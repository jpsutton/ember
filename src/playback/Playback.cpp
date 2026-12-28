// SPDX-License-Identifier: GPL-3.0-only

#include "Playback.h"

#include <mpv/client.h>

#include <QDateTime>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>

#include "../app/SystemIntegration.h"
#include "../jellyfin/ApiClient.h"
#include "../jellyfin/Items.h"
#include "../jellyfin/Session.h"
#include "../player/MpvVideo.h"
#include "EmberSettings.h"
#include "Shuffle.h"
#include "TrackLanguage.h"

Q_LOGGING_CATEGORY(lcPlayback, "ember.playback")

namespace ember {
namespace {

// Live: how far short of the live edge skips stop.
constexpr double kLiveMarginSeconds = 3.0;

using jellyfin::ApiClient;
using jellyfin::Reply;
using jellyfin::Session;

constexpr double kTicksPerSecond = 1e7;
constexpr int kProgressIntervalMs = 10000;
constexpr qint64 kOriginalQualityBitrate = 200'000'000;

qint64 Ticks(double seconds) { return qint64(std::llround(seconds * kTicksPerSecond)); }
double Seconds(qint64 ticks) { return double(ticks) / kTicksPerSecond; }

QString Str(const QJsonObject& o, const char* key) { return o.value(QLatin1String(key)).toString(); }

// Absolute URL for a server-relative path (TranscodingUrl, DeliveryUrl),
// with the token as ApiKey: Jellyfin 12 rejects api_key.
QString AbsoluteUrl(const ApiClient* api, QString relative) {
  relative.replace(QStringLiteral("api_key="), QStringLiteral("ApiKey="));
  QString url = api->baseUrl().toString() + relative;
  if (!url.contains(QStringLiteral("ApiKey="))) {
    url += (url.contains(QLatin1Char('?')) ? QStringLiteral("&") : QStringLiteral("?")) + QStringLiteral("ApiKey=") +
           api->token();
  }
  return url;
}

// Whether a live source's codecs are ones the device profile direct-plays.
bool CanDirectStreamLive(const QJsonObject& source, const QJsonObject& profile) {
  const QStringList video_codecs = profile.value(QStringLiteral("DirectPlayProfiles"))
                                       .toArray()
                                       .first()
                                       .toObject()
                                       .value(QStringLiteral("VideoCodec"))
                                       .toString()
                                       .split(QLatin1Char(','));
  for (const QJsonValue& value : source.value(QStringLiteral("MediaStreams")).toArray()) {
    const QJsonObject stream = value.toObject();
    const QString type = Str(stream, "Type");
    const QString codec = Str(stream, "Codec").toLower();
    if (type == QLatin1String("Video") && !codec.isEmpty() && !video_codecs.contains(codec)) return false;
    if (type == QLatin1String("Audio") && codec == QLatin1String("ac4")) return false;
  }
  return true;
}

}  // namespace

Playback::Playback(QObject* parent) : QObject(parent) {
  progress_timer_.setInterval(kProgressIntervalMs);
  connect(&progress_timer_, &QTimer::timeout, this, [this]() {
    if (session_open_ && started_reported_) report(QStringLiteral("Progress"));
  });
}

Playback::~Playback() {
  if (session_open_) report(QStringLiteral("Stopped"));
}

void Playback::setVideo(MpvVideo* video) {
  if (video == video_) return;
  if (video_) disconnect(video_, nullptr, this, nullptr);
  video_ = video;
  if (video_) {
    connect(video_, &MpvVideo::mpvEvent, this, &Playback::onMpvEvent);
    connect(video_, &MpvVideo::mpvPropertyChanged, this, &Playback::onMpvProperty);
    for (const char* name : {"time-pos", "duration", "video-params/aspect"}) {
      video_->observe(QString::fromLatin1(name), QStringLiteral("double"));
    }
    for (const char* name : {"pause", "paused-for-cache", "eof-reached", "deinterlace-active"}) {
      video_->observe(QString::fromLatin1(name), QStringLiteral("flag"));
    }
    video_->observe(QStringLiteral("track-list"), QStringLiteral("node"));
    video_->observe(QStringLiteral("demuxer-cache-state"), QStringLiteral("node"));
    applyAudioSettings();
    if (audio_delay_ != 0) video_->setOption(QStringLiteral("audio-delay"), audio_delay_ / 1000.0);
    // Deinterlace frames the decoder marks interlaced (broadcast 480i and
    // 1080i, which Live TV passes through untouched), as Kodi does by
    // default. With VA-API this is the GPU's vavpp; progressive video is
    // left alone.
    video_->setOption(QStringLiteral("deinterlace"), QStringLiteral("auto"));
    // Time frames to the display's refresh, resampling the audio a little,
    // so 29.97 fps on 60 Hz shows every frame for exactly two refreshes. Timed
    // to audio instead, the drift between the two clocks walks frames across
    // the compositor's deadline every ~17 s, a few seconds of stutter each.
    // Without a known refresh rate mpv falls back to audio timing.
    video_->setOption(QStringLiteral("video-sync"), QStringLiteral("display-resample"));
    // Songs run into each other: the next one is appended to the playlist
    // (see armGapless) and opened ahead of time.
    video_->setOption(QStringLiteral("gapless-audio"), QStringLiteral("weak"));
    video_->setOption(QStringLiteral("prefetch-playlist"), true);
    if (repeat_mode_ == QLatin1String("RepeatOne")) video_->setOption(QStringLiteral("loop-file"), QStringLiteral("inf"));
    if (CouchboxConfig().fastScaling()) {
      // couchbox's profile for weak GPUs: cheap scalers, no dithering.
      for (const auto& [name, value] :
           std::initializer_list<std::pair<const char*, const char*>>{{"scale", "bilinear"},
                                                                     {"dscale", "bilinear"},
                                                                     {"cscale", "bilinear"},
                                                                     {"dither", "no"},
                                                                     {"correct-downscaling", "no"},
                                                                     {"linear-downscaling", "no"},
                                                                     {"sigmoid-upscaling", "no"},
                                                                     {"hdr-compute-peak", "no"}}) {
        video_->setOption(QString::fromLatin1(name), QString::fromLatin1(value));
      }
    }
  }
  emit videoChanged();
}

void Playback::applyAudioSettings() {
  if (!video_) return;
  EmberSettings* settings = EmberSettings::self();
  if (settings->downmix()) {
    // Kodi's centre level: 10^((-3 + boost) / 20). Swresample options are
    // read when the filter chain is built, so they go before audio-channels.
    const int boost = std::clamp(settings->centerBoostDb(), 0, 12);
    const double level = std::pow(10.0, (-3.0 + boost) / 20.0);
    video_->setOption(QStringLiteral("audio-swresample-o"), QStringLiteral("center_mix_level=%1").arg(level, 0, 'f', 4));
    video_->setOption(QStringLiteral("audio-normalize-downmix"), QStringLiteral("no"));
    video_->setOption(QStringLiteral("audio-channels"), QStringLiteral("stereo"));
  } else {
    video_->setOption(QStringLiteral("audio-swresample-o"), QString());
    video_->setOption(QStringLiteral("audio-channels"), QStringLiteral("auto-safe"));
  }
}

QString Playback::title() const {
  if (item_.value(QStringLiteral("type")).toString() == QLatin1String("Episode")) {
    return item_.value(QStringLiteral("seriesName")).toString();
  }
  return item_.value(QStringLiteral("name")).toString();
}

QString Playback::subtitle() const {
  if (music_) {
    // Artist · album.
    QStringList parts;
    for (const char* key : {"artists", "album"}) {
      const QString part = item_.value(QLatin1String(key)).toString();
      if (!part.isEmpty()) parts.append(part);
    }
    return parts.join(QStringLiteral(" · "));
  }
  if (item_.value(QStringLiteral("type")).toString() == QLatin1String("Episode")) {
    return item_.value(QStringLiteral("episodeLabel")).toString() + QStringLiteral(" · ") +
           item_.value(QStringLiteral("name")).toString();
  }
  const QVariant year = item_.value(QStringLiteral("year"));
  return year.isValid() ? year.toString() : QString();
}

void Playback::setState(State state) {
  if (state == state_) return;
  state_ = state;
  emit stateChanged();
}

void Playback::setError(const QString& error) {
  if (error == error_string_) return;
  error_string_ = error;
  emit errorStringChanged();
}

void Playback::play(const QString& item_id, bool from_start) {
  stopShuffle();
  setQueue({item_id}, 0);
  live_retried_ = false;
  playTask(item_id, from_start, -1, ++generation_);
}

void Playback::playAt(const QString& item_id, double seconds) {
  stopShuffle();
  setQueue({item_id}, 0);
  playTask(item_id, false, std::max(0.0, seconds), ++generation_);
}

void Playback::shuffle(const QString& series_id, const QString& season_id) {
  stopShuffle();
  setQueue({}, -1);
  shuffleTask(series_id, season_id, ++generation_);
}

// ---- The play queue ----

QVariantList Playback::queue() const {
  QVariantList list;
  list.reserve(queue_ids_.size());
  for (const QString& id : queue_ids_) {
    const auto it = queue_info_.constFind(id);
    list.append(it != queue_info_.constEnd() ? *it : QVariantMap{{QStringLiteral("id"), id}});
  }
  return list;
}

int Playback::nextQueueIndex() const {
  if (queue_index_ < 0 || queue_ids_.isEmpty()) return -1;
  if (queue_index_ + 1 < queue_ids_.size()) return queue_index_ + 1;
  return repeat_mode_ == QLatin1String("RepeatAll") ? 0 : -1;
}

void Playback::setQueue(const QStringList& ids, int index) {
  ++queue_generation_;
  queue_ids_ = ids;
  queue_unshuffled_ = ids;
  queue_shuffled_ = false;
  queue_index_ = ids.isEmpty() ? -1 : std::clamp(index, 0, int(ids.size()) - 1);
  queue_info_.clear();
  emit queueChanged();
  if (ids.size() > 1) loadQueueInfo(queue_generation_);
}

void Playback::playQueueEntry(int index, bool from_start, double start_seconds) {
  if (index < 0 || index >= queue_ids_.size()) return;
  stopShuffle();
  queue_index_ = index;
  emit queueChanged();
  live_retried_ = false;
  playTask(queue_ids_.at(index), from_start, start_seconds, ++generation_);
}

void Playback::playIds(const QStringList& ids, int start_index, double start_seconds) {
  if (ids.isEmpty()) return;
  stopShuffle();
  setQueue(ids, start_index);
  playQueueEntry(queue_index_, false, start_seconds >= 0 ? start_seconds : -1);
}

void Playback::playQueueIndex(int index) { playQueueEntry(index, true); }

void Playback::playPrevious() {
  // As on a CD player: back to the start, unless the item only just began.
  if (position_ > 3 || queue_index_ <= 0) {
    if (queue_index_ <= 0 && repeat_mode_ == QLatin1String("RepeatAll") && position_ <= 3 && queue_ids_.size() > 1) {
      playQueueEntry(int(queue_ids_.size()) - 1, true);
      return;
    }
    seekTo(0);
    return;
  }
  playQueueEntry(queue_index_ - 1, true);
}

QVariantMap Playback::MusicRequest(const QVariantMap& item, const QString& user_id) {
  const QString type = item.value(QStringLiteral("type")).toString();
  const QString id = item.value(QStringLiteral("id")).toString();
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("userId"), user_id);
  QString path = QStringLiteral("/Items");
  const QString album_order = QStringLiteral("ParentIndexNumber,IndexNumber,SortName");
  if (type == QLatin1String("Audio")) {
    query.addQueryItem(QStringLiteral("Ids"), id);
  } else if (type == QLatin1String("MusicAlbum")) {
    query.addQueryItem(QStringLiteral("ParentId"), id);
    query.addQueryItem(QStringLiteral("SortBy"), album_order);
  } else if (type == QLatin1String("MusicArtist")) {
    query.addQueryItem(QStringLiteral("ArtistIds"), id);
    query.addQueryItem(QStringLiteral("SortBy"), QStringLiteral("ProductionYear,Album,") + album_order);
  } else if (type == QLatin1String("MusicGenre")) {
    query.addQueryItem(QStringLiteral("GenreIds"), id);
    const QString library = item.value(QStringLiteral("libraryId")).toString();
    if (!library.isEmpty()) query.addQueryItem(QStringLiteral("ParentId"), library);
    query.addQueryItem(QStringLiteral("SortBy"), QStringLiteral("AlbumArtist,Album,") + album_order);
  } else if (type == QLatin1String("Playlist")) {
    path = QStringLiteral("/Playlists/%1/Items").arg(id);
  } else if (item.value(QStringLiteral("collectionType")).toString() == QLatin1String("music") ||
             type == QLatin1String("AllGenres")) {
    // A music library, or its "All genres" row.
    query.addQueryItem(QStringLiteral("ParentId"),
                       type == QLatin1String("AllGenres") ? item.value(QStringLiteral("libraryId")).toString() : id);
    query.addQueryItem(QStringLiteral("SortBy"), QStringLiteral("AlbumArtist,Album,") + album_order);
  } else {
    return {};
  }
  if (path == QLatin1String("/Items")) {
    query.addQueryItem(QStringLiteral("IncludeItemTypes"), QStringLiteral("Audio"));
    query.addQueryItem(QStringLiteral("Recursive"), QStringLiteral("true"));
  }
  return {{QStringLiteral("path"), path}, {QStringLiteral("query"), query.toString(QUrl::FullyEncoded)}};
}

