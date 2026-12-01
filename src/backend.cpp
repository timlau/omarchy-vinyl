#include "backend.h"

#include "appconfig.h"

#include <QByteArray>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSqlError>
#include <QStringList>
#include <utility>

namespace {

constexpr qint64 kMaxCoverBytes = 12 * 1024 * 1024;

// The Python app normalizes features as a comma separated list; keep the same
// shape so both interfaces can open the same database.
QString cleanFeatures(const QString &features) {
    QStringList parts;
    for (const QString &part : features.split(',', Qt::SkipEmptyParts))
        if (!part.trimmed().isEmpty())
            parts << part.trimmed();
    return parts.isEmpty() ? QString("") : parts.join(", ");
}

QString like(const QString &text) {
    return "%" + text.trimmed() + "%";
}

} // namespace

Backend::Backend(const QString &databasePath, QObject *parent)
    : QObject(parent) {
    static int connections = 0;
    m_connection = QString("vinyl-%1").arg(++connections);
    m_db = QSqlDatabase::addDatabase("QSQLITE", m_connection);

    const QString path = databasePath.isEmpty() ? defaultDatabasePath() : databasePath;
    QDir().mkpath(QFileInfo(path).absolutePath());
    m_db.setDatabaseName(path);
    if (!m_db.open()) {
        setMessage(tr("Could not open database: %1").arg(m_db.lastError().text()));
        return;
    }
    createTables();
    refresh();
}

Backend::~Backend() {
    const QString connection = m_db.connectionName();
    m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(connection);
}

QString Backend::defaultDatabasePath() {
    return AppConfig::databasePath();
}

bool Backend::prepare(const QString &sql, const QVariantList &params, QSqlQuery *query) {
    QSqlQuery statement(m_db);
    if (!statement.prepare(sql)) {
        fail(tr("Database error: %1"), statement);
        return false;
    }
    for (const QVariant &value : params)
        statement.addBindValue(value);
    if (!statement.exec()) {
        fail(tr("Database error: %1"), statement);
        return false;
    }
    if (query)
        *query = std::move(statement);
    return true;
}

void Backend::fail(const QString &context, const QSqlQuery &query) {
    setMessage(context.arg(query.lastError().text()));
}

void Backend::setMessage(const QString &message) {
    if (m_message == message)
        return;
    m_message = message;
    emit messageChanged();
}

void Backend::createTables() {
    QSqlQuery query(m_db);
    const QStringList statements{
        "PRAGMA foreign_keys = ON",
        "CREATE TABLE IF NOT EXISTS artists ("
        "artist_id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL UNIQUE, "
        "musicbrainz_artist_id TEXT)",
        "CREATE TABLE IF NOT EXISTS records ("
        "record_id INTEGER PRIMARY KEY AUTOINCREMENT, artist_id INTEGER NOT NULL, "
        "title TEXT NOT NULL, release_year INTEGER NOT NULL, catalog_num TEXT UNIQUE, "
        "features TEXT NOT NULL, added_date TEXT NOT NULL, "
        "FOREIGN KEY (artist_id) REFERENCES artists (artist_id) ON DELETE RESTRICT)",
        "CREATE TABLE IF NOT EXISTS songs ("
        "song_id INTEGER PRIMARY KEY AUTOINCREMENT, record_id INTEGER NOT NULL, "
        "title TEXT NOT NULL, album TEXT NOT NULL, disc INTEGER NOT NULL, side TEXT NOT NULL, "
        "placement INTEGER NOT NULL, playtime TEXT NOT NULL, "
        "FOREIGN KEY (record_id) REFERENCES records (record_id) ON DELETE CASCADE)",
        "CREATE INDEX IF NOT EXISTS idx_records_artist_id ON records(artist_id)",
        "CREATE INDEX IF NOT EXISTS idx_records_catalog_num ON records(catalog_num)",
        "CREATE INDEX IF NOT EXISTS idx_songs_record_id ON songs(record_id)",
    };
    for (const QString &sql : statements)
        if (!query.exec(sql))
            fail(tr("Database error: %1"), query);
    addCoverColumn();
}

