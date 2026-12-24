// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QObject>
#include <QTimer>
#include <QtQml/qqmlregistration.h>
#include <cstdint>
#include <vector>

#include "AudioTap.h"
#include "SpectrumAnalyzer.h"

namespace ember {

// How loud mpv's music has been over the last 3 seconds, without the
// Spectrum visualization: A-weighted, in dB relative to full scale (see
// SpectrumAnalyzer), updated ten times a second while |running|. It listens
// through its own AudioTap, closed while not running.
class LoudnessMeter : public QObject {
  Q_OBJECT
  QML_ELEMENT
  Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
  Q_PROPERTY(qreal loudness READ loudness NOTIFY loudnessChanged)

 public:
  explicit LoudnessMeter(QObject* parent = nullptr);

  bool running() const { return running_; }
  void setRunning(bool running);
  qreal loudness() const { return loudness_; }

 signals:
  void runningChanged();
  void loudnessChanged();

 private:
  void poll();

  bool running_ = false;
  qreal loudness_ = SpectrumAnalyzer::kSilenceDb;
  QTimer timer_;
  AudioTap tap_;
  SpectrumAnalyzer analyzer_{AudioTap::kRate};
  uint64_t cursor_ = 0;
  std::vector<float> samples_;
};

}  // namespace ember
