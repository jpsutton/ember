// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QElapsedTimer>
#include <QQuickRhiItem>
#include <QtQml/qqmlregistration.h>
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
// The scene is laid out for |fullHeight| (Kodi stretches it to the screen);
// a shorter item shows it smaller, keeping its shape. 0 means the item's own
// height.
class SpectrumItem : public QQuickRhiItem {
  Q_OBJECT
  QML_NAMED_ELEMENT(Spectrum)
  Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
  Q_PROPERTY(qreal fullHeight READ fullHeight WRITE setFullHeight NOTIFY fullHeightChanged)

 public:
  explicit SpectrumItem(QQuickItem* parent = nullptr);

  bool running() const { return running_; }
  void setRunning(bool running);
  qreal fullHeight() const { return full_height_; }
  void setFullHeight(qreal height);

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

 protected:
  QQuickRhiItemRenderer* createRenderer() override;

 private:
  bool running_ = false;
  qreal full_height_ = 0;
  QMetaObject::Connection frame_swapped_;
  AudioTap tap_;
  SpectrumAnalyzer analyzer_{AudioTap::kRate};
  uint64_t cursor_ = 0;
  std::vector<float> samples_;
  QElapsedTimer clock_;
  // Kodi starts at 45 degrees and turns half a degree per frame.
  float y_angle_ = 45.0f;
};

}  // namespace ember