// Existing collections have no cover column. An ALTER keeps every record,
// artist, and track exactly where it was.
void Backend::addCoverColumn() {
    QSqlQuery query(m_db);
    if (!query.exec("PRAGMA table_info(records)"))
        return;
    while (query.next())
        if (query.value(1).toString() == "cover_image")
            return;
    if (!query.exec("ALTER TABLE records ADD COLUMN cover_image BLOB"))
        fail(tr("Database error: %1"), query);
}

int Backend::countArtists() const {
    QSqlQuery query(m_db);
    return query.exec("SELECT COUNT(*) FROM artists") && query.next() ? query.value(0).toInt() : 0;
}

int Backend::countAlbums() const {
    QSqlQuery query(m_db);
    return query.exec("SELECT COUNT(*) FROM records") && query.next() ? query.value(0).toInt() : 0;
}

int Backend::countTracks() const {
    QSqlQuery query(m_db);
    return query.exec("SELECT COUNT(*) FROM songs") && query.next() ? query.value(0).toInt() : 0;
}

int Backend::artistCount() const {
    return countArtists();
}

void Backend::loadArtists() {
    QVariantList rows;
    rows << QVariantMap{{"itemId", -1}, {"name", tr("All artists")}, {"count", countAlbums()}};

    QString sql = "SELECT a.artist_id, a.name, "
                  "(SELECT COUNT(*) FROM records r WHERE r.artist_id = a.artist_id) AS album_count "
                  "FROM artists a";
    QVariantList params;
    if (!m_search.trimmed().isEmpty()) {
        sql += " WHERE (a.name LIKE ? OR EXISTS (SELECT 1 FROM records r WHERE r.artist_id = a.artist_id "
               "AND (r.title LIKE ? OR r.features LIKE ? OR EXISTS (SELECT 1 FROM songs s WHERE s.record_id = r.record_id "
               "AND s.title LIKE ?))))";
        const QString pattern = like(m_search);
        params << pattern << pattern << pattern << pattern;
    }
    sql += " ORDER BY a.name";

    QSqlQuery query;
    if (prepare(sql, params, &query)) {
        while (query.next())
            rows << QVariantMap{{"itemId", query.value(0).toInt()},
                                {"name", query.value(1).toString()},
                                {"count", query.value(2).toInt()}};
    }

    bool found = false;
    for (const QVariant &row : rows)
        if (row.toMap().value("itemId").toInt() == m_artistId)
            found = true;
    if (!found)
        m_artistId = -1;

    m_artistRows = rows;
    m_artists.setRows(rows);
}

void Backend::loadAlbums() {
    QString sql = "SELECT r.record_id, r.artist_id, a.name, r.title, r.release_year, "
                  "r.catalog_num, r.features, r.added_date, "
                  "(SELECT COUNT(*) FROM songs s WHERE s.record_id = r.record_id) AS track_count "
                  "FROM records r JOIN artists a ON r.artist_id = a.artist_id WHERE 1 = 1";
    QVariantList params;
    if (m_artistId > 0) {
        sql += " AND r.artist_id = ?";
        params << m_artistId;
    }
    if (!m_search.trimmed().isEmpty()) {
        sql += " AND (a.name LIKE ? OR r.title LIKE ? OR r.features LIKE ? OR EXISTS "
               "(SELECT 1 FROM songs s WHERE s.record_id = r.record_id AND s.title LIKE ?))";
        const QString pattern = like(m_search);
        params << pattern << pattern << pattern << pattern;
    }
    sql += " ORDER BY a.name, r.title";

    QVariantList rows;
    QSqlQuery query;
    if (prepare(sql, params, &query)) {
        while (query.next())
            rows << QVariantMap{{"itemId", query.value(0).toInt()},
                                {"artistId", query.value(1).toInt()},
                                {"artist", query.value(2).toString()},
                                {"title", query.value(3).toString()},
                                {"year", query.value(4).toInt()},
                                {"catalog", query.value(5).toString()},
                                {"features", query.value(6).toString()},
                                {"added", query.value(7).toString()},
                                {"songCount", query.value(8).toInt()}};
    }

    bool found = false;
    for (const QVariant &row : rows)
        if (row.toMap().value("itemId").toInt() == m_albumId)
            found = true;
    if (!found && !rows.isEmpty())
        m_albumId = rows.first().toMap().value("itemId").toInt();
    else if (!found)
        m_albumId = -1;

    m_albumRows = rows;
    m_albums.setRows(rows);
}

