// SPDX-License-Identifier: GPL-3.0-only

#include "ItemListModel.h"

#include <QJsonArray>
#include <QLoggingCategory>
#include <QPointer>
#include <QUrlQuery>

#include <QCoroTimer>

#include <algorithm>

#include "../jellyfin/ApiClient.h"
#include "../jellyfin/Items.h"
#include "../jellyfin/Session.h"

namespace ember {
namespace {

constexpr int kPageSize = 100;

using jellyfin::ApiClient;
using jellyfin::Reply;
using jellyfin::Session;

// Keys every row map has, exposed as roles of the same name.
const QList<QByteArray>& FieldNames() {
  static const QList<QByteArray> names = {
      "id",          "name",          "type",          "isFolder",       "playable",       "collectionType",
      "sortName",    "originalTitle", "overview",      "tagline",        "year",           "premiereDate",
      "dateCreated", "airedDate",     "officialRating", "communityRating", "criticRating", "runtimeTicks",   "runtimeText",
      "genres",      "studios",       "seriesId",      "seriesName",     "seasonId",       "seasonName",
      "indexNumber", "parentIndexNumber", "episodeLabel", "childCount",  "recursiveCount", "played",
      "playedPercentage", "playbackPositionTicks", "resumeText", "unplayedCount", "isFavorite", "status",
      "poster",      "backdrop",      "logo",          "thumb",          "infoBadges",     "mediaBadges",
      "mediaType",   "album",         "albumId",       "albumArtist",    "artists",        "artistId"};
  return names;
}

QString LetterOf(const QString& sort_name) {
  if (sort_name.isEmpty()) return QStringLiteral("#");
  const QChar first = sort_name.at(0).toUpper();
  return first.isLetter() && first.unicode() < 128 ? QString(first) : QStringLiteral("#");
}

}  // namespace

ItemListModel::ItemListModel(QObject* parent) : QAbstractListModel(parent) {
  reload_timer_.setSingleShot(true);
  reload_timer_.setInterval(0);
  connect(&reload_timer_, &QTimer::timeout, this, &ItemListModel::reload);
  auto bump = [this]() {
    ++revision_;
    emit revisionChanged();
  };
  connect(this, &QAbstractItemModel::dataChanged, this, bump);
  connect(this, &QAbstractItemModel::modelReset, this, bump);
  connect(this, &QAbstractItemModel::rowsInserted, this, bump);

  // Changes pushed by the server: watched state per item (refreshed in one
  // request per burst), and the library as a whole (the list goes stale).
  changed_timer_.setSingleShot(true);
  changed_timer_.setInterval(300);
  connect(&changed_timer_, &QTimer::timeout, this, [this]() {
    QStringList ids;
    ids.swap(changed_ids_);
    if (!ids.isEmpty()) refreshItemsTask(ids);
  });
  if (Session* session = Session::instance()) {
    connect(session, &Session::userDataChanged, this, [this](const QString& id) {
      if (indexOfId(id) < 0 || changed_ids_.contains(id)) return;
      changed_ids_.append(id);
      changed_timer_.start();
    });
    connect(session, &Session::libraryChanged, this, [this]() {
      if (stale_ || rows_.isEmpty()) return;
      stale_ = true;
      emit staleChanged();
    });
  }
}

int ItemListModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(rows_.size()); }

QVariant ItemListModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() >= rows_.size()) return {};
  const QVariantMap& row = rows_.at(index.row());
  if (role == ItemRole) return row;
  if (role == Qt::DisplayRole) return row.value(QStringLiteral("name"));
  const int field = role - FirstFieldRole;
  if (field < 0 || field >= FieldNames().size()) return {};
  return row.value(QString::fromLatin1(FieldNames().at(field)));
}

QHash<int, QByteArray> ItemListModel::roleNames() const {
  QHash<int, QByteArray> roles{{ItemRole, "item"}, {Qt::DisplayRole, "display"}};
  for (int i = 0; i < FieldNames().size(); ++i) roles.insert(FirstFieldRole + i, FieldNames().at(i));
  return roles;
}

