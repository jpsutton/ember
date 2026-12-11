// SPDX-License-Identifier: GPL-3.0-only

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QStandardPaths>
#include <QTest>
#include <QTimeZone>
#include <QUrlQuery>

#include "jellyfin/ApiClient.h"
#include "jellyfin/Items.h"
#include "playback/Playback.h"
#include "playback/Shuffle.h"

using ember::jellyfin::ApiClient;

// The fixtures are real BaseItemDto responses from a Jellyfin 12.2 server
// running scripts/dev-server.sh.
class TestItems : public QObject {
  Q_OBJECT

 private:
  static QJsonObject Fixture(const char* name) {
    QFile file(QStringLiteral(EMBER_TEST_DATA "/%1.json").arg(QLatin1String(name)));
    if (!file.open(QIODevice::ReadOnly)) qFatal("missing fixture %s", name);
    return QJsonDocument::fromJson(file.readAll()).object();
  }

  // "tag|value" or "icon|value" per badge, space-separated.
  static QString Badges(const QVariant& list) {
    QStringList out;
    for (const QVariant& v : list.toList()) {
      const QVariantMap b = v.toMap();
      const QString head = b.value("tag").toString().isEmpty() ? b.value("icon").toString() : b.value("tag").toString();
      out.append(b.value("value").toString().isEmpty() ? head : head + QLatin1Char('|') + b.value("value").toString());
    }
    return out.join(QLatin1Char(' '));
  }

  QNetworkAccessManager network_;
  ApiClient api_{&network_, QStringLiteral("device-1")};

 private slots:
  void initTestCase() {
    // Settings from a scratch config: the default subtitle language, eng-US.
    QStandardPaths::setTestModeEnabled(true);
    api_.setBaseUrl(QUrl(QStringLiteral("http://media.example:8096/jellyfin/")));
    api_.setToken(QStringLiteral("secret"));
  }

  void movie() {
    const QJsonObject json = Fixture("movie");
    const QVariantMap m = ember::jellyfin::ItemToVariant(json, &api_);
    QCOMPARE(m.value("name").toString(), QStringLiteral("Night of the Living Dead"));
    QCOMPARE(m.value("type").toString(), QStringLiteral("Movie"));
    QCOMPARE(m.value("year").toInt(), 1968);
    QVERIFY(m.value("playable").toBool());
    QCOMPARE(Badges(m.value("mediaBadges")),
             QStringLiteral("HD|720 film|H.264 aspect|1.78 speaker|DD channels|5.1 CC"));
    QVERIFY(Badges(m.value("infoBadges")).startsWith(QStringLiteral("NR calendar|1968 clock|4 min star|7.6 critic|95%")));
    QCOMPARE(m.value("runtimeText").toString(), QStringLiteral("4 min"));

    const QJsonObject user = json.value("UserData").toObject();
    const QString expected = user.value("Played").toBool() ? QStringLiteral("watched")
                             : user.value("PlaybackPositionTicks").toInteger() > 0 ? QStringLiteral("inProgress")
                                                                                    : QStringLiteral("unwatched");
    QCOMPARE(m.value("status").toString(), expected);

    // Images: JPEG for photos, PNG for logos, under the server's base path.
    const QUrl poster(m.value("poster").toString());
    QCOMPARE(poster.path(), QStringLiteral("/jellyfin/Items/%1/Images/Primary").arg(json.value("Id").toString()));
    QCOMPARE(QUrlQuery(poster).queryItemValue("format"), QStringLiteral("Jpg"));
    QCOMPARE(QUrlQuery(QUrl(m.value("logo").toString())).queryItemValue("format"), QStringLiteral("Png"));
    QVERIFY(!m.value("backdrop").toString().isEmpty());
  }

  void episode() {
    const QJsonObject json = Fixture("episode");
    const QVariantMap m = ember::jellyfin::ItemToVariant(json, &api_);
    QCOMPARE(m.value("episodeLabel").toString(), QStringLiteral("S01E03"));
    QCOMPARE(m.value("seriesName").toString(), QStringLiteral("The Twilight Zone"));
    QCOMPARE(m.value("status").toString(), QStringLiteral("inProgress"));
    QVERIFY(!m.value("resumeText").toString().isEmpty());
    // No season poster in the fixture: the pane falls back to the show's.
    QVERIFY(m.value("poster").toString().contains(json.value("SeriesId").toString()));
    // The episode still is kept as the thumbnail.
    QVERIFY(m.value("thumb").toString().contains(json.value("Id").toString()));
    // Mono AAC, no language tags and no subtitles.
    QCOMPARE(Badges(m.value("mediaBadges")), QStringLiteral("HD|720 film|H.264 aspect|1.78 speaker|AAC channels|1.0"));
    QVERIFY(Badges(m.value("infoBadges")).startsWith(QStringLiteral("TV-PG calendar|")));
    QVERIFY(!Badges(m.value("infoBadges")).contains(QStringLiteral("RESUME")));
  }

