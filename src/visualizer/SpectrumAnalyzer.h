// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <array>
#include <complex>
#include <cstddef>
#include <vector>

namespace ember {

// The numbers behind Kodi's Spectrum visualization (visualization.spectrum,
// GPL-2.0-or-later, Team Kodi): a 16 x 16 grid of bars, frequency bands
// across and time going back, each bar easing toward its target height by a
// fixed step per frame.
//
// Kodi's add-on takes the peak of raw samples in each "band"; here each band
// is the peak of a real spectrum (a 2048-point FFT, 16 bands spaced evenly
// in octaves from 50 Hz to 16 kHz), with Kodi's height curve on top.
class SpectrumAnalyzer {
 public:
  static constexpr int kBands = 16;
  static constexpr int kRows = 16;
  static constexpr int kFftSize = 2048;
  // New samples per analysis. Kodi's add-on gets 256 stereo frames per
  // call, and each call pushes the grid back one row.
  static constexpr int kHop = 256;
  static constexpr float kLowHz = 50.0f;
  static constexpr float kHighHz = 16000.0f;

  explicit SpectrumAnalyzer(int sample_rate);

  // Feeds mono samples in [-1, 1]. Every kHop samples, the grid moves back a
  // row and the newest row gets the current spectrum.
  void push(const float* samples, size_t count);

  // Moves the shown heights toward the targets: |frames| is the time since
  // the last call in 60 Hz frames, so the speed holds at any refresh rate.
  void ease(float frames);

  // Row 0 is the newest.
  float shown(int row, int band) const { return shown_[row][band]; }
  float target(int row, int band) const { return target_[row][band]; }

  void clear();

  // How loud the last kLoudnessSeconds were: the mean A-weighted power over
  // that time (not the mean of decibels), in dB relative to a full-scale
  // sine (dBFS). Silence reads kSilenceDb.
  static constexpr float kLoudnessSeconds = 3.0f;
  static constexpr float kSilenceDb = -100.0f;
  float loudness() const;

  // The A-weighting curve's gain at |hz|, in dB (0 at 1 kHz).
  static float AWeightingDb(float hz);

  // Kodi's "bar height": 0.5 small, 1 standard, 2 big, 3 real big.
  void setHeightFactor(float factor) { height_factor_ = factor; }
  // Kodi's "speed": the most a bar moves per frame (0.0125 is its default).
  void setSpeed(float speed) { speed_ = speed; }

  // The first FFT bin of |band|; band kBands gives the end of the last one.
  int bandStart(int band) const { return band_start_[band]; }
  float binHz() const { return static_cast<float>(sample_rate_) / kFftSize; }

  // Kodi's curve: a peak |amplitude| (1 = full scale) becomes a bar height,
  // about 1 at full scale and 0 at -48 dB.
  static float Height(float amplitude, float factor);

  // In-place radix-2 FFT; |data|'s size is a power of two.
  static void Fft(std::vector<std::complex<float>>& data);

 private:
  void analyse();

  int sample_rate_;
  float height_factor_ = 1.0f;
  float speed_ = 0.0125f;

  std::array<int, kBands + 1> band_start_{};
  std::array<float, kBands> band_gain_{};
  std::vector<float> window_;
  float window_sum_ = 0;

  std::vector<float> recent_ = std::vector<float>(kFftSize);  // circular
  size_t recent_pos_ = 0;
  int since_hop_ = 0;
  std::vector<std::complex<float>> fft_ = std::vector<std::complex<float>>(kFftSize);

  // Power weights per bin for A-weighting, and the mean-square power of
  // each recent hop in a ring with its running sum.
  std::vector<float> a_weight_;
  float power_scale_ = 0;
  std::vector<double> hop_power_;
  size_t hop_power_pos_ = 0;
  double hop_power_sum_ = 0;
  int hops_since_resum_ = 0;

  float target_[kRows][kBands] = {};
  float shown_[kRows][kBands] = {};
};

}  // namespace ember