void Playback::playRequest(const QVariantMap& request, const QString& start_id, bool shuffle) {
  if (request.isEmpty()) return;
  stopShuffle();
  ++queue_generation_;
  ++generation_;
  setError(QString());
  setState(State::Loading);
  playRequestTask(request, start_id, shuffle, queue_generation_);
}

void Playback::playMusic(const QVariantMap& item, bool shuffle) {
  playRequest(MusicRequest(item, Session::instance()->userId()), QString(), shuffle);
}

namespace {

// The most entries a queue takes from one request.
constexpr int kQueueLimit = 2000;

// The ids a queue request returns, in order.
QCoro::Task<QStringList> FetchIds(QVariantMap request, QString* error) {
  Session* session = Session::instance();
  QUrlQuery query(request.value(QStringLiteral("query")).toString());
  query.removeAllQueryItems(QStringLiteral("StartIndex"));
  query.removeAllQueryItems(QStringLiteral("Limit"));
  query.addQueryItem(QStringLiteral("Limit"), QString::number(kQueueLimit));
  query.addQueryItem(QStringLiteral("EnableImages"), QStringLiteral("false"));
  query.addQueryItem(QStringLiteral("EnableUserData"), QStringLiteral("false"));
  const Reply reply = co_await session->api()->get(request.value(QStringLiteral("path")).toString(), query);
  QStringList ids;
  if (!reply.ok()) {
    if (error) *error = reply.error;
    co_return ids;
  }
  for (const QJsonValue& value : reply.object().value(QStringLiteral("Items")).toArray()) {
    const QJsonObject item = value.toObject();
    // Folders (a playlist of albums) are left out; only what plays.
    if (jellyfin::IsPlayable(item)) ids.append(Str(item, "Id"));
  }
  co_return ids;
}

}  // namespace

QCoro::Task<> Playback::playRequestTask(QVariantMap request, QString start_id, bool shuffle, quint64 queue_generation) {
  QPointer<Playback> self(this);
  QString error;
  const QStringList ids = co_await FetchIds(request, &error);
  if (!self || queue_generation != queue_generation_) co_return;
  if (ids.isEmpty()) {
    setError(error.isEmpty() ? tr("There is nothing to play here.") : tr("Could not load the songs (%1).").arg(error));
    setState(State::Failed);
    co_return;
  }
  QStringList order = ids;
  int start = std::max(0, int(ids.indexOf(start_id)));
  if (shuffle) {
    // The chosen song first (if any), the rest in random order.
    QString first;
    if (!start_id.isEmpty() && ids.contains(start_id)) {
      first = start_id;
      order.removeOne(first);
    }
    std::shuffle(order.begin(), order.end(), *QRandomGenerator::global());
    if (!first.isEmpty()) order.prepend(first);
    start = 0;
  }
  setQueue(order, start);
  if (shuffle) {
    queue_unshuffled_ = ids;
    queue_shuffled_ = true;
    emit queueChanged();
  }
  playQueueEntry(queue_index_, true);
}

