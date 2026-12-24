// SPDX-License-Identifier: GPL-3.0-only

#include "Snowflake.h"

#include <QQuickTextureFactory>
#include <QPointer>
#include <QThreadPool>
#include <algorithm>
#include <cmath>
#include <random>

namespace ember {

Snowflake::Params Snowflake::ParamsFor(uint32_t seed) {
  std::mt19937 random(seed * 2654435761u + 0x5eed);
  std::uniform_real_distribution<float> unit(0.0f, 1.0f);
  const auto between = [&](float low, float high) { return low + (high - low) * unit(random); };
  Params params;
  params.alpha = between(0.8f, 1.6f);
  // The kinds of crystal the model gives, by how much vapour is around.
  const float kind = unit(random);
  if (kind < 0.25f) {
    // Needle-armed stars.
    params.beta = between(0.35f, 0.5f);
    params.gamma = between(0.0001f, 0.002f);
  } else if (kind < 0.6f) {
    // Broad arms with many side branches.
    params.beta = between(0.7f, 0.86f);
    params.gamma = between(0.0f, 0.003f);
  } else if (kind < 0.8f) {
    // Slender stars.
    params.beta = between(0.88f, 0.91f);
    params.gamma = between(0.0f, 0.003f);
  } else {
    // Lacy plates, branching at the corners.
    params.beta = between(0.92f, 0.945f);
    params.gamma = between(0.0f, 0.002f);
  }
  return params;
}

Snowflake::Crystal Snowflake::Grow(const Params& params, int radius, int max_steps) {
  const int n = 2 * radius + 3;
  Crystal crystal;
  crystal.radius = radius;
  crystal.water.assign(static_cast<size_t>(n) * n, params.beta);

  // The cells inside the hexagon; the rest stay at |beta|, an endless supply
  // of vapour around it.
  std::vector<int> inside;
  for (int r = -radius; r <= radius; ++r) {
    for (int q = -radius; q <= radius; ++q) {
      if (Distance(q, r) <= radius) inside.push_back(Index(radius, q, r));
    }
  }
  // The six neighbours, as steps in the flat grid.
  const int around[6] = {1, -1, n, -n, n - 1, -n + 1};

  std::vector<float>& water = crystal.water;
  water[Index(radius, 0, 0)] = 1.0f;
  std::vector<uint8_t> receptive(water.size(), 0);
  std::vector<float> vapour(water.size(), params.beta);  // the diffusing part
  const float half_alpha = params.alpha / 2.0f;
  const int stop_at = radius - 2;

  for (crystal.steps = 0; crystal.steps < max_steps && crystal.extent < stop_at; ++crystal.steps) {
    // Ice, and the cells touching it, take in vapour; the others pass it on.
    for (int i : inside) {
      bool touches = water[i] >= 1.0f;
      for (int k = 0; k < 6 && !touches; ++k) touches = water[i + around[k]] >= 1.0f;
      receptive[i] = touches;
      vapour[i] = touches ? 0.0f : water[i];
    }
    for (int i : inside) {
      float sum = 0;
      for (int k = 0; k < 6; ++k) sum += vapour[i + around[k]];
      const float diffused = vapour[i] + half_alpha * (sum / 6.0f - vapour[i]);
      water[i] = receptive[i] ? water[i] + params.gamma + diffused : diffused;
    }
    // How far the ice reaches: only cells at the frontier can be new ice.
    for (int i : inside) {
      if (receptive[i] && water[i] >= 1.0f) {
        const int q = i % n - radius - 1;
        const int r = i / n - radius - 1;
        crystal.extent = std::max(crystal.extent, Distance(q, r));
      }
    }
  }
  return crystal;
}

QImage Snowflake::Render(const Crystal& crystal, int size) {
  QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::transparent);

  float most = 1.0f;
  for (float w : crystal.water) most = std::max(most, w);
  const float range = std::max(most - 1.0f, 1e-6f);

  // Cells |spacing| apart, the farthest ice at the image's edge.
  const float spacing = (size / 2.0f - 1.0f) / (crystal.extent + 0.75f);
  const float root3 = std::sqrt(3.0f);
  const float centre = size / 2.0f;
  constexpr int kSub = 3;  // samples per pixel each way, for smooth edges

  for (int y = 0; y < size; ++y) {
    auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
    for (int x = 0; x < size; ++x) {
      float coverage = 0;
      for (int sy = 0; sy < kSub; ++sy) {
        for (int sx = 0; sx < kSub; ++sx) {
          const float px = (x + (sx + 0.5f) / kSub - centre) / spacing;
          const float py = (y + (sy + 0.5f) / kSub - centre) / spacing;
          // To axial coordinates, then the nearest cell.
          const float fr = py * 2.0f / root3;
          const float fq = px - fr / 2.0f;
          const float fs = -fq - fr;
          int q = static_cast<int>(std::lround(fq));
          int r = static_cast<int>(std::lround(fr));
          const int s = static_cast<int>(std::lround(fs));
          const float dq = std::abs(q - fq), dr = std::abs(r - fr), ds = std::abs(s - fs);
          if (dq > dr && dq > ds) {
            q = -r - s;
          } else if (dr > ds) {
            r = -q - s;
          }
          if (Distance(q, r) > crystal.radius) continue;
          const float w = crystal.Water(q, r);
          if (w < 1.0f) continue;
          // Older ice has taken in more: brighter ridges along the arms.
          coverage += 0.7f + 0.3f * std::sqrt(std::min(1.0f, (w - 1.0f) / range));
        }
      }
      const int alpha = static_cast<int>(std::lround(255.0f * coverage / (kSub * kSub)));
      line[x] = qRgba(alpha, alpha, alpha, alpha);
    }
  }
  return image;
}

namespace {

// Grows the flake on the thread pool, then hands it to the response on the
// response's own thread, which the engine is listening on by then.
class SnowflakeResponse : public QQuickImageResponse {
 public:
  SnowflakeResponse(SnowflakeImages* images, uint32_t seed) {
    QThreadPool::globalInstance()->start([images, seed, self = QPointer<SnowflakeResponse>(this)]() {
      const QImage image = images->image(seed);
      if (!self) return;
      QMetaObject::invokeMethod(
          self.data(), [self, image]() {
            if (!self) return;
            self->image_ = image;
            emit self->finished();
          },
          Qt::QueuedConnection);
    });
  }

  QQuickTextureFactory* textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(image_); }

 private:
  QImage image_;
};

}  // namespace

QImage SnowflakeImages::image(uint32_t seed) {
  {
    QMutexLocker lock(&mutex_);
    const auto found = images_.constFind(seed);
    if (found != images_.constEnd()) return *found;
  }
  // Grown outside the lock, so flakes grow side by side; two asking for the
  // same one at once both grow it, which is harmless.
  const QImage image =
      Snowflake::Render(Snowflake::Grow(Snowflake::ParamsFor(seed), kRadius, kMaxSteps), kSize);
  QMutexLocker lock(&mutex_);
  images_.insert(seed, image);
  return image;
}

QQuickImageResponse* SnowflakeImages::requestImageResponse(const QString& id, const QSize&) {
  return new SnowflakeResponse(this, id.toUInt());
}

}  // namespace ember
