// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <algorithm>

#include <QCoroTask>

#include "MpvVideo.h"

namespace ember {

// Plays Jellyfin items through an MpvVideo: negotiates direct play or a
// server transcode (POST /Items/{id}/PlaybackInfo), picks audio and subtitle
// tracks, reports progress to the server, and finds the next episode.
//
// It also keeps a play queue: a "Play On" list from another client, or the
// songs of an album, artist, playlist or list. Songs play gaplessly: once a
// song has started, the next one is negotiated and appended to mpv's
// playlist, and when mpv moves on to it the queue follows.
//
// Behaviour follows Plezy's Jellyfin backend (GPL-3.0): playback.dart,
// playback_progress_tracker.dart, track_selection_service.dart.
class Playback : public QObject {
  Q_OBJECT
  QML_ELEMENT

  Q_PROPERTY(MpvVideo* video READ video WRITE setVideo NOTIFY videoChanged)
  Q_PROPERTY(State state READ state NOTIFY stateChanged)
  Q_PROPERTY(QVariantMap item READ item NOTIFY itemChanged)
  Q_PROPERTY(QString title READ title NOTIFY itemChanged)
  Q_PROPERTY(QString subtitle READ subtitle NOTIFY itemChanged)
  Q_PROPERTY(double position READ position NOTIFY positionChanged)
  Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
  // Width over height of the picture as shown (0 until known).
  Q_PROPERTY(double videoAspect READ videoAspect NOTIFY videoAspectChanged)
  Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
  Q_PROPERTY(bool buffering READ buffering NOTIFY bufferingChanged)
  // True once the first frame is up; until then QML keeps the screen black.
  Q_PROPERTY(bool videoShown READ videoShown NOTIFY videoShownChanged)
  Q_PROPERTY(QString errorString READ errorString NOTIFY errorStringChanged)
  Q_PROPERTY(QString playMethod READ playMethod NOTIFY streamChanged)
  Q_PROPERTY(QVariantList chapters READ chapters NOTIFY itemChanged)
  // {index, title, language, codec, channels, isDefault, isForced, isExternal, selected}
  Q_PROPERTY(QVariantList audioTracks READ audioTracks NOTIFY tracksChanged)
  Q_PROPERTY(QVariantList subtitleTracks READ subtitleTracks NOTIFY tracksChanged)
  Q_PROPERTY(int audioIndex READ audioIndex NOTIFY tracksChanged)
  Q_PROPERTY(int subtitleIndex READ subtitleIndex NOTIFY tracksChanged)
  // Intro and credits ranges in seconds (-1 when unknown).
  Q_PROPERTY(double introStart READ introStart NOTIFY segmentsChanged)
  Q_PROPERTY(double introEnd READ introEnd NOTIFY segmentsChanged)
  Q_PROPERTY(double creditsStart READ creditsStart NOTIFY segmentsChanged)
  // The episode after this one, or empty.
  Q_PROPERTY(QVariantMap nextItem READ nextItem NOTIFY nextItemChanged)
  // Playing a show or season in random order (shuffle()); nextItem is then
  // a random episode rather than the following one.
  Q_PROPERTY(bool shuffling READ shuffling NOTIFY shufflingChanged)
  // A Live TV channel: no resume, no end; the cache keeps the last minutes,
  // so pausing and skipping back work within it (timeshift).
  Q_PROPERTY(bool live READ live NOTIFY itemChanged)
  // Another page covers the player (Home while playing): the sound plays on
  // but the picture isn't decoded.
  Q_PROPERTY(bool background READ background WRITE setBackground NOTIFY backgroundChanged)
  // Shifts the sound against the picture, in milliseconds (mpv's
  // audio-delay): positive plays it later. Kept for the next item, so it
  // holds across channel changes and episodes.
  Q_PROPERTY(int audioDelay READ audioDelay WRITE setAudioDelay NOTIFY audioDelayChanged)
  // The cache in a live stream: the earliest position to skip back to, the
  // live edge, and how far behind it the picture is (0 while at the edge).
  Q_PROPERTY(double seekableStart READ seekableStart NOTIFY cacheChanged)
  Q_PROPERTY(double liveEdge READ liveEdge NOTIFY cacheChanged)
  Q_PROPERTY(double behindLive READ behindLive NOTIFY cacheChanged)
  // {url (with %1 for the tile index), width, height, tileWidth, tileHeight,
  //  count, interval (seconds)}, or empty.
  // The item is a song (or other audio): no picture, no subtitles.
  Q_PROPERTY(bool music READ music NOTIFY itemChanged)
  // The play queue: one map per entry (an item map once its details have
  // arrived, else just {id}), the entry playing, and how many there are.
  Q_PROPERTY(QVariantList queue READ queue NOTIFY queueChanged)
  Q_PROPERTY(int queueIndex READ queueIndex NOTIFY queueChanged)
  Q_PROPERTY(int queueLength READ queueLength NOTIFY queueChanged)
  // Jellyfin's names: RepeatNone, RepeatAll (the queue), RepeatOne (the item).
  Q_PROPERTY(QString repeatMode READ repeatMode WRITE setRepeatMode NOTIFY repeatModeChanged)
  // The queue after the playing entry is in random order.
  Q_PROPERTY(bool queueShuffled READ queueShuffled WRITE setQueueShuffled NOTIFY queueChanged)