bool ItemListModel::pagedMode() const {
  return mode_ == QLatin1String("items") || mode_ == QLatin1String("resume") || mode_ == QLatin1String("nextup") ||
         mode_ == QLatin1String("search") || mode_ == QLatin1String("aired") ||
         (mode_ == QLatin1String("artists") && genre_id_.isEmpty()) || mode_ == QLatin1String("playlist");
}

bool ItemListModel::canFetchMore(const QModelIndex& parent) const {
  return !parent.isValid() && pagedMode() && !loading_ && !exhausted_ && rows_.size() < total_;
}

void ItemListModel::fetchMore(const QModelIndex& parent) {
  if (!canFetchMore(parent)) return;
  fetchPage(generation_, mode_ == QLatin1String("aired") ? aired_fetched_ : int(rows_.size()));
}

void ItemListModel::scheduleReload() { reload_timer_.start(); }

void ItemListModel::reload() {
  reload_timer_.stop();
  ++generation_;
  beginResetModel();
  rows_.clear();
  aired_pending_.clear();
  aired_fetched_ = 0;
  total_ = 0;
  unfiltered_count_ = 0;
  exhausted_ = false;
  endResetModel();
  if (stale_) {
    stale_ = false;
    emit staleChanged();
  }
  emit countChanged();
  setError(QString());
  setLoading(false);
  if (Session::instance() == nullptr || Session::instance()->state() != Session::State::SignedIn) return;
  if (mode_ == QLatin1String("search") && search_term_.isEmpty()) return;
  fetchPage(generation_, 0);
}

void ItemListModel::setLoading(bool loading) {
  if (loading == loading_) return;
  loading_ = loading;
  emit loadingChanged();
}

void ItemListModel::setError(const QString& error) {
  if (error == error_string_) return;
  error_string_ = error;
  emit errorStringChanged();
}

void ItemListModel::appendRows(const QJsonArray& items) {
  if (items.isEmpty()) return;
  ApiClient* api = Session::instance()->api();
  beginInsertRows({}, int(rows_.size()), int(rows_.size() + items.size() - 1));
  for (const QJsonValue& value : items) rows_.append(jellyfin::ItemToVariant(value.toObject(), api));
  endInsertRows();
  emit countChanged();
}

void ItemListModel::addFilters(QUrlQuery& query) const {
  if (!parent_id_.isEmpty()) query.addQueryItem(QStringLiteral("ParentId"), parent_id_);
  if (!include_types_.isEmpty()) query.addQueryItem(QStringLiteral("IncludeItemTypes"), include_types_);
  if (!media_types_.isEmpty()) query.addQueryItem(QStringLiteral("MediaTypes"), media_types_);
  const bool recursive = recursive_ || mode_ == QLatin1String("search") || !genre_id_.isEmpty() || year_ > 0 ||
                         !artist_id_.isEmpty();
  if (recursive) query.addQueryItem(QStringLiteral("Recursive"), QStringLiteral("true"));
  if (!genre_id_.isEmpty()) query.addQueryItem(QStringLiteral("GenreIds"), genre_id_);
  if (year_ > 0) query.addQueryItem(QStringLiteral("Years"), QString::number(year_));
  if (!artist_id_.isEmpty()) {
    // An artist's albums are those credited to them as album artist; their
    // songs include the ones they appear on.
    query.addQueryItem(include_types_ == QLatin1String("MusicAlbum") ? QStringLiteral("AlbumArtistIds")
                                                                     : QStringLiteral("ArtistIds"),
                       artist_id_);
  }
  QStringList filters;
  if (hide_watched_) filters.append(QStringLiteral("IsUnplayed"));
  if (!filters_.isEmpty()) filters.append(filters_);
  if (!filters.isEmpty()) query.addQueryItem(QStringLiteral("Filters"), filters.join(QLatin1Char(',')));
}

