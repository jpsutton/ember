// SPDX-License-Identifier: GPL-3.0-only

#include "LoudnessMeter.h"

namespace ember {

LoudnessMeter::LoudnessMeter(QObject* parent) : QObject(parent) {
  timer_.setInterval(100);
  connect(&timer_, &QTimer::timeout, this, &LoudnessMeter::poll);
}

void LoudnessMeter::setRunning(bool running) {
  if (running == running_) return;
  running_ = running;
  if (running) {
    analyzer_.clear();
    cursor_ = 0;
    tap_.start();
    timer_.start();
  } else {
    tap_.stop();
    timer_.stop();
    if (loudness_ != SpectrumAnalyzer::kSilenceDb) {
      loudness_ = SpectrumAnalyzer::kSilenceDb;
      emit loudnessChanged();
    }
  }
  emit runningChanged();
}

void LoudnessMeter::poll() {
  tap_.read(cursor_, samples_);
  analyzer_.push(samples_.data(), samples_.size());
  samples_.clear();
  const qreal loudness = analyzer_.loudness();
  if (loudness == loudness_) return;
  loudness_ = loudness;
  emit loudnessChanged();
}

}  // namespace ember
