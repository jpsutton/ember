// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QJsonObject>
#include <QTimer>
#include <QUrlQuery>
#include <QtQml/qqmlregistration.h>

#include <QCoroTask>

namespace ember {

// One list of Jellyfin items, fetched a page at a time as the view scrolls.
//
// The query is set through properties; any change reloads the list (once,
// after the current event). `mode` selects the endpoint:
//   "items"     /Items under parentId (folders, libraries, collections, a
//               genre or year when genreId/year is set)
//   "seasons"   /Shows/{seriesId}/Seasons
//   "episodes"  /Shows/{seriesId}/Episodes, of seasonId when set
//   "resume"    /UserItems/Resume (in progress)
//   "nextup"    /Shows/NextUp
//   "genres"    /Genres under parentId
//   "years"     the production years present under parentId
//   "search"    /Items matching searchTerm across the shown libraries
//   "aired"     /Items under parentId, newest first by jellyfin::AiredDate
//               (episodes a streaming service released early sort by the
//               date they were added, not their future air date)
//   "artists"   /Artists/AlbumArtists under parentId; with genreId, the
//               album artists of that genre's albums (not paged)
//   "musicgenres" /MusicGenres under parentId, after an "All genres" row
//               (type AllGenres)
//   "musiclibraries" the home menu's music libraries, in its order
//   "playlist"  /Playlists/{parentId}/Items, in the playlist's order
// In "items", artistId keeps an artist's albums (includeTypes MusicAlbum)
// or songs, and mediaTypes filters by "Audio" or "Video".
class ItemListModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT

  Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY queryChanged)
  Q_PROPERTY(QString parentId READ parentId WRITE setParentId NOTIFY queryChanged)
  Q_PROPERTY(QString seriesId READ seriesId WRITE setSeriesId NOTIFY queryChanged)
  Q_PROPERTY(QString seasonId READ seasonId WRITE setSeasonId NOTIFY queryChanged)
  Q_PROPERTY(QString includeTypes READ includeTypes WRITE setIncludeTypes NOTIFY queryChanged)
  Q_PROPERTY(bool recursive READ recursive WRITE setRecursive NOTIFY queryChanged)
  Q_PROPERTY(QString sortBy READ sortBy WRITE setSortBy NOTIFY queryChanged)
  Q_PROPERTY(bool descending READ descending WRITE setDescending NOTIFY queryChanged)
  Q_PROPERTY(bool hideWatched READ hideWatched WRITE setHideWatched NOTIFY queryChanged)
  Q_PROPERTY(QString genreId READ genreId WRITE setGenreId NOTIFY queryChanged)
  Q_PROPERTY(int year READ year WRITE setYear NOTIFY queryChanged)
  Q_PROPERTY(QString searchTerm READ searchTerm WRITE setSearchTerm NOTIFY queryChanged)
  Q_PROPERTY(QString artistId READ artistId WRITE setArtistId NOTIFY queryChanged)
  Q_PROPERTY(QString mediaTypes READ mediaTypes WRITE setMediaTypes NOTIFY queryChanged)
  // Jellyfin's item filters, such as "IsPlayed" or "IsFavorite".
  Q_PROPERTY(QString filters READ filters WRITE setFilters NOTIFY queryChanged)
  Q_PROPERTY(int count READ count NOTIFY countChanged)
  Q_PROPERTY(int totalCount READ totalCount NOTIFY countChanged)
  // Seasons and episodes before "hide watched" dropped the watched ones.
  Q_PROPERTY(int unfilteredCount READ unfilteredCount NOTIFY countChanged)
  Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
  Q_PROPERTY(QString errorString READ errorString NOTIFY errorStringChanged)
  // Changes whenever any row does, so bindings that call get() re-evaluate.
  Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
  // The server's library changed since the list loaded; reload() when
  // convenient (LibraryPage does when it is shown again).
  Q_PROPERTY(bool stale READ stale NOTIFY staleChanged)

 public:
  explicit ItemListModel(QObject* parent = nullptr);

  enum Role { ItemRole = Qt::UserRole + 1, FirstFieldRole };

  int rowCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role) const override;
  QHash<int, QByteArray> roleNames() const override;
  bool canFetchMore(const QModelIndex& parent) const override;
  void fetchMore(const QModelIndex& parent) override;

  QString mode() const { return mode_; }
  void setMode(const QString& v) { setQueryField(mode_, v); }
  QString parentId() const { return parent_id_; }
  void setParentId(const QString& v) { setQueryField(parent_id_, v); }
  QString seriesId() const { return series_id_; }
  void setSeriesId(const QString& v) { setQueryField(series_id_, v); }
  QString seasonId() const { return season_id_; }
  void setSeasonId(const QString& v) { setQueryField(season_id_, v); }
  QString includeTypes() const { return include_types_; }
  void setIncludeTypes(const QString& v) { setQueryField(include_types_, v); }
  bool recursive() const { return recursive_; }
  void setRecursive(bool v) { setQueryField(recursive_, v); }
  QString sortBy() const { return sort_by_; }
  void setSortBy(const QString& v) { setQueryField(sort_by_, v); }
  bool descending() const { return descending_; }
  void setDescending(bool v) { setQueryField(descending_, v); }
  bool hideWatched() const { return hide_watched_; }
  void setHideWatched(bool v) { setQueryField(hide_watched_, v); }
  QString genreId() const { return genre_id_; }
  void setGenreId(const QString& v) { setQueryField(genre_id_, v); }
  int year() const { return year_; }
  void setYear(int v) { setQueryField(year_, v); }
  QString searchTerm() const { return search_term_; }
  void setSearchTerm(const QString& v) { setQueryField(search_term_, v); }
  QString artistId() const { return artist_id_; }
  void setArtistId(const QString& v) { setQueryField(artist_id_, v); }
  QString mediaTypes() const { return media_types_; }
  void setMediaTypes(const QString& v) { setQueryField(media_types_, v); }
  QString filters() const { return filters_; }
  void setFilters(const QString& v) { setQueryField(filters_, v); }

  int count() const { return int(rows_.size()); }
  int totalCount() const { return total_; }
  int unfilteredCount() const { return unfiltered_count_; }
  bool loading() const { return loading_; }
  QString errorString() const { return error_string_; }
  int revision() const { return revision_; }
  bool stale() const { return stale_; }

  Q_INVOKABLE QVariantMap get(int index) const;
  Q_INVOKABLE int indexOfId(const QString& id) const;
  Q_INVOKABLE void reload();
  // Re-reads one item (after playback changed its watched state).
  Q_INVOKABLE void refreshItem(const QString& id);
  Q_INVOKABLE void setPlayed(const QString& id, bool played);
  // Finds the first row whose sort name starts at or after |letter| ("#" for
  // digits and symbols), loads pages up to it, then emits letterFound.
  Q_INVOKABLE void findLetter(const QString& letter);
  // Loads pages until |id| is a row, then emits idFound with its index (or -1
  // when the list ends, or reaches |maxRows|, without it).
  Q_INVOKABLE void findId(const QString& id, int maxRows = -1);
  // Loads the rest of a paged list, then emits lastRowLoaded: wrapping from
  // the top goes to the real end, not the last row loaded so far.
  Q_INVOKABLE void loadToEnd();
  // The letters present in the list, for the A-Z strip.
  Q_INVOKABLE QStringList letters() const;
  // The request for every row of this list, unpaged, for the music player's
  // queue: {path, query (encoded)}. A list of albums gives their songs, album
  // by album. Empty for lists that are not of items.
  Q_INVOKABLE QVariantMap trackRequest() const;

 signals:
  void queryChanged();
  void countChanged();
  void loadingChanged();
  void errorStringChanged();
  void letterFound(int index);
  void idFound(int index);
  void lastRowLoaded(int index);
  void revisionChanged();
  void staleChanged();
  // The first page has arrived after a reload.
  void loaded();

 private:
  template <typename T>
  void setQueryField(T& field, const T& value) {
    if (field == value) return;
    field = value;
    emit queryChanged();
    scheduleReload();
  }

  void scheduleReload();
  QCoro::Task<> fetchPage(quint64 generation, int start, int limit = 0);
  QCoro::Task<> loadToEndTask(quint64 generation);
  // "artists" in a genre: the album artists of the genre's albums.
  QCoro::Task<> fetchGenreArtists(quint64 generation);
  QCoro::Task<> refreshItemsTask(QStringList ids);
  QCoro::Task<> setPlayedTask(QString id, bool played);
  QCoro::Task<> findLetterTask(QString letter, quint64 generation);
  QCoro::Task<> findIdTask(QString id, int maxRows, quint64 generation);
  bool pagedMode() const;
  // The "items" filters (parent, types, genre, year, artist, played) and
  // the sort order.
  void addFilters(QUrlQuery& query) const;
  void addSort(QUrlQuery& query) const;
  void setLoading(bool loading);
  void setError(const QString& error);
  void appendRows(const QJsonArray& items);
  // "aired": the server sorts by premiere date (then date added), and an
  // item's aired date is never later than either, so a held item is placed
  // once the pages have passed its date. Returns how many rows were added.
  int releaseAired(const QDateTime& cutoff);

  QString mode_ = QStringLiteral("items");
  QString parent_id_;
  QString series_id_;
  QString season_id_;
  QString include_types_;
  bool recursive_ = false;
  QString sort_by_ = QStringLiteral("SortName");
  bool descending_ = false;
  bool hide_watched_ = false;
  QString genre_id_;
  int year_ = 0;
  QString search_term_;
  QString artist_id_;
  QString media_types_;
  QString filters_;

  QList<QVariantMap> rows_;
  // "aired": items fetched but not yet placed, and how many the server sent.
  QList<QJsonObject> aired_pending_;
  int aired_fetched_ = 0;
  int total_ = 0;
  int unfiltered_count_ = 0;
  bool loading_ = false;
  bool exhausted_ = false;
  QString error_string_;
  quint64 generation_ = 0;
  int revision_ = 0;
  bool stale_ = false;
  QTimer reload_timer_;
  // Items whose watched state changed, refreshed together.
  QStringList changed_ids_;
  QTimer changed_timer_;
  QList<QByteArray> field_names_;
};

}  // namespace ember