  void song() {
    const QJsonObject json = Fixture("song");
    const QVariantMap m = ember::jellyfin::ItemToVariant(json, &api_);
    QCOMPARE(m.value("name").toString(), QStringLiteral("Dawn"));
    QVERIFY(m.value("playable").toBool());
    QCOMPARE(m.value("mediaType").toString(), QStringLiteral("Audio"));
    QCOMPARE(m.value("album").toString(), QStringLiteral("First Light"));
    QCOMPARE(m.value("albumId").toString(), json.value("AlbumId").toString());
    QCOMPARE(m.value("artists").toString(), QStringLiteral("Ember Test Band"));
    QCOMPARE(m.value("artistId").toString(), json.value("AlbumArtists").toArray().first().toObject().value("Id").toString());
    QCOMPARE(m.value("indexNumber").toInt(), 1);
    // A song's length as on a CD player, and no watched state.
    QCOMPARE(m.value("runtimeText").toString(), QStringLiteral("0:40"));
    QCOMPARE(m.value("status").toString(), QString());
    QVERIFY(!Badges(m.value("infoBadges")).contains(QStringLiteral("WATCHED")));
    // No art of its own: the album's cover.
    QVERIFY(m.value("poster").toString().contains(json.value("AlbumId").toString()));
    // Lossless: bit depth and sample rate.
    QCOMPARE(Badges(m.value("mediaBadges")), QStringLiteral("speaker|FLAC channels|1.0 BIT|24 KHZ|96"));
  }

  void album() {
    const QJsonObject json = Fixture("album");
    const QVariantMap m = ember::jellyfin::ItemToVariant(json, &api_);
    QCOMPARE(m.value("type").toString(), QStringLiteral("MusicAlbum"));
    QVERIFY(!m.value("playable").toBool());
    QCOMPARE(m.value("albumArtist").toString(), QStringLiteral("Ember Test Band"));
    QVERIFY(!m.value("artistId").toString().isEmpty());
    QCOMPARE(m.value("status").toString(), QString());
    QCOMPARE(Badges(m.value("infoBadges")), QStringLiteral("calendar|2020 clock|3 min TRACKS|4"));
  }

  // The songs a music item plays, as the queue asks the server for them.
  void musicRequest_data() {
    QTest::addColumn<QString>("type");
    QTest::addColumn<QString>("collectionType");
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("filter");
    QTest::addColumn<QString>("sort");
    QTest::newRow("song") << "Audio" << "" << "/Items" << "Ids" << "";
    QTest::newRow("album") << "MusicAlbum" << "" << "/Items" << "ParentId" << "ParentIndexNumber,IndexNumber,SortName";
    QTest::newRow("artist") << "MusicArtist" << "" << "/Items" << "ArtistIds"
                            << "ProductionYear,Album,ParentIndexNumber,IndexNumber,SortName";
    QTest::newRow("genre") << "MusicGenre" << "" << "/Items" << "GenreIds"
                           << "AlbumArtist,Album,ParentIndexNumber,IndexNumber,SortName";
    QTest::newRow("playlist") << "Playlist" << "" << "/Playlists/x1/Items" << "" << "";
    QTest::newRow("library") << "CollectionFolder" << "music" << "/Items" << "ParentId"
                             << "AlbumArtist,Album,ParentIndexNumber,IndexNumber,SortName";
    QTest::newRow("all genres") << "AllGenres" << "" << "/Items" << "ParentId"
                                << "AlbumArtist,Album,ParentIndexNumber,IndexNumber,SortName";
  }

  void musicRequest() {
    QFETCH(QString, type);
    QFETCH(QString, collectionType);
    QFETCH(QString, path);
    QFETCH(QString, filter);
    QFETCH(QString, sort);
    const QVariantMap request = ember::Playback::MusicRequest(
        {{"type", type}, {"id", type == QLatin1String("AllGenres") ? "allgenres:x1" : "x1"}, {"libraryId", "x1"},
         {"collectionType", collectionType}},
        QStringLiteral("u1"));
    QCOMPARE(request.value("path").toString(), path);
    const QUrlQuery query(request.value("query").toString());
    QCOMPARE(query.queryItemValue("userId"), QStringLiteral("u1"));
    if (!filter.isEmpty()) QCOMPARE(query.queryItemValue(filter), QStringLiteral("x1"));
    QCOMPARE(query.queryItemValue("SortBy"), sort);
    if (path == QLatin1String("/Items")) QCOMPARE(query.queryItemValue("IncludeItemTypes"), QStringLiteral("Audio"));
  }

