// SPDX-License-Identifier: GPL-3.0-only

#include "SpectrumItem.h"

#include <QFile>
#include <QMatrix4x4>
#include <QQuickWindow>
#include <algorithm>
#include <cmath>
#include <memory>
#include <rhi/qrhi.h>

namespace ember {

namespace {

constexpr int kBars = SpectrumAnalyzer::kRows * SpectrumAnalyzer::kBands;
// Six faces of two triangles.
constexpr int kCubeVertices = 36;

// A unit box (x and z from 0 to 1, y from 0 to 1, scaled to the bar's height
// in the shader), each vertex with its face's shade. The sides are shaded as
// in Kodi's solid mode; the top and bottom take the full colour.
std::vector<float> CubeVertices() {
  struct V {
    float x, y, z;
  };
  std::vector<float> out;
  auto quad = [&out](V a, V b, V c, V d, float shade) {
    for (const V& v : {a, b, c, a, c, d}) out.insert(out.end(), {v.x, v.y, v.z, shade});
  };
  quad({0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}, 1.0f);   // bottom
  quad({0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 1, 0}, 0.5f);   // left
  quad({0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}, 0.25f);  // back
  quad({0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}, 0.75f);  // front
  quad({1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {1, 0, 1}, 0.5f);   // right
  quad({0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 1, 0}, 1.0f);   // top
  return out;
}

QShader LoadShader(const QString& name) {
  QFile file(name);
  return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}

class SpectrumRenderer : public QQuickRhiItemRenderer {
 public:
  void initialize(QRhiCommandBuffer* cb) override {
    if (rhi_ != rhi()) {
      pipeline_.reset();
      rhi_ = rhi();
    }
    if (sample_count_ != renderTarget()->sampleCount()) {
      sample_count_ = renderTarget()->sampleCount();
      pipeline_.reset();
    }
    if (pipeline_) return;

    const std::vector<float> cube = CubeVertices();
    cube_.reset(rhi_->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, cube.size() * sizeof(float)));
    cube_->create();
    bars_buffer_.reset(
        rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, kBars * sizeof(SpectrumItem::Bar)));
    bars_buffer_->create();
    uniforms_.reset(rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 64));
    uniforms_->create();

    bindings_.reset(rhi_->newShaderResourceBindings());
    bindings_->setBindings(
        {QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, uniforms_.get())});
    bindings_->create();

    pipeline_.reset(rhi_->newGraphicsPipeline());
    pipeline_->setShaderStages({{QRhiShaderStage::Vertex, LoadShader(QStringLiteral(":/shaders/spectrum.vert.qsb"))},
                                {QRhiShaderStage::Fragment, LoadShader(QStringLiteral(":/shaders/spectrum.frag.qsb"))}});
    QRhiVertexInputLayout layout;
    layout.setBindings({{4 * sizeof(float)}, {sizeof(SpectrumItem::Bar), QRhiVertexInputBinding::PerInstance}});
    layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float3, 0},
                          {0, 1, QRhiVertexInputAttribute::Float, 3 * sizeof(float)},
                          {1, 2, QRhiVertexInputAttribute::Float3, 0},
                          {1, 3, QRhiVertexInputAttribute::Float3, 3 * sizeof(float)}});
    pipeline_->setVertexInputLayout(layout);
    pipeline_->setDepthTest(true);
    pipeline_->setDepthWrite(true);
    pipeline_->setDepthOp(QRhiGraphicsPipeline::Less);
    pipeline_->setSampleCount(sample_count_);
    pipeline_->setShaderResourceBindings(bindings_.get());
    pipeline_->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
    pipeline_->create();

    QRhiResourceUpdateBatch* updates = rhi_->nextResourceUpdateBatch();
    updates->uploadStaticBuffer(cube_.get(), cube.data());
    cb->resourceUpdate(updates);
  }

  void synchronize(QQuickRhiItem* item) override {
    auto* spectrum = static_cast<SpectrumItem*>(item);
    spectrum->advance(bars_, y_angle_);
    // A shorter item than the scene's height sees more of the field across,
    // so the scene shrinks evenly instead of squashing.
    const qreal height = spectrum->height();
    const qreal full = spectrum->fullHeight();
    x_extent_ = height > 0 && full > height ? static_cast<float>(full / height) : 1.0f;
  }

  void render(QRhiCommandBuffer* cb) override {
    // As in Kodi: a frustum of -1..1 at a near plane of 1.5, stretched to
    // the screen, looking down at the field from 20 degrees.
    QMatrix4x4 projection;
    projection.frustum(-x_extent_, x_extent_, -1.0f, 1.0f, 1.5f, 10.0f);
    QMatrix4x4 model;
    model.translate(0.0f, -0.5f, -5.0f);
    model.rotate(20.0f, 1.0f, 0.0f, 0.0f);
    model.rotate(y_angle_, 0.0f, 1.0f, 0.0f);
    const QMatrix4x4 mvp = rhi_->clipSpaceCorrMatrix() * projection * model;

    QRhiResourceUpdateBatch* updates = rhi_->nextResourceUpdateBatch();
    updates->updateDynamicBuffer(uniforms_.get(), 0, 64, mvp.constData());
    if (!bars_.empty()) updates->updateDynamicBuffer(bars_buffer_.get(), 0, bars_.size() * sizeof(SpectrumItem::Bar), bars_.data());

    cb->beginPass(renderTarget(), Qt::black, {1.0f, 0}, updates);
    if (!bars_.empty()) {
      cb->setGraphicsPipeline(pipeline_.get());
      const QSize size = renderTarget()->pixelSize();
      cb->setViewport(QRhiViewport(0, 0, size.width(), size.height()));
      cb->setShaderResources();
      const QRhiCommandBuffer::VertexInput inputs[] = {{cube_.get(), 0}, {bars_buffer_.get(), 0}};
      cb->setVertexInput(0, 2, inputs);
      cb->draw(kCubeVertices, static_cast<quint32>(bars_.size()));
    }
    cb->endPass();
  }

 private:
  QRhi* rhi_ = nullptr;
  int sample_count_ = 1;
  std::unique_ptr<QRhiBuffer> cube_;
  std::unique_ptr<QRhiBuffer> bars_buffer_;
  std::unique_ptr<QRhiBuffer> uniforms_;
  std::unique_ptr<QRhiShaderResourceBindings> bindings_;
  std::unique_ptr<QRhiGraphicsPipeline> pipeline_;
  std::vector<SpectrumItem::Bar> bars_;
  float y_angle_ = 0;
  float x_extent_ = 1.0f;
};

}  // namespace