void Backend::loadSongs() {
    QVariantList rows;
    if (m_albumId > 0) {
        QSqlQuery query;
        const QString sql = "SELECT song_id, title, album, disc, side, placement, playtime "
                            "FROM songs WHERE record_id = ? ORDER BY disc, side, placement";
        if (prepare(sql, {m_albumId}, &query)) {
            while (query.next())
                rows << QVariantMap{{"itemId", query.value(0).toInt()},
                                    {"title", query.value(1).toString()},
                                    {"album", query.value(2).toString()},
                                    {"disc", query.value(3).toInt()},
                                    {"side", query.value(4).toString()},
                                    {"placement", query.value(5).toInt()},
                                    {"playtime", query.value(6).toString()}};
        }
    }
    bool trackFound = false;
    for (const QVariant &row : rows)
        if (row.toMap().value("itemId").toInt() == m_trackId)
            trackFound = true;
    if (!trackFound)
        m_trackId = rows.isEmpty() ? -1 : rows.first().toMap().value("itemId").toInt();

    m_trackRows = rows;
    m_songs.setRows(rows);
}

void Backend::updateSelection() {
    m_artist = m_artistRows.isEmpty() ? QVariantMap{} : m_artistRows.first().toMap();
    for (const QVariant &row : m_artistRows)
        if (row.toMap().value("itemId").toInt() == m_artistId)
            m_artist = row.toMap();

    m_album.clear();
    for (const QVariant &row : m_albumRows)
        if (row.toMap().value("itemId").toInt() == m_albumId)
            m_album = row.toMap();

    m_track.clear();
    for (const QVariant &row : m_trackRows)
        if (row.toMap().value("itemId").toInt() == m_trackId)
            m_track = row.toMap();
    refreshCover();
    emit selectionChanged();
}

void Backend::reloadLists() {
    loadArtists();
    loadAlbums();
    loadSongs();
    updateSelection();
    emit collectionChanged();
}

void Backend::refresh() {
    reloadLists();
}

void Backend::copyArtistName() {
    if (m_artistId <= 0)
        return;
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (clipboard)
        clipboard->setText(m_artist.value("name").toString());
}

void Backend::setSearchText(const QString &text) {
    if (m_search == text)
        return;
    const QString trimmed = text.trimmed();
    const bool wasSearching = !m_search.trimmed().isEmpty();
    const bool nowSearching = !trimmed.isEmpty();
    m_search = text;
    if (nowSearching && !wasSearching)
        m_artistId = -1;
    emit searchTextChanged();
    reloadLists();
}

void Backend::selectArtist(int artistId) {
    if (m_artistId == artistId)
        return;
    m_artistId = artistId;
    m_albumId = -1;
    reloadLists();
}

void Backend::selectAlbum(int albumId) {
    if (m_albumId == albumId)
        return;
    m_albumId = albumId;
    m_trackId = -1;
    loadSongs();
    updateSelection();
}

void Backend::selectTrack(int trackId) {
    if (m_trackId == trackId)
        return;
    m_trackId = trackId;
    updateSelection();
}

bool Backend::createArtist(const QString &name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        setMessage(tr("Artist name is required"));
        return false;
    }
    QSqlQuery query;
    if (!prepare("INSERT INTO artists (name) VALUES (?)", {trimmed}, &query))
        return false;
    m_artistId = query.lastInsertId().toInt();
    m_albumId = -1;
    refresh();
    setMessage(tr("Artist added"));
    return true;
}

bool Backend::renameArtist(int artistId, const QString &name) {
    const QString trimmed = name.trimmed();
    if (artistId <= 0 || trimmed.isEmpty()) {
        setMessage(tr("Artist name is required"));
        return false;
    }
    if (!prepare("UPDATE artists SET name = ? WHERE artist_id = ?", {trimmed, artistId}))
        return false;
    refresh();
    setMessage(tr("Artist renamed"));
    return true;
}