  void musicRequestOther() {
    // A film has no songs.
    QVERIFY(ember::Playback::MusicRequest({{"type", "Movie"}, {"id", "x1"}}, QStringLiteral("u1")).isEmpty());
  }

  void mediaBadges() {
    using ember::jellyfin::MediaBadges;
    const auto stream = [](QJsonObject o) { return QJsonValue(o); };
    QJsonObject item{{"MediaStreams", QJsonArray{
        stream({{"Type", "Video"}, {"Codec", "hevc"}, {"Width", 3840}, {"Height", 1606}, {"VideoRangeType", "DOVIWithHDR10"}}),
        stream({{"Type", "Audio"}, {"Codec", "truehd"}, {"Profile", "Dolby TrueHD + Dolby Atmos"}, {"Channels", 8},
                {"Language", "eng"}, {"IsDefault", true}}),
        stream({{"Type", "Subtitle"}, {"Language", "eng"}}), stream({{"Type", "Subtitle"}, {"Language", "spa"}}),
        stream({{"Type", "Subtitle"}, {"Language", "fre"}}), stream({{"Type", "Subtitle"}, {"Language", "ger"}}),
        stream({{"Type", "Subtitle"}, {"Language", "eng"}})}}};
    const QString us = QStringLiteral("eng-US");
    QCOMPARE(Badges(MediaBadges(item, us)),
             QStringLiteral("UHD|4K film|HEVC DV HDR|10 aspect|2.39 speaker|TrueHD ATMOS channels|7.1 CC"));
    // CC only for subtitles in the preferred language.
    QVERIFY(!Badges(MediaBadges(item, QStringLiteral("jpn"))).contains(QStringLiteral("CC")));

    // Broadcast 1080i MPEG-2 with stereo DTS-HD MA (made up); its subtitles
    // have no language, so CC shows only without a preference.
    item = QJsonObject{{"MediaStreams", QJsonArray{
        stream({{"Type", "Video"}, {"Codec", "mpeg2video"}, {"Width", 1920}, {"Height", 1080}, {"IsInterlaced", true},
                {"AspectRatio", "16:9"}}),
        stream({{"Type", "Audio"}, {"Codec", "dts"}, {"Profile", "DTS-HD MA"}, {"Channels", 2}}),
        stream({{"Type", "Subtitle"}})}}};
    QCOMPARE(Badges(MediaBadges(item, us)), QStringLiteral("HD|1080i film|MPEG-2 aspect|1.78 speaker|DTS-HD MA channels|2.0"));
    QVERIFY(Badges(MediaBadges(item, QString())).endsWith(QStringLiteral(" CC")));
  }