SpectrumItem::SpectrumItem(QQuickItem* parent) : QQuickRhiItem(parent) {
  setSampleCount(4);
  // Draws a new frame after each one the window shows, while running.
  connect(this, &QQuickItem::windowChanged, this, [this](QQuickWindow* window) {
    disconnect(frame_swapped_);
    if (window) {
      frame_swapped_ = connect(window, &QQuickWindow::frameSwapped, this, [this]() {
        if (running_) update();
      });
    }
  });
}

void SpectrumItem::setRunning(bool running) {
  if (running == running_) return;
  running_ = running;
  if (running) {
    analyzer_.clear();
    tap_.start();
    clock_.start();
  } else {
    tap_.stop();
  }
  update();
  emit runningChanged();
}

void SpectrumItem::setBarHeight(qreal factor) {
  if (factor == bar_height_) return;
  bar_height_ = factor;
  analyzer_.setHeightFactor(static_cast<float>(factor));
  emit barHeightChanged();
}

void SpectrumItem::setSpeed(qreal speed) {
  if (speed == speed_) return;
  speed_ = speed;
  analyzer_.setSpeed(static_cast<float>(speed));
  emit speedChanged();
}

void SpectrumItem::setTurnSpeed(qreal degrees) {
  if (degrees == turn_speed_) return;
  turn_speed_ = degrees;
  emit turnSpeedChanged();
}

void SpectrumItem::setFullHeight(qreal height) {
  if (height == full_height_) return;
  full_height_ = height;
  update();
  emit fullHeightChanged();
}

QQuickRhiItemRenderer* SpectrumItem::createRenderer() { return new SpectrumRenderer; }

void SpectrumItem::advance(std::vector<Bar>& bars, float& y_angle) {
  // Time since the last frame, in Kodi's 60 Hz frames; a long gap (the item
  // was hidden) counts as one.
  float frames = 1.0f;
  if (running_ && clock_.isValid()) {
    frames = static_cast<float>(clock_.restart()) / (1000.0f / 60.0f);
    if (frames > 30.0f) frames = 1.0f;
  }

  if (running_) {
    tap_.read(cursor_, samples_);
    // After a stall, only the latest window counts.
    const size_t keep = SpectrumAnalyzer::kFftSize + SpectrumAnalyzer::kHop * SpectrumAnalyzer::kRows;
    const size_t skip = samples_.size() > keep ? samples_.size() - keep : 0;
    analyzer_.push(samples_.data() + skip, samples_.size() - skip);
    samples_.clear();
    analyzer_.ease(frames);
    y_angle_ = std::fmod(y_angle_ + static_cast<float>(turn_speed_) * frames, 360.0f);
  }

  // Kodi's layout: bands 0.2 apart from -1.6, the newest row in front; red
  // in front turning blue toward the back, and green toward the high bands.
  bars.resize(kBars);
  for (int row = 0; row < SpectrumAnalyzer::kRows; ++row) {
    const float blue = row / 15.0f;
    const float red_base = 1.0f - blue;
    for (int band = 0; band < SpectrumAnalyzer::kBands; ++band) {
      Bar& bar = bars[row * SpectrumAnalyzer::kBands + band];
      bar.x = -1.6f + band * 0.2f;
      bar.z = -1.6f + (15 - row) * 0.2f;
      bar.height = analyzer_.shown(row, band);
      bar.r = red_base - band * (red_base / 15.0f);
      bar.g = band / 15.0f;
      bar.b = blue;
    }
  }
  y_angle = y_angle_;
}

}  // namespace ember
