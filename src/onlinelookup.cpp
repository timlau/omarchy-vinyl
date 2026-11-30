#include "onlinelookup.h"

#include "appconfig.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QMap>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStringList>
#include <QTimer>
#include <QUrlQuery>

#include <algorithm>

namespace {

const char *kDefaultUserAgent = "OmarchyVinylManager/1.0 (https://github.com/timlau/omarchy-vinyl)";
constexpr int kRequestTimeoutMs = 10000;

QString idString(const QJsonValue &value) {
    return value.toVariant().toString();
}

} // namespace

OnlineLookup::OnlineLookup(QObject *parent)
    : QObject(parent) {
}

void OnlineLookup::armTimeout(QNetworkReply *reply) {
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [reply] { reply->abort(); });
    connect(reply, &QObject::destroyed, this, [timer] {
        timer->stop();
        timer->deleteLater();
    });
    timer->start(kRequestTimeoutMs);
}

QUrl OnlineLookup::endpoint(const QUrl &base, const QString &path) {
    QString text = base.toString();
    while (text.endsWith('/'))
        text.chop(1);
    return QUrl(text + path);
}

QString OnlineLookup::configValue(const QString &key) {
    return AppConfig::value(key);
}

QNetworkRequest OnlineLookup::requestFor(const QUrl &url, const QString &source) const {
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setRawHeader("Accept", source.isEmpty()
        ? "image/avif,image/webp,image/*,*/*;q=0.8" : "application/json");

    const bool discogs = source == "Discogs";
    QString agent = discogs ? QString("OmarchyVinylManager/1.0") : configValue("musicbrainz_user_agent");
    if (agent.isEmpty())
        agent = QString::fromUtf8(kDefaultUserAgent);
    request.setHeader(QNetworkRequest::UserAgentHeader, agent);

    if (discogs) {
        const QString token = configValue("discogs_token");
        if (!token.isEmpty())
            request.setRawHeader("Authorization", "Discogs token=" + token.toUtf8());
    }
    return request;
}

void OnlineLookup::searchReleases(const QString &source, const QString &artist, const QString &title) {
    QUrl url;
    QUrlQuery query;
    if (source == "Discogs") {
        url = endpoint(m_discogsUrl, "/database/search");
        query.addQueryItem("type", "release");
        query.addQueryItem("artist", artist);
        if (!title.trimmed().isEmpty())
            query.addQueryItem("title", title.trimmed());
        query.addQueryItem("per_page", "50");
        query.addQueryItem("sort", "year");
        query.addQueryItem("sort_order", "desc");
    } else {
        url = endpoint(m_musicbrainzUrl, "/release");
        const QString text = title.trimmed().isEmpty()
            ? QString("artist:\"%1\"").arg(artist)
            : QString("artist:\"%1\" AND release:\"%2\"").arg(artist, title.trimmed());
        query.addQueryItem("query", text);
        query.addQueryItem("fmt", "json");
        query.addQueryItem("limit", "50");
    }
    url.setQuery(query);

    auto *reply = m_manager.get(requestFor(url, source));
    reply->setProperty("kind", "search");
    reply->setProperty("source", source);
    connect(reply, &QNetworkReply::finished, this, &OnlineLookup::onFinished);
    armTimeout(reply);
}

void OnlineLookup::loadRelease(const QString &source, const QString &releaseId) {
    QUrl url;
    QUrlQuery query;
    if (source == "Discogs") {
        url = endpoint(m_discogsUrl, "/releases/" + QUrl::toPercentEncoding(releaseId));
    } else {
        url = endpoint(m_musicbrainzUrl, "/release/" + QUrl::toPercentEncoding(releaseId));
        query.addQueryItem("fmt", "json");
        query.addQueryItem("inc", "recordings");
        url.setQuery(query);
    }

    auto *reply = m_manager.get(requestFor(url, source));
    reply->setProperty("kind", "release");
    reply->setProperty("source", source);
    reply->setProperty("releaseId", releaseId);
    connect(reply, &QNetworkReply::finished, this, &OnlineLookup::onFinished);
    armTimeout(reply);
}