void ItemListModel::addSort(QUrlQuery& query) const {
  if (sort_by_.isEmpty()) return;
  // Ties broken by name, so equal dates or ratings keep a stable order.
  QString sort = sort_by_;
  if (!sort.contains(QLatin1Char(',')) && sort != QLatin1String("SortName") && sort != QLatin1String("Random")) {
    sort += QStringLiteral(",SortName");
  }
  query.addQueryItem(QStringLiteral("SortBy"), sort);
  query.addQueryItem(QStringLiteral("SortOrder"), descending_ ? QStringLiteral("Descending") : QStringLiteral("Ascending"));
}

QVariantMap ItemListModel::trackRequest() const {
  // The songs of this list, in its order: a list of songs as it is, and a
  // list of albums (an artist's, a genre's) as their songs.
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("userId"), Session::instance()->userId());
  QString path;
  if (mode_ == QLatin1String("playlist")) {
    path = QStringLiteral("/Playlists/%1/Items").arg(parent_id_);
  } else if (mode_ == QLatin1String("items") && include_types_ == QLatin1String("MusicAlbum")) {
    // The albums' songs, in album order.
    path = QStringLiteral("/Items");
    if (!parent_id_.isEmpty()) query.addQueryItem(QStringLiteral("ParentId"), parent_id_);
    query.addQueryItem(QStringLiteral("IncludeItemTypes"), QStringLiteral("Audio"));
    query.addQueryItem(QStringLiteral("Recursive"), QStringLiteral("true"));
    if (!genre_id_.isEmpty()) query.addQueryItem(QStringLiteral("GenreIds"), genre_id_);
    if (year_ > 0) query.addQueryItem(QStringLiteral("Years"), QString::number(year_));
    if (!artist_id_.isEmpty()) query.addQueryItem(QStringLiteral("AlbumArtistIds"), artist_id_);
    const QString album_order = QStringLiteral("Album,ParentIndexNumber,IndexNumber,SortName");
    query.addQueryItem(QStringLiteral("SortBy"), artist_id_.isEmpty() ? QStringLiteral("AlbumArtist,") + album_order
                                                                      : QStringLiteral("ProductionYear,") + album_order);
  } else if (mode_ == QLatin1String("items") || mode_ == QLatin1String("search")) {
    path = QStringLiteral("/Items");
    addFilters(query);
    if (mode_ == QLatin1String("search")) query.addQueryItem(QStringLiteral("SearchTerm"), search_term_);
    else addSort(query);
  } else {
    return {};
  }
  return {{QStringLiteral("path"), path}, {QStringLiteral("query"), query.toString(QUrl::FullyEncoded)}};
}