bool Backend::deleteArtist(int artistId) {
    if (artistId <= 0) {
        setMessage(tr("Select an artist first"));
        return false;
    }
    QSqlQuery query;
    if (!prepare("SELECT COUNT(*) FROM records WHERE artist_id = ?", {artistId}, &query))
        return false;
    if (query.next() && query.value(0).toInt() > 0) {
        setMessage(tr("Delete its albums first"));
        return false;
    }
    if (!prepare("DELETE FROM artists WHERE artist_id = ?", {artistId}))
        return false;
    refresh();
    setMessage(tr("Artist deleted"));
    return true;
}

bool Backend::createAlbum(int artistId, const QString &title, int year, const QString &catalog,
                          const QString &features) {
    const QString name = title.trimmed();
    if (artistId <= 0) {
        setMessage(tr("Choose an artist"));
        return false;
    }
    if (name.isEmpty()) {
        setMessage(tr("Album title is required"));
        return false;
    }
    if (year < 1900) {
        setMessage(tr("Release year must be 1900 or later"));
        return false;
    }
    const QString number = catalog.trimmed();
    QSqlQuery query;
    const bool ok = prepare("INSERT INTO records (artist_id, title, release_year, catalog_num, "
                            "features, added_date) VALUES (?, ?, ?, ?, ?, datetime('now'))",
                            {artistId, name, year, number.isEmpty() ? QVariant() : QVariant(number),
                             cleanFeatures(features)},
                            &query);
    if (!ok)
        return false;
    m_artistId = artistId;
    m_albumId = query.lastInsertId().toInt();
    refresh();
    setMessage(tr("Album added"));
    return true;
}

bool Backend::updateAlbum(int albumId, int artistId, const QString &title, int year,
                          const QString &catalog, const QString &features) {
    const QString name = title.trimmed();
    if (albumId <= 0 || artistId <= 0 || name.isEmpty()) {
        setMessage(tr("Album title is required"));
        return false;
    }
    if (year < 1900) {
        setMessage(tr("Release year must be 1900 or later"));
        return false;
    }
    const QString number = catalog.trimmed();
    if (!prepare("UPDATE records SET artist_id = ?, title = ?, release_year = ?, "
                 "catalog_num = ?, features = ? WHERE record_id = ?",
                 {artistId, name, year, number.isEmpty() ? QVariant() : QVariant(number),
                  cleanFeatures(features), albumId}))
        return false;
    m_artistId = artistId;
    m_albumId = albumId;
    refresh();
    setMessage(tr("Album updated"));
    return true;
}

bool Backend::deleteAlbum(int albumId) {
    if (albumId <= 0) {
        setMessage(tr("Select an album first"));
        return false;
    }
    if (!prepare("DELETE FROM records WHERE record_id = ?", {albumId}))
        return false;
    m_albumId = -1;
    refresh();
    setMessage(tr("Album deleted"));
    return true;
}

bool Backend::albumExists(int albumId) const {
    if (albumId <= 0)
        return false;
    QSqlQuery query(m_db);
    if (!query.prepare("SELECT 1 FROM records WHERE record_id = ?"))
        return false;
    query.addBindValue(albumId);
    return query.exec() && query.next();
}

QString Backend::coverSuffix(const QByteArray &data) {
    if (data.startsWith(QByteArrayLiteral("\x89PNG\r\n\x1a\n")))
        return ".png";
    if (data.startsWith(QByteArrayLiteral("\xff\xd8\xff")))
        return ".jpg";
    if (data.startsWith(QByteArrayLiteral("GIF8")))
        return ".gif";
    if (data.size() >= 12 && data.startsWith(QByteArrayLiteral("RIFF"))
            && data.mid(8, 4) == QByteArrayLiteral("WEBP"))
        return ".webp";
    if (data.trimmed().startsWith(QByteArrayLiteral("<svg")))
        return ".svg";
    return ".img";
}

QString Backend::coverCachePath(const QByteArray &data) const {
    const QString folder = QFileInfo(m_db.databaseName()).absolutePath() + "/covers";
    if (!QDir().mkpath(folder))
        return {};
    return folder + "/" + QString::number(m_albumId) + coverSuffix(data);
}