  void liveTv() {
    const QVariantMap channel = ember::jellyfin::ItemToVariant(Fixture("channel"), &api_);
    QCOMPARE(channel.value("type").toString(), QStringLiteral("TvChannel"));
    QCOMPARE(channel.value("channelNumber").toString(), QStringLiteral("7.1"));
    QVERIFY(channel.value("playable").toBool());
    QCOMPARE(channel.value("status").toString(), QString());  // never "watched"
    QVERIFY(channel.value("isFavorite").toBool());
    QVERIFY(!channel.value("poster").toString().isEmpty());

    const QVariantMap program = ember::jellyfin::ItemToVariant(Fixture("program"), &api_);
    QCOMPARE(program.value("channelId").toString(), QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f90"));
    QCOMPARE(program.value("episodeTitle").toString(), QStringLiteral("The Hanging of Newly O'Brien"));
    QCOMPARE(program.value("startEpoch").toLongLong(), QDateTime(QDate(2026, 10, 6), QTime(17, 0), QTimeZone::UTC).toSecsSinceEpoch());
    QCOMPARE(program.value("endEpoch").toLongLong() - program.value("startEpoch").toLongLong(), 3600);
    QVERIFY(!program.value("playable").toBool());
  }

  void folders() {
    const QVariantMap season = ember::jellyfin::ItemToVariant(Fixture("season"), &api_);
    QCOMPARE(season.value("type").toString(), QStringLiteral("Season"));
    QVERIFY(!season.value("playable").toBool());
    QCOMPARE(season.value("status").toString(), QString());

    const QVariantMap series = ember::jellyfin::ItemToVariant(Fixture("series"), &api_);
    QCOMPARE(series.value("type").toString(), QStringLiteral("Series"));
    QVERIFY(!series.value("playable").toBool());
    QVERIFY(series.value("recursiveCount").toInt() > 0);
    // An ended show's run, then its counts.
    QVERIFY(Badges(series.value("infoBadges")).contains(QStringLiteral("calendar|1959–1964 clock|25 min star|8.5 SEASONS|2 EPISODES|8")));
    QCOMPARE(Badges(season.value("infoBadges")).section(' ', 0, 0), QStringLiteral("EPISODES|5"));
  }

  void runtime_data() {
    QTest::addColumn<qint64>("ticks");
    QTest::addColumn<QString>("text");
    QTest::newRow("none") << qint64(0) << QString();
    QTest::newRow("under half a minute") << qint64(290'000'000) << QStringLiteral("< 1 min");
    QTest::newRow("1 min") << qint64(600'000'000) << QStringLiteral("1 min");
    QTest::newRow("hour") << qint64(36'000'000'000) << QStringLiteral("1 h 0 min");
    QTest::newRow("feature") << qint64(57'000'000'000) << QStringLiteral("1 h 35 min");
  }

  void runtime() {
    QFETCH(qint64, ticks);
    QFETCH(QString, text);
    QCOMPARE(ember::jellyfin::FormatRuntime(ticks), text);
  }

  void airedDate_data() {
    QTest::addColumn<QString>("premiere");
    QTest::addColumn<QString>("created");
    QTest::addColumn<QString>("aired");
    const QString may = QStringLiteral("2026-05-01T00:00:00.0000000Z");
    const QString june = QStringLiteral("2026-06-01T00:00:00.0000000Z");
    QTest::newRow("added after airing") << may << june << may;
    // Released early on streaming: the episode was there before its air date.
    QTest::newRow("added before airing") << june << may << may;
    QTest::newRow("no premiere date") << QString() << june << june;
    QTest::newRow("no added date") << may << QString() << may;
    QTest::newRow("neither") << QString() << QString() << QString();
  }

  void airedDate() {
    QFETCH(QString, premiere);
    QFETCH(QString, created);
    QFETCH(QString, aired);
    QJsonObject item;
    if (!premiere.isEmpty()) item.insert(QStringLiteral("PremiereDate"), premiere);
    if (!created.isEmpty()) item.insert(QStringLiteral("DateCreated"), created);
    QCOMPARE(ember::jellyfin::AiredDate(item), QDateTime::fromString(aired, Qt::ISODate));
  }

  void shuffleOrder() {
    QStringList aired;
    for (int i = 1; i <= 10; ++i) aired << QStringLiteral("e%1").arg(i);
    QRandomGenerator random(7);
    for (int run = 0; run < 200; ++run) {
      const QString previous = aired.at(run % aired.size());
      const QStringList order = ember::ShuffleOrder(aired, previous, random);
      QStringList sorted = order;
      std::sort(sorted.begin(), sorted.end(), [&](const QString& a, const QString& b) {
        return aired.indexOf(a) < aired.indexOf(b);
      });
      QCOMPARE(sorted, aired);
      // Never an episode and the one that aired after it, back to back.
      for (qsizetype i = 0; i + 1 < order.size(); ++i) {
        QVERIFY(aired.indexOf(order.at(i + 1)) != aired.indexOf(order.at(i)) + 1);
      }
      // Nor straight on from the episode just played.
      QVERIFY(order.first() != previous);
      QVERIFY(aired.indexOf(order.first()) != aired.indexOf(previous) + 1);
    }
  }

  void shuffleOrderSmall() {
    QRandomGenerator random(1);
    QCOMPARE(ember::ShuffleOrder({QStringLiteral("a")}, QString(), random), QStringList{QStringLiteral("a")});
    // Two episodes: only "b, a" avoids playing them in order.
    QCOMPARE(ember::ShuffleOrder({QStringLiteral("a"), QStringLiteral("b")}, QString(), random),
             (QStringList{QStringLiteral("b"), QStringLiteral("a")}));
  }

  void authorization() {
    const QString header = QString::fromUtf8(api_.authorization());
    QVERIFY(header.startsWith(QStringLiteral("MediaBrowser Client=\"Ember\"")));
    QVERIFY(header.contains(QStringLiteral("DeviceId=\"device-1\"")));
    QVERIFY(header.contains(QStringLiteral("Token=\"secret\"")));
  }

  void urls() {
    QCOMPARE(api_.url(QStringLiteral("/Items")).toString(), QStringLiteral("http://media.example:8096/jellyfin/Items"));
    // Jellyfin 12 accepts ApiKey, never api_key.
    const QUrl stream = api_.authenticatedUrl(QStringLiteral("/Videos/x/stream"));
    QCOMPARE(QUrlQuery(stream).queryItemValue("ApiKey"), QStringLiteral("secret"));
    QVERIFY(!QUrlQuery(stream).hasQueryItem("api_key"));
  }
};

QTEST_MAIN(TestItems)
#include "tst_items.moc"