void Playback::enqueueIds(const QStringList& ids, bool next) {
  if (ids.isEmpty()) return;
  if (queue_ids_.isEmpty() || state_ == State::Idle || state_ == State::Ended || state_ == State::Failed) {
    playIds(ids, 0, -1);
    return;
  }
  const int at = next ? queue_index_ + 1 : int(queue_ids_.size());
  for (int i = 0; i < ids.size(); ++i) queue_ids_.insert(at + i, ids.at(i));
  queue_unshuffled_.append(ids);
  emit queueChanged();
  loadQueueInfo(queue_generation_);
  // What comes next may have changed.
  disarmGapless();
  next_item_.clear();
  emit nextItemChanged();
  loadNextItem(item_json_, generation_);
}

void Playback::enqueueMusic(const QVariantMap& item, bool next) {
  const QVariantMap request = MusicRequest(item, Session::instance()->userId());
  if (request.isEmpty()) return;
  enqueueRequestTask(request, next, queue_generation_);
}

QCoro::Task<> Playback::enqueueRequestTask(QVariantMap request, bool next, quint64 queue_generation) {
  QPointer<Playback> self(this);
  const QStringList ids = co_await FetchIds(request, nullptr);
  if (!self || queue_generation != queue_generation_) co_return;
  enqueueIds(ids, next);
}

QCoro::Task<> Playback::loadQueueInfo(quint64 queue_generation) {
  QPointer<Playback> self(this);
  Session* session = Session::instance();
  QStringList missing;
  for (const QString& id : queue_ids_) {
    if (!queue_info_.contains(id) && !missing.contains(id)) missing.append(id);
  }
  // A hundred ids to a request keeps the URL short.
  for (qsizetype from = 0; from < missing.size(); from += 100) {
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("userId"), session->userId());
    query.addQueryItem(QStringLiteral("Ids"), missing.mid(from, 100).join(QLatin1Char(',')));
    query.addQueryItem(QStringLiteral("EnableImageTypes"), QStringLiteral("Primary"));
    query.addQueryItem(QStringLiteral("ImageTypeLimit"), QStringLiteral("1"));
    const Reply reply = co_await session->api()->get(QStringLiteral("/Items"), query);
    if (!self || queue_generation != queue_generation_) co_return;
    if (!reply.ok()) co_return;
    for (const QJsonValue& value : reply.object().value(QStringLiteral("Items")).toArray()) {
      const QJsonObject item = value.toObject();
      queue_info_.insert(Str(item, "Id"), jellyfin::ItemToVariant(item, session->api()));
    }
    emit queueChanged();
  }
}

void Playback::setRepeatMode(const QString& mode) {
  const QString value = mode == QLatin1String("RepeatAll") || mode == QLatin1String("RepeatOne") ? mode
                                                                                                  : QStringLiteral("RepeatNone");
  if (value == repeat_mode_) return;
  repeat_mode_ = value;
  // Repeating one item is mpv's own loop; it never reaches the end.
  if (video_) video_->setOption(QStringLiteral("loop-file"), value == QLatin1String("RepeatOne") ? QStringLiteral("inf") : QStringLiteral("no"));
  emit repeatModeChanged();
  disarmGapless();
  if (!item_json_.isEmpty() && state_ != State::Idle) {
    next_item_.clear();
    emit nextItemChanged();
    loadNextItem(item_json_, generation_);
  }
  if (started_reported_ && session_open_) report(QStringLiteral("Progress"));
}

void Playback::setQueueShuffled(bool shuffled) {
  if (shuffled == queue_shuffled_) return;
  queue_shuffled_ = shuffled;
  if (queue_index_ >= 0 && queue_ids_.size() > 1) {
    const QString current = queue_ids_.at(queue_index_);
    if (shuffled) {
      // The playing entry first, everything else after it in random order.
      queue_unshuffled_ = queue_ids_;
      QStringList rest = queue_ids_;
      rest.removeAt(queue_index_);
      std::shuffle(rest.begin(), rest.end(), *QRandomGenerator::global());
      rest.prepend(current);
      queue_ids_ = rest;
      queue_index_ = 0;
    } else {
      queue_ids_ = queue_unshuffled_;
      queue_index_ = std::max(0, int(queue_ids_.indexOf(current)));
    }
    disarmGapless();
    next_item_.clear();
    emit nextItemChanged();
    loadNextItem(item_json_, generation_);
  }
  emit queueChanged();
  if (started_reported_ && session_open_) report(QStringLiteral("Progress"));
}

// ---- Gapless songs ----

void Playback::armGapless() {
  // queue_index is set while arming (>= 0) and after a failed try (-2).
  if (!music_ || !video_ || !session_open_ || !started_reported_ || gapless_.queue_index != -1) return;
  if (repeat_mode_ == QLatin1String("RepeatOne")) return;
  const int next = nextQueueIndex();
  if (next < 0 || next_item_.isEmpty() || next_item_.value(QStringLiteral("id")).toString() != queue_ids_.at(next)) return;
  if (next_item_.value(QStringLiteral("mediaType")).toString() != QLatin1String("Audio")) return;
  gapless_.queue_index = next;
  armGaplessTask(next, gapless_serial_);
}

QCoro::Task<> Playback::armGaplessTask(int queue_index, quint64 serial) {
  QPointer<Playback> self(this);
  Session* session = Session::instance();
  const QString item_id = queue_ids_.at(queue_index);
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("userId"), session->userId());
  query.addQueryItem(QStringLiteral("Fields"), jellyfin::ListFields() + QStringLiteral(",MediaSources,Chapters"));
  const Reply reply = co_await session->api()->get(QStringLiteral("/Items/%1").arg(item_id), query);
  if (!self || serial != gapless_serial_ || gapless_.queue_index != queue_index) co_return;
  if (!reply.ok()) {
    // Left to the ordinary way: the song starts when this one ends.
    gapless_ = Gapless();
    gapless_.queue_index = -2;  // not again for this song
    co_return;
  }
  const QJsonObject item = reply.object();
  const StreamResult result = co_await requestStream(item_id, true, 0, QString(), -1, -2);
  if (!self || serial != gapless_serial_ || gapless_.queue_index != queue_index) co_return;
  if (!result.ok || !video_ || !session_open_) {
    gapless_ = Gapless();
    gapless_.queue_index = -2;
    co_return;
  }
  gapless_.armed = true;
  gapless_.item = item;
  gapless_.stream = result.stream;
  const QString title = Str(item, "Name");
  video_->command({QStringLiteral("loadfile"), result.stream.url, QStringLiteral("append"), QStringLiteral("-1"),
                   QStringLiteral("vid=no,force-media-title=%1").arg(QString(title).remove(QLatin1Char(',')))});
  qCInfo(lcPlayback).noquote() << "queued next song gaplessly:" << title << "by" << result.stream.method;
}

void Playback::disarmGapless() {
  ++gapless_serial_;
  if (gapless_.armed && video_) video_->command({QStringLiteral("playlist-clear")});
  gapless_ = Gapless();
}

void Playback::adoptGapless() {
  const Gapless next = gapless_;
  gapless_ = Gapless();
  ++gapless_serial_;
  progress_timer_.stop();
  if (session_open_) {
    // The song before ran to its end.
    position_ = std::max(position_, duration_);
    report(QStringLiteral("Stopped"));
  }
  ++generation_;
  resetForItem();
  item_json_ = next.item;
  item_ = jellyfin::ItemToVariant(item_json_, Session::instance()->api());
  music_ = true;
  live_ = false;
  chapters_.clear();
  queue_index_ = next.queue_index;
  emit queueChanged();
  emit itemChanged();
  stream_ = next.stream;
  play_method_ = stream_.method;
  emit streamChanged();
  audio_index_ = -1;
  subtitle_index_ = -2;
  chooseDefaultTracks();
  start_seconds_ = 0;
  session_open_ = true;
  // The song before is still the playlist's first entry.
  if (video_) video_->command({QStringLiteral("playlist-remove"), QStringLiteral("0")});
  qCInfo(lcPlayback).noquote() << "playing" << item_.value(QStringLiteral("name")).toString() << "gaplessly";
  loadNextItem(item_json_, generation_);
}

