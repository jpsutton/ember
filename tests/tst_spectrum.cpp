// SPDX-License-Identifier: GPL-3.0-only

#include <QTest>
#include <cmath>
#include <numbers>
#include <vector>

#include "visualizer/SpectrumAnalyzer.h"

using ember::SpectrumAnalyzer;

class TestSpectrum : public QObject {
  Q_OBJECT

 private:
  static constexpr int kRate = 48000;

  static std::vector<float> Sine(float hz, float amplitude, int count) {
    std::vector<float> out(count);
    for (int i = 0; i < count; ++i) out[i] = amplitude * std::sin(2.0f * std::numbers::pi_v<float> * hz * i / kRate);
    return out;
  }

  static int BandOf(const SpectrumAnalyzer& a, float hz) {
    const int bin = static_cast<int>(std::lround(hz / a.binHz()));
    for (int band = 0; band < SpectrumAnalyzer::kBands; ++band) {
      if (bin >= a.bandStart(band) && bin < a.bandStart(band + 1)) return band;
    }
    return -1;
  }

 private slots:
  void heightFollowsKodi() {
    QCOMPARE(SpectrumAnalyzer::Height(0.0f, 1.0f), 0.0f);
    // Below 1/256 of full scale, nothing shows.
    QCOMPARE(SpectrumAnalyzer::Height(0.003f, 1.0f), 0.0f);
    QVERIFY(std::abs(SpectrumAnalyzer::Height(1.0f, 1.0f) - std::log(255.0f) / std::log(256.0f)) < 1e-5f);
    QVERIFY(std::abs(SpectrumAnalyzer::Height(1.0f, 2.0f) - 2 * SpectrumAnalyzer::Height(1.0f, 1.0f)) < 1e-5f);
    QVERIFY(SpectrumAnalyzer::Height(0.1f, 1.0f) < SpectrumAnalyzer::Height(0.5f, 1.0f));
  }

  void bandsCoverTheRangeInOrder() {
    SpectrumAnalyzer a(kRate);
    for (int band = 0; band < SpectrumAnalyzer::kBands; ++band) QVERIFY(a.bandStart(band) < a.bandStart(band + 1));
    QVERIFY(a.bandStart(0) * a.binHz() <= SpectrumAnalyzer::kLowHz);
    QVERIFY(a.bandStart(SpectrumAnalyzer::kBands) * a.binHz() >= SpectrumAnalyzer::kHighHz - a.binHz());
  }

  void fftFindsASine() {
    std::vector<std::complex<float>> data(64);
    for (int i = 0; i < 64; ++i) data[i] = std::sin(2.0f * std::numbers::pi_v<float> * 5 * i / 64);
    SpectrumAnalyzer::Fft(data);
    for (int bin = 0; bin < 32; ++bin) {
      if (bin == 5) QVERIFY(std::abs(std::abs(data[bin]) - 32.0f) < 1e-3f);
      else QVERIFY(std::abs(data[bin]) < 1e-3f);
    }
  }

  void sineLightsItsBand() {
    SpectrumAnalyzer a(kRate);
    const std::vector<float> tone = Sine(1000.0f, 0.5f, SpectrumAnalyzer::kFftSize);
    a.push(tone.data(), tone.size());
    const int band = BandOf(a, 1000.0f);
    QVERIFY(band > 0);
    QVERIFY(a.target(0, band) > 0.7f);
    // Far from the tone, the window keeps the others dark.
    QCOMPARE(a.target(0, 0), 0.0f);
    QCOMPARE(a.target(0, SpectrumAnalyzer::kBands - 1), 0.0f);
  }

  // Kodi's bar height setting scales every height.
  void heightFactorScalesTheBars() {
    const std::vector<float> tone = Sine(1000.0f, 0.5f, SpectrumAnalyzer::kFftSize);
    SpectrumAnalyzer standard(kRate);
    standard.push(tone.data(), tone.size());
    SpectrumAnalyzer big(kRate);
    big.setHeightFactor(2.0f);
    big.push(tone.data(), tone.size());
    const int band = BandOf(standard, 1000.0f);
    QVERIFY(standard.target(0, band) > 0.0f);
    QVERIFY(std::abs(big.target(0, band) - 2.0f * standard.target(0, band)) < 1e-5f);
  }

