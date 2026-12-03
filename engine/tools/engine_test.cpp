// Sanity checks for the DSP engine: pitch lands where expected, output level
// stays close to input, and the engine stays stable on silence and noise.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <random>
#include <vector>

#include "../src/fft.h"
#include "../src/voice_engine.h"

namespace {

int failures = 0;

void check(bool ok, const char* what) {
  std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) ++failures;
}

float rms(const std::vector<float>& x, size_t from) {
  double s = 0;
  for (size_t i = from; i < x.size(); ++i) s += x[i] * x[i];
  return static_cast<float>(std::sqrt(s / (x.size() - from)));
}

float dominantHz(const std::vector<float>& x, size_t from, int sr) {
  const int n = 8192;
  vc::Fft fft(n);
  std::vector<std::complex<float>> buf(n);
  for (int i = 0; i < n; ++i) {
    const float w = 0.5f - 0.5f * std::cos(2 * M_PI * i / n);
    buf[i] = x[from + i] * w;
  }
  fft.forward(buf.data());
  int best = 1;
  for (int k = 1; k < n / 2; ++k) {
    if (std::abs(buf[k]) > std::abs(buf[best])) best = k;
  }
  return static_cast<float>(best) * sr / n;
}

// Energy above 2 kHz, where breath noise lives.
float highBand(const std::vector<float>& x, size_t from, int sr) {
  const int n = 8192;
  vc::Fft fft(n);
  std::vector<std::complex<float>> buf(n);
  for (int i = 0; i < n; ++i) buf[i] = x[from + i] * (0.5f - 0.5f * std::cos(2 * M_PI * i / n));
  fft.forward(buf.data());
  double e = 0;
  for (int k = 2000 * n / sr; k < n / 2; ++k) e += std::norm(buf[k]);
  return static_cast<float>(e);
}

// Peak-to-RMS per 50 ms block, averaged: high for sharp glottal-like pulses,
// lower when a phase vocoder smears the harmonics' alignment.
float crest(const std::vector<float>& x, size_t from, int sr) {
  const size_t block = sr / 20;
  double acc = 0;
  int blocks = 0;
  for (size_t b = from; b + block < x.size(); b += block) {
    double s = 0, pk = 0;
    for (size_t i = b; i < b + block; ++i) {
      s += x[i] * x[i];
      pk = std::max(pk, static_cast<double>(std::fabs(x[i])));
    }
    acc += pk / std::sqrt(s / block);
    ++blocks;
  }
  return static_cast<float>(acc / blocks);
}

// Pulse train at f0 (with 5 Hz vibrato) whose harmonics fall as 1/frequency, up to 5 kHz.
std::vector<float> pulses(int sr, float f0, float seconds) {
  std::vector<float> v(static_cast<size_t>(sr * seconds));
  double ph = 0;
  for (size_t i = 0; i < v.size(); ++i) {
    const double f = f0 * (1 + 0.03 * std::sin(2 * M_PI * 5 * i / sr));
    ph += 2 * M_PI * f / sr;
    float s = 0;
    for (int h = 1; h * f < 5000; ++h) s += std::cos(h * ph) * 130.0f / (h * f0);
    v[i] = 0.05f * s;
  }
  return v;
}

// Fundamental near `at` seconds, from a 0.25 s window with parabolic interpolation.
float f0At(const std::vector<float>& x, float at, int sr) {
  const int n = 4096;
  vc::Fft fft(n);
  std::vector<std::complex<float>> buf(n);
  const size_t from = static_cast<size_t>(at * sr) - sr / 8;
  for (int i = 0; i < n; ++i) buf[i] = x[from + i * sr / 16000] * (0.5f - 0.5f * std::cos(2 * M_PI * i / n));
  fft.forward(buf.data());
  int best = 60 * n / 16000;
  for (int k = best; k < 400 * n / 16000; ++k) if (std::abs(buf[k]) > std::abs(buf[best])) best = k;
  const float a = std::abs(buf[best - 1]), b = std::abs(buf[best]), c = std::abs(buf[best + 1]);
  return (best + 0.5f * (a - c) / (a - 2 * b + c)) * 16000.0f / n;
}

