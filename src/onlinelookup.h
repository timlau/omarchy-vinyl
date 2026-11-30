#pragma once

#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

class QNetworkReply;

// Async Discogs/MusicBrainz lookups for the album dialogs. The Python app does
// the same searches synchronously; QML needs a non-blocking, signal-based API.
class OnlineLookup : public QObject {
    Q_OBJECT
    Q_PROPERTY(QUrl discogsUrl READ discogsUrl WRITE setDiscogsUrl)
    Q_PROPERTY(QUrl musicbrainzUrl READ musicbrainzUrl WRITE setMusicbrainzUrl)

public:
    explicit OnlineLookup(QObject *parent = nullptr);

    QUrl discogsUrl() const { return m_discogsUrl; }
    void setDiscogsUrl(const QUrl &url) { m_discogsUrl = url; }
    QUrl musicbrainzUrl() const { return m_musicbrainzUrl; }
    void setMusicbrainzUrl(const QUrl &url) { m_musicbrainzUrl = url; }

public slots:
    void searchReleases(const QString &source, const QString &artist, const QString &title);
    void loadRelease(const QString &source, const QString &releaseId);

signals:
    void searchFinished(const QVariantList &releases, const QString &error);
    void releaseFinished(const QVariantMap &release, const QVariantList &tracks, const QString &error);

private slots:
    void onFinished();

private:
    void armTimeout(QNetworkReply *reply);
    QNetworkRequest requestFor(const QUrl &url, const QString &source) const;
    static QUrl endpoint(const QUrl &base, const QString &path);
    static QString configValue(const QString &key);
    static QString stripArtist(const QString &title);
    static QString normalizePlaytime(const QString &duration);
    static QString formatPlaytime(qint64 milliseconds);
    static QString normalizeFeature(const QString &text);
    static QStringList uniqueFeatures(const QStringList &features);
    static void sideAndPlacement(int trackNumber, int total, QString *side, int *placement);
    static QVariantList parseSearch(const QString &source, const QByteArray &data,
                                    bool *ok, QString *error);
    static QVariantList discogsTracks(const QJsonArray &tracklist, const QString &album);
    static QVariantList musicbrainzTracks(const QJsonArray &media, const QString &album);
    static void parseRelease(const QString &source, const QByteArray &data,
                             QVariantMap *release, QVariantList *tracks,
                             bool *ok, QString *error);

    QNetworkAccessManager m_manager;
    QUrl m_discogsUrl{"https://api.discogs.com"};
    QUrl m_musicbrainzUrl{"https://musicbrainz.org/ws/2"};
};