  void silenceIsFlat() {
    SpectrumAnalyzer a(kRate);
    const std::vector<float> quiet(SpectrumAnalyzer::kFftSize, 0.0f);
    a.push(quiet.data(), quiet.size());
    for (int band = 0; band < SpectrumAnalyzer::kBands; ++band) QCOMPARE(a.target(0, band), 0.0f);
  }

  void eachHopPushesTheGridBack() {
    SpectrumAnalyzer a(kRate);
    const int band = BandOf(a, 1000.0f);
    const std::vector<float> tone = Sine(1000.0f, 0.5f, SpectrumAnalyzer::kFftSize);
    a.push(tone.data(), tone.size());
    const float loud = a.target(0, band);
    // Short of a hop, nothing moves.
    const float older = a.target(1, band);
    const std::vector<float> quiet(SpectrumAnalyzer::kFftSize, 0.0f);
    a.push(quiet.data(), SpectrumAnalyzer::kHop - 1);
    QCOMPARE(a.target(1, band), older);
    QCOMPARE(a.target(0, band), loud);
    a.push(quiet.data(), 1);
    QCOMPARE(a.target(1, band), loud);
  }

  void easingStepsTowardTheTarget() {
    SpectrumAnalyzer a(kRate);
    a.setSpeed(0.1f);
    const int band = BandOf(a, 1000.0f);
    const std::vector<float> tone = Sine(1000.0f, 0.5f, SpectrumAnalyzer::kFftSize);
    a.push(tone.data(), tone.size());
    const float target = a.target(0, band);
    a.ease(1.0f);
    QVERIFY(std::abs(a.shown(0, band) - 0.1f) < 1e-6f);
    a.ease(2.0f);
    QVERIFY(std::abs(a.shown(0, band) - 0.3f) < 1e-6f);
    for (int i = 0; i < 20; ++i) a.ease(1.0f);
    // Within one step of the target, it stays put.
    QVERIFY(std::abs(a.shown(0, band) - target) <= 0.1f);
    a.clear();
    QCOMPARE(a.shown(0, band), 0.0f);
  }

  void aWeightingMatchesTheStandard() {
    QVERIFY(std::abs(SpectrumAnalyzer::AWeightingDb(1000.0f)) < 0.05f);
    QVERIFY(std::abs(SpectrumAnalyzer::AWeightingDb(100.0f) - -19.1f) < 0.1f);
    QVERIFY(std::abs(SpectrumAnalyzer::AWeightingDb(10000.0f) - -2.5f) < 0.1f);
  }

  void loudnessAveragesThreeSeconds() {
    SpectrumAnalyzer a(kRate);
    QCOMPARE(a.loudness(), SpectrumAnalyzer::kSilenceDb);
    // Three seconds and one FFT window, so no earlier sound lingers.
    const int three_seconds = 3 * kRate + SpectrumAnalyzer::kFftSize;
    // A full-scale 1 kHz sine for three seconds reads 0 dB, one at a tenth
    // of full scale -20 dB, and a 100 Hz one A-weighting's -19 dB.
    a.push(Sine(1000.0f, 1.0f, three_seconds).data(), three_seconds);
    QVERIFY2(std::abs(a.loudness()) < 0.3f, qPrintable(QString::number(a.loudness())));
    a.push(Sine(1000.0f, 0.1f, three_seconds).data(), three_seconds);
    QVERIFY2(std::abs(a.loudness() - -20.0f) < 0.3f, qPrintable(QString::number(a.loudness())));
    a.push(Sine(100.0f, 1.0f, three_seconds).data(), three_seconds);
    QVERIFY2(std::abs(a.loudness() - -19.1f) < 0.5f, qPrintable(QString::number(a.loudness())));
    // Half the window silent: half the power, 3 dB down.
    a.push(Sine(1000.0f, 1.0f, three_seconds).data(), three_seconds);
    const std::vector<float> silence(3 * kRate / 2);
    a.push(silence.data(), silence.size());
    QVERIFY2(std::abs(a.loudness() - -3.0f) < 0.3f, qPrintable(QString::number(a.loudness())));
    a.clear();
    QCOMPARE(a.loudness(), SpectrumAnalyzer::kSilenceDb);
  }
};

QTEST_GUILESS_MAIN(TestSpectrum)
#include "tst_spectrum.moc"