void Playback::resetForItem() {
  setError(QString());
  setState(State::Loading);
  stream_ = Stream();
  started_reported_ = false;
  file_loaded_ = false;
  if (video_shown_) {
    video_shown_ = false;
    emit videoShownChanged();
  }
  position_ = 0;
  duration_ = 0;
  emit positionChanged();
  emit durationChanged();
  if (video_aspect_ != 0) {
    video_aspect_ = 0;
    emit videoAspectChanged();
  }
  intro_start_ = intro_end_ = credits_start_ = -1;
  emit segmentsChanged();
  next_item_.clear();
  emit nextItemChanged();
}

void Playback::stopShuffle() {
  if (shuffle_aired_.isEmpty()) return;
  shuffle_aired_.clear();
  shuffle_queue_.clear();
  emit shufflingChanged();
}

QCoro::Task<> Playback::shuffleTask(QString series_id, QString season_id, quint64 generation) {
  QPointer<Playback> self(this);
  setError(QString());
  setState(State::Loading);
  Session* session = Session::instance();
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("userId"), session->userId());
  query.addQueryItem(QStringLiteral("IsMissing"), QStringLiteral("false"));
  if (!season_id.isEmpty()) query.addQueryItem(QStringLiteral("SeasonId"), season_id);
  const Reply reply = co_await session->api()->get(QStringLiteral("/Shows/%1/Episodes").arg(series_id), query);
  if (!self || generation != generation_) co_return;
  if (!reply.ok()) {
    setError(tr("Could not load the episodes (%1).").arg(reply.error));
    setState(State::Failed);
    co_return;
  }
  QStringList aired;
  QStringList specials;
  for (const QJsonValue& value : reply.object().value(QStringLiteral("Items")).toArray()) {
    const QJsonObject episode = value.toObject();
    const bool special = episode.value(QStringLiteral("ParentIndexNumber")).toInt(-1) == 0;
    (special && season_id.isEmpty() ? specials : aired).append(Str(episode, "Id"));
  }
  // A show with nothing but specials shuffles those.
  if (aired.isEmpty()) aired = specials;
  if (aired.isEmpty()) {
    setError(tr("There are no episodes to shuffle."));
    setState(State::Failed);
    co_return;
  }
  shuffle_aired_ = aired;
  shuffle_queue_ = ShuffleOrder(aired, QString(), *QRandomGenerator::global());
  emit shufflingChanged();
  playTask(shuffle_queue_.takeFirst(), true, -1, generation);
}

QCoro::Task<> Playback::playTask(QString item_id, bool from_start, double start_seconds, quint64 generation) {
  QPointer<Playback> self(this);
  if (session_open_) {
    // Switching items (next episode): close the old session first.
    session_open_ = false;
    progress_timer_.stop();
    const QString previous = item_.value(QStringLiteral("id")).toString();
    const bool finished_previous = mark_previous_played_;
    mark_previous_played_ = false;
    const QString unstarted_live = live_ && !started_reported_ ? stream_.live_stream_id : QString();
    co_await report(QStringLiteral("Stopped"));
    if (!self) co_return;
    if (!unstarted_live.isEmpty()) co_await closeLiveStream(unstarted_live);
    if (!self) co_return;
    if (finished_previous && !previous.isEmpty() && !music_) {
      // Moving on from Up Next means the episode was watched, even when the
      // credits started before the server's 90 % mark.
      Session* session = Session::instance();
      QUrlQuery query;
      query.addQueryItem(QStringLiteral("userId"), session->userId());
      co_await session->api()->post(QStringLiteral("/UserPlayedItems/%1").arg(previous), {}, query);
      if (!self) co_return;
      co_await session->api()->post(QStringLiteral("/UserItems/%1/UserData").arg(previous),
                                    QJsonDocument(QJsonObject{{QStringLiteral("PlaybackPositionTicks"), 0}}), query);
      if (!self) co_return;
    }
  }
  if (generation != generation_) co_return;
  disarmGapless();
  resetForItem();

  Session* session = Session::instance();
  ApiClient* api = session->api();
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("userId"), session->userId());
  query.addQueryItem(QStringLiteral("Fields"), jellyfin::ListFields() + QStringLiteral(",MediaSources,Chapters"));
  const Reply reply = co_await api->get(QStringLiteral("/Items/%1").arg(item_id), query);
  if (!self || generation != generation_) co_return;
  if (!reply.ok()) {
    setError(tr("Could not load the item (%1).").arg(reply.error));
    setState(State::Failed);
    co_return;
  }
  item_json_ = reply.object();
  item_ = jellyfin::ItemToVariant(item_json_, api);
  live_ = Str(item_json_, "Type") == QLatin1String("TvChannel");
  music_ = Str(item_json_, "MediaType") == QLatin1String("Audio");
  live_started_ms_ = QDateTime::currentMSecsSinceEpoch();
  seekable_start_ = live_edge_ = live_gap_ = 0;
  shifted_ = false;
  emit cacheChanged();

  chapters_.clear();
  for (const QJsonValue& value : item_json_.value(QStringLiteral("Chapters")).toArray()) {
    const QJsonObject chapter = value.toObject();
    chapters_.append(QVariantMap{{QStringLiteral("title"), Str(chapter, "Name")},
                                 {QStringLiteral("start"), Seconds(chapter.value(QStringLiteral("StartPositionTicks")).toInteger())}});
  }

  emit itemChanged();

  const qint64 saved = item_json_.value(QStringLiteral("UserData")).toObject().value(QStringLiteral("PlaybackPositionTicks")).toInteger();
  // A channel has no position to resume, and a song starts from the top.
  start_seconds_ = live_ ? 0 : start_seconds >= 0 ? start_seconds : (from_start || music_) ? 0 : Seconds(saved);
  audio_index_ = -1;
  subtitle_index_ = -2;  // not chosen yet
  if (!co_await negotiate(start_seconds_, generation)) co_return;
  if (!self || generation != generation_) co_return;
  chooseDefaultTracks();
  loadStream(start_seconds_);
  if (live_) co_return;
  if (!music_) loadSegments(item_id, generation);
  loadNextItem(item_json_, generation);
}

