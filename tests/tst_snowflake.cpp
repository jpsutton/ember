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
