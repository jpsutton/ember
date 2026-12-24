// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QHash>
#include <QImage>
#include <QMutex>
#include <QQuickAsyncImageProvider>
#include <algorithm>
#include <cstdlib>
#include <cstdint>
#include <vector>

namespace ember {

// Snowflakes grown rather than drawn, by Reiter's model of ice crystals
// ("A local cellular model for snow crystal growth", Chaos, Solitons &
// Fractals 23, 2005): a hexagonal grid of cells holding water, where cells
// that are ice or touch ice take in vapour and freeze at 1, and the rest
// pass vapour on by diffusion. Three numbers shape the crystal: |alpha|
// (how fast vapour diffuses), |beta| (the vapour around it) and |gamma|
// (vapour added to the growing edge each step). Small changes give
// anything from fern-like dendrites to solid plates; only the dendrites
// look like snowflakes, so ParamsFor keeps to those, often after a small
// plate at the centre, and GrowFlake turns away what still fills in.
class Snowflake {
 public:
  struct Params {
    float alpha = 1.0f;
    float beta = 0.4f;
    float gamma = 0.001f;
    // The weather the centre grows in, until the ice reaches |core| of the
    // way to the edge (0: none).
    float core = 0.0f;
    float core_alpha = 1.0f;
    float core_beta = 0.4f;
    float core_gamma = 0.001f;
  };

  // The grown crystal: each cell's water on a hex grid of |radius| (axial
  // coordinates, stored row by row with a ring of border cells; see Index).
  struct Crystal {
    int radius = 0;
    std::vector<float> water;
    int steps = 0;
    int extent = 0;  // the farthest ice from the centre, in cells
    float Water(int q, int r) const { return water[Index(radius, q, r)]; }
    bool Ice(int q, int r) const { return Water(q, r) >= 1.0f; }
  };

  // The parameters for |seed|, spread over the range that gives flakes
  // rather than blobs.
  static Params ParamsFor(uint32_t seed);

  // Whether |crystal| looks like a snowflake: at most |kMostFill| of its
  // hexagon is ice, and at most |kMostBetweenArms| of the line midway
  // between two arms.
  static constexpr float kMostFill = 0.45f;
  static constexpr float kMostBetweenArms = 0.25f;
  static bool FlakeLike(const Crystal& crystal);

  // The crystal for |seed|: grown from ParamsFor, and if it isn't FlakeLike,
  // grown again from other parameters (at most kAttempts in all; the last
  // stands).
  static constexpr uint32_t kAttempts = 4;
  static Crystal GrowFlake(uint32_t seed, int radius, int max_steps);

  // Grows a crystal until its ice nears the edge of the grid, or for at
  // most |max_steps|.
  static Crystal Grow(const Params& params, int radius, int max_steps);

  // White ice on clear, the crystal filling a |size| square; older (thicker)
  // ice shows brighter.
  static QImage Render(const Crystal& crystal, int size);

  static int Index(int radius, int q, int r) {
    const int n = 2 * radius + 3;
    return (r + radius + 1) * n + (q + radius + 1);
  }
  static int Distance(int q, int r) { return std::max({std::abs(q), std::abs(r), std::abs(q + r)}); }
};

// image://snowflake/<seed>: a grown snowflake, made on the thread pool and
// kept for reuse.
class SnowflakeImages : public QQuickAsyncImageProvider {
 public:
  static constexpr int kRadius = 100;
  static constexpr int kMaxSteps = 12000;
  static constexpr int kSize = 192;

  QQuickImageResponse* requestImageResponse(const QString& id, const QSize& requested_size) override;

  // The image for |seed|, grown on first use.
  QImage image(uint32_t seed);

 private:
  QMutex mutex_;
  QHash<uint32_t, QImage> images_;
};

}  // namespace ember
