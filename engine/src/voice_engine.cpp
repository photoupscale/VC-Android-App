#include "voice_engine.h"

#include <algorithm>
#include <cmath>

namespace vc {
namespace {

constexpr float kPi = static_cast<float>(M_PI);
constexpr float kTwoPi = 2.0f * kPi;

int chooseFftSize(int sampleRate) {
  // 32-43 ms analysis window: long enough to resolve the harmonics of a low
  // male voice (needed for phase locking), short enough for call latency.
  return sampleRate > 24000 ? 2048 : 512;
}

int chooseLifter(int sampleRate) {
  // Keep quefrencies below the shortest expected pitch period (~600 Hz)
  // so the envelope follows formants, not harmonics.
  return std::max(12, sampleRate / 600);
}

inline float wrapPhase(float x) {
  return x - kTwoPi * std::nearbyint(x / kTwoPi);
}

inline float softClip(float x) {
  const float a = std::fabs(x);
  if (a <= 0.9f) return x;
  const float y = 0.9f + 0.1f * std::tanh((a - 0.9f) / 0.1f);
  return x < 0 ? -y : y;
}

}  // namespace

VoiceEngine::VoiceEngine(int sampleRate)
    : sampleRate_(sampleRate),
      fftSize_(chooseFftSize(sampleRate)),
      hop_(fftSize_ / oversample_),
      lifter_(chooseLifter(sampleRate)),
      fft_(fftSize_),
      window_(fftSize_),
      inFifo_(fftSize_),
      outFifo_(fftSize_),
      outAccum_(2 * fftSize_),
      spectrum_(fftSize_),
      cepstrum_(fftSize_),
      lastPhase_(fftSize_ / 2 + 1),
      anaPhase_(fftSize_ / 2 + 1),
      prevSynPhase_(fftSize_ / 2 + 1),
      synPhase_(fftSize_ / 2 + 1),
      peakPhase_(fftSize_ / 2 + 1),
      synBest_(fftSize_ / 2 + 1),
      peaks_(fftSize_ / 2 + 1),
      peakOf_(fftSize_ / 2 + 1),
      anaMag_(fftSize_ / 2 + 1),
      anaFreq_(fftSize_ / 2 + 1),
      env_(fftSize_ / 2 + 1),
      synMag_(fftSize_ / 2 + 1),
      rover_(0),
      shelf_(fftSize_ / 2 + 1, 1.0f),
      breathWeight_(fftSize_ / 2 + 1),
      dryDelay_(fftSize_),
      eqGain_(fftSize_ / 2 + 1, 1.0f) {
  for (int i = 0; i < fftSize_; ++i) {
    window_[i] = 0.5f - 0.5f * std::cos(kTwoPi * i / fftSize_);
  }
  float sumSq = 0.0f;
  for (float w : window_) sumSq += w * w;
  olaGain_ = sumSq / hop_;
  const float binHz = static_cast<float>(sampleRate_) / fftSize_;
  for (int k = 0; k <= fftSize_ / 2; ++k) {
    const float hz = k * binHz;
    breathWeight_[k] = 1.0f / (1.0f + std::exp(-(hz - 1500.0f) / 300.0f));
  }
  reset();
}

void VoiceEngine::setParams(const VoiceParams& p) {
  pPitch_.store(std::clamp(p.pitchSemitones, -12.0f, 12.0f));
  pIntonation_.store(std::clamp(p.intonation, 0.5f, 2.0f));
  pTargetHz_.store(p.targetHz > 0.0f ? std::clamp(p.targetHz, 60.0f, 500.0f) : 0.0f);
  pFormant_.store(std::clamp(p.formantRatio, 0.6f, 1.6f));
  pBright_.store(std::clamp(p.brightnessDb, -12.0f, 12.0f));
  pBreath_.store(std::clamp(p.breathiness, 0.0f, 1.0f));
  pMix_.store(std::clamp(p.mix, 0.0f, 1.0f));
}

void VoiceEngine::setEq(const float* gainsDb) {
  for (int b = 0; b < kEqBands; ++b) {
    pendingEq_[b].store(gainsDb ? std::clamp(gainsDb[b], -12.0f, 12.0f) : 0.0f);
  }
  eqDirty_.store(true);
}

void VoiceEngine::reset() {
  std::fill(inFifo_.begin(), inFifo_.end(), 0.0f);
  std::fill(outFifo_.begin(), outFifo_.end(), 0.0f);
  std::fill(outAccum_.begin(), outAccum_.end(), 0.0f);
  std::fill(lastPhase_.begin(), lastPhase_.end(), 0.0f);
  std::fill(prevSynPhase_.begin(), prevSynPhase_.end(), 0.0f);
  std::fill(dryDelay_.begin(), dryDelay_.end(), 0.0f);
  rover_ = latencySamples();
  pulseShift_ = 0.0f;
  meanSt_ = 0.0f;
  intonationSt_ = 0.0f;
  speakerSt_ = 0.0f;
  voicedSeconds_ = 0.0f;
  pitchHist_.fill(0.0f);
  noiseFloor_ = 1.0f;
  dryPos_ = 0;
  wet_ = enabled_.load() ? 1.0f : 0.0f;
}

void VoiceEngine::process(const float* in, float* out, int numSamples) {
  const int latency = latencySamples();
  const float wetTarget = enabled_.load() ? 1.0f : 0.0f;
  // ~10 ms crossfade when toggled mid-call, so switching never clicks.
  const float smooth = 1.0f / (0.01f * sampleRate_);

  for (int i = 0; i < numSamples; ++i) {
    const float x = in[i];
    inFifo_[rover_] = x;
    const float y = outFifo_[rover_ - latency];
    ++rover_;
    if (rover_ >= fftSize_) {
      rover_ = latency;
      processFrame();
    }

    // Delay the dry path by the same latency so mixing does not comb-filter.
    const float dry = dryDelay_[dryPos_];
    dryDelay_[dryPos_] = x;
    dryPos_ = (dryPos_ + 1) % latency;

    wet_ += (wetTarget - wet_) * smooth;
    const float w = wet_ * mix_;
    out[i] = softClip(dry * (1.0f - w) + y * w);
  }
}

void VoiceEngine::estimateEnvelope(const float* mag, float* env) {
  const int n = fftSize_;
  const int half = n / 2;
  for (int k = 0; k <= half; ++k) {
    cepstrum_[k] = std::log(mag[k] + 1e-6f);
  }
  for (int k = half + 1; k < n; ++k) cepstrum_[k] = cepstrum_[n - k];

  fft_.inverse(cepstrum_.data());
  const float norm = 1.0f / n;

  // Pitch from the cepstral peak over 70-450 Hz; the envelope uses only low quefrencies.
  const int qMin = std::max(lifter_ + 1, sampleRate_ / 450);
  const int qMax = std::min(half - 1, sampleRate_ / 70);
  int best = qMin;
  for (int q = qMin; q <= qMax; ++q) {
    if (cepstrum_[q].real() > cepstrum_[best].real()) best = q;
  }
  cepPeak_ = cepstrum_[best].real() * norm;
  cepQuef_ = static_cast<float>(best);
  if (best > qMin && best < qMax) {
    const float a = cepstrum_[best - 1].real(), b = cepstrum_[best].real(), c = cepstrum_[best + 1].real();
    const float d = a - 2 * b + c;
    if (d < 0) cepQuef_ += 0.5f * (a - c) / d;
  }

  for (int q = 0; q < n; ++q) {
    float w;
    if (q < lifter_ || q > n - lifter_) {
      w = 1.0f;
    } else if (q == lifter_ || q == n - lifter_) {
      w = 0.5f;
    } else {
      w = 0.0f;
    }
    cepstrum_[q] = std::complex<float>(cepstrum_[q].real() * norm * w, 0.0f);
  }
  fft_.forward(cepstrum_.data());
  for (int k = 0; k <= half; ++k) {
    env[k] = std::exp(cepstrum_[k].real());
  }
}

void VoiceEngine::processFrame() {
  const int n = fftSize_;
  const int half = n / 2;
  const float expected = kTwoPi * hop_ / n;
  const float binHz = static_cast<float>(sampleRate_) / n;

  // Pick up new parameters once per frame.
  const float fixedSemitones = pPitch_.load();
  const float targetHz = pTargetHz_.load();
  intonation_ = pIntonation_.load();
  formant_ = pFormant_.load();
  brightDb_ = pBright_.load();
  breath_ = pBreath_.load();
  mix_ = pMix_.load();
  if (eqDirty_.exchange(false)) {
    // Interpolate band gains in log-frequency onto the FFT bins.
    std::array<float, kEqBands> db;
    for (int b = 0; b < kEqBands; ++b) db[b] = pendingEq_[b].load();
    const float logMin = std::log(kEqMinHz);
    const float perBand = std::log(kEqMaxHz / kEqMinHz) / (kEqBands - 1);
    for (int k = 0; k <= half; ++k) {
      const float hz = std::max(k * binHz, 1.0f);
      const float pos = std::clamp((std::log(hz) - logMin) / perBand, 0.0f, static_cast<float>(kEqBands - 1));
      const int b0 = std::min(static_cast<int>(pos), kEqBands - 2);
      const float frac = pos - b0;
      eqGain_[k] = std::pow(10.0f, (db[b0] * (1.0f - frac) + db[b0 + 1] * frac) / 20.0f);
    }
  }
  if (brightDb_ != shelfDb_) {
    // Rebuilt only when brightness changes, not every frame.
    shelfDb_ = brightDb_;
    const float gain = std::pow(10.0f, brightDb_ / 20.0f);
    for (int k = 0; k <= half; ++k) {
      const float hz = k * binHz;
      shelf_[k] = 1.0f + (gain - 1.0f) / (1.0f + std::exp(-(hz - 3000.0f) / 400.0f));
    }
  }

  // --- Analysis ---
  for (int k = 0; k < n; ++k) {
    spectrum_[k] = std::complex<float>(inFifo_[k] * window_[k], 0.0f);
  }
  fft_.forward(spectrum_.data());

  for (int k = 0; k <= half; ++k) {
    const float mag = 2.0f * std::abs(spectrum_[k]);
    const float phase = std::arg(spectrum_[k]);
    float delta = phase - lastPhase_[k];
    lastPhase_[k] = phase;
    delta -= k * expected;
    delta = wrapPhase(delta);
    anaMag_[k] = mag;
    anaPhase_[k] = phase;
    anaFreq_[k] = k + delta * oversample_ / kTwoPi;  // true frequency in bins
  }

  estimateEnvelope(anaMag_.data(), env_.data());

  // --- Fundamental: cepstral estimate refined on the harmonic peaks ---
  float f0Bins = 0.0f;  // fundamental in FFT bins, 0 when unvoiced
  {
    float frameEnergy = 0.0f;
    for (int k = 0; k <= half; ++k) frameEnergy += anaMag_[k] * anaMag_[k];
    noiseFloor_ = std::min(noiseFloor_ * 1.002f + 1e-12f, frameEnergy);
    const bool loudEnough = frameEnergy > 1e-7f && frameEnergy > 8.0f * noiseFloor_;
    if (loudEnough && cepPeak_ > kVoicedCepstrum) {
      const float guess = n / cepQuef_;
      float num = 0.0f, den = 0.0f;
      for (int k = 1; k <= half; ++k) {
        if (!(anaMag_[k] > anaMag_[k - 1] && anaMag_[k] >= anaMag_[k + 1 > half ? half : k + 1])) continue;
        const float h = std::round(anaFreq_[k] / guess);
        if (h < 1.0f || h > 12.0f || std::fabs(anaFreq_[k] / guess - h) > 0.2f) continue;
        num += anaMag_[k] * anaFreq_[k];
        den += anaMag_[k] * h;
      }
      f0Bins = den > 0.0f ? num / den : guess;
    }
  }

  // --- Livelier intonation: widen pitch movement around the speaker's average ---
  float extraSemitones = 0.0f;
  if (f0Bins > 0.0f) {
    const float st = 12.0f * std::log2(f0Bins * binHz);
    if (meanSt_ <= 0.0f) meanSt_ = st;
    // ~3 s running average of the speaker's pitch.
    meanSt_ += (st - meanSt_) * (static_cast<float>(hop_) / (3.0f * sampleRate_));
    const float dev = std::clamp(st - meanSt_, -6.0f, 6.0f);
    extraSemitones = std::clamp((intonation_ - 1.0f) * dev, -4.0f, 4.0f);

    // Speaker's natural pitch: the peak of a decaying pitch histogram (half-semitone
    // bins). Using the most common pitch, not the mean, ignores tracker errors.
    // It settles within a couple of seconds of speech, then follows ~10 s.
    voicedSeconds_ += static_cast<float>(hop_) / sampleRate_;
    const float tau = std::clamp(voicedSeconds_, 0.5f, 10.0f);
    const float decay = 1.0f - static_cast<float>(hop_) / (tau * sampleRate_);
    for (float& h : pitchHist_) h *= decay;
    const float pos = (st - kHistLowSt) * 2.0f;
    const int bin = static_cast<int>(std::lround(pos));
    if (bin >= 0 && bin < kHistBins) pitchHist_[bin] += 1.0f;
    int peak = 0;
    for (int i = 1; i < kHistBins; ++i) if (pitchHist_[i] > pitchHist_[peak]) peak = i;
    float wsum = 0.0f, isum = 0.0f;
    for (int i = std::max(0, peak - 3); i <= std::min(kHistBins - 1, peak + 3); ++i) {
      wsum += pitchHist_[i];
      isum += pitchHist_[i] * i;
    }
    if (wsum > 0.0f) speakerSt_ = kHistLowSt + 0.5f * isum / wsum;
  }
  // With a target voice pitch, the shift is whatever takes this speaker there,
  // so a deep and a light male voice both land in the same female range.
  float baseSemitones = fixedSemitones;
  if (targetHz > 0.0f) {
    // Before any speech is heard, assume a typical voice of the opposite range.
    const float speaker = speakerSt_ > 0.0f ? speakerSt_ : 12.0f * std::log2(targetHz >= 165.0f ? 120.0f : 210.0f);
    baseSemitones = std::clamp(12.0f * std::log2(targetHz) - speaker, -14.0f, 14.0f);
  }
  // Glide rather than jump, so octave errors in the tracker never sound like a crack.
  intonationSt_ += (extraSemitones - intonationSt_) * 0.3f;
  pitch_ = std::pow(2.0f, (baseSemitones + intonationSt_) / 12.0f);

  // Spectral peaks and the region of bins each one owns (split at the lowest
  // bin between neighbouring peaks). Used for phase locking below.
  int numPeaks = 0;
  for (int k = 2; k <= half - 2; ++k) {
    const float m = anaMag_[k];
    if (m > anaMag_[k - 1] && m >= anaMag_[k + 1] && m > anaMag_[k - 2] && m >= anaMag_[k + 2]) peaks_[numPeaks++] = k;
  }
  if (numPeaks == 0) peaks_[numPeaks++] = 1;
  {
    int p = 0;
    for (int k = 0; k <= half; ++k) {
      while (p + 1 < numPeaks) {
        // Boundary: the quietest bin between peak p and p+1.
        int lo = peaks_[p], hi = peaks_[p + 1], valley = lo;
        if (k <= lo) break;
        for (int j = lo; j <= hi; ++j) if (anaMag_[j] < anaMag_[valley]) valley = j;
        if (k < valley) break;
        ++p;
      }
      peakOf_[k] = peaks_[p];
    }
  }

  // --- Pitch shift the flattened excitation, with identity phase locking ---
  // Only peak bins advance their phase from the previous frame; the bins around
  // each peak keep their phase offset relative to it, as in the input. This
  // keeps the harmonics of each glottal pulse aligned, which is what removes
  // the hollow, echoey "phasey" sound of a plain phase vocoder.
  std::fill(synMag_.begin(), synMag_.end(), 0.0f);
  std::fill(synBest_.begin(), synBest_.end(), -1.0f);
  float excitationSum = 0.0f;
  // In voiced frames each harmonic h is rotated by h times the phase gap between
  // the shifted and the original fundamental. That is a pure time shift of every
  // glottal pulse, so the pulses stay sharp instead of smearing into a buzz.
  if (f0Bins > 0.0f) {
    pulseShift_ = wrapPhase(pulseShift_ + kTwoPi * f0Bins * hop_ / n * (pitch_ - 1.0f));
  }
  for (int i = 0; i < numPeaks; ++i) {
    const int k = peaks_[i];
    const int idx = static_cast<int>(std::lround(k * pitch_));
    if (idx > half) continue;
    const float h = f0Bins > 0.0f ? std::round(anaFreq_[k] / f0Bins) : 0.0f;
    if (h >= 1.0f && std::fabs(anaFreq_[k] / f0Bins - h) < 0.25f) {
      // FFT phase is measured at the frame start but the window is centred, so moving a
      // lobe by an odd number of bins flips it at the centre; -pi*shift undoes that.
      peakPhase_[k] = wrapPhase(anaPhase_[k] + h * pulseShift_ - kPi * static_cast<float>(idx - k));
    } else {
      const float advance = kTwoPi * (anaFreq_[k] * pitch_ - idx) / oversample_ + idx * expected;
      peakPhase_[k] = wrapPhase(prevSynPhase_[idx] + advance);
    }
  }
  for (int k = 0; k <= half; ++k) {
    const float exc = anaMag_[k] / (env_[k] + 1e-9f);
    excitationSum += exc * exc;
    // Each peak's lobe moves as a block, keeping its shape instead of being stretched.
    const int pk = peakOf_[k];
    const int idx = k + static_cast<int>(std::lround(pk * pitch_)) - pk;
    if (idx < 0 || idx > half) continue;
    synMag_[idx] += exc;
    if (exc > synBest_[idx]) {
      // When several input bins land on one output bin, the loudest sets the phase.
      synBest_[idx] = exc;
      synPhase_[idx] = peakPhase_[pk] + (anaPhase_[k] - anaPhase_[pk]);
    }
  }
  // Output bins nothing mapped to (pitch up) borrow the phase of their neighbour.
  for (int k = 1; k <= half; ++k) {
    if (synBest_[k] < 0.0f) synPhase_[k] = synPhase_[k - 1];
  }
  // Breath noise sits at the excitation's RMS level and is then coloured by the
  // envelope, so it follows the voice and is silent when the speaker is.
  const float noiseLevel = 3.0f * breath_ * std::sqrt(excitationSum / (half + 1));

  // --- Re-apply warped envelope + brightness, then resynthesise ---
  for (int k = 0; k <= half; ++k) {
    const float src = k / formant_;
    float e;
    if (src >= half) {
      e = env_[half];
    } else {
      const int i0 = static_cast<int>(src);
      const float frac = src - i0;
      e = env_[i0] * (1.0f - frac) + env_[i0 + 1] * frac;
    }
    const float colour = e * shelf_[k] * eqGain_[k];
    const float mag = synMag_[k] * colour;

    prevSynPhase_[k] = synPhase_[k];
    spectrum_[k] = std::polar(mag, synPhase_[k]);
    if (noiseLevel > 0.0f && breathWeight_[k] > 0.01f) {
      rng_ ^= rng_ << 13;
      rng_ ^= rng_ >> 17;
      rng_ ^= rng_ << 5;
      const float u = (rng_ >> 8) * (1.0f / 16777216.0f);
      spectrum_[k] += std::polar(noiseLevel * breathWeight_[k] * colour, kTwoPi * u);
    }
  }
  for (int k = half + 1; k < n; ++k) spectrum_[k] = 0.0f;

  fft_.inverse(spectrum_.data());

  // Undo the FFT size and the Hann^2 overlap-add gain (1.5 at 4x overlap).
  const float scale = 1.0f / (n * olaGain_);
  for (int k = 0; k < n; ++k) {
    outAccum_[k] += window_[k] * spectrum_[k].real() * scale;
  }
  for (int k = 0; k < hop_; ++k) outFifo_[k] = outAccum_[k];
  std::move(outAccum_.begin() + hop_, outAccum_.begin() + hop_ + n, outAccum_.begin());
  std::fill(outAccum_.begin() + n, outAccum_.end(), 0.0f);
  std::move(inFifo_.begin() + hop_, inFifo_.end(), inFifo_.begin());
}

}  // namespace vc