 public:
  enum class State { Idle, Loading, Playing, Ended, Failed };
  Q_ENUM(State)

  explicit Playback(QObject* parent = nullptr);
  ~Playback() override;

  MpvVideo* video() const { return video_; }
  void setVideo(MpvVideo* video);
  bool background() const { return background_; }
  void setBackground(bool background);
  int audioDelay() const { return audio_delay_; }
  void setAudioDelay(int milliseconds);
  State state() const { return state_; }
  QVariantMap item() const { return item_; }
  QString title() const;
  QString subtitle() const;
  double position() const { return position_; }
  double duration() const { return duration_; }
  double videoAspect() const { return video_aspect_; }
  bool paused() const { return paused_; }
  bool buffering() const { return buffering_; }
  bool videoShown() const { return video_shown_; }
  QString errorString() const { return error_string_; }
  QString playMethod() const { return play_method_; }
  QVariantList chapters() const { return chapters_; }
  QVariantList audioTracks() const { return Tracks(QStringLiteral("Audio"), audio_index_); }
  QVariantList subtitleTracks() const { return Tracks(QStringLiteral("Subtitle"), subtitle_index_); }
  int audioIndex() const { return audio_index_; }
  int subtitleIndex() const { return subtitle_index_; }
  double introStart() const { return intro_start_; }
  double introEnd() const { return intro_end_; }
  double creditsStart() const { return credits_start_; }
  QVariantMap nextItem() const { return next_item_; }
  bool shuffling() const { return !shuffle_aired_.isEmpty(); }
  bool live() const { return live_; }
  double seekableStart() const { return seekable_start_; }
  double liveEdge() const { return live_edge_; }
  double behindLive() const { return shifted_ ? std::max(0.0, live_edge_ - position_ - live_gap_) : 0; }
  bool music() const { return music_; }
  QVariantList queue() const;
  int queueIndex() const { return queue_index_; }
  int queueLength() const { return int(queue_ids_.size()); }
  QString repeatMode() const { return repeat_mode_; }
  void setRepeatMode(const QString& mode);
  bool queueShuffled() const { return queue_shuffled_; }
  void setQueueShuffled(bool shuffled);