void OnlineLookup::fetchCover(int albumId, const QUrl &url) {
    if (!url.isValid() || (url.scheme() != "http" && url.scheme() != "https")) {
        emit coverFetched(albumId, url, {}, tr("Cover URL must use HTTP or HTTPS"));
        return;
    }
    // Cover images are public even when the metadata came from an authenticated
    // API, but a Discogs host still gets its configured token.
    const QString source = url.host().contains("discogs", Qt::CaseInsensitive) ? "Discogs" : "";
    auto *reply = m_manager.get(requestFor(url, source));
    reply->setProperty("kind", "cover");
    reply->setProperty("albumId", albumId);
    reply->setProperty("coverUrl", url);
    connect(reply, &QNetworkReply::finished, this, &OnlineLookup::onFinished);
    armTimeout(reply);
}

bool OnlineLookup::isImageData(const QByteArray &data) {
    return data.startsWith(QByteArrayLiteral("\x89PNG\r\n\x1a\n"))
        || data.startsWith(QByteArrayLiteral("\xff\xd8\xff"))
        || data.startsWith(QByteArrayLiteral("GIF8"))
        || (data.size() >= 12 && data.startsWith(QByteArrayLiteral("RIFF"))
            && data.mid(8, 4) == QByteArrayLiteral("WEBP"))
        || data.trimmed().startsWith(QByteArrayLiteral("<svg"));
}

void OnlineLookup::onFinished() {
    auto *reply = qobject_cast<QNetworkReply *>(sender());
    if (!reply)
        return;

    const QString kind = reply->property("kind").toString();
    const QString source = reply->property("source").toString();
    const QByteArray data = reply->readAll();
    QString error;
    if (reply->error() != QNetworkReply::NoError) {
        error = reply->errorString();
    } else if (const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
               status >= 400) {
        error = tr("HTTP %1").arg(status);
    }

    if (kind == "cover") {
        QString coverError = error;
        if (coverError.isEmpty() && !isImageData(data))
            coverError = tr("No image at this URL");
        const int fetchedAlbumId = reply->property("albumId").toInt();
        const QUrl fetchedUrl = reply->property("coverUrl").toUrl();
        reply->deleteLater();
        emit coverFetched(fetchedAlbumId, fetchedUrl,
                          coverError.isEmpty() ? data : QByteArray(), coverError);
        return;
    }

    QVariantList releases;
    QVariantList tracks;
    QVariantMap release;
    if (error.isEmpty()) {
        bool ok = false;
        if (kind == "search") {
            releases = parseSearch(source, data, &ok, &error);
        } else {
            parseRelease(source, data, &release, &tracks, &ok, &error);
            // MusicBrainz JSON has no image; the Cover Art Archive does, and
            // its release id is the same one used for the metadata request.
            if (source == "MusicBrainz" && ok) {
                const QString releaseId = reply->property("releaseId").toString();
                if (!releaseId.isEmpty() && !release.contains("coverUrl")) {
                    release.insert("coverUrl", endpoint(m_coverArtUrl,
                        "/" + QUrl::toPercentEncoding(releaseId) + "/front-500").toString());
                }
            }
        }
        if (!ok && error.isEmpty())
            error = tr("Could not read the service response");
    }
    reply->deleteLater();

    if (kind == "search")
        emit searchFinished(releases, error);
    else
        emit releaseFinished(release, tracks, error);
}

QString OnlineLookup::stripArtist(const QString &title) {
    const int split = title.indexOf(" - ");
    return split < 0 ? title : title.mid(split + 3);
}

QString OnlineLookup::normalizePlaytime(const QString &duration) {
    QString text = duration.section('.', 0, 0).trimmed();
    const QStringList parts = text.split(':', Qt::KeepEmptyParts);
    if (parts.size() != 2)
        return "0:00";
    bool ok = false;
    const int minutes = parts[0].toInt(&ok);
    if (!ok)
        return "0:00";
    const int seconds = parts[1].toInt(&ok);
    if (!ok || seconds < 0 || seconds > 59)
        return "0:00";
    return QString("%1:%2").arg(minutes).arg(seconds, 2, 10, QChar('0'));
}