QCoro::Task<> ItemListModel::fetchGenreArtists(quint64 generation) {
  // Jellyfin filters artists by their own genres, which artists read from
  // tags seldom have; go by the genre's albums and their album artists.
  QPointer<ItemListModel> self(this);
  Session* session = Session::instance();
  ApiClient* api = session->api();
  setLoading(true);
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("userId"), session->userId());
  if (!parent_id_.isEmpty()) query.addQueryItem(QStringLiteral("ParentId"), parent_id_);
  query.addQueryItem(QStringLiteral("IncludeItemTypes"), QStringLiteral("MusicAlbum"));
  query.addQueryItem(QStringLiteral("Recursive"), QStringLiteral("true"));
  query.addQueryItem(QStringLiteral("GenreIds"), genre_id_);
  query.addQueryItem(QStringLiteral("EnableImages"), QStringLiteral("false"));
  query.addQueryItem(QStringLiteral("EnableUserData"), QStringLiteral("false"));
  const Reply albums = co_await api->get(QStringLiteral("/Items"), query);
  if (!self || generation != generation_) co_return;
  if (!albums.ok()) {
    setLoading(false);
    setError(tr("Could not load the list (%1).").arg(albums.error));
    exhausted_ = true;
    co_return;
  }
  QStringList ids;
  for (const QJsonValue& value : albums.object().value(QStringLiteral("Items")).toArray()) {
    for (const QJsonValue& artist : value.toObject().value(QStringLiteral("AlbumArtists")).toArray()) {
      const QString id = artist.toObject().value(QStringLiteral("Id")).toString();
      if (!id.isEmpty() && !ids.contains(id)) ids.append(id);
    }
  }
  // A hundred ids to a request keeps the URL short.
  QList<QJsonObject> artists;
  for (qsizetype from = 0; from < ids.size(); from += 100) {
    QUrlQuery artist_query;
    artist_query.addQueryItem(QStringLiteral("userId"), session->userId());
    artist_query.addQueryItem(QStringLiteral("Ids"), ids.mid(from, 100).join(QLatin1Char(',')));
    artist_query.addQueryItem(QStringLiteral("Fields"), jellyfin::ListFields());
    artist_query.addQueryItem(QStringLiteral("EnableImageTypes"), QStringLiteral("Primary,Backdrop,Logo,Thumb"));
    artist_query.addQueryItem(QStringLiteral("ImageTypeLimit"), QStringLiteral("1"));
    const Reply reply = co_await api->get(QStringLiteral("/Items"), artist_query);
    if (!self || generation != generation_) co_return;
    if (!reply.ok()) {
      setLoading(false);
      setError(tr("Could not load the list (%1).").arg(reply.error));
      exhausted_ = true;
      co_return;
    }
    for (const QJsonValue& value : reply.object().value(QStringLiteral("Items")).toArray()) artists.append(value.toObject());
  }
  std::sort(artists.begin(), artists.end(), [](const QJsonObject& a, const QJsonObject& b) {
    const auto key = [](const QJsonObject& o) {
      const QString sort = o.value(QStringLiteral("SortName")).toString();
      return (sort.isEmpty() ? o.value(QStringLiteral("Name")).toString() : sort).toLower();
    };
    return key(a) < key(b);
  });
  if (descending_) std::reverse(artists.begin(), artists.end());
  QJsonArray rows;
  for (const QJsonObject& artist : artists) rows.append(artist);
  setLoading(false);
  total_ = unfiltered_count_ = int(rows.size());
  exhausted_ = true;
  appendRows(rows);
  emit countChanged();
  emit loaded();
}