  // Starts |item_id|, resuming from the saved position unless |from_start|.
  Q_INVOKABLE void play(const QString& item_id, bool from_start = false);
  // Starts |item_id| at |seconds| (a remote "Play On" request).
  Q_INVOKABLE void playAt(const QString& item_id, double seconds);
  // Plays the episodes of |series_id| in random order, or only those of
  // |season_id| when it is set (the show's specials are left out). Each
  // episode starts from the beginning, and once all have played the order
  // is shuffled again, so with auto-play on it carries on until stopped.
  Q_INVOKABLE void shuffle(const QString& series_id, const QString& season_id = QString());
  // Stops and reports the position; emits finished().
  Q_INVOKABLE void stop();
  Q_INVOKABLE void togglePause();
  Q_INVOKABLE void setPaused(bool paused);
  Q_INVOKABLE void seekRelative(double seconds);
  Q_INVOKABLE void seekTo(double seconds);
  Q_INVOKABLE void selectAudio(int index);
  // -1 turns subtitles off.
  Q_INVOKABLE void selectSubtitle(int index);
  Q_INVOKABLE void playNext();
  // Back to the start of the item, or (near its start) the previous entry
  // in the queue.
  Q_INVOKABLE void playPrevious();
  // Jumps to an entry of the queue.
  Q_INVOKABLE void playQueueIndex(int index);
  // Replaces the queue with |ids| and plays the one at |start_index|, from
  // |start_seconds| (< 0: resume a video, start a song from the top).
  Q_INVOKABLE void playIds(const QStringList& ids, int start_index = 0, double start_seconds = -1);
  // Replaces the queue with the items of a request ({path, query} as from
  // ItemListModel::trackRequest), starting with |start_id| (the first when
  // empty), in random order when |shuffle|.
  Q_INVOKABLE void playRequest(const QVariantMap& request, const QString& start_id = QString(), bool shuffle = false);
  // The songs of a song, album, artist, playlist, music genre or music
  // library (also a genre list's "All genres" row, by its libraryId).
  Q_INVOKABLE void playMusic(const QVariantMap& item, bool shuffle = false);
  // Adds to the queue: after the playing entry when |next|, else at the end.
  Q_INVOKABLE void enqueueIds(const QStringList& ids, bool next);
  Q_INVOKABLE void enqueueMusic(const QVariantMap& item, bool next);
  // The request for the songs of a music item ({path, query}), as
  // playRequest takes it; empty for other items.
  static QVariantMap MusicRequest(const QVariantMap& item, const QString& user_id);
  // Live: back to just short of the live edge.
  Q_INVOKABLE void backToLive();

 signals:
  void videoChanged();
  void stateChanged();
  void itemChanged();
  void positionChanged();
  void durationChanged();
  void videoAspectChanged();
  void pausedChanged();
  void bufferingChanged();
  void videoShownChanged();
  void errorStringChanged();
  void streamChanged();
  void tracksChanged();
  void segmentsChanged();
  void nextItemChanged();
  void shufflingChanged();
  void cacheChanged();
  void backgroundChanged();
  void audioDelayChanged();
  void queueChanged();
  void repeatModeChanged();
  // Playback ended by the user or at the end of the file, and the server
  // has been told. |completed| is true at the natural end.
  void finished(bool completed);
  // A seek jumped the position (for MPRIS).
  void seeked();

 private:
  struct Stream {
    QString url;
    QString method;  // DirectPlay, DirectStream, Transcode
    QString media_source_id;
    QString play_session_id;
    QString live_stream_id;  // a tuner the server opened for this playback
    QJsonObject source;
  };
  struct StreamResult {
    bool ok = false;
    Stream stream;
    QString error;
  };
  // The next song, appended to mpv's playlist ahead of time.
  struct Gapless {
    bool armed = false;
    QJsonObject item;
    Stream stream;
    int queue_index = -1;
  };

