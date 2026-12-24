// SPDX-License-Identifier: GPL-3.0-only

// ember-visualizer-spike FILE [NAME=VALUE...]: plays FILE (audio only)
// through libmpv in this process, as Ember does, with the Spectrum
// visualization in a window. The rest are mpv options, such as
// audio-device=pipewire/SINK to play into a null sink.
//
// EMBER_SPIKE_SHOT=FILE.png drives frames by grabbing the window (for when
// the compositor sends no frame callbacks, as with the window off screen)
// and saves the picture after five seconds.

#include <mpv/client.h>

#include <QGuiApplication>
#include <clocale>
#include <functional>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QtQml/qqmlextensionplugin.h>

#include "visualizer/Snowflake.h"

Q_IMPORT_QML_PLUGIN(EmberPlugin)

int main(int argc, char* argv[]) {
  QGuiApplication app(argc, argv);
  // libmpv refuses to start under any other numeric locale.
  std::setlocale(LC_NUMERIC, "C");
  if (argc < 2) {
    qWarning("usage: ember-visualizer-spike FILE");
    return 2;
  }

  mpv_handle* mpv = mpv_create();
  if (!mpv) return 1;
  mpv_set_option_string(mpv, "vid", "no");
  mpv_set_option_string(mpv, "loop-file", "inf");
  for (int i = 2; i < argc; ++i) {
    const QByteArray option(argv[i]);
    const qsizetype eq = option.indexOf('=');
    if (eq > 0) mpv_set_option_string(mpv, option.left(eq).constData(), option.mid(eq + 1).constData());
  }
  if (mpv_initialize(mpv) < 0) return 1;
  const QByteArray file = QByteArray(argv[1]);
  const char* command[] = {"loadfile", file.constData(), nullptr};
  mpv_command_async(mpv, 0, command);

  QQmlApplicationEngine engine;
  engine.addImageProvider(QStringLiteral("snowflake"), new ember::SnowflakeImages);
  engine.loadData(R"(
    import QtQuick
    import Ember
    Window {
      width: 1280; height: 720; visible: true; color: "black"
      Spectrum { anchors.fill: parent; running: true }
    })");

  const QString shot = qEnvironmentVariable("EMBER_SPIKE_SHOT");
  auto* window = engine.rootObjects().isEmpty() ? nullptr : qobject_cast<QQuickWindow*>(engine.rootObjects().first());
  QTimer frames;
  if (window && !shot.isEmpty()) {
    int count = 0;
    QObject::connect(&frames, &QTimer::timeout, window, [window, shot, &count]() {
      // The whole tree: the Spectrum may sit inside a Loader or another item.
      std::function<void(QQuickItem*)> touch = [&touch](QQuickItem* item) {
        item->update();
        for (QQuickItem* child : item->childItems()) touch(child);
      };
      touch(window->contentItem());
      const QImage image = window->grabWindow();
      if (++count == 5 * 30) {
        image.save(shot);
        QCoreApplication::quit();
      }
    });
    frames.start(1000 / 30);
  }

  const int result = app.exec();
  mpv_terminate_destroy(mpv);
  return result;
}