QJsonObject Playback::deviceProfile() const {
  // Read at each negotiation, so a change on the Settings page applies to
  // the next thing played.
  const EmberSettings* settings = EmberSettings::self();
  QStringList video_codecs{QStringLiteral("h264"), QStringLiteral("mpeg4"), QStringLiteral("mpeg2video"), QStringLiteral("vp8")};
  if (!settings->transcodeHEVC()) video_codecs << QStringLiteral("hevc");
  if (!settings->transcodeVP9()) video_codecs << QStringLiteral("vp9");
  if (!settings->transcodeAV1()) video_codecs << QStringLiteral("av1");

  QJsonArray codec_profiles;
  if (!settings->transcodeHEVC() && settings->transcodeHEVC10()) {
    codec_profiles.append(QJsonObject{
        {QStringLiteral("Type"), QStringLiteral("Video")},
        {QStringLiteral("Codec"), QStringLiteral("hevc")},
        {QStringLiteral("Conditions"),
         QJsonArray{QJsonObject{{QStringLiteral("Condition"), QStringLiteral("LessThanEqual")},
                                {QStringLiteral("Property"), QStringLiteral("VideoBitDepth")},
                                {QStringLiteral("Value"), QStringLiteral("8")},
                                {QStringLiteral("IsRequired"), true}}}}});
  }

  QJsonArray subtitle_profiles;
  for (const char* format : {"srt", "subrip", "ass", "ssa", "vtt", "webvtt"}) {
    subtitle_profiles.append(QJsonObject{{QStringLiteral("Format"), QString::fromLatin1(format)}, {QStringLiteral("Method"), QStringLiteral("External")}});
  }
  for (const char* format : {"srt", "subrip", "ass", "ssa", "vtt", "webvtt", "pgssub", "pgs", "dvdsub", "dvbsub", "sub", "mov_text"}) {
    subtitle_profiles.append(QJsonObject{{QStringLiteral("Format"), QString::fromLatin1(format)}, {QStringLiteral("Method"), QStringLiteral("Embed")}});
  }

  const int max_mbps = EmberSettings::self()->maxBitrateMbps();
  const qint64 bitrate = max_mbps > 0 ? qint64(max_mbps) * 1'000'000 : kOriginalQualityBitrate;
  return QJsonObject{
      {QStringLiteral("Name"), QStringLiteral("Ember")},
      {QStringLiteral("MaxStreamingBitrate"), bitrate},
      {QStringLiteral("MaxStaticBitrate"), bitrate},
      // Video first: CanDirectStreamLive reads the first profile.
      {QStringLiteral("DirectPlayProfiles"),
       QJsonArray{QJsonObject{{QStringLiteral("Type"), QStringLiteral("Video")},
                              {QStringLiteral("Container"), QStringLiteral("mp4,m4v,mkv,webm,mov,ts,mpegts,avi,ogg,wmv,asf")},
                              {QStringLiteral("VideoCodec"), video_codecs.join(QLatin1Char(','))}},
                  // mpv plays any audio file FFmpeg reads.
                  QJsonObject{{QStringLiteral("Type"), QStringLiteral("Audio")},
                              {QStringLiteral("Container"),
                               QStringLiteral("mp3,flac,m4a,m4b,mp4,aac,ogg,oga,opus,webm,wav,wv,ape,alac,aif,aiff,dsf,dff,"
                                              "mka,wma,asf,mpc,tta,ac3,eac3,dts")}}}},
      {QStringLiteral("TranscodingProfiles"),
       QJsonArray{QJsonObject{{QStringLiteral("Type"), QStringLiteral("Video")},
                              {QStringLiteral("Container"), QStringLiteral("ts")},
                              {QStringLiteral("Protocol"), QStringLiteral("hls")},
                              {QStringLiteral("Context"), QStringLiteral("Streaming")},
                              {QStringLiteral("VideoCodec"), QStringLiteral("h264")},
                              {QStringLiteral("AudioCodec"), QStringLiteral("aac,ac3,mp3")},
                              {QStringLiteral("MaxAudioChannels"), QStringLiteral("6")},
                              {QStringLiteral("MinSegments"), 1},
                              {QStringLiteral("BreakOnNonKeyFrames"), true}},
                  // Songs over the bitrate limit (a lossless file on a
                  // slow link) come as MP3.
                  QJsonObject{{QStringLiteral("Type"), QStringLiteral("Audio")},
                              {QStringLiteral("Container"), QStringLiteral("mp3")},
                              {QStringLiteral("Protocol"), QStringLiteral("http")},
                              {QStringLiteral("Context"), QStringLiteral("Streaming")},
                              {QStringLiteral("AudioCodec"), QStringLiteral("mp3")},
                              {QStringLiteral("MaxAudioChannels"), QStringLiteral("2")}}}},
      {QStringLiteral("ContainerProfiles"), QJsonArray()},
      {QStringLiteral("CodecProfiles"), codec_profiles},
      {QStringLiteral("SubtitleProfiles"), subtitle_profiles}};
}

QCoro::Task<bool> Playback::negotiate(double start_seconds, quint64 generation) {
  QPointer<Playback> self(this);
  const QString item_id = item_.value(QStringLiteral("id")).toString();
  // Set when renegotiating the same item (a track change during a transcode).
  const StreamResult result = co_await requestStream(item_id, music_, start_seconds, stream_.media_source_id,
                                                     audio_index_, subtitle_index_);
  if (!self || generation != generation_) co_return false;
  if (!result.ok) {
    setError(result.error);
    setState(State::Failed);
    co_return false;
  }
  const Stream& stream = result.stream;
  qCInfo(lcPlayback).noquote() << "playing" << item_.value(QStringLiteral("name")).toString() << "by" << stream.method;
  stream_ = stream;
  play_method_ = stream.method;
  emit streamChanged();
  emit tracksChanged();
  co_return true;
}

QCoro::Task<Playback::StreamResult> Playback::requestStream(QString item_id, bool audio, double start_seconds,
                                                            QString media_source_id, int audio_index,
                                                            int subtitle_index) {
  QPointer<Playback> self(this);
  Session* session = Session::instance();
  ApiClient* api = session->api();
  StreamResult result;
  const QJsonObject profile = deviceProfile();
  QJsonObject body{{QStringLiteral("UserId"), session->userId()},
                   {QStringLiteral("MaxStreamingBitrate"), profile.value(QStringLiteral("MaxStreamingBitrate"))},
                   {QStringLiteral("StartTimeTicks"), Ticks(start_seconds)},
                   {QStringLiteral("DeviceProfile"), profile},
                   {QStringLiteral("EnableDirectPlay"), true},
                   {QStringLiteral("EnableDirectStream"), true},
                   {QStringLiteral("EnableTranscoding"), true},
                   {QStringLiteral("AllowVideoStreamCopy"), true},
                   {QStringLiteral("AllowAudioStreamCopy"), true},
                   {QStringLiteral("AutoOpenLiveStream"), true}};
  if (!media_source_id.isEmpty()) body.insert(QStringLiteral("MediaSourceId"), media_source_id);
  if (audio_index >= 0) body.insert(QStringLiteral("AudioStreamIndex"), audio_index);
  if (subtitle_index >= -1) body.insert(QStringLiteral("SubtitleStreamIndex"), subtitle_index);
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("userId"), session->userId());
  const Reply reply = co_await api->post(QStringLiteral("/Items/%1/PlaybackInfo").arg(item_id), QJsonDocument(body), query);
  if (!self) co_return result;
  const QJsonArray sources = reply.object().value(QStringLiteral("MediaSources")).toArray();
  if (!reply.ok() || sources.isEmpty()) {
    const QString code = Str(reply.object(), "ErrorCode");
    result.error = code.isEmpty() ? tr("The server can't play this (%1).").arg(reply.error) : tr("The server can't play this (%1).").arg(code);
    co_return result;
  }
  const QJsonObject source = sources.first().toObject();
  Stream stream;
  stream.source = source;
  stream.media_source_id = Str(source, "Id");
  stream.play_session_id = Str(reply.object(), "PlaySessionId");
  stream.live_stream_id = Str(source, "LiveStreamId");
  const QString transcoding_url = Str(source, "TranscodingUrl");
  if (stream.live_stream_id.isEmpty() && !transcoding_url.isEmpty()) {
    stream.live_stream_id = QUrlQuery(QUrl(transcoding_url)).queryItemValue(QStringLiteral("LiveStreamId"));
  }
  // Live TV: the tuner's stream as it arrives, rather than the HLS the server
  // offers. HLS comes in ~3 s segments as they're made, and at the live edge
  // mpv ran dry before each one and stalled for 80-250 ms every few seconds;
  // the continuous stream doesn't, and runs closer to live. Only when Ember
  // can decode it (no AC-4 from ATSC 3.0, for one).
  const bool live_direct = !stream.live_stream_id.isEmpty() && CanDirectStreamLive(source, deviceProfile());
  if (live_direct || source.value(QStringLiteral("SupportsDirectPlay")).toBool() || transcoding_url.isEmpty()) {
    QUrlQuery stream_query;
    stream_query.addQueryItem(QStringLiteral("Static"), QStringLiteral("true"));
    stream_query.addQueryItem(QStringLiteral("MediaSourceId"), stream.media_source_id);
    if (!stream.play_session_id.isEmpty()) stream_query.addQueryItem(QStringLiteral("PlaySessionId"), stream.play_session_id);
    if (!stream.live_stream_id.isEmpty()) stream_query.addQueryItem(QStringLiteral("LiveStreamId"), stream.live_stream_id);
    stream_query.addQueryItem(QStringLiteral("DeviceId"), api->deviceId());
    const QString path = audio ? QStringLiteral("/Audio/%1/stream") : QStringLiteral("/Videos/%1/stream");
    stream.url = api->authenticatedUrl(path.arg(item_id), stream_query).toString();
    stream.method = live_direct ? QStringLiteral("DirectStream") : QStringLiteral("DirectPlay");
  } else {
    stream.url = AbsoluteUrl(api, transcoding_url);
    stream.method = source.value(QStringLiteral("SupportsDirectStream")).toBool() &&
                            Str(source, "TranscodingSubProtocol") != QLatin1String("hls")
                        ? QStringLiteral("DirectStream")
                        : QStringLiteral("Transcode");
    if (QUrlQuery(QUrl(stream.url)).hasQueryItem(QStringLiteral("PlaySessionId"))) {
      stream.play_session_id = QUrlQuery(QUrl(stream.url)).queryItemValue(QStringLiteral("PlaySessionId"));
    }
  }
  result.ok = true;
  result.stream = stream;
  co_return result;
}