QString OnlineLookup::formatPlaytime(qint64 milliseconds) {
    if (milliseconds <= 0)
        return "0:00";
    const qint64 seconds = milliseconds / 1000;
    return QString("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QChar('0'));
}

QString OnlineLookup::normalizeFeature(const QString &text) {
    const QString value = text.trimmed();
    if (value.isEmpty())
        return QString();
    const QString lower = value.toLower();
    if (lower.contains("180g"))
        return "180g vinyl";
    if (lower.contains("200g"))
        return "200g vinyl";
    if (lower == "lp" || lower == "album" || lower == "single" || lower == "ep"
        || lower == "cd" || lower == "vinyl" || lower == "record")
        return QString();
    return value;
}

QStringList OnlineLookup::uniqueFeatures(const QStringList &features) {
    QStringList result;
    for (const QString &feature : features)
        if (!feature.isEmpty() && !result.contains(feature, Qt::CaseInsensitive))
            result << feature;
    return result;
}

void OnlineLookup::sideAndPlacement(int trackNumber, int total, QString *side, int *placement) {
    const int middle = (total + 1) / 2;
    *side = trackNumber <= middle ? "A" : "B";
    *placement = 1;
    for (int previous = 1; previous < trackNumber; ++previous) {
        const QString previousSide = previous <= middle ? "A" : "B";
        if (previousSide == *side)
            ++*placement;
    }
}

QVariantList OnlineLookup::parseSearch(const QString &source, const QByteArray &data,
                                       bool *ok, QString *error) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        *error = parseError.errorString();
        return {};
    }

    QVariantList result;
    // The Python app shows one release per title/year, newest first.
    QMap<QString, qsizetype> seen;
    if (source == "Discogs") {
        const QJsonArray entries = document.object().value("results").toArray();
        for (const QJsonValue &entry : entries) {
            const QJsonObject object = entry.toObject();
            QString title = stripArtist(object.value("title").toString());
            if (title.isEmpty())
                continue;
            QStringList formats;
            for (const QJsonValue &format : object.value("format").toArray())
                formats << format.toString();
            const QString joined = formats.join(' ').toLower();
            if (joined.contains("7\"") || joined.contains("single"))
                continue;
            const int year = object.value("year").toInt();
            const QString key = title + "|" + QString::number(year);
            if (seen.contains(key))
                continue;
            QVariantMap item;
            item["id"] = idString(object.value("id"));
            item["title"] = title;
            item["year"] = year;
            item["format"] = formats.isEmpty() ? QString("Unknown") : formats.first();
            item["tracks"] = 0;
            item["source"] = source;
            seen.insert(key, result.size());
            result << item;
        }
    } else {
        for (const QJsonValue &entry : document.object().value("releases").toArray()) {
            const QJsonObject object = entry.toObject();
            if (object.value("status").toString() != "Official")
                continue;
            const QJsonObject group = object.value("release-group").toObject();
            if (group.value("primary-type").toString() == "Single")
                continue;
            const QString title = object.value("title").toString();
            if (title.isEmpty())
                continue;
            int tracks = 0;
            QString format = "Unknown";
            for (const QJsonValue &medium : object.value("media").toArray()) {
                const QJsonObject mediumObject = medium.toObject();
                tracks += mediumObject.value("track-count").toInt();
                if (format == "Unknown" && !mediumObject.value("format").toString().isEmpty())
                    format = mediumObject.value("format").toString();
            }
            if (tracks <= 2)
                continue;
            const int year = object.value("date").toString().section('-', 0, 0).toInt();
            const QString key = title + "|" + QString::number(year);
            QVariantMap item;
            item["id"] = idString(object.value("id"));
            item["title"] = title;
            item["year"] = year;
            item["format"] = format;
            item["tracks"] = tracks;
            item["source"] = source;
            if (seen.contains(key)) {
                const qsizetype previous = seen.value(key);
                if (tracks <= result.at(previous).toMap().value("tracks").toInt())
                    continue;
                result.replace(previous, item);
                continue;
            }
            seen.insert(key, result.size());
            result << item;
        }
    }

    std::sort(result.begin(), result.end(), [](const QVariant &left, const QVariant &right) {
        const QVariantMap a = left.toMap(), b = right.toMap();
        const int yearA = a.value("year").toInt(), yearB = b.value("year").toInt();
        if (yearA != yearB)
            return yearA > yearB;
        return a.value("title").toString() < b.value("title").toString();
    });
    *ok = true;
    return result;
}

