// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QElapsedTimer>
#include <QQuickRhiItem>
#include <QTimer>
#include <QtQml/qqmlregistration.h>
#include <atomic>
#include <cstdint>
#include <vector>

#include "AudioTap.h"
#include "SpectrumAnalyzer.h"

namespace ember {

// Kodi's Spectrum visualization: a 16 x 16 field of bars, frequency across
// and the last moments of sound going back, turning slowly. Drawn with
// QRhi, so it runs on OpenGL, GLES and Vulkan alike.
//
// While |running|, it listens to mpv through an AudioTap and redraws every
// frame; otherwise it holds still and the tap is closed.
//
// The field is framed to fill the item, with room for the tallest bar the
// bar height allows, whichever way it has turned. It keeps the sideways
// stretch Kodi gives it on a screen |fullHeight| tall (0: the item's own
// height), so a shorter item doesn't squash it.
//
// Kodi's settings: |barHeight| scales the bars (1 is Kodi's standard),
// |speed| is how far they move toward a new height per 60 Hz frame, and
// |turnSpeed| is how many degrees the field turns per frame (0 holds it).
//
// |christmas| paints the bars holly red and green in place of Kodi's
// colours.
//
// |loudness| is how loud the music has been over the last 3 seconds:
// A-weighted, in dB relative to full scale (see SpectrumAnalyzer), updated
// ten times a second while running.
class SpectrumItem : public QQuickRhiItem {
  Q_OBJECT
  QML_NAMED_ELEMENT(Spectrum)
  Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
  Q_PROPERTY(qreal fullHeight READ fullHeight WRITE setFullHeight NOTIFY fullHeightChanged)
  Q_PROPERTY(qreal barHeight READ barHeight WRITE setBarHeight NOTIFY barHeightChanged)
  Q_PROPERTY(qreal speed READ speed WRITE setSpeed NOTIFY speedChanged)
  Q_PROPERTY(qreal turnSpeed READ turnSpeed WRITE setTurnSpeed NOTIFY turnSpeedChanged)
  Q_PROPERTY(bool christmas READ christmas WRITE setChristmas NOTIFY christmasChanged)
  Q_PROPERTY(qreal loudness READ loudness NOTIFY loudnessChanged)

 public:
  explicit SpectrumItem(QQuickItem* parent = nullptr);

  bool running() const { return running_; }
  void setRunning(bool running);
  qreal fullHeight() const { return full_height_; }
  void setFullHeight(qreal height);
  qreal barHeight() const { return bar_height_; }
  void setBarHeight(qreal factor);
  qreal speed() const { return speed_; }
  void setSpeed(qreal speed);
  qreal turnSpeed() const { return turn_speed_; }
  void setTurnSpeed(qreal degrees);
  bool christmas() const { return christmas_; }
  void setChristmas(bool christmas);
  qreal loudness() const { return loudness_; }

  // One bar per band and row, for the renderer: x and z of its corner, its
  // height, and its colour.
  struct Bar {
    float x, z, height, r, g, b;
  };
  static_assert(sizeof(Bar) == 6 * sizeof(float));

  // Called by the renderer once per frame on the render thread while the GUI
  // thread waits: takes in new audio, eases the bars and turns the field.
  void advance(std::vector<Bar>& bars, float& y_angle);

 signals:
  void runningChanged();
  void fullHeightChanged();
  void barHeightChanged();
  void speedChanged();
  void turnSpeedChanged();
  void christmasChanged();
  void loudnessChanged();

 protected:
  QQuickRhiItemRenderer* createRenderer() override;

 private:
  bool running_ = false;
  qreal full_height_ = 0;
  qreal bar_height_ = 1.0;
  qreal speed_ = 0.0125;
  qreal turn_speed_ = 0.5;
  bool christmas_ = false;
  qreal loudness_ = SpectrumAnalyzer::kSilenceDb;
  // Set on the render thread, read on the GUI thread by the timer.
  std::atomic<float> latest_loudness_{SpectrumAnalyzer::kSilenceDb};
  QTimer loudness_timer_;
  QMetaObject::Connection frame_swapped_;
  AudioTap tap_;
  SpectrumAnalyzer analyzer_{AudioTap::kRate};
  uint64_t cursor_ = 0;
  std::vector<float> samples_;
  QElapsedTimer clock_;
  // Kodi starts at 45 degrees.
  float y_angle_ = 45.0f;
};

}  // namespace ember