void Backend::refreshCover() {
    const bool wasCover = m_hasCover;
    const QUrl previousUrl = m_coverUrl;
    m_hasCover = false;
    m_coverUrl = QUrl();

    if (m_albumId <= 0) {
        m_coverAlbumId = -1;
        m_coverHash.clear();
    } else {
        QByteArray data;
        QByteArray hash;
        QSqlQuery query;
        if (prepare("SELECT cover_image FROM records WHERE record_id = ?", {m_albumId}, &query)
                && query.next()) {
            data = query.value(0).toByteArray();
            if (!data.isEmpty()) {
                hash = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
                const QString path = coverCachePath(data);
                if (!path.isEmpty()) {
                    QFile file(path);
                    const bool needsWrite = !file.exists() || file.size() != data.size()
                        || m_coverAlbumId != m_albumId || m_coverHash != hash;
                    bool ready = !needsWrite;
                    if (needsWrite && file.open(QIODevice::WriteOnly)
                            && file.write(data) == data.size()) {
                        file.close();
                        ready = true;
                    }
                    if (ready) {
                        m_hasCover = true;
                        // A fragment makes the source change even when the bytes don't.
                        m_coverUrl = QUrl::fromLocalFile(path);
                        m_coverUrl.setFragment(QString::fromUtf8(hash.toHex().left(12)));
                    }
                }
            }
        }
        m_coverAlbumId = m_albumId;
        m_coverHash = m_hasCover ? hash : QByteArray();
    }

    if (wasCover != m_hasCover || previousUrl != m_coverUrl)
        emit coverChanged();
}

bool Backend::storeCover(int albumId, const QByteArray &data) {
    if (!albumExists(albumId)) {
        setMessage(tr("Select an album first"));
        return false;
    }
    if (data.isEmpty()) {
        setMessage(tr("Cover image is empty"));
        return false;
    }
    if (data.size() > kMaxCoverBytes) {
        setMessage(tr("Cover image is too large"));
        return false;
    }
    const bool hadCover = albumId == m_albumId && m_hasCover;
    if (!prepare("UPDATE records SET cover_image = ? WHERE record_id = ?", {data, albumId}))
        return false;
    m_albumId = albumId;
    refresh();
    setMessage(hadCover ? tr("Cover updated") : tr("Cover added"));
    return true;
}

bool Backend::setAlbumCoverData(int albumId, const QByteArray &data) {
    return storeCover(albumId, data);
}

bool Backend::setAlbumCoverFromFile(int albumId, const QString &filePath) {
    if (albumId <= 0) {
        setMessage(tr("Select an album first"));
        return false;
    }
    QString path = filePath.trimmed();
    if (path.startsWith("file://"))
        path = QUrl(path).toLocalFile();
    else if (path.startsWith("~/"))
        path = QDir::homePath() + path.mid(1);
    if (path.isEmpty()) {
        setMessage(tr("Cover file is required"));
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setMessage(tr("Could not read the cover file"));
        return false;
    }
    const QByteArray data = file.readAll();
    if (data.isEmpty()) {
        setMessage(tr("Cover image is empty"));
        return false;
    }
    return storeCover(albumId, data);
}

bool Backend::clearAlbumCover(int albumId) {
    if (!albumExists(albumId)) {
        setMessage(tr("Select an album first"));
        return false;
    }
    if (!prepare("UPDATE records SET cover_image = NULL WHERE record_id = ?", {albumId}))
        return false;
    m_albumId = albumId;
    refresh();
    setMessage(tr("Cover removed"));
    return true;
}

void Backend::saveFetchedCover(int albumId, const QUrl &url, const QByteArray &data,
                               const QString &error) {
    Q_UNUSED(url)
    if (!error.isEmpty()) {
        setMessage(tr("Cover download failed: %1").arg(error));
        return;
    }
    setAlbumCoverData(albumId, data);
}