  // |start_seconds| < 0 resumes from the saved position (or 0 with |from_start|).
  QCoro::Task<> playTask(QString item_id, bool from_start, double start_seconds, quint64 generation);
  QCoro::Task<bool> negotiate(double start_seconds, quint64 generation);
  QCoro::Task<StreamResult> requestStream(QString item_id, bool audio, double start_seconds, QString media_source_id,
                                          int audio_index, int subtitle_index);
  // The queue entry after the playing one (-1 at the end, unless repeating).
  int nextQueueIndex() const;
  void setQueue(const QStringList& ids, int index);
  void playQueueEntry(int index, bool from_start, double start_seconds = -1);
  QCoro::Task<> playRequestTask(QVariantMap request, QString start_id, bool shuffle, quint64 queue_generation);
  QCoro::Task<> enqueueRequestTask(QVariantMap request, bool next, quint64 queue_generation);
  QCoro::Task<> loadQueueInfo(quint64 queue_generation);
  // Gapless: append the next song once both it and the playing one are known.
  void armGapless();
  QCoro::Task<> armGaplessTask(int queue_index, quint64 serial);
  // Drops an appended song (the queue changed under it).
  void disarmGapless();
  // mpv moved on to the appended song.
  void adoptGapless();
  // Resets what belongs to one item, before the next starts.
  void resetForItem();
  QCoro::Task<> loadSegments(QString item_id, quint64 generation);
  QCoro::Task<> loadNextItem(QJsonObject item, quint64 generation);
  QCoro::Task<> shuffleTask(QString series_id, QString season_id, quint64 generation);
  void stopShuffle();
  QCoro::Task<> report(QString what);
  QJsonObject deviceProfile() const;
  QJsonObject progressBody() const;
  void loadStream(double start_seconds);
  void applyAudioSettings();
  void chooseDefaultTracks();
  void applyTrackSelection();
  void onMpvEvent(const QString& name, const QVariantMap& data);
  void onMpvProperty(const QString& name, const QVariant& value);
  void setState(State state);
  void setError(const QString& error);
  void endSession(bool completed);
  // Frees the tuner of a live stream that was opened but never reported as
  // playing (a Stopped report closes the others).
  QCoro::Task<> closeLiveStream(QString live_stream_id);
  QVariantList Tracks(const QString& type, int selected) const;
  QJsonObject streamByIndex(int index) const;
  int mpvTrackId(const QString& type, int jellyfin_index) const;

  QPointer<MpvVideo> video_;
  bool background_ = false;
  int audio_delay_ = 0;
  State state_ = State::Idle;
  QVariantMap item_;
  QJsonObject item_json_;
  Stream stream_;
  double position_ = 0;
  double duration_ = 0;
  double video_aspect_ = 0;
  double start_seconds_ = 0;
  bool paused_ = false;
  bool buffering_ = false;
  bool video_shown_ = false;
  QString error_string_;
  QString play_method_;
  QVariantList chapters_;
  int audio_index_ = -1;
  int subtitle_index_ = -1;
  double intro_start_ = -1;
  double intro_end_ = -1;
  double credits_start_ = -1;
  QVariantMap next_item_;
  bool live_ = false;
  // Live: when this stream started (reports give the wall-clock position),
  // whether it has been retuned after ending, the cache's bounds, and the
  // usual gap between the picture and the edge while not shifted.
  qint64 live_started_ms_ = 0;
  bool live_retried_ = false;
  double seekable_start_ = 0;
  double live_edge_ = 0;
  double live_gap_ = 0;
  bool shifted_ = false;
  // Shuffle: the episodes in airing order, and those still to play.
  QStringList shuffle_aired_;
  QStringList shuffle_queue_;
  QVariantList mpv_tracks_;
  bool started_reported_ = false;
  bool session_open_ = false;
  bool file_loaded_ = false;
  // The next play() comes from Up Next: mark the current item watched.
  bool mark_previous_played_ = false;
  quint64 generation_ = 0;
  QTimer progress_timer_;
  bool music_ = false;
  QStringList queue_ids_;
  // The order before shuffling, to go back to.
  QStringList queue_unshuffled_;
  int queue_index_ = -1;
  bool queue_shuffled_ = false;
  QString repeat_mode_ = QStringLiteral("RepeatNone");
  // Item maps of queue entries, by id, as they arrive.
  QHash<QString, QVariantMap> queue_info_;
  quint64 queue_generation_ = 0;
  Gapless gapless_;
  // Bumped whenever an appended song is dropped, so an append in flight
  // can tell it is no longer wanted.
  quint64 gapless_serial_ = 0;
};

}  // namespace ember