QVariantList OnlineLookup::discogsTracks(const QJsonArray &tracklist, const QString &album) {
    QVariantList tracks;
    const int total = tracklist.size();
    int number = 0;
    for (const QJsonValue &entry : tracklist) {
        const QJsonObject object = entry.toObject();
        const QString title = object.value("title").toString();
        if (title.isEmpty())
            continue;
        ++number;
        QString side;
        int placement = 1;
        sideAndPlacement(number, total, &side, &placement);
        QVariantMap track;
        track["title"] = title;
        track["album"] = album;
        track["disc"] = 1;
        track["side"] = side;
        track["placement"] = placement;
        track["playtime"] = normalizePlaytime(object.value("duration").toString());
        tracks << track;
    }
    return tracks;
}

QVariantList OnlineLookup::musicbrainzTracks(const QJsonArray &media, const QString &album) {
    QVariantList tracks;
    int disc = 1;
    for (const QJsonValue &entry : media) {
        const QJsonArray entries = entry.toObject().value("tracks").toArray();
        const int total = entries.size();
        int number = 0;
        for (const QJsonValue &item : entries) {
            const QJsonObject object = item.toObject();
            const QJsonObject recording = object.value("recording").toObject();
            QString title = recording.value("title").toString();
            if (title.isEmpty())
                title = object.value("title").toString();
            if (title.isEmpty())
                continue;
            ++number;
            QString side;
            int placement = 1;
            sideAndPlacement(number, total, &side, &placement);
            QVariantMap track;
            track["title"] = title;
            track["album"] = album;
            track["disc"] = disc;
            track["side"] = side;
            track["placement"] = placement;
            track["playtime"] = formatPlaytime(recording.value("length").toVariant().toLongLong());
            tracks << track;
        }
        ++disc;
    }
    return tracks;
}

void OnlineLookup::parseRelease(const QString &source, const QByteArray &data,
                                QVariantMap *release, QVariantList *tracks,
                                bool *ok, QString *error) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        *error = parseError.errorString();
        return;
    }
    const QJsonObject object = document.object();
    QStringList features;

    if (source == "Discogs") {
        const QString title = stripArtist(object.value("title").toString());
        QString catalog;
        const QJsonArray labels = object.value("labels").toArray();
        if (!labels.isEmpty())
            catalog = labels.first().toObject().value("catno").toString();
        QString cover;
        const QJsonArray images = object.value("images").toArray();
        for (const QJsonValue &image : images) {
            const QJsonObject imageObject = image.toObject();
            const QString uri = imageObject.value("uri").toString();
            if (imageObject.value("type").toString() == "primary" && !uri.isEmpty()) {
                cover = uri;
                break;
            }
            if (cover.isEmpty())
                cover = uri.isEmpty() ? imageObject.value("uri150").toString() : uri;
        }
        release->insert("coverUrl", cover);
        for (const QJsonValue &format : object.value("formats").toArray()) {
            const QJsonObject formatObject = format.toObject();
            for (const QJsonValue &description : formatObject.value("descriptions").toArray())
                features << normalizeFeature(description.toString());
        }
        for (const QJsonValue &style : object.value("styles").toArray())
            features << normalizeFeature(style.toString());
        release->insert("title", title);
        release->insert("year", object.value("year").toInt());
        release->insert("catalog", catalog);
        release->insert("features", uniqueFeatures(features).join(", "));
        *tracks = discogsTracks(object.value("tracklist").toArray(), title);
    } else {
        const QString title = object.value("title").toString();
        QString catalog;
        const QJsonArray labelInfo = object.value("label-info").toArray();
        if (!labelInfo.isEmpty())
            catalog = labelInfo.first().toObject().value("catalog-number").toString();
        const QJsonArray media = object.value("media").toArray();
        for (const QJsonValue &medium : media) {
            const QString format = normalizeFeature(medium.toObject().value("format").toString());
            if (!format.isEmpty())
                features << format;
        }
        release->insert("title", title);
        release->insert("year", object.value("date").toString().section('-', 0, 0).toInt());
        release->insert("catalog", catalog);
        release->insert("features", uniqueFeatures(features).join(", "));
        *tracks = musicbrainzTracks(media, title);
    }

    release->insert("id", idString(object.value("id")));
    release->insert("source", source);
    *ok = true;
}