void Playback::chooseDefaultTracks() {
  EmberSettings* settings = EmberSettings::self();
  const QJsonObject& source = stream_.source;
  const QJsonArray streams = source.value(QStringLiteral("MediaStreams")).toArray();

  if (audio_index_ < 0) {
    audio_index_ = PickAudioStream(streams, settings->audioLanguage(),
                                   source.value(QStringLiteral("DefaultAudioStreamIndex")).toInt(-1));
  }
  if (subtitle_index_ == -2) {
    subtitle_index_ = PickSubtitleStream(streams, settings->subtitleLanguage(), settings->subtitleMode(),
                                         source.value(QStringLiteral("DefaultSubtitleStreamIndex")).toInt(-1));
  }
  emit tracksChanged();
}

void Playback::loadStream(double start_seconds) {
  if (!video_) return;
  disarmGapless();
  file_loaded_ = false;
  mpv_tracks_.clear();
  QStringList command{QStringLiteral("loadfile"), stream_.url, QStringLiteral("replace"), QStringLiteral("-1")};
  QStringList options;
  if (start_seconds > 0) options << QStringLiteral("start=%1").arg(start_seconds, 0, 'f', 3);
  if (live_) {
    // A cache to pause and skip back in (couchbox-iptv's sizes).
    options << QStringLiteral("demuxer-seekable-cache=yes") << QStringLiteral("demuxer-max-bytes=256MiB")
            << QStringLiteral("demuxer-max-back-bytes=128MiB") << QStringLiteral("demuxer-readahead-secs=10");
    // display-resample plays 29.97 fps at 30 on a 60 Hz screen, 0.1% fast,
    // which on a live source catches up with the broadcast and runs dry.
    // display-vdrop keeps frames on the refresh too, but holds the
    // broadcast's pace by showing a frame one refresh longer every ~33 s.
    options << QStringLiteral("video-sync=display-vdrop");
  }
  // A song's embedded cover would otherwise become a video track; the
  // player page shows the server's artwork instead.
  if (music_) options << QStringLiteral("vid=no");
  options << QStringLiteral("force-media-title=%1").arg(QString(title()).remove(QLatin1Char(',')));
  command << options.join(QLatin1Char(','));
  video_->setOption(QStringLiteral("pause"), false);
  video_->command(command);
  session_open_ = true;
}

QJsonObject Playback::streamByIndex(int index) const {
  for (const QJsonValue& value : stream_.source.value(QStringLiteral("MediaStreams")).toArray()) {
    if (value.toObject().value(QStringLiteral("Index")).toInt(-100) == index) return value.toObject();
  }
  return {};
}

int Playback::mpvTrackId(const QString& type, int jellyfin_index) const {
  const QJsonObject stream = streamByIndex(jellyfin_index);
  const bool external = stream.value(QStringLiteral("IsExternal")).toBool() ||
                        Str(stream, "DeliveryMethod") == QLatin1String("External");
  const QString marker = QStringLiteral("/Subtitles/%1/").arg(jellyfin_index);
  for (const QVariant& value : mpv_tracks_) {
    const QVariantMap track = value.toMap();
    if (track.value(QStringLiteral("type")).toString() != type) continue;
    if (track.value(QStringLiteral("external")).toBool()) {
      if (external && track.value(QStringLiteral("external-filename")).toString().contains(marker)) {
        return track.value(QStringLiteral("id")).toInt();
      }
    } else if (!external && stream_.method == QLatin1String("DirectPlay") &&
               track.value(QStringLiteral("ff-index")).toInt() == jellyfin_index) {
      return track.value(QStringLiteral("id")).toInt();
    }
  }
  return -1;
}

void Playback::applyTrackSelection() {
  // A song has one audio track and no subtitles; mpv's choice stands.
  if (!video_ || !file_loaded_ || music_) return;
  ApiClient* api = Session::instance()->api();
  if (stream_.method == QLatin1String("DirectPlay")) {
    const int aid = mpvTrackId(QStringLiteral("audio"), audio_index_);
    video_->setOption(QStringLiteral("aid"), aid > 0 ? QString::number(aid) : QStringLiteral("auto"));
    qCInfo(lcPlayback, "audio stream %d -> mpv aid %d", audio_index_, aid);
  }
  qCInfo(lcPlayback, "subtitle stream %d -> mpv sid %d", subtitle_index_,
         subtitle_index_ >= 0 ? mpvTrackId(QStringLiteral("sub"), subtitle_index_) : -1);
  if (subtitle_index_ < 0) {
    video_->setOption(QStringLiteral("sid"), QStringLiteral("no"));
    return;
  }
  const QJsonObject stream = streamByIndex(subtitle_index_);
  if (Str(stream, "DeliveryMethod") == QLatin1String("Encode")) {
    // Burned into the video by the server.
    video_->setOption(QStringLiteral("sid"), QStringLiteral("no"));
    return;
  }
  const int sid = mpvTrackId(QStringLiteral("sub"), subtitle_index_);
  if (sid > 0) {
    video_->setOption(QStringLiteral("sid"), QString::number(sid));
    return;
  }
  const QString delivery = Str(stream, "DeliveryUrl");
  if (!delivery.isEmpty()) {
    video_->command({QStringLiteral("sub-add"), AbsoluteUrl(api, delivery), QStringLiteral("select"),
                     Str(stream, "DisplayTitle"), Str(stream, "Language")});
  }
}

QVariantList Playback::Tracks(const QString& type, int selected) const {
  QVariantList result;
  for (const QJsonValue& value : stream_.source.value(QStringLiteral("MediaStreams")).toArray()) {
    const QJsonObject s = value.toObject();
    if (Str(s, "Type") != type) continue;
    const int index = s.value(QStringLiteral("Index")).toInt();
    QString label = Str(s, "DisplayTitle");
    if (label.isEmpty()) label = Str(s, "Title");
    if (label.isEmpty()) label = Str(s, "Language");
    if (label.isEmpty()) label = tr("Track %1").arg(index);
    result.append(QVariantMap{{QStringLiteral("index"), index},
                              {QStringLiteral("title"), label},
                              {QStringLiteral("language"), Str(s, "Language")},
                              {QStringLiteral("codec"), Str(s, "Codec")},
                              {QStringLiteral("isDefault"), s.value(QStringLiteral("IsDefault")).toBool()},
                              {QStringLiteral("isForced"), s.value(QStringLiteral("IsForced")).toBool()},
                              {QStringLiteral("isExternal"), s.value(QStringLiteral("IsExternal")).toBool()},
                              {QStringLiteral("selected"), index == selected}});
  }
  return result;
}

void Playback::selectAudio(int index) {
  if (index == audio_index_) return;
  audio_index_ = index;
  emit tracksChanged();
  if (stream_.method == QLatin1String("DirectPlay")) {
    applyTrackSelection();
    if (started_reported_) report(QStringLiteral("Progress"));
    return;
  }
  // The server encodes one audio track; ask again with the new one.
  const quint64 generation = ++generation_;
  const double resume_at = position_;
  [](Playback* self, double at, quint64 gen) -> QCoro::Task<> {
    QPointer<Playback> guard(self);
    if (!co_await self->negotiate(at, gen) || !guard || gen != self->generation_) co_return;
    self->loadStream(at);
  }(this, resume_at, generation);
}

void Playback::selectSubtitle(int index) {
  if (index == subtitle_index_) return;
  const bool was_burned = Str(streamByIndex(subtitle_index_), "DeliveryMethod") == QLatin1String("Encode");
  const QJsonObject next = streamByIndex(index);
  const bool burn = !next.isEmpty() && Str(next, "DeliveryMethod") == QLatin1String("Encode");
  const bool needs_server = stream_.method != QLatin1String("DirectPlay") && (was_burned || burn ||
                            (!next.isEmpty() && Str(next, "DeliveryUrl").isEmpty() && mpvTrackId(QStringLiteral("sub"), index) < 0));
  subtitle_index_ = index;
  emit tracksChanged();
  if (!needs_server) {
    applyTrackSelection();
    if (started_reported_) report(QStringLiteral("Progress"));
    return;
  }
  const quint64 generation = ++generation_;
  const double resume_at = position_;
  [](Playback* self, double at, quint64 gen) -> QCoro::Task<> {
    QPointer<Playback> guard(self);
    if (!co_await self->negotiate(at, gen) || !guard || gen != self->generation_) co_return;
    self->loadStream(at);
  }(this, resume_at, generation);
}