std::vector<float> run(int sr, const std::vector<float>& in, vc::VoiceParams p) {
  vc::VoiceEngine e(sr);
  e.setParams(p);
  e.reset();
  std::vector<float> out(in.size());
  for (size_t i = 0; i < in.size(); i += 160) {
    const int n = static_cast<int>(std::min<size_t>(160, in.size() - i));
    e.process(in.data() + i, out.data() + i, n);
  }
  return out;
}

}  // namespace

int main() {
  for (int sr : {16000, 48000}) {
    std::vector<float> sine(sr * 2);
    for (size_t i = 0; i < sine.size(); ++i) sine[i] = 0.3f * std::sin(2 * M_PI * 200.0 * i / sr);

    vc::VoiceParams up;
    up.pitchSemitones = 12;
    up.formantRatio = 1.0f;
    auto out = run(sr, sine, up);
    const float hz = dominantHz(out, sr / 2, sr);
    char msg[128];
    std::snprintf(msg, sizeof msg, "%d Hz: +12 st moves 200 Hz to ~400 Hz (got %.1f)", sr, hz);
    check(std::fabs(hz - 400.0f) < 8.0f, msg);

    vc::VoiceParams down;
    down.pitchSemitones = -5;
    down.formantRatio = 0.87f;
    out = run(sr, sine, down);
    const float hzDown = dominantHz(out, sr / 2, sr);
    const float expected = 200.0f * std::pow(2.0f, -5.0f / 12.0f);
    std::snprintf(msg, sizeof msg, "%d Hz: -5 st moves 200 Hz to ~%.0f Hz (got %.1f)", sr, expected, hzDown);
    check(std::fabs(hzDown - expected) < 8.0f, msg);

    vc::VoiceParams flat;
    out = run(sr, sine, flat);
    const float ratio = rms(out, sr / 2) / rms(sine, sr / 2);
    std::snprintf(msg, sizeof msg, "%d Hz: level preserved at 0 st (ratio %.2f)", sr, ratio);
    check(ratio > 0.7f && ratio < 1.3f, msg);

    std::mt19937 rng(1);
    std::normal_distribution<float> nd(0.0f, 0.1f);
    std::vector<float> noise(sr);
    for (auto& v : noise) v = nd(rng);
    out = run(sr, noise, up);
    bool finite = true;
    for (float v : out) finite = finite && std::isfinite(v) && std::fabs(v) <= 1.0f;
    std::snprintf(msg, sizeof msg, "%d Hz: stable and bounded on noise", sr);
    check(finite, msg);

    // Voice-like source: 140 Hz with harmonics falling off at 12 dB/octave.
    std::vector<float> voice(sr * 2);
    for (size_t i = 0; i < voice.size(); ++i) {
      float v = 0.0f;
      for (int h = 1; 140 * h < sr / 2 && h <= 40; ++h) v += std::sin(2 * M_PI * 140.0 * h * i / sr) / (h * h);
      voice[i] = 0.25f * v;
    }
    vc::VoiceParams female;
    female.pitchSemitones = 5;
    female.formantRatio = 1.16f;
    const auto plainOut = run(sr, voice, female);
    vc::VoiceParams breathy = female;
    breathy.breathiness = 0.4f;
    const auto breathOut = run(sr, voice, breathy);
    const float hfGainDb = 10.0f * std::log10(highBand(breathOut, sr / 2, sr) / highBand(plainOut, sr / 2, sr));
    const float levelRatio = rms(breathOut, sr / 2) / rms(plainOut, sr / 2);
    std::snprintf(msg, sizeof msg, "%d Hz: breathiness 0.4 adds air above 2 kHz (+%.1f dB) without changing loudness (x%.2f)",
                  sr, hfGainDb, levelRatio);
    check(hfGainDb > 1.5f && hfGainDb < 15.0f && levelRatio < 1.3f, msg);

    // Phase locking keeps the shifted glottal pulses sharp (a smeared, phasey
    // vocoder sound drops to ~2.5 here; ideal pulse trains score 4.4 / 5.0).
    const auto source = pulses(sr, 130.0f, 3.0f);
    for (float st : {5.0f, -5.0f}) {
      vc::VoiceParams shift;
      shift.pitchSemitones = st;
      const float c = crest(run(sr, source, shift), sr, sr);
      std::snprintf(msg, sizeof msg, "%d Hz: %+.0f st keeps glottal pulses sharp (crest %.2f)", sr, st, c);
      check(c > 3.5f, msg);
    }

    // Intonation: a slow 0.25 Hz pitch swing of +-10% should come out wider at 1.5.
    std::vector<float> melody(sr * 12);
    {
      double ph = 0;
      for (size_t i = 0; i < melody.size(); ++i) {
        const double f = 130 * (1 + 0.1 * std::sin(2 * M_PI * 0.25 * i / sr));
        ph += 2 * M_PI * f / sr;
        float v = 0;
        for (int h = 1; h * f < 4000; ++h) v += std::sin(h * ph) / (h * h);
        melody[i] = 0.25f * v;
      }
    }
    vc::VoiceParams lively;
    lively.intonation = 1.5f;
    const auto livelyOut = run(sr, melody, lively);
    const float inRange = 12 * std::log2(f0At(melody, 9, sr) / f0At(melody, 11, sr));
    const float outRange = 12 * std::log2(f0At(livelyOut, 9, sr) / f0At(livelyOut, 11, sr));
    std::snprintf(msg, sizeof msg, "%d Hz: intonation 1.5 widens a %.1f st swing (got %.1f st)", sr, inRange, outRange);
    check(outRange > inRange * 1.2f && outRange < inRange * 1.7f, msg);
    vc::VoiceParams steady;
    const auto steadyOut = run(sr, melody, steady);
    const float steadyRange = 12 * std::log2(f0At(steadyOut, 9, sr) / f0At(steadyOut, 11, sr));
    std::snprintf(msg, sizeof msg, "%d Hz: intonation 1.0 leaves the swing alone (got %.1f st)", sr, steadyRange);
    check(std::fabs(steadyRange - inRange) < 0.3f, msg);

    // Target pitch: a deep and a light male voice both end up near 220 Hz.
    for (float f0 : {100.0f, 135.0f}) {
      vc::VoiceParams toFemale;
      toFemale.targetHz = 220.0f;
      toFemale.formantRatio = 1.2f;
      const auto out = run(sr, pulses(sr, f0, 4.0f), toFemale);
      const float got = f0At(out, 3.0f, sr);
      std::snprintf(msg, sizeof msg, "%d Hz: target 220 Hz takes a %.0f Hz voice to %.0f Hz", sr, f0, got);
      check(std::fabs(12 * std::log2(got / 220.0f)) < 0.7f, msg);
    }

    std::vector<float> silence(sr, 0.0f);
    out = run(sr, silence, breathy);
    std::snprintf(msg, sizeof msg, "%d Hz: silence stays silent", sr);
    check(rms(out, 0) < 1e-4f, msg);
  }
  // Rough CPU budget: one second of 48 kHz audio must convert far faster than real time.
  {
    std::vector<float> speechish(48000 * 10);
    for (size_t i = 0; i < speechish.size(); ++i) {
      speechish[i] = 0.2f * std::sin(2 * M_PI * 140.0 * i / 48000) + 0.05f * std::sin(2 * M_PI * 2400.0 * i / 48000);
    }
    vc::VoiceParams p;
    p.pitchSemitones = 5;
    p.formantRatio = 1.16f;
    p.breathiness = 0.2f;
    const auto t0 = std::chrono::steady_clock::now();
    run(48000, speechish, p);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("INFO 10 s of 48 kHz audio converted in %.3f s (%.1f%% of real time)\n", secs, secs * 10.0);
  }
  return failures == 0 ? 0 : 1;
}
