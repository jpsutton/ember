// SPDX-License-Identifier: GPL-3.0-only

#include "SpectrumAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ember {

SpectrumAnalyzer::SpectrumAnalyzer(int sample_rate) : sample_rate_(sample_rate) {
  window_.resize(kFftSize);
  for (int i = 0; i < kFftSize; ++i) {
    window_[i] = 0.5f - 0.5f * std::cos(2.0f * std::numbers::pi_v<float> * i / (kFftSize - 1));
    window_sum_ += window_[i];
  }

  // Band edges spaced evenly in octaves, each band at least one bin wide.
  const int last_bin = kFftSize / 2;
  for (int band = 0; band <= kBands; ++band) {
    const float hz = kLowHz * std::pow(kHighHz / kLowHz, static_cast<float>(band) / kBands);
    int bin = static_cast<int>(std::lround(hz / binHz()));
    if (band > 0) bin = std::max(bin, band_start_[band - 1] + 1);
    band_start_[band] = std::min(bin, last_bin);
  }

  // Music has far less energy up high than down low (roughly 3 dB less per
  // octave), and a band's spectral peak sits well below the sample peaks
  // Kodi measures. Lifting each band by 3 dB per octave around 1 kHz, plus
  // 12 dB overall, gives bars about as tall as Kodi's on the same songs.
  for (int band = 0; band < kBands; ++band) {
    const float centre = std::sqrt(static_cast<float>(band_start_[band]) * band_start_[band + 1]) * binHz();
    band_gain_[band] = 4.0f * std::sqrt(centre / 1000.0f);
  }
}

float SpectrumAnalyzer::Height(float amplitude, float factor) {
  // As in Kodi: scale to 16 bits, drop 7 bits, take the log.
  const int level = static_cast<int>(std::min(amplitude, 1.0f) * 32767.0f) >> 7;
  return level > 0 ? std::log(static_cast<float>(level)) * factor / std::log(256.0f) : 0.0f;
}

void SpectrumAnalyzer::Fft(std::vector<std::complex<float>>& data) {
  const size_t n = data.size();
  for (size_t i = 1, j = 0; i < n; ++i) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(data[i], data[j]);
  }
  for (size_t len = 2; len <= n; len <<= 1) {
    const float angle = -2.0f * std::numbers::pi_v<float> / static_cast<float>(len);
    const std::complex<float> step(std::cos(angle), std::sin(angle));
    for (size_t start = 0; start < n; start += len) {
      std::complex<float> w(1.0f, 0.0f);
      for (size_t k = 0; k < len / 2; ++k) {
        const std::complex<float> even = data[start + k];
        const std::complex<float> odd = data[start + k + len / 2] * w;
        data[start + k] = even + odd;
        data[start + k + len / 2] = even - odd;
        w *= step;
      }
    }
  }
}

void SpectrumAnalyzer::push(const float* samples, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    recent_[recent_pos_] = samples[i];
    recent_pos_ = (recent_pos_ + 1) % kFftSize;
    if (++since_hop_ == kHop) {
      since_hop_ = 0;
      analyse();
    }
  }
}

void SpectrumAnalyzer::analyse() {
  // Oldest sample first.
  for (int i = 0; i < kFftSize; ++i) fft_[i] = {recent_[(recent_pos_ + i) % kFftSize] * window_[i], 0.0f};
  Fft(fft_);

  for (int row = kRows - 1; row > 0; --row) std::copy_n(target_[row - 1], kBands, target_[row]);

  // A sine at full scale comes out at amplitude 1.
  const float to_amplitude = 2.0f / window_sum_;
  for (int band = 0; band < kBands; ++band) {
    float peak = 0;
    for (int bin = band_start_[band]; bin < band_start_[band + 1]; ++bin) peak = std::max(peak, std::abs(fft_[bin]));
    target_[0][band] = Height(peak * to_amplitude * band_gain_[band], height_factor_);
  }
}

void SpectrumAnalyzer::ease(float frames) {
  const float step = speed_ * frames;
  for (int row = 0; row < kRows; ++row) {
    for (int band = 0; band < kBands; ++band) {
      float& shown = shown_[row][band];
      const float target = target_[row][band];
      // Kodi's rule: move a full step, or not at all when within one.
      if (std::abs(shown - target) > step) shown += shown < target ? step : -step;
    }
  }
}

void SpectrumAnalyzer::clear() {
  std::fill(recent_.begin(), recent_.end(), 0.0f);
  since_hop_ = 0;
  for (auto& row : target_) std::fill(std::begin(row), std::end(row), 0.0f);
  for (auto& row : shown_) std::fill(std::begin(row), std::end(row), 0.0f);
}

}  // namespace ember