void Playback::togglePause() { setPaused(!paused_); }

void Playback::setPaused(bool paused) {
  if (video_ && state_ == State::Playing) video_->setOption(QStringLiteral("pause"), paused);
}

void Playback::seekRelative(double seconds) {
  if (live_) {
    seekTo(position_ + seconds);
    return;
  }
  if (video_ && state_ == State::Playing) video_->command({QStringLiteral("seek"), QString::number(seconds), QStringLiteral("relative")});
}

void Playback::seekTo(double seconds) {
  if (!video_ || state_ != State::Playing) return;
  if (live_) {
    // Only within the cache, and short of the edge, so the picture never
    // catches up with the stream and stalls.
    seconds = std::clamp(seconds, seekable_start_, std::max(seekable_start_, live_edge_ - kLiveMarginSeconds));
    if (seconds < position_) shifted_ = true;
  }
  video_->command({QStringLiteral("seek"), QString::number(std::max(0.0, seconds), 'f', 3), QStringLiteral("absolute")});
}

void Playback::backToLive() {
  if (!live_) return;
  setPaused(false);
  seekTo(live_edge_);
  shifted_ = false;
  emit cacheChanged();
}

QCoro::Task<> Playback::closeLiveStream(QString live_stream_id) {
  if (live_stream_id.isEmpty()) co_return;
  Session* session = Session::instance();
  if (session == nullptr) co_return;
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("liveStreamId"), live_stream_id);
  const Reply reply = co_await session->api()->post(QStringLiteral("/LiveStreams/Close"), {}, query);
  qCInfo(lcPlayback).noquote() << "closed live stream:" << (reply.ok() ? QStringLiteral("ok") : reply.error);
}

void Playback::setBackground(bool background) {
  if (background == background_) return;
  background_ = background;
  // vid is an option, so it holds for the next episode too; back in front,
  // mpv picks the video track again and catches it up to the sound.
  // A song never shows a picture (see loadStream).
  if (video_ && !music_) video_->setOption(QStringLiteral("vid"), background ? QStringLiteral("no") : QStringLiteral("auto"));
  emit backgroundChanged();
}

void Playback::setAudioDelay(int milliseconds) {
  milliseconds = std::clamp(milliseconds, -5000, 5000);
  if (milliseconds == audio_delay_) return;
  audio_delay_ = milliseconds;
  if (video_) video_->setOption(QStringLiteral("audio-delay"), milliseconds / 1000.0);
  emit audioDelayChanged();
}

void Playback::stop() {
  ++generation_;
  if (video_) video_->command({QStringLiteral("stop")});
  endSession(false);
}

void Playback::endSession(bool completed) {
  progress_timer_.stop();
  if (session_open_) {
    session_open_ = false;
    report(QStringLiteral("Stopped"));
    if (live_ && !started_reported_) closeLiveStream(stream_.live_stream_id);
  }
  setState(completed ? State::Ended : State::Idle);
  emit finished(completed);
}

void Playback::playNext() {
  const int next = nextQueueIndex();
  if (next >= 0) {
    // The queue: songs from the top; videos (Play On) resume as when
    // started on their own.
    playQueueEntry(next, music_);
    return;
  }
  const QString id = next_item_.value(QStringLiteral("id")).toString();
  if (id.isEmpty()) return;
  mark_previous_played_ = true;
  if (shuffling()) {
    if (!shuffle_queue_.isEmpty() && shuffle_queue_.first() == id) shuffle_queue_.removeFirst();
    playTask(id, true, -1, ++generation_);
    return;
  }
  // The next episode becomes the queue.
  setQueue({id}, 0);
  live_retried_ = false;
  playTask(id, next_item_.value(QStringLiteral("played")).toBool(), -1, ++generation_);
}

QJsonObject Playback::progressBody() const {
  // Live: the position is how long the stream has been watched.
  const double position = live_ ? (QDateTime::currentMSecsSinceEpoch() - live_started_ms_) / 1000.0 : position_;
  QJsonObject body{{QStringLiteral("ItemId"), item_.value(QStringLiteral("id")).toString()},
                   {QStringLiteral("MediaSourceId"), stream_.media_source_id},
                   {QStringLiteral("PositionTicks"), Ticks(position)},
                   {QStringLiteral("IsPaused"), paused_},
                   {QStringLiteral("IsMuted"), false},
                   {QStringLiteral("CanSeek"), !live_},
                   {QStringLiteral("PlayMethod"), stream_.method},
                   {QStringLiteral("AudioStreamIndex"), audio_index_},
                   {QStringLiteral("SubtitleStreamIndex"), subtitle_index_},
                   {QStringLiteral("RepeatMode"), repeat_mode_},
                   {QStringLiteral("PlaybackOrder"), queue_shuffled_ ? QStringLiteral("Shuffle") : QStringLiteral("Default")}};
  // The queue, so another client's remote shows it.
  if (queue_ids_.size() > 1) {
    QJsonArray queue;
    for (int i = 0; i < queue_ids_.size(); ++i) {
      queue.append(QJsonObject{{QStringLiteral("Id"), queue_ids_.at(i)},
                               {QStringLiteral("PlaylistItemId"), QStringLiteral("q%1").arg(i)}});
    }
    body.insert(QStringLiteral("NowPlayingQueue"), queue);
    if (queue_index_ >= 0) body.insert(QStringLiteral("PlaylistItemId"), QStringLiteral("q%1").arg(queue_index_));
  }
  if (!stream_.play_session_id.isEmpty()) body.insert(QStringLiteral("PlaySessionId"), stream_.play_session_id);
  if (!stream_.live_stream_id.isEmpty()) body.insert(QStringLiteral("LiveStreamId"), stream_.live_stream_id);
  return body;
}

QCoro::Task<> Playback::report(QString what) {
  Session* session = Session::instance();
  if (session == nullptr || item_.isEmpty()) co_return;
  QString path = QStringLiteral("/Sessions/Playing");
  if (what != QLatin1String("Started")) path += QLatin1Char('/') + what;
  const QJsonObject body = progressBody();
  qCDebug(lcPlayback).noquote() << "report" << what << "at" << position_;
  const Reply reply = co_await session->api()->post(path, QJsonDocument(body));
  if (!reply.ok()) qCInfo(lcPlayback).noquote() << "progress report" << what << "failed:" << reply.error;
}

QCoro::Task<> Playback::loadSegments(QString item_id, quint64 generation) {
  QPointer<Playback> self(this);
  Session* session = Session::instance();
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("includeSegmentTypes"), QStringLiteral("Intro"));
  query.addQueryItem(QStringLiteral("includeSegmentTypes"), QStringLiteral("Outro"));
  const Reply reply = co_await session->api()->get(QStringLiteral("/MediaSegments/%1").arg(item_id), query);
  if (!self || generation != generation_) co_return;
  for (const QJsonValue& value : reply.object().value(QStringLiteral("Items")).toArray()) {
    const QJsonObject segment = value.toObject();
    const double start = Seconds(segment.value(QStringLiteral("StartTicks")).toInteger());
    const double end = Seconds(segment.value(QStringLiteral("EndTicks")).toInteger());
    if (Str(segment, "Type") == QLatin1String("Intro") && intro_start_ < 0) {
      intro_start_ = start;
      intro_end_ = end;
    } else if (Str(segment, "Type") == QLatin1String("Outro") && credits_start_ < 0) {
      credits_start_ = start;
    }
  }
  // Without segments, chapter names are the next best hint.
  static const QRegularExpression intro_name(QStringLiteral("^(intro|opening|opening credits|cold open)$"),
                                             QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression credits_name(QStringLiteral("^(credits|end credits|closing credits|outro|ending)$"),
                                               QRegularExpression::CaseInsensitiveOption);
  for (int i = 0; i < chapters_.size(); ++i) {
    const QVariantMap chapter = chapters_.at(i).toMap();
    const QString name = chapter.value(QStringLiteral("title")).toString().trimmed();
    const double start = chapter.value(QStringLiteral("start")).toDouble();
    if (intro_start_ < 0 && intro_name.match(name).hasMatch() && i + 1 < chapters_.size()) {
      const double end = chapters_.at(i + 1).toMap().value(QStringLiteral("start")).toDouble();
      if (end - start <= 180) {
        intro_start_ = start;
        intro_end_ = end;
      }
    }
    if (credits_start_ < 0 && credits_name.match(name).hasMatch()) credits_start_ = start;
  }
  qCInfo(lcPlayback, "segments: intro %.1f-%.1f, credits from %.1f (%s)", intro_start_, intro_end_, credits_start_,
         reply.ok() ? "server" : "request failed");
  emit segmentsChanged();
}