QCoro::Task<> ItemListModel::fetchPage(quint64 generation, int start, int limit) {
  QPointer<ItemListModel> self(this);
  Session* session = Session::instance();
  ApiClient* api = session->api();
  const QString user_id = session->userId();
  if (mode_ == QLatin1String("artists") && !genre_id_.isEmpty()) {
    co_await fetchGenreArtists(generation);
    co_return;
  }
  setLoading(true);

  QUrlQuery query;
  query.addQueryItem(QStringLiteral("userId"), user_id);
  query.addQueryItem(QStringLiteral("Fields"), jellyfin::ListFields());
  query.addQueryItem(QStringLiteral("EnableImageTypes"), QStringLiteral("Primary,Backdrop,Logo,Thumb"));
  query.addQueryItem(QStringLiteral("ImageTypeLimit"), QStringLiteral("1"));
  QString path;
  const bool paged = pagedMode();
  if (paged) {
    query.addQueryItem(QStringLiteral("StartIndex"), QString::number(start));
    query.addQueryItem(QStringLiteral("Limit"), QString::number(limit > 0 ? limit : kPageSize));
    query.addQueryItem(QStringLiteral("EnableTotalRecordCount"), QStringLiteral("true"));
  }

  if (mode_ == QLatin1String("items") || mode_ == QLatin1String("search")) {
    path = QStringLiteral("/Items");
    addFilters(query);
    if (mode_ == QLatin1String("search")) query.addQueryItem(QStringLiteral("SearchTerm"), search_term_);
    if (mode_ != QLatin1String("search")) addSort(query);
  } else if (mode_ == QLatin1String("artists")) {
    // Album artists, as the Jellyfin apps list them.
    path = QStringLiteral("/Artists/AlbumArtists");
    if (!parent_id_.isEmpty()) query.addQueryItem(QStringLiteral("ParentId"), parent_id_);
    addSort(query);
  } else if (mode_ == QLatin1String("playlist")) {
    // A playlist in its own order.
    path = QStringLiteral("/Playlists/%1/Items").arg(parent_id_);
  } else if (mode_ == QLatin1String("musiclibraries")) {
    path = QStringLiteral("/UserViews");
  } else if (mode_ == QLatin1String("musicgenres")) {
    path = QStringLiteral("/MusicGenres");
    if (!parent_id_.isEmpty()) query.addQueryItem(QStringLiteral("ParentId"), parent_id_);
    query.addQueryItem(QStringLiteral("SortBy"), QStringLiteral("SortName"));
  } else if (mode_ == QLatin1String("aired")) {
    path = QStringLiteral("/Items");
    if (!parent_id_.isEmpty()) query.addQueryItem(QStringLiteral("ParentId"), parent_id_);
    if (!include_types_.isEmpty()) query.addQueryItem(QStringLiteral("IncludeItemTypes"), include_types_);
    query.addQueryItem(QStringLiteral("Recursive"), QStringLiteral("true"));
    query.addQueryItem(QStringLiteral("IsMissing"), QStringLiteral("false"));
    if (hide_watched_) query.addQueryItem(QStringLiteral("Filters"), QStringLiteral("IsUnplayed"));
    query.addQueryItem(QStringLiteral("SortBy"), QStringLiteral("PremiereDate,DateCreated,SortName"));
    query.addQueryItem(QStringLiteral("SortOrder"), QStringLiteral("Descending"));
  } else if (mode_ == QLatin1String("seasons")) {
    path = QStringLiteral("/Shows/%1/Seasons").arg(series_id_);
  } else if (mode_ == QLatin1String("episodes")) {
    path = QStringLiteral("/Shows/%1/Episodes").arg(series_id_);
    if (!season_id_.isEmpty()) query.addQueryItem(QStringLiteral("SeasonId"), season_id_);
    query.addQueryItem(QStringLiteral("IsMissing"), QStringLiteral("false"));
  } else if (mode_ == QLatin1String("resume")) {
    path = QStringLiteral("/UserItems/Resume");
    query.addQueryItem(QStringLiteral("MediaTypes"), QStringLiteral("Video"));
    if (!parent_id_.isEmpty()) query.addQueryItem(QStringLiteral("ParentId"), parent_id_);
    if (!include_types_.isEmpty()) query.addQueryItem(QStringLiteral("IncludeItemTypes"), include_types_);
  } else if (mode_ == QLatin1String("nextup")) {
    path = QStringLiteral("/Shows/NextUp");
    if (!parent_id_.isEmpty()) query.addQueryItem(QStringLiteral("ParentId"), parent_id_);
    if (!series_id_.isEmpty()) query.addQueryItem(QStringLiteral("SeriesId"), series_id_);
    query.addQueryItem(QStringLiteral("EnableResumable"), QStringLiteral("false"));
  } else if (mode_ == QLatin1String("genres")) {
    path = QStringLiteral("/Genres");
    if (!parent_id_.isEmpty()) query.addQueryItem(QStringLiteral("ParentId"), parent_id_);
    if (!include_types_.isEmpty()) query.addQueryItem(QStringLiteral("IncludeItemTypes"), include_types_);
    query.addQueryItem(QStringLiteral("SortBy"), QStringLiteral("SortName"));
  } else if (mode_ == QLatin1String("years")) {
    path = QStringLiteral("/Items/Filters");
    if (!parent_id_.isEmpty()) query.addQueryItem(QStringLiteral("ParentId"), parent_id_);
    if (!include_types_.isEmpty()) query.addQueryItem(QStringLiteral("IncludeItemTypes"), include_types_);
  } else {
    setError(tr("Unknown list mode %1").arg(mode_));
    setLoading(false);
    co_return;
  }

  const Reply reply = co_await api->get(path, query);
  if (!self || generation != generation_) co_return;
  setLoading(false);
  if (!reply.ok()) {
    setError(tr("Could not load the list (%1).").arg(reply.error));
    exhausted_ = true;
    co_return;
  }

  if (mode_ == QLatin1String("years")) {
    // Synthesize one row per year, newest first.
    QList<int> years;
    for (const QJsonValue& value : reply.object().value(QStringLiteral("Years")).toArray()) years.append(value.toInt());
    std::sort(years.begin(), years.end(), std::greater<int>());
    QJsonArray items;
    for (int y : years) {
      items.append(QJsonObject{{QStringLiteral("Id"), QStringLiteral("year:%1").arg(y)},
                               {QStringLiteral("Name"), QString::number(y)},
                               {QStringLiteral("Type"), QStringLiteral("Year")},
                               {QStringLiteral("IsFolder"), true},
                               {QStringLiteral("ProductionYear"), y}});
    }
    total_ = int(items.size());
    exhausted_ = true;
    appendRows(items);
  } else if (mode_ == QLatin1String("aired")) {
    const QJsonArray items = reply.object().value(QStringLiteral("Items")).toArray();
    total_ = reply.object().value(QStringLiteral("TotalRecordCount")).toInt();
    aired_fetched_ += int(items.size());
    if (items.isEmpty() || aired_fetched_ >= total_) exhausted_ = true;
    for (const QJsonValue& value : items) aired_pending_.append(value.toObject());
    // No later item aired after this page's last one: the server sorts by
    // premiere date, and items without one come last, by date added.
    QDateTime cutoff;
    if (!items.isEmpty()) {
      const QJsonObject last = items.last().toObject();
      cutoff = QDateTime::fromString(last.value(QStringLiteral("PremiereDate")).toString(), Qt::ISODate);
      if (!cutoff.isValid()) cutoff = QDateTime::fromString(last.value(QStringLiteral("DateCreated")).toString(), Qt::ISODate);
    }
    // Nothing could be placed yet: read on rather than wait for the view.
    if (releaseAired(cutoff) == 0 && !exhausted_) fetchPage(generation, aired_fetched_);
  } else {
    QJsonArray items = reply.json.isArray() ? reply.array() : reply.object().value(QStringLiteral("Items")).toArray();
    if (mode_ == QLatin1String("musiclibraries")) {
      // The music libraries the home menu shows, in its order.
      QJsonArray music;
      for (const QVariant& entry : session->shownLibraries()) {
        const QVariantMap library = entry.toMap();
        if (library.value(QStringLiteral("collectionType")).toString() != QLatin1String("music")) continue;
        for (const QJsonValue& value : items) {
          if (value.toObject().value(QStringLiteral("Id")).toString() == library.value(QStringLiteral("id")).toString()) {
            music.append(value);
          }
        }
      }
      items = music;
    } else if (mode_ == QLatin1String("musicgenres")) {
      // Every artist, whatever their genre (and songs with none).
      items.prepend(QJsonObject{{QStringLiteral("Id"), QStringLiteral("allgenres:") + parent_id_},
                                {QStringLiteral("Name"), tr("All genres")},
                                {QStringLiteral("Type"), QStringLiteral("AllGenres")},
                                {QStringLiteral("IsFolder"), true}});
    }
    unfiltered_count_ = int(items.size());
    // The server's seasons and episodes endpoints have no played filter.
    if (hide_watched_ && (mode_ == QLatin1String("seasons") || mode_ == QLatin1String("episodes"))) {
      QJsonArray unwatched;
      for (const QJsonValue& value : items) {
        const QJsonObject user = value.toObject().value(QStringLiteral("UserData")).toObject();
        if (!user.value(QStringLiteral("Played")).toBool()) unwatched.append(value);
      }
      items = unwatched;
    }
    total_ = paged ? reply.object().value(QStringLiteral("TotalRecordCount")).toInt(int(rows_.size() + items.size()))
                   : int(items.size());
    if (!paged || items.isEmpty()) exhausted_ = true;
    appendRows(items);
  }
  emit countChanged();
  if (start == 0) emit loaded();
}