bool Backend::createSong(int albumId, const QString &title, int disc, const QString &side,
                         int placement, const QString &playtime) {
    const QString name = title.trimmed();
    const QString face = side.trimmed().toUpper();
    if (albumId <= 0 || name.isEmpty()) {
        setMessage(tr("Track title is required"));
        return false;
    }
    if (disc < 1) {
        setMessage(tr("Disc must be 1 or later"));
        return false;
    }
    if (face != "A" && face != "B") {
        setMessage(tr("Side must be A or B"));
        return false;
    }
    if (placement < 1) {
        setMessage(tr("Track number must be 1 or later"));
        return false;
    }
    QSqlQuery query;
    const bool ok = prepare("INSERT INTO songs (record_id, title, album, disc, side, placement, "
                            "playtime) VALUES (?, ?, (SELECT title FROM records WHERE record_id = ?), "
                            "?, ?, ?, ?)",
                            {albumId, name, albumId, disc, face, placement, playtime.trimmed()}, &query);
    if (!ok)
        return false;
    m_albumId = albumId;
    refresh();
    setMessage(tr("Track added"));
    return true;
}

bool Backend::setSongs(int albumId, const QVariantList &songs) {
    if (albumId <= 0) {
        setMessage(tr("Select an album first"));
        return false;
    }
    if (!m_db.transaction()) {
        setMessage(tr("Database error: %1").arg(m_db.lastError().text()));
        return false;
    }
    if (!prepare("DELETE FROM songs WHERE record_id = ?", {albumId})) {
        m_db.rollback();
        return false;
    }

    for (const QVariant &entry : songs) {
        const QVariantMap song = entry.toMap();
        const QString name = song.value("title").toString().trimmed();
        const QString face = song.value("side").toString().trimmed().toUpper();
        const int disc = song.value("disc").toInt();
        const int placement = song.value("placement").toInt();
        if (name.isEmpty()) {
            m_db.rollback();
            setMessage(tr("Track title is required"));
            return false;
        }
        if (disc < 1) {
            m_db.rollback();
            setMessage(tr("Disc must be 1 or later"));
            return false;
        }
        if (face != "A" && face != "B") {
            m_db.rollback();
            setMessage(tr("Side must be A or B"));
            return false;
        }
        if (placement < 1) {
            m_db.rollback();
            setMessage(tr("Track number must be 1 or later"));
            return false;
        }
        if (!prepare("INSERT INTO songs (record_id, title, album, disc, side, placement, "
                     "playtime) VALUES (?, ?, (SELECT title FROM records WHERE record_id = ?), "
                     "?, ?, ?, ?)",
                     {albumId, name, albumId, disc, face, placement,
                      song.value("playtime").toString().trimmed()})) {
            m_db.rollback();
            return false;
        }
    }

    if (!m_db.commit()) {
        setMessage(tr("Database error: %1").arg(m_db.lastError().text()));
        return false;
    }
    m_albumId = albumId;
    refresh();
    setMessage(tr("Imported %1 track(s)").arg(songs.size()));
    return true;
}

bool Backend::updateSong(int songId, const QString &title, int disc, const QString &side,
                         int placement, const QString &playtime) {
    const QString name = title.trimmed();
    const QString face = side.trimmed().toUpper();
    if (songId <= 0 || name.isEmpty()) {
        setMessage(tr("Track title is required"));
        return false;
    }
    if (disc < 1) {
        setMessage(tr("Disc must be 1 or later"));
        return false;
    }
    if (face != "A" && face != "B") {
        setMessage(tr("Side must be A or B"));
        return false;
    }
    if (placement < 1) {
        setMessage(tr("Track number must be 1 or later"));
        return false;
    }
    if (!prepare("UPDATE songs SET title = ?, disc = ?, side = ?, placement = ?, "
                 "playtime = ? WHERE song_id = ?",
                 {name, disc, face, placement, playtime.trimmed(), songId}))
        return false;
    refresh();
    setMessage(tr("Track updated"));
    return true;
}

bool Backend::deleteSong(int songId) {
    if (songId <= 0) {
        setMessage(tr("Select a track first"));
        return false;
    }
    if (!prepare("DELETE FROM songs WHERE song_id = ?", {songId}))
        return false;
    refresh();
    setMessage(tr("Track deleted"));
    return true;
}