QCoro::Task<> Playback::loadNextItem(QJsonObject item, quint64 generation) {
  QPointer<Playback> self(this);
  Session* session = Session::instance();
  if (queue_ids_.size() > 1) {
    const int next = nextQueueIndex();
    if (next < 0) co_return;
    const QString id = queue_ids_.at(next);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("userId"), session->userId());
    query.addQueryItem(QStringLiteral("Ids"), id);
    query.addQueryItem(QStringLiteral("Fields"), jellyfin::ListFields());
    const Reply reply = co_await session->api()->get(QStringLiteral("/Items"), query);
    if (!self || generation != generation_ || !reply.ok()) co_return;
    const QJsonArray items = reply.object().value(QStringLiteral("Items")).toArray();
    // The queue may have changed meanwhile.
    if (items.isEmpty() || nextQueueIndex() != next || queue_ids_.at(next) != id) co_return;
    next_item_ = jellyfin::ItemToVariant(items.first().toObject(), session->api());
    emit nextItemChanged();
    armGapless();
    co_return;
  }
  if (shuffling()) {
    // Once every episode has played, shuffle them all again.
    if (shuffle_queue_.isEmpty() && shuffle_aired_.size() > 1) {
      shuffle_queue_ = ShuffleOrder(shuffle_aired_, Str(item, "Id"), *QRandomGenerator::global());
    }
    if (shuffle_queue_.isEmpty()) co_return;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("userId"), session->userId());
    query.addQueryItem(QStringLiteral("Ids"), shuffle_queue_.first());
    query.addQueryItem(QStringLiteral("Fields"), jellyfin::ListFields());
    const Reply reply = co_await session->api()->get(QStringLiteral("/Items"), query);
    if (!self || generation != generation_ || !reply.ok()) co_return;
    const QJsonArray items = reply.object().value(QStringLiteral("Items")).toArray();
    if (items.isEmpty()) co_return;
    next_item_ = jellyfin::ItemToVariant(items.first().toObject(), session->api());
    emit nextItemChanged();
    co_return;
  }
  if (Str(item, "Type") != QLatin1String("Episode") || Str(item, "SeriesId").isEmpty()) co_return;
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("userId"), session->userId());
  query.addQueryItem(QStringLiteral("StartItemId"), Str(item, "Id"));
  query.addQueryItem(QStringLiteral("Limit"), QStringLiteral("2"));
  query.addQueryItem(QStringLiteral("IsMissing"), QStringLiteral("false"));
  query.addQueryItem(QStringLiteral("Fields"), jellyfin::ListFields());
  const Reply reply = co_await session->api()->get(QStringLiteral("/Shows/%1/Episodes").arg(Str(item, "SeriesId")), query);
  if (!self || generation != generation_ || !reply.ok()) co_return;
  const QJsonArray items = reply.object().value(QStringLiteral("Items")).toArray();
  if (items.size() < 2) co_return;
  next_item_ = jellyfin::ItemToVariant(items.at(1).toObject(), session->api());
  emit nextItemChanged();
}

void Playback::onMpvEvent(const QString& name, const QVariantMap& data) {
  if (name == QLatin1String("start-file")) {
    // mpv moved on from a song that had loaded to the one appended after it.
    if (gapless_.armed && file_loaded_ && session_open_) adoptGapless();
  } else if (name == QLatin1String("file-loaded")) {
    file_loaded_ = true;
    applyTrackSelection();
  } else if (name == QLatin1String("playback-restart")) {
    if (state_ == State::Loading) {
      setState(State::Playing);
      if (!video_shown_) {
        video_shown_ = true;
        emit videoShownChanged();
      }
    }
    if (!started_reported_ && session_open_) {
      started_reported_ = true;
      report(QStringLiteral("Started"));
      progress_timer_.start();
      armGapless();
    } else if (started_reported_) {
      report(QStringLiteral("Progress"));
      emit seeked();
    }
  } else if (name == QLatin1String("end-file")) {
    const int reason = data.value(QStringLiteral("reason")).toInt();
    if (reason == MPV_END_FILE_REASON_ERROR && state_ == State::Loading) {
      setError(tr("Playback failed: %1").arg(data.value(QStringLiteral("message")).toString()));
      if (live_) closeLiveStream(stream_.live_stream_id);
      session_open_ = false;
      progress_timer_.stop();
      setState(State::Failed);
    }
  }
}

void Playback::onMpvProperty(const QString& name, const QVariant& value) {
  if (name == QLatin1String("time-pos")) {
    if (!value.isValid()) return;
    position_ = value.toDouble();
    emit positionChanged();
  } else if (name == QLatin1String("duration")) {
    // Unknown for a moment when a song repeats (loop-file); a new item
    // starts from 0 anyway (resetForItem).
    if (!value.isValid()) return;
    duration_ = value.toDouble();
    emit durationChanged();
  } else if (name == QLatin1String("video-params/aspect")) {
    const double aspect = value.isValid() ? value.toDouble() : 0;
    if (qFuzzyCompare(aspect + 1, video_aspect_ + 1)) return;
    video_aspect_ = aspect;
    emit videoAspectChanged();
  } else if (name == QLatin1String("deinterlace-active")) {
    if (value.toBool()) qCInfo(lcPlayback, "deinterlacing");
  } else if (name == QLatin1String("pause")) {
    const bool paused = value.toBool();
    if (paused == paused_) return;
    paused_ = paused;
    if (live_ && paused) shifted_ = true;
    emit pausedChanged();
    if (started_reported_ && session_open_) report(QStringLiteral("Progress"));
  } else if (name == QLatin1String("paused-for-cache")) {
    buffering_ = value.toBool();
    emit bufferingChanged();
  } else if (name == QLatin1String("track-list")) {
    mpv_tracks_ = value.toList();
  } else if (name == QLatin1String("demuxer-cache-state")) {
    if (!live_) return;
    const QVariantMap cache = value.toMap();
    const QVariantList ranges = cache.value(QStringLiteral("seekable-ranges")).toList();
    seekable_start_ = ranges.isEmpty() ? position_ : ranges.first().toMap().value(QStringLiteral("start")).toDouble();
    live_edge_ = cache.value(QStringLiteral("cache-end")).toDouble();
    const double gap = std::max(0.0, live_edge_ - position_);
    // At the edge, the gap is just the read-ahead; remember it, so being
    // behind is measured beyond it.
    if (!shifted_ && !paused_) live_gap_ = gap;
    if (shifted_ && !paused_ && gap - live_gap_ < 1.0) shifted_ = false;
    emit cacheChanged();
  } else if (name == QLatin1String("eof-reached")) {
    // A live stream doesn't end: the tuner or the server dropped it. Tune
    // in again once, then give up.
    if (value.toBool() && live_ && state_ == State::Playing && session_open_) {
      const QString id = item_.value(QStringLiteral("id")).toString();
      if (!live_retried_) {
        live_retried_ = true;
        qCInfo(lcPlayback) << "live stream ended; tuning in again";
        playTask(id, true, -1, ++generation_);
      } else {
        setError(tr("The channel stopped."));
        endSession(false);
        setState(State::Failed);
      }
      return;
    }
    // keep-open holds the last frame instead of ending the file. With a
    // song appended, mpv goes on to it instead.
    if (value.toBool() && state_ == State::Playing && session_open_ && !gapless_.armed) {
      position_ = std::max(position_, duration_);
      endSession(true);
    }
  }
}

}  // namespace ember
