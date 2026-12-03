#pragma once

#include <QAbstractItemModel>
#include <QByteArray>
#include <QObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include "recordlistmodel.h"

// The collection's state and work. SQLite stays in C++; QML binds to the three
// list models and calls the actions, and every value it shows is a property
// with a NOTIFY signal.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QAbstractItemModel *artists READ artistsModel CONSTANT)
    Q_PROPERTY(QAbstractItemModel *albums READ albumsModel CONSTANT)
    Q_PROPERTY(QAbstractItemModel *songs READ songsModel CONSTANT)
    Q_PROPERTY(QVariantMap artist READ artist NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap album READ album NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap track READ track NOTIFY selectionChanged)
    Q_PROPERTY(bool hasCover READ hasCover NOTIFY coverChanged)
    Q_PROPERTY(QUrl coverImageUrl READ coverImageUrl NOTIFY coverChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchTextChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(int artistCount READ artistCount NOTIFY collectionChanged)
    Q_PROPERTY(int albumCount READ albumCount NOTIFY collectionChanged)
    Q_PROPERTY(int trackCount READ trackCount NOTIFY collectionChanged)
    Q_PROPERTY(int itemIdRole READ itemIdRole CONSTANT)
    Q_PROPERTY(int nameRole READ nameRole CONSTANT)

public:
    explicit Backend(const QString &databasePath = QString(), QObject *parent = nullptr);
    ~Backend() override;

    QAbstractItemModel *artistsModel() { return &m_artists; }
    QAbstractItemModel *albumsModel() { return &m_albums; }
    QAbstractItemModel *songsModel() { return &m_songs; }

    QVariantMap artist() const { return m_artist; }
    QVariantMap album() const { return m_album; }
    QVariantMap track() const { return m_track; }
    bool hasCover() const { return m_hasCover; }
    QUrl coverImageUrl() const { return m_coverUrl; }
    QString searchText() const { return m_search; }
    QString message() const { return m_message; }
    int artistCount() const;
    int albumCount() const { return countAlbums(); }
    int trackCount() const { return countTracks(); }
    int itemIdRole() const { return RecordListModel::ItemIdRole; }
    int nameRole() const { return RecordListModel::NameRole; }

    static QString defaultDatabasePath();

public slots:
    void setSearchText(const QString &text);
    void selectArtist(int artistId);
    void selectAlbum(int albumId);
    void selectTrack(int trackId);
    void copyArtistName();
    void refresh();

    Q_INVOKABLE QUrl defaultExportFileUrl() const;
    bool exportCollection(const QUrl &fileUrl);
    bool importCollection(const QUrl &fileUrl, bool merge = false);

    bool createArtist(const QString &name);
    bool renameArtist(int artistId, const QString &name);
    bool deleteArtist(int artistId);

    bool createAlbum(int artistId, const QString &title, int year, const QString &catalog,
                     const QString &features);
    bool updateAlbum(int albumId, int artistId, const QString &title, int year,
                     const QString &catalog, const QString &features);
    bool deleteAlbum(int albumId);

    bool setAlbumCoverFromFile(int albumId, const QString &filePath);
    bool setAlbumCoverData(int albumId, const QByteArray &data);
    bool clearAlbumCover(int albumId);
    void saveFetchedCover(int albumId, const QUrl &url, const QByteArray &data,
                          const QString &error);

    bool createSong(int albumId, const QString &title, int disc, const QString &side,
                    int placement, const QString &playtime);
    bool setSongs(int albumId, const QVariantList &songs);
    bool updateSong(int songId, const QString &title, int disc, const QString &side,
                    int placement, const QString &playtime);
    bool deleteSong(int songId);

signals:
    void selectionChanged();
    void coverChanged();
    void searchTextChanged();
    void messageChanged();
    void collectionChanged();

private:
    bool prepare(const QString &sql, const QVariantList &params = {}, QSqlQuery *query = nullptr);
    void fail(const QString &context, const QSqlQuery &query);
    void setMessage(const QString &message);
    void createTables();
    void addCoverColumn();
    bool storeCover(int albumId, const QByteArray &data);
    bool albumExists(int albumId) const;
    void refreshCover();
    QString coverCachePath(const QByteArray &data) const;
    static QString coverSuffix(const QByteArray &data);
    static bool validateCollectionFile(const QString &path, QString *error);
    bool mergeCollectionDatabase(const QString &sourceDbPath);
    bool openDatabase(const QString &path);
    void closeDatabase();
    void loadArtists();
    void loadAlbums();
    void loadSongs();
    void reloadLists();
    void updateSelection();
    int countArtists() const;
    int countAlbums() const;
    int countTracks() const;

    QString m_connection;
    QSqlDatabase m_db;
    RecordListModel m_artists;
    RecordListModel m_albums;
    RecordListModel m_songs;
    QVariantList m_artistRows;
    QVariantList m_albumRows;
    QVariantList m_trackRows;
    QVariantMap m_artist;
    QVariantMap m_album;
    QVariantMap m_track;
    QUrl m_coverUrl;
    QByteArray m_coverHash;
    QString m_search;
    QString m_message;
    bool m_hasCover = false;
    int m_coverAlbumId = -1;
    int m_artistId = -1; // -1 is the "All artists" row.
    int m_albumId = -1;
    int m_trackId = -1;
};
