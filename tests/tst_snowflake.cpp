// SPDX-License-Identifier: GPL-3.0-only

#include <QTest>

#include "visualizer/Snowflake.h"

using ember::Snowflake;

class TestSnowflake : public QObject {
  Q_OBJECT

 private slots:
  void paramsDependOnlyOnTheSeed() {
    const Snowflake::Params a = Snowflake::ParamsFor(7);
    const Snowflake::Params b = Snowflake::ParamsFor(7);
    QCOMPARE(a.alpha, b.alpha);
    QCOMPARE(a.beta, b.beta);
    QCOMPARE(a.gamma, b.gamma);
    bool differ = false;
    for (uint32_t seed = 0; seed < 8; ++seed) differ |= Snowflake::ParamsFor(seed).beta != a.beta;
    QVERIFY(differ);
  }

  void crystalGrowsToTheEdgeWithSixFoldSymmetry() {
    for (uint32_t seed : {0u, 3u, 12u, 29u}) {
      const Snowflake::Crystal crystal = Snowflake::Grow(Snowflake::ParamsFor(seed), 40, 20000);
      QVERIFY2(crystal.extent >= 38, qPrintable(QStringLiteral("seed %1 reached %2").arg(seed).arg(crystal.extent)));
      QVERIFY(crystal.Ice(0, 0));
      for (int r = -40; r <= 40; ++r) {
        for (int q = -40; q <= 40; ++q) {
          if (Snowflake::Distance(q, r) > 40) continue;
          // A sixth of a turn, and a mirror across an arm.
          QCOMPARE(crystal.Ice(q, r), crystal.Ice(-r, q + r));
          QCOMPARE(crystal.Ice(q, r), crystal.Ice(r, q));
        }
      }
    }
  }

  void platesAreNotFlakes() {
    // Thick air and plenty of vapour at the edge: a solid hexagon.
    const Snowflake::Crystal plate = Snowflake::Grow({1.0f, 0.99f, 0.01f}, 40, 20000);
    QVERIFY(!Snowflake::FlakeLike(plate));
    for (uint32_t seed = 0; seed < 8; ++seed) {
      QVERIFY2(Snowflake::FlakeLike(Snowflake::GrowFlake(seed, 60, 20000)), qPrintable(QString::number(seed)));
    }
  }

  void aPlateCoreGrowsArms() {
    Snowflake::Params params{1.5f, 0.4f, 0.001f};
    params.core = 0.3f;
    params.core_beta = 0.96f;
    params.core_gamma = 0.005f;
    const Snowflake::Crystal crystal = Snowflake::Grow(params, 60, 20000);
    QCOMPARE(crystal.extent, 58);
    // Mostly ice at the centre, open between the arms further out.
    int ice = 0, cells = 0;
    for (int r = -10; r <= 10; ++r) {
      for (int q = -10; q <= 10; ++q) {
        if (Snowflake::Distance(q, r) > 10) continue;
        ++cells;
        ice += crystal.Ice(q, r);
      }
    }
    QVERIFY2(ice > 0.6 * cells, qPrintable(QStringLiteral("%1 of %2").arg(ice).arg(cells)));
    QVERIFY(Snowflake::FlakeLike(crystal));
  }

  void renderShowsIceOnClear() {
    const Snowflake::Crystal crystal = Snowflake::Grow(Snowflake::ParamsFor(1), 30, 20000);
    const QImage image = Snowflake::Render(crystal, 64);
    QCOMPARE(image.size(), QSize(64, 64));
    QVERIFY(qAlpha(image.pixel(32, 32)) > 100);
    QCOMPARE(qAlpha(image.pixel(0, 0)), 0);
  }
};

QTEST_GUILESS_MAIN(TestSnowflake)
#include "tst_snowflake.moc"
