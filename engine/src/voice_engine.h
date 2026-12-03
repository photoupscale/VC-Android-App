#pragma once

#include <atomic>
#include <cstdint>
#include <complex>
#include <vector>

#include "fft.h"
#include "voice_match.h"

namespace vc {

struct VoiceParams {
  // Pitch shift in semitones. Male->female is typically +4..+7, female->male -4..-7.
  float pitchSemitones = 0.0f;
  // If > 0, ignore pitchSemitones and shift the speaker's average pitch to this
  // many Hz instead (adult women speak at ~190-260 Hz, men at ~100-130 Hz).
  float targetHz = 0.0f;
  // Formant (vocal tract) scaling. >1 sounds smaller/female, <1 larger/male.
  float formantRatio = 1.0f;
  // High-shelf tilt above ~3 kHz in dB. Female voices usually sit slightly brighter.
  float brightnessDb = 0.0f;
  // 0..1 aspiration noise shaped by the vocal tract above ~1.5 kHz. Female
  // voices are naturally breathier; a little of this hides the "buzzy" sound
  // of a shifted male voice.
  float breathiness = 0.0f;
  // Scales how far pitch moves around the speaker's average while talking.
  // Women's speech typically spans a wider range than men's; 1 = unchanged.
  float intonation = 1.0f;
  // Dry/wet mix, 1 = fully converted.
  float mix = 1.0f;
};

// Streaming mono voice converter: phase-vocoder pitch shift with spectral
// envelope (formant) preservation and independent formant warping.
//
// The envelope is estimated per frame by cepstral liftering. The excitation
// (envelope-flattened spectrum) is pitch-shifted, then re-coloured with the
// envelope warped by formantRatio. Keeping pitch and formants decoupled is
// what avoids the "chipmunk" / robotic sound of a plain pitch shift.
//
// process() is real-time safe: no allocation, no locks.
class VoiceEngine {
 public:
  explicit VoiceEngine(int sampleRate);

  // Thread-safe; picked up at the next analysis frame.
  void setParams(const VoiceParams& p);
  // Tone-matching EQ: kEqBands gains in dB at eqBandHz(i); nullptr resets to flat.
  // Thread-safe; picked up at the next analysis frame.
  void setEq(const float* gainsDb);
  void setEnabled(bool enabled) { enabled_.store(enabled); }
  bool enabled() const { return enabled_.load(); }

  // in and out may alias.
  void process(const float* in, float* out, int numSamples);

  void reset();

  int sampleRate() const { return sampleRate_; }
  int latencySamples() const { return fftSize_ - hop_; }

 private:
  void processFrame();
  void estimateEnvelope(const float* mag, float* env);

  const int sampleRate_;
  const int fftSize_;
  const int oversample_ = 4;
  const int hop_;
  const int lifter_;

  Fft fft_;
  std::vector<float> window_;
  float olaGain_ = 1.0f;
  std::vector<float> inFifo_;
  std::vector<float> outFifo_;
  std::vector<float> outAccum_;
  std::vector<std::complex<float>> spectrum_;
  std::vector<std::complex<float>> cepstrum_;
  std::vector<float> lastPhase_;
  std::vector<float> anaPhase_;
  std::vector<float> prevSynPhase_;
  std::vector<float> synPhase_;
  std::vector<float> peakPhase_;  // indexed by input peak bin
  std::vector<float> synBest_;
  std::vector<int> peaks_;
  std::vector<int> peakOf_;
  std::vector<float> anaMag_;
  std::vector<float> anaFreq_;
  std::vector<float> env_;
  std::vector<float> synMag_;
  int rover_;

  // Pending params written by the UI thread, current params used by audio thread.
  std::atomic<float> pIntonation_{1.0f};
  std::atomic<float> pTargetHz_{0.0f};
  float speakerSt_ = 0.0f;     // speaker's average pitch, semitones re 1 Hz
  float voicedSeconds_ = 0.0f;
  static constexpr int kHistBins = 72;            // 60 Hz .. ~490 Hz in half semitones
  static constexpr float kHistLowSt = 70.88f;     // 12 * log2(60)
  std::array<float, kHistBins> pitchHist_{};
  float intonation_ = 1.0f;
  // Pitch tracking (cepstral peak from estimateEnvelope).
  static constexpr float kVoicedCepstrum = 0.08f;
  float cepPeak_ = 0.0f, cepQuef_ = 0.0f;
  float noiseFloor_ = 1.0f;
  float meanSt_ = 0.0f, intonationSt_ = 0.0f;
  float pulseShift_ = 0.0f;
  std::atomic<float> pPitch_{0.0f}, pFormant_{1.0f}, pBright_{0.0f}, pBreath_{0.0f}, pMix_{1.0f};
  float pitch_ = 1.0f, formant_ = 1.0f, brightDb_ = 0.0f, breath_ = 0.0f, mix_ = 1.0f;
  float shelfDb_ = 1e9f;  // brightness the shelf_ table was built for
  std::vector<float> shelf_;
  std::vector<float> breathWeight_;
  uint32_t rng_ = 0x9E3779B9u;
  std::atomic<bool> enabled_{true};
  float wet_ = 1.0f;  // smoothed enable crossfade
  std::vector<float> dryDelay_;
  int dryPos_ = 0;
  std::array<std::atomic<float>, kEqBands> pendingEq_{};
  std::atomic<bool> eqDirty_{true};
  std::vector<float> eqGain_;  // per-bin linear gain
};

}  // namespace vc