int ItemListModel::releaseAired(const QDateTime& cutoff) {
  std::stable_sort(aired_pending_.begin(), aired_pending_.end(), [](const QJsonObject& a, const QJsonObject& b) {
    const QDateTime da = jellyfin::AiredDate(a);
    const QDateTime db = jellyfin::AiredDate(b);
    if (da.isValid() != db.isValid()) return da.isValid();
    return da > db;
  });
  QJsonArray ready;
  while (!aired_pending_.isEmpty()) {
    const QDateTime aired = jellyfin::AiredDate(aired_pending_.first());
    // Items with no dates at all can go anywhere until the list is complete.
    if (!exhausted_ && (!cutoff.isValid() || !aired.isValid() || aired < cutoff)) break;
    ready.append(aired_pending_.takeFirst());
  }
  appendRows(ready);
  return int(ready.size());
}

QVariantMap ItemListModel::get(int index) const {
  if (index < 0 || index >= rows_.size()) return {};
  return rows_.at(index);
}

int ItemListModel::indexOfId(const QString& id) const {
  for (int i = 0; i < rows_.size(); ++i) {
    if (rows_.at(i).value(QStringLiteral("id")).toString() == id) return i;
  }
  return -1;
}

void ItemListModel::refreshItem(const QString& id) { refreshItemsTask({id}); }

QCoro::Task<> ItemListModel::refreshItemsTask(QStringList ids) {
  QPointer<ItemListModel> self(this);
  Session* session = Session::instance();
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("userId"), session->userId());
  query.addQueryItem(QStringLiteral("Ids"), ids.join(QLatin1Char(',')));
  query.addQueryItem(QStringLiteral("Fields"), jellyfin::ListFields());
  query.addQueryItem(QStringLiteral("EnableImageTypes"), QStringLiteral("Primary,Backdrop,Logo,Thumb"));
  const quint64 generation = generation_;
  const Reply reply = co_await session->api()->get(QStringLiteral("/Items"), query);
  if (!self || generation != generation_ || !reply.ok()) co_return;
  for (const QJsonValue& value : reply.object().value(QStringLiteral("Items")).toArray()) {
    const QJsonObject item = value.toObject();
    const int row = indexOfId(item.value(QStringLiteral("Id")).toString());
    if (row < 0) continue;
    rows_[row] = jellyfin::ItemToVariant(item, session->api());
    emit dataChanged(index(row), index(row));
  }
}

void ItemListModel::setPlayed(const QString& id, bool played) { setPlayedTask(id, played); }

QCoro::Task<> ItemListModel::setPlayedTask(QString id, bool played) {
  QPointer<ItemListModel> self(this);
  Session* session = Session::instance();
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("userId"), session->userId());
  const QString path = QStringLiteral("/UserPlayedItems/%1").arg(id);
  const Reply reply = played ? co_await session->api()->post(path, {}, query) : co_await session->api()->del(path, query);
  if (!self || !reply.ok()) co_return;
  if (played) {
    // Marking played leaves a resume point behind; clear it.
    co_await session->api()->post(QStringLiteral("/UserItems/%1/UserData").arg(id),
                                  QJsonDocument(QJsonObject{{QStringLiteral("PlaybackPositionTicks"), 0}}), query);
    if (!self) co_return;
  }
  refreshItem(id);
}

QStringList ItemListModel::letters() const {
  QStringList result;
  for (const QVariantMap& row : rows_) {
    const QString letter = LetterOf(row.value(QStringLiteral("sortName")).toString().isEmpty()
                                        ? row.value(QStringLiteral("name")).toString()
                                        : row.value(QStringLiteral("sortName")).toString());
    if (!result.contains(letter)) result.append(letter);
  }
  return result;
}

void ItemListModel::findLetter(const QString& letter) { findLetterTask(letter, generation_); }

void ItemListModel::findId(const QString& id, int maxRows) { findIdTask(id, maxRows, generation_); }

QCoro::Task<> ItemListModel::findIdTask(QString id, int maxRows, quint64 generation) {
  QPointer<ItemListModel> self(this);
  while (indexOfId(id) < 0 && pagedMode() && !exhausted_ && rows_.size() < total_
         && (maxRows < 0 || rows_.size() < maxRows)) {
    if (loading_) {
      co_await QCoro::sleepFor(std::chrono::milliseconds(50));
    } else if (mode_ == QLatin1String("aired")) {
      co_await fetchPage(generation, aired_fetched_);
    } else {
      co_await fetchPage(generation, int(rows_.size()));
    }
    if (!self || generation != generation_) co_return;
  }
  emit idFound(indexOfId(id));
}

void ItemListModel::loadToEnd() { loadToEndTask(generation_); }

QCoro::Task<> ItemListModel::loadToEndTask(quint64 generation) {
  QPointer<ItemListModel> self(this);
  while (rows_.size() < total_ && !exhausted_ && pagedMode()) {
    if (loading_) {
      co_await QCoro::sleepFor(std::chrono::milliseconds(50));
    } else if (mode_ == QLatin1String("aired")) {
      co_await fetchPage(generation, aired_fetched_);
    } else {
      // The rest in one request.
      co_await fetchPage(generation, int(rows_.size()), std::max(kPageSize, total_ - int(rows_.size())));
    }
    if (!self || generation != generation_) co_return;
  }
  if (!rows_.isEmpty()) emit lastRowLoaded(int(rows_.size()) - 1);
}

QCoro::Task<> ItemListModel::findLetterTask(QString letter, quint64 generation) {
  QPointer<ItemListModel> self(this);
  int target = 0;
  if (mode_ == QLatin1String("items") && sort_by_ == QLatin1String("SortName") && !descending_ && letter != QLatin1String("#")) {
    // Count the rows that sort before the letter; that's its first index.
    Session* session = Session::instance();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("userId"), session->userId());
    addFilters(query);
    query.addQueryItem(QStringLiteral("NameLessThan"), letter);
    query.addQueryItem(QStringLiteral("Limit"), QStringLiteral("0"));
    query.addQueryItem(QStringLiteral("EnableTotalRecordCount"), QStringLiteral("true"));
    const Reply reply = co_await session->api()->get(QStringLiteral("/Items"), query);
    if (!self || generation != generation_) co_return;
    if (!reply.ok()) co_return;
    target = reply.object().value(QStringLiteral("TotalRecordCount")).toInt();
  } else {
    // Unsorted by name, or not paged: search what is loaded.
    for (int i = 0; i < rows_.size(); ++i) {
      const QVariantMap& row = rows_.at(i);
      const QString name = row.value(QStringLiteral("sortName")).toString().isEmpty()
                               ? row.value(QStringLiteral("name")).toString()
                               : row.value(QStringLiteral("sortName")).toString();
      if (LetterOf(name) == letter || (letter != QLatin1String("#") && LetterOf(name) > letter)) {
        target = i;
        break;
      }
    }
  }
  target = std::min(target, std::max(0, total_ - 1));
  while (target >= rows_.size() && !exhausted_ && pagedMode()) {
    if (loading_) {
      co_await QCoro::sleepFor(std::chrono::milliseconds(50));
    } else {
      co_await fetchPage(generation, int(rows_.size()));
    }
    if (!self || generation != generation_) co_return;
  }
  emit letterFound(std::min(target, int(rows_.size()) - 1));
}

}  // namespace ember
