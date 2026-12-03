#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <QtTest>

#include "appconfig.h"
#include "backend.h"
#include "onlinelookup.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// A real 1x1 PNG, so the cover tests exercise image bytes rather than a string.
QByteArray coverPng() {
    return QByteArray::fromHex(
        "89504e470d0a1a0a0000000d4948445200000001000000010802000000907753de"
        "0000000c49444154789c63f8cfc0000003010100c9fe92ef0000000049454e44"
        "ae426082");
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A ListView's delegates are items, not QObject children; find one by the
// model's itemId so a test can click exactly the row it means.
QQuickItem *delegateWithId(QQuickItem *from, int id) {
    if (from->property("itemId").isValid() && from->property("itemId").toInt() == id)
        return from;
    for (auto *child : from->childItems())
        if (auto *found = delegateWithId(child, id))
            return found;
    return nullptr;
}

void clickItem(QQuickWindow *window, QQuickItem *target) {
    const QPointF center = target->mapToScene(QPointF(target->width() / 2, target->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center.toPoint());
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

class EnvGuard {
public:
    EnvGuard(const char *name, const QByteArray &value)
        : m_name(name), m_old(qgetenv(name)), m_had(!m_old.isEmpty()) {
        qputenv(m_name, value);
    }
    ~EnvGuard() {
        if (m_had)
            qputenv(m_name, m_old);
        else
            qunsetenv(m_name);
    }

private:
    const char *m_name;
    QByteArray m_old;
    bool m_had;
};

// A tiny HTTP server for the lookup classes. Tests get real QNetworkAccessManager
// behaviour (URLs, headers, async signals) without reaching the internet.
class StubLookupServer {
public:
    StubLookupServer() {
        QObject::connect(&m_server, &QTcpServer::newConnection, [this] {
            while (m_server.hasPendingConnections()) {
                auto *socket = m_server.nextPendingConnection();
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    if (socket->property("responded").toBool())
                        return;
                    QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                    const qsizetype end = request.indexOf("\r\n\r\n");
                    if (end < 0) {
                        socket->setProperty("request", request);
                        return;
                    }
                    socket->setProperty("responded", true);
                    m_lastRequest = request;
                    const QString line = QString::fromLatin1(request.left(end).split('\n').first()).trimmed();
                    m_lastPath = line.split(' ', Qt::SkipEmptyParts).value(1);

                    const QByteArray body = responseFor(m_lastPath);
                    const QByteArray response = "HTTP/1.1 200 OK\r\n"
                        "Content-Type: application/json\r\n"
                        "Connection: close\r\n"
                        "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
                    socket->write(response);
                    socket->flush();
                    socket->disconnectFromHost();
                });
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        m_server.listen(QHostAddress::LocalHost, 0);
    }

    bool listening() const { return m_server.isListening(); }
    QUrl baseUrl() const {
        return QUrl(QString("http://127.0.0.1:%1").arg(m_server.serverPort()));
    }
    QString lastPath() const { return m_lastPath; }
    QByteArray lastRequest() const { return m_lastRequest; }

private:
    static QByteArray json(const QJsonObject &object) {
        return QJsonDocument(object).toJson(QJsonDocument::Compact);
    }

    static QByteArray discogsSearch() {
        return json(QJsonObject{{"results", QJsonArray{
            QJsonObject{{"id", 123}, {"title", "Pink Floyd - The Wall"},
                        {"year", 1979}, {"format", QJsonArray{"Vinyl", "LP"}}},
            QJsonObject{{"id", 456}, {"title", "Pink Floyd - The Wall"},
                        {"year", 1979}, {"format", QJsonArray{"Vinyl", "LP"}}},
            QJsonObject{{"id", 789}, {"title", "Pink Floyd - Another Brick"},
                        {"year", 1979}, {"format", QJsonArray{"7\"", "Single"}}}
        }}});
    }

    static QByteArray discogsRelease() {
        return json(QJsonObject{
            {"title", "Pink Floyd - The Wall"},
            {"year", 1979},
            {"labels", QJsonArray{QJsonObject{{"catno", "SMAL 1"}}}},
            {"formats", QJsonArray{QJsonObject{
                {"descriptions", QJsonArray{"180g Vinyl", "Gatefold", "LP"}}}}},
            {"styles", QJsonArray{"Progressive Rock"}},
            {"images", QJsonArray{QJsonObject{
                {"type", "primary"}, {"uri", "https://example.invalid/cover.jpg"}}}},
            {"tracklist", QJsonArray{
                QJsonObject{{"title", "In the Flesh?"}, {"duration", "3:16.000"}},
                QJsonObject{{"title", "The Thin Ice"}, {"duration", "2:27"}},
                QJsonObject{{"title", "Another Brick in the Wall"}, {"duration", "4:00"}},
                QJsonObject{{"title", "Goodbye Blue Sky"}, {"duration", "2:45"}}
            }}
        });
    }

    static QByteArray musicbrainzSearch() {
        return json(QJsonObject{{"releases", QJsonArray{
            QJsonObject{{"id", "mb-1"}, {"title", "The Wall"}, {"date", "1979-11-30"},
                        {"status", "Official"},
                        {"release-group", QJsonObject{{"primary-type", "Album"}}},
                        {"media", QJsonArray{QJsonObject{{"format", "Vinyl"}, {"track-count", 4}}}}},
            QJsonObject{{"id", "mb-2"}, {"title", "The Wall"}, {"date", "1979-11-30"},
                        {"status", "Official"},
                        {"release-group", QJsonObject{{"primary-type", "Album"}}},
                        {"media", QJsonArray{QJsonObject{{"format", "Vinyl"}, {"track-count", 2}}}}},
            QJsonObject{{"id", "mb-other"}, {"title", "Ummagumma"}, {"date", "1969-11-07"},
                        {"status", "Official"},
                        {"release-group", QJsonObject{{"primary-type", "Album"}}},
                        {"media", QJsonArray{QJsonObject{{"format", "Vinyl"}, {"track-count", 4}}}}},
            QJsonObject{{"id", "mb-bootleg"}, {"title", "Bootleg"}, {"date", "1980-01-01"},
                        {"status", "Bootleg"},
                        {"release-group", QJsonObject{{"primary-type", "Album"}}},
                        {"media", QJsonArray{QJsonObject{{"format", "Vinyl"}, {"track-count", 8}}}}},
            QJsonObject{{"id", "mb-single"}, {"title", "Another Brick"}, {"date", "1979-01-01"},
                        {"status", "Official"},
                        {"release-group", QJsonObject{{"primary-type", "Single"}}},
                        {"media", QJsonArray{QJsonObject{{"format", "Vinyl"}, {"track-count", 2}}}}}
        }}});
    }

    static QByteArray musicbrainzRelease() {
        const auto track = [](const QString &title, int length) {
            return QJsonObject{{"title", title},
                               {"recording", QJsonObject{{"title", title}, {"length", length}}}};
        };
        return json(QJsonObject{
            {"title", "The Wall"},
            {"date", "1979-11-30"},
            {"label-info", QJsonArray{QJsonObject{{"catalog-number", "SMAL 1"}}}},
            {"media", QJsonArray{
                QJsonObject{{"format", "180g Vinyl"}, {"tracks", QJsonArray{
                    track("In the Flesh?", 196000), track("The Thin Ice", 167000)}}},
                QJsonObject{{"format", "180g Vinyl"}, {"tracks", QJsonArray{
                    track("Another Brick in the Wall", 240000), track("Goodbye Blue Sky", 165000)}}}
            }}
        });
    }

    static QByteArray responseFor(const QString &path) {
        if (path.startsWith("/database/search"))
            return discogsSearch();
        if (path.startsWith("/releases/"))
            return discogsRelease();
        if (path.startsWith("/ws/2/release/"))
            return musicbrainzRelease();
        if (path.startsWith("/ws/2/release?"))
            return musicbrainzSearch();
        if (path.contains("broken"))
            return json(QJsonObject{});
        if (path.startsWith("/caa/release/") || path.startsWith("/covers/"))
            return coverPng();
        return json(QJsonObject{});
    }

    QTcpServer m_server;
    QByteArray m_lastRequest;
    QString m_lastPath;
};

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class VinylRecordsTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void defaultDatabasePathUsesTheGuiLocation() {
        struct Restore {
            QByteArray home = qgetenv("HOME");
            QByteArray db = qgetenv("VINYL_DB");
            ~Restore() {
                if (home.isEmpty()) qunsetenv("HOME"); else qputenv("HOME", home);
                if (db.isEmpty()) qunsetenv("VINYL_DB"); else qputenv("VINYL_DB", db);
            }
        } restore;

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("HOME", dir.path().toUtf8());
        qunsetenv("VINYL_DB");
        QCOMPARE(Backend::defaultDatabasePath(),
                 QDir::cleanPath(dir.path() + "/.local/share/omarchy-vinyl/vinyl.db"));
    }

    void guiConfigReadsDatabaseAndLookupSettings() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        EnvGuard home("HOME", dir.path().toUtf8());
        EnvGuard database("VINYL_DB", "");
        EnvGuard token("DISCOGS_TOKEN", "");
        EnvGuard agent("MUSICBRAINZ_USER_AGENT", "");
        QVERIFY(QDir().mkpath(dir.path() + "/.config/omarchy-vinyl"));
        QVERIFY(write(dir.path() + "/.config/omarchy-vinyl/config.toml",
                      "# discogs_token = \"ignored\"\n"
                      "discogs_token = 'from-config'\n"
                      "musicbrainz_user_agent = \"VinylTests/1.0\"\n"
                      "database_path = \"~/records/my copy.db\"\n"));

        QCOMPARE(AppConfig::path(),
                 QDir::cleanPath(dir.path() + "/.config/omarchy-vinyl/config.toml"));
        QCOMPARE(AppConfig::value("discogs_token"), QString("from-config"));
        QCOMPARE(AppConfig::value("musicbrainz_user_agent"), QString("VinylTests/1.0"));
        QCOMPARE(AppConfig::databasePath(),
                 QDir::cleanPath(dir.path() + "/records/my copy.db"));
    }

    void backendStartsEmpty() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("vinyl.db"));
        QCOMPARE(backend.artistCount(), 0);
        QCOMPARE(backend.albumCount(), 0);
        QCOMPARE(backend.trackCount(), 0);
        // The "All artists" row is always there.
        QCOMPARE(backend.artistsModel()->rowCount(), 1);
    }

    void backendAddsArtistsAlbumsAndTracks() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("Pink Floyd"));
        const int artistId = backend.artist().value("itemId").toInt();
        QCOMPARE(backend.artistCount(), 1);
        QCOMPARE(backend.artist().value("name").toString(), QString("Pink Floyd"));

        QVERIFY(backend.createAlbum(artistId, "The Dark Side of the Moon", 1973, "SMAL 1",
                                    "180g vinyl, gatefold"));
        const int albumId = backend.album().value("itemId").toInt();
        QCOMPARE(backend.albumCount(), 1);
        QCOMPARE(backend.album().value("title").toString(), QString("The Dark Side of the Moon"));
        QCOMPARE(backend.album().value("features").toString(), QString("180g vinyl, gatefold"));

        QVERIFY(backend.createSong(albumId, "Speak to Me", 1, "A", 1, "1:30"));
        const int songId = backend.track().value("itemId").toInt();
        QCOMPARE(backend.trackCount(), 1);
        QCOMPARE(backend.songsModel()->rowCount(), 1);
        QCOMPARE(backend.track().value("title").toString(), QString("Speak to Me"));
        QCOMPARE(backend.track().value("side").toString(), QString("A"));
        QVERIFY(songId > 0);
    }

    void backendSearchesAcrossArtistsTitlesAndTracks() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("The Beatles"));
        QVERIFY(backend.createAlbum(backend.artist().value("itemId").toInt(), "Abbey Road", 1969, "", ""));
        QVERIFY(backend.createArtist("Frank Zappa"));
        QVERIFY2(backend.createAlbum(backend.artist().value("itemId").toInt(), "Hot Rats", 1969, "", ""),
                 qPrintable(backend.message()));
        QCOMPARE(backend.albumCount(), 2);

        backend.setSearchText("Abbey");
        QCOMPARE(backend.albumsModel()->rowCount(), 1);
        QCOMPARE(backend.album().value("title").toString(), QString("Abbey Road"));
        backend.setSearchText("Zappa");
        QCOMPARE(backend.albumsModel()->rowCount(), 1);
        QCOMPARE(backend.album().value("title").toString(), QString("Hot Rats"));
        backend.setSearchText("");
        QCOMPARE(backend.albumsModel()->rowCount(), 2);
    }

    void backendSortsSelectedArtistAlbumsLatestFirst() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("Pink Floyd"));
        const int pinkId = backend.artist().value("itemId").toInt();
        QVERIFY(backend.createAlbum(pinkId, "The Dark Side of the Moon", 1973, "", ""));
        QVERIFY(backend.createAlbum(pinkId, "Animals", 1977, "", ""));
        QVERIFY(backend.createAlbum(pinkId, "The Wall", 1979, "", ""));
        QVERIFY(backend.createAlbum(pinkId, "Atom Heart Mother", 1970, "", ""));
        QVERIFY(backend.createAlbum(pinkId, "A Saucerful of Secrets", 1968, "", ""));
        QVERIFY(backend.createAlbum(pinkId, "Obscured by Clouds", 1972, "", ""));
        QVERIFY(backend.createAlbum(pinkId, "Meddle", 1971, "", ""));
        // Same release year breaks ties alphabetically by title.
        QVERIFY(backend.createArtist("The Beatles"));
        const int beatlesId = backend.artist().value("itemId").toInt();
        QVERIFY(backend.createAlbum(beatlesId, "Yellow Submarine", 1969, "", ""));
        QVERIFY(backend.createAlbum(beatlesId, "Abbey Road", 1969, "", ""));
        QVERIFY(backend.createAlbum(beatlesId, "Let It Be", 1970, "", ""));

        backend.selectArtist(pinkId);
        auto *albums = backend.albumsModel();
        QCOMPARE(albums->rowCount(), 7);
        const QStringList expectedPink{"The Wall", "Animals", "The Dark Side of the Moon",
                                       "Obscured by Clouds", "Meddle", "Atom Heart Mother",
                                       "A Saucerful of Secrets"};
        for (int i = 0; i < expectedPink.size(); ++i)
            QCOMPARE(albums->index(i, 0).data(RecordListModel::TitleRole).toString(),
                     expectedPink.at(i));
        QCOMPARE(backend.album().value("title").toString(), QString("The Wall"));

        backend.selectArtist(beatlesId);
        QCOMPARE(albums->rowCount(), 3);
        const QStringList expectedBeatles{"Let It Be", "Abbey Road", "Yellow Submarine"};
        for (int i = 0; i < expectedBeatles.size(); ++i)
            QCOMPARE(albums->index(i, 0).data(RecordListModel::TitleRole).toString(),
                     expectedBeatles.at(i));

        // "All artists" keeps sorting by artist name, then album title.
        backend.selectArtist(-1);
        QCOMPARE(albums->rowCount(), 10);
        QCOMPARE(albums->index(0, 0).data(RecordListModel::TitleRole).toString(),
                 QString("A Saucerful of Secrets"));
        QCOMPARE(albums->index(7, 0).data(RecordListModel::TitleRole).toString(),
                 QString("Abbey Road"));
    }

    void backendEditsAndDeletesTheCollection() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("Pink Floyd"));
        const int artistId = backend.artist().value("itemId").toInt();
        QVERIFY(backend.renameArtist(artistId, "Pink Floyd!"));
        QCOMPARE(backend.artist().value("name").toString(), QString("Pink Floyd!"));

        QVERIFY(backend.createAlbum(artistId, "The Wall", 1979, "", ""));
        const int albumId = backend.album().value("itemId").toInt();
        QVERIFY(backend.updateAlbum(albumId, artistId, "The Wall (Remaster)", 1979, "EMS 1", "180g"));
        QCOMPARE(backend.album().value("title").toString(), QString("The Wall (Remaster)"));
        QCOMPARE(backend.album().value("catalog").toString(), QString("EMS 1"));

        QVERIFY(backend.createSong(albumId, "In the Flesh?", 1, "A", 1, "3:16"));
        const int songId = backend.track().value("itemId").toInt();
        QVERIFY(backend.updateSong(songId, "In the Flesh", 1, "B", 2, "3:00"));
        QCOMPARE(backend.track().value("title").toString(), QString("In the Flesh"));
        QCOMPARE(backend.track().value("side").toString(), QString("B"));
        QVERIFY(backend.deleteAlbum(albumId));
        QCOMPARE(backend.albumCount(), 0);
        QCOMPARE(backend.trackCount(), 0);
        QVERIFY(backend.deleteArtist(artistId));
        QCOMPARE(backend.artistCount(), 0);
    }

    void backendRefusesBadInputAndProtectedArtists() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(!backend.createArtist("   "));
        QCOMPARE(backend.message(), QString("Artist name is required"));

        QVERIFY(backend.createArtist("Pink Floyd"));
        const int artistId = backend.artist().value("itemId").toInt();
        QVERIFY(!backend.createAlbum(artistId, "", 1973, "", ""));
        QCOMPARE(backend.message(), QString("Album title is required"));
        QVERIFY(!backend.createAlbum(artistId, "Old album", 1899, "", ""));
        QCOMPARE(backend.message(), QString("Release year must be 1900 or later"));

        QVERIFY(backend.createAlbum(artistId, "The Wall", 1979, "", ""));
        const int albumId = backend.album().value("itemId").toInt();
        QVERIFY(!backend.deleteArtist(artistId));
        QCOMPARE(backend.message(), QString("Delete its albums first"));
        QVERIFY(!backend.createSong(albumId, "In the Flesh?", 1, "C", 1, "3:16"));
        QCOMPARE(backend.message(), QString("Side must be A or B"));
    }

    void backendImportsAndReplacesTrackLists() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("Pink Floyd"));
        QVERIFY(backend.createAlbum(backend.artist().value("itemId").toInt(),
                                    "The Wall", 1979, "", ""));
        const int albumId = backend.album().value("itemId").toInt();

        QVariantList songs;
        songs << QVariantMap{{"title", "In the Flesh?"}, {"disc", 1},
                             {"side", "A"}, {"placement", 1}, {"playtime", "3:16"}};
        songs << QVariantMap{{"title", "The Thin Ice"}, {"disc", 1},
                             {"side", "A"}, {"placement", 2}, {"playtime", "2:27"}};
        QVERIFY2(backend.setSongs(albumId, songs), qPrintable(backend.message()));
        QCOMPARE(backend.trackCount(), 2);
        QCOMPARE(backend.songsModel()->rowCount(), 2);
        QCOMPARE(backend.songsModel()->index(0, 0).data(RecordListModel::TitleRole).toString(),
                 QString("In the Flesh?"));

        QVariantList invalid = songs;
        QVariantMap bad = invalid.at(1).toMap();
        bad["side"] = "C";
        invalid.replace(1, bad);
        QVERIFY(!backend.setSongs(albumId, invalid));
        QCOMPARE(backend.message(), QString("Side must be A or B"));
        QCOMPARE(backend.trackCount(), 2);
        QCOMPARE(backend.songsModel()->index(1, 0).data(RecordListModel::TitleRole).toString(),
                 QString("The Thin Ice"));

        QVariantList replacement;
        replacement << QVariantMap{{"title", "Goodbye Blue Sky"}, {"disc", 1},
                                   {"side", "B"}, {"placement", 1}, {"playtime", "2:45"}};
        QVERIFY(backend.setSongs(albumId, replacement));
        QCOMPARE(backend.trackCount(), 1);
        QCOMPARE(backend.songsModel()->index(0, 0).data(RecordListModel::TitleRole).toString(),
                 QString("Goodbye Blue Sky"));
    }

    void backendStoresAndClearsAlbumCovers() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("Pink Floyd"));
        const int artistId = backend.artist().value("itemId").toInt();
        QVERIFY(backend.createAlbum(artistId, "The Wall", 1979, "", ""));
        const int albumId = backend.album().value("itemId").toInt();

        QVERIFY(!backend.setAlbumCoverData(albumId, QByteArray()));
        QCOMPARE(backend.message(), QString("Cover image is empty"));
        QVERIFY(!backend.setAlbumCoverData(0, coverPng()));
        QCOMPARE(backend.message(), QString("Select an album first"));
        QVERIFY(backend.setAlbumCoverData(albumId, coverPng()));
        QVERIFY(backend.hasCover());
        QVERIFY(backend.coverImageUrl().isLocalFile());
        const QString cached = backend.coverImageUrl().toLocalFile();
        QVERIFY(QFile::exists(cached));
        QFile cachedFile(cached);
        QVERIFY(cachedFile.open(QIODevice::ReadOnly));
        QCOMPARE(cachedFile.readAll(), coverPng());
        QCOMPARE(backend.message(), QString("Cover added"));

        QVERIFY(write(dir.filePath("source.png"), coverPng()));
        QVERIFY(backend.setAlbumCoverFromFile(albumId, dir.filePath("source.png")));
        QCOMPARE(backend.message(), QString("Cover updated"));
        QVERIFY(!backend.setAlbumCoverFromFile(albumId, ""));
        QCOMPARE(backend.message(), QString("Cover file is required"));
        QVERIFY(!backend.setAlbumCoverFromFile(albumId, dir.filePath("missing.png")));
        QCOMPARE(backend.message(), QString("Could not read the cover file"));

        QVERIFY(backend.createAlbum(artistId, "The Dark Side of the Moon", 1973, "", ""));
        QVERIFY(!backend.hasCover());
        backend.selectAlbum(albumId);
        QVERIFY(backend.hasCover());
        QVERIFY(backend.clearAlbumCover(albumId));
        QVERIFY(!backend.hasCover());
        QCOMPARE(backend.message(), QString("Cover removed"));
        QCOMPARE(backend.albumCount(), 2);
        QCOMPARE(backend.trackCount(), 0);

        // A fresh connection reads the BLOB back from the migrated database.
        QVERIFY(backend.setAlbumCoverData(albumId, coverPng()));
        Backend reopened(dir.filePath("vinyl.db"));
        reopened.selectAlbum(albumId);
        QVERIFY(reopened.hasCover());
        QCOMPARE(reopened.albumCount(), 2);
    }

    void backendExportsAndImportsTheWholeCollection() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("Pink Floyd"));
        const int artistId = backend.artist().value("itemId").toInt();
        QVERIFY(backend.createAlbum(artistId, "The Wall", 1979, "SMAL 1", "180g vinyl"));
        const int albumId = backend.album().value("itemId").toInt();
        QVERIFY(backend.createSong(albumId, "In the Flesh?", 1, "A", 1, "3:16"));
        QVERIFY(backend.setAlbumCoverData(albumId, coverPng()));

        const QUrl exported = QUrl::fromLocalFile(dir.filePath("collection.zip"));
        QCOMPARE(backend.defaultExportFileUrl().fileName(),
                 QString("vinyl-export-%1.zip").arg(QDate::currentDate().toString("yyyy-MM-dd")));
        QVERIFY(backend.exportCollection(exported));
        QCOMPARE(backend.message(), QString("Collection exported"));
        QVERIFY(QFile::exists(exported.toLocalFile()));
        QFile zipFile(exported.toLocalFile());
        QVERIFY(zipFile.open(QIODevice::ReadOnly));
        QCOMPARE(zipFile.read(2), QByteArray("PK"));
        zipFile.close();

        // Import replaces what the second collection already had, covers and
        // all, so the two machines end up with the same library.
        Backend other(dir.filePath("other.db"));
        QVERIFY(other.createArtist("Old artist"));
        QCOMPARE(other.artistCount(), 1);
        QVERIFY(other.importCollection(exported));
        QCOMPARE(other.message(), QString("Collection imported"));
        QCOMPARE(other.artistCount(), 1);
        QCOMPARE(other.albumCount(), 1);
        QCOMPARE(other.trackCount(), 1);
        const int importedArtistId =
            other.artistsModel()->data(other.artistsModel()->index(1, 0), other.itemIdRole()).toInt();
        other.selectArtist(importedArtistId);
        QCOMPARE(other.artist().value("name").toString(), QString("Pink Floyd"));
        other.selectAlbum(other.album().value("itemId").toInt());
        QCOMPARE(other.album().value("title").toString(), QString("The Wall"));
        QCOMPARE(other.album().value("year").toInt(), 1979);
        QCOMPARE(other.album().value("catalog").toString(), QString("SMAL 1"));
        QCOMPARE(other.track().value("title").toString(), QString("In the Flesh?"));
        QVERIFY(other.hasCover());
        QCOMPARE(other.coverImageUrl().toString().isEmpty(), false);
    }

    void backendMergesImportedCollection() {
        QTemporaryDir dir;
        Backend source(dir.filePath("source.db"));
        QVERIFY(source.createArtist("Miles Davis"));
        const int srcMilesId = source.artist().value("itemId").toInt();
        QVERIFY(source.createAlbum(srcMilesId, "Kind of Blue", 1959, "CL 1355", ""));
        const int srcBlueId = source.album().value("itemId").toInt();
        QVERIFY(source.createSong(srcBlueId, "So What", 1, "A", 1, "9:22"));
        QVERIFY(source.createSong(srcBlueId, "Freddie Freeloader", 1, "A", 2, "9:46"));
        QVERIFY(source.createAlbum(srcMilesId, "Bitches Brew", 1970, "GP 26", ""));
        const int srcBrewId = source.album().value("itemId").toInt();
        QVERIFY(source.createSong(srcBrewId, "Pharaoh's Dance", 1, "A", 1, "20:05"));

        QVERIFY(source.createArtist("Pink Floyd"));
        const int srcFloydId = source.artist().value("itemId").toInt();
        QVERIFY(source.createAlbum(srcFloydId, "The Wall", 1979, "SMAL 1", ""));
        const int srcWallId = source.album().value("itemId").toInt();
        QVERIFY(source.createSong(srcWallId, "In the Flesh?", 1, "A", 1, "3:16"));

        const QUrl exported = QUrl::fromLocalFile(dir.filePath("merge.zip"));
        QVERIFY(source.exportCollection(exported));

        Backend target(dir.filePath("target.db"));
        QVERIFY(target.createArtist("Miles Davis"));
        const int dstMilesId = target.artist().value("itemId").toInt();
        QVERIFY(target.createAlbum(dstMilesId, "Kind of Blue", 1959, "CL 1355", ""));
        const int dstBlueId = target.album().value("itemId").toInt();
        QVERIFY(target.createSong(dstBlueId, "So What", 1, "A", 1, "9:22"));

        QVERIFY(target.importCollection(exported, true));
        QCOMPARE(target.message(), QString("Collection merged: 2 album(s), 3 track(s) added"));
        QCOMPARE(target.artistCount(), 2);
        QCOMPARE(target.albumCount(), 3);
        QCOMPARE(target.trackCount(), 4);

        // Merging the same archive again adds nothing.
        QVERIFY(target.importCollection(exported, true));
        QCOMPARE(target.message(), QString("Collection merged: 0 album(s), 0 track(s) added"));
        QCOMPARE(target.artistCount(), 2);
        QCOMPARE(target.albumCount(), 3);
        QCOMPARE(target.trackCount(), 4);
    }

    void backendRefusesUnsafeOrInvalidCollectionFiles() {
        QTemporaryDir dir;
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("Pink Floyd"));
        const QUrl current = QUrl::fromLocalFile(dir.filePath("vinyl.db"));

        QVERIFY(!backend.exportCollection(QUrl()));
        QCOMPARE(backend.message(), QString("Choose a file to export to"));
        QVERIFY(!backend.exportCollection(current));
        QCOMPARE(backend.message(), QString("Choose another file"));
        QVERIFY(!backend.importCollection(QUrl()));
        QCOMPARE(backend.message(), QString("Choose a file to import"));
        QVERIFY(!backend.importCollection(current));
        QCOMPARE(backend.message(), QString("Choose another file"));

        QVERIFY(!backend.importCollection(QUrl::fromLocalFile(dir.filePath("missing.zip"))));
        QCOMPARE(backend.message(), QString("Could not read the import file"));

        // A non-zip file without the collection tables changes nothing.
        QVERIFY(write(dir.filePath("notes.zip"), "this is not a collection"));
        QVERIFY(!backend.importCollection(QUrl::fromLocalFile(dir.filePath("notes.zip"))));
        QCOMPARE(backend.message(), QString("This file is not a Vinyl collection"));
        QCOMPARE(backend.artistCount(), 1);
        QCOMPARE(backend.artist().value("name").toString(), QString("Pink Floyd"));
    }

    void onlineLookupSearchesDiscogsAndImportsTracks() {
        EnvGuard token("DISCOGS_TOKEN", "test-token");
        StubLookupServer server;
        QVERIFY(server.listening());
        OnlineLookup lookup;
        lookup.setDiscogsUrl(server.baseUrl());

        QSignalSpy searchSpy(&lookup, &OnlineLookup::searchFinished);
        lookup.searchReleases("Discogs", "Pink Floyd", "The Wall");
        QTRY_COMPARE(searchSpy.count(), 1);
        const QList<QVariant> searchResult = searchSpy.takeFirst();
        QVERIFY(searchResult.at(1).toString().isEmpty());
        const QVariantList releases = searchResult.at(0).toList();
        // The duplicate release is folded into one, and the 7" single is skipped.
        QCOMPARE(releases.size(), 1);
        const QVariantMap release = releases.first().toMap();
        QCOMPARE(release.value("id").toString(), QString("123"));
        QCOMPARE(release.value("title").toString(), QString("The Wall"));
        QCOMPARE(release.value("year").toInt(), 1979);
        QCOMPARE(release.value("format").toString(), QString("Vinyl"));
        QVERIFY(server.lastRequest().contains("Authorization: Discogs token=test-token"));
        const QUrlQuery query(QUrl("http://example.com" + server.lastPath()).query());
        QCOMPARE(query.queryItemValue("type"), QString("release"));
        QCOMPARE(query.queryItemValue("artist"), QString("Pink Floyd"));
        QCOMPARE(query.queryItemValue("title"), QString("The Wall"));

        QSignalSpy releaseSpy(&lookup, &OnlineLookup::releaseFinished);
        lookup.loadRelease("Discogs", "123");
        QTRY_COMPARE(releaseSpy.count(), 1);
        const QList<QVariant> loaded = releaseSpy.takeFirst();
        QVERIFY(loaded.at(2).toString().isEmpty());
        const QVariantMap details = loaded.at(0).toMap();
        QCOMPARE(details.value("title").toString(), QString("The Wall"));
        QCOMPARE(details.value("year").toInt(), 1979);
        QCOMPARE(details.value("catalog").toString(), QString("SMAL 1"));
        QCOMPARE(details.value("features").toString(),
                 QString("180g vinyl, Gatefold, Progressive Rock"));
        QCOMPARE(details.value("coverUrl").toString(),
                 QString("https://example.invalid/cover.jpg"));

        const QVariantList tracks = loaded.at(1).toList();
        QCOMPARE(tracks.size(), 4);
        const QVariantMap first = tracks.at(0).toMap();
        QCOMPARE(first.value("title").toString(), QString("In the Flesh?"));
        QCOMPARE(first.value("disc").toInt(), 1);
        QCOMPARE(first.value("side").toString(), QString("A"));
        QCOMPARE(first.value("placement").toInt(), 1);
        QCOMPARE(first.value("playtime").toString(), QString("3:16"));
        const QVariantMap third = tracks.at(2).toMap();
        QCOMPARE(third.value("side").toString(), QString("B"));
        QCOMPARE(third.value("placement").toInt(), 1);
    }

    void onlineLookupSearchesMusicBrainzAndImportsTracks() {
        EnvGuard agent("MUSICBRAINZ_USER_AGENT", "VinylTests/1.0");
        StubLookupServer server;
        QVERIFY(server.listening());
        OnlineLookup lookup;
        lookup.setMusicbrainzUrl(QUrl(server.baseUrl().toString() + "/ws/2"));
        lookup.setCoverArtUrl(QUrl(server.baseUrl().toString() + "/caa/release"));

        QSignalSpy searchSpy(&lookup, &OnlineLookup::searchFinished);
        lookup.searchReleases("MusicBrainz", "Pink Floyd", "The Wall");
        QTRY_COMPARE(searchSpy.count(), 1);
        const QList<QVariant> searchResult = searchSpy.takeFirst();
        QVERIFY(searchResult.at(1).toString().isEmpty());
        const QVariantList releases = searchResult.at(0).toList();
        // Bootlegs and singles are gone; the duplicate keeps the larger track count.
        QCOMPARE(releases.size(), 2);
        const QVariantMap release = releases.first().toMap();
        QCOMPARE(release.value("id").toString(), QString("mb-1"));
        QCOMPARE(release.value("title").toString(), QString("The Wall"));
        QCOMPARE(release.value("year").toInt(), 1979);
        QCOMPARE(release.value("tracks").toInt(), 4);
        QVERIFY(server.lastRequest().contains("User-Agent: VinylTests/1.0"));
        const QUrlQuery query(QUrl("http://example.com" + server.lastPath()).query());
        QCOMPARE(query.queryItemValue("query"),
                 QString("artist:\"Pink Floyd\" AND release:\"The Wall\""));
        QCOMPARE(query.queryItemValue("fmt"), QString("json"));

        QSignalSpy releaseSpy(&lookup, &OnlineLookup::releaseFinished);
        lookup.loadRelease("MusicBrainz", "mb-1");
        QTRY_COMPARE(releaseSpy.count(), 1);
        const QList<QVariant> loaded = releaseSpy.takeFirst();
        QVERIFY(loaded.at(2).toString().isEmpty());
        const QVariantMap details = loaded.at(0).toMap();
        QCOMPARE(details.value("title").toString(), QString("The Wall"));
        QCOMPARE(details.value("year").toInt(), 1979);
        QCOMPARE(details.value("catalog").toString(), QString("SMAL 1"));
        QCOMPARE(details.value("features").toString(), QString("180g vinyl"));
        QCOMPARE(details.value("coverUrl").toString(),
                 server.baseUrl().toString() + "/caa/release/mb-1/front-500");

        const QVariantList tracks = loaded.at(1).toList();
        QCOMPARE(tracks.size(), 4);
        const QVariantMap first = tracks.at(0).toMap();
        QCOMPARE(first.value("title").toString(), QString("In the Flesh?"));
        QCOMPARE(first.value("disc").toInt(), 1);
        QCOMPARE(first.value("playtime").toString(), QString("3:16"));
        const QVariantMap third = tracks.at(2).toMap();
        QCOMPARE(third.value("title").toString(), QString("Another Brick in the Wall"));
        QCOMPARE(third.value("disc").toInt(), 2);
        QCOMPARE(third.value("side").toString(), QString("A"));
        QCOMPARE(third.value("placement").toInt(), 1);
        QCOMPARE(third.value("playtime").toString(), QString("4:00"));
    }

    void onlineLookupFetchesCoverBytes() {
        StubLookupServer server;
        QVERIFY(server.listening());
        OnlineLookup lookup;
        QSignalSpy spy(&lookup, &OnlineLookup::coverFetched);

        const QUrl coverUrl(server.baseUrl().toString() + "/caa/release/mb-1/front-500");
        lookup.fetchCover(7, coverUrl);
        QTRY_COMPARE(spy.count(), 1);
        const QList<QVariant> result = spy.takeFirst();
        QCOMPARE(result.at(0).toInt(), 7);
        QCOMPARE(result.at(1).toUrl(), coverUrl);
        QVERIFY(result.at(2).toByteArray() == coverPng());
        QVERIFY(result.at(3).toString().isEmpty());
        QVERIFY(server.lastPath().startsWith("/caa/release/"));
        QVERIFY(server.lastRequest().contains("Accept: image/"));

        lookup.fetchCover(7, QUrl("ftp://example.com/cover.png"));
        QTRY_COMPARE(spy.count(), 1);
        const QList<QVariant> badScheme = spy.takeFirst();
        QCOMPARE(badScheme.at(3).toString(), QString("Cover URL must use HTTP or HTTPS"));

        lookup.fetchCover(7, QUrl(server.baseUrl().toString() + "/not-an-image"));
        QTRY_COMPARE(spy.count(), 1);
        const QList<QVariant> notImage = spy.takeFirst();
        QCOMPARE(notImage.at(3).toString(), QString("No image at this URL"));
    }

    void themeReadsTheDesktopTextSize() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/shell.toml", "[font]\nbase-size = 15\n"));
        Theme theme(dir.path());
        QCOMPARE(theme.textSize(), 15);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowSelectsFromTheListsWithTheMouse() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("Miles Davis"));
        const int miles = backend.artist().value("itemId").toInt();
        QVERIFY(backend.createAlbum(miles, "Kind of Blue", 1959, "", ""));
        QVERIFY(backend.createArtist("Pink Floyd"));
        const int pink = backend.artist().value("itemId").toInt();
        QVERIFY(backend.createAlbum(pink, "The Wall", 1979, "", ""));
        QVERIFY(backend.createAlbum(pink, "The Dark Side of the Moon", 1973, "", ""));
        const int darkSide = backend.album().value("itemId").toInt();
        QVERIFY(backend.createSong(darkSide, "Speak to Me", 1, "A", 1, "1:30"));
        const int trackId = backend.track().value("itemId").toInt();
        OnlineLookup lookup;

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("lookup", &lookup);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *artistList = item(window->contentItem(), "artistList");
        auto *albumList = item(window->contentItem(), "albumList");
        auto *trackList = item(window->contentItem(), "trackList");
        QVERIFY(artistList && albumList && trackList);

        auto *pinkRow = delegateWithId(artistList, pink);
        QVERIFY(pinkRow);
        clickItem(window, pinkRow);
        QCOMPARE(backend.artist().value("name").toString(), QString("Pink Floyd"));
        QCOMPARE(albumList->property("count").toInt(), 2);
        QCOMPARE(backend.albumsModel()->index(0, 0).data(RecordListModel::TitleRole).toString(),
                 QString("The Wall"));
        QCOMPARE(backend.albumsModel()->index(1, 0).data(RecordListModel::TitleRole).toString(),
                 QString("The Dark Side of the Moon"));

        auto *copyArtistNameShortcut = window->findChild<QObject *>("copyArtistNameShortcut");
        QVERIFY(copyArtistNameShortcut);
        QCOMPARE(QQmlProperty(copyArtistNameShortcut, "sequence").read().toString(),
                 QString("Meta+C"));
        auto *clipboard = QGuiApplication::clipboard();
        QVERIFY(clipboard);
        clipboard->clear();
        QTest::keyClick(window, Qt::Key_C, Qt::MetaModifier);
        QCOMPARE(clipboard->text(), QString("Pink Floyd"));

        clipboard->clear();
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(clipboard->text(), QString("Pink Floyd"));

        auto *albumRow = delegateWithId(albumList, darkSide);
        QVERIFY(albumRow);
        clickItem(window, albumRow);
        QCOMPARE(backend.album().value("title").toString(), QString("The Dark Side of the Moon"));

        auto *trackRow = delegateWithId(trackList, trackId);
        QVERIFY(trackRow);
        clickItem(window, trackRow);
        QCOMPARE(backend.track().value("title").toString(), QString("Speak to Me"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language, theme, and database, so the test never touches the
        // desktop or the user's collection.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("Pink Floyd"));
        const int artistId = backend.artist().value("itemId").toInt();
        QVERIFY(backend.createAlbum(artistId, "The Dark Side of the Moon", 1973, "SMAL 1", "180g vinyl"));
        OnlineLookup lookup;

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("lookup", &lookup);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QCOMPARE(window->title(), QString("Omarchy Vinyl Manager"));
        auto *appTitle = item(window->contentItem(), "appTitleLabel");
        QVERIFY(appTitle);
        QCOMPARE(appTitle->property("text").toString(), QString("Omarchy Vinyl Manager"));
        auto *appIcon = item(window->contentItem(), "appIcon");
        QVERIFY(appIcon);
        QCOMPARE(appIcon->property("source").toUrl().toString(), QString("qrc:/vinyl.svg"));
        QVERIFY2(appIcon->width() > 0 && appIcon->height() > 0, "app icon has no size");

        auto *coverFrame = item(window->contentItem(), "coverFrame");
        auto *coverImage = item(window->contentItem(), "albumCoverImage");
        auto *addCoverButton = item(window->contentItem(), "addCoverButton");
        auto *removeCoverButton = item(window->contentItem(), "removeCoverButton");
        QVERIFY(coverFrame && coverImage && addCoverButton && removeCoverButton);
        QVERIFY2(coverFrame->width() >= 128 && coverFrame->height() >= 128,
                 qPrintable(QString("cover %1x%2").arg(coverFrame->width())
                            .arg(coverFrame->height())));
        QCOMPARE(coverImage->property("visible").toBool(), false);
        QCOMPARE(QQmlProperty(addCoverButton, "icon.source").read().toUrl().toString(),
                 QString("qrc:/icons/cover-download.svg"));
        QCOMPARE(QQmlProperty(removeCoverButton, "icon.source").read().toUrl().toString(),
                 QString("qrc:/icons/delete.svg"));
        QCOMPARE(removeCoverButton->property("enabled").toBool(), false);

        QVERIFY(write(dir.filePath("cover.png"), coverPng()));
        clickItem(window, addCoverButton);
        auto *coverDialog = window->findChild<QObject *>("coverDialog");
        QVERIFY(coverDialog);
        QTRY_VERIFY(coverDialog->property("opened").toBool());
        auto *coverContent = coverDialog->property("contentItem").value<QQuickItem *>();
        auto *coverFileField = item(coverContent, "coverFileField");
        auto *loadCoverFileButton = item(coverContent, "loadCoverFileButton");
        QVERIFY(coverFileField && loadCoverFileButton);
        coverFileField->setProperty("text", dir.filePath("cover.png"));
        clickItem(window, loadCoverFileButton);
        QTRY_VERIFY(backend.hasCover());
        QTRY_VERIFY(!coverDialog->property("opened").toBool());
        QTRY_VERIFY(!coverDialog->property("visible").toBool());
        QCOMPARE(coverImage->property("visible").toBool(), true);
        QCOMPARE(removeCoverButton->property("enabled").toBool(), true);
        clickItem(window, removeCoverButton);
        QVERIFY(!backend.hasCover());

        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *albumList = item(window->contentItem(), "albumList");
        QVERIFY(albumList);
        QCOMPARE(albumList->property("count").toInt(), 1);
        auto *newAlbumButton = item(window->contentItem(), "newAlbumButton");
        QVERIFY(newAlbumButton);
        // A highlighted button's icon reads on the accent, not in white.
        QCOMPARE(newAlbumButton->property("iconColor").value<QColor>(), theme.accentForeground());

        auto *dialog = window->findChild<QObject *>("albumDialog");
        QVERIFY(dialog);
        const QPointF center = newAlbumButton->mapToScene(
            QPointF(newAlbumButton->width() / 2, newAlbumButton->height() / 2));
        for (const char *name : {"newAlbumButton", "newArtistButton", "helpButton", "menuButton",
                                 "editAlbumButton", "deleteAlbumButton", "addTrackButton",
                                 "editTrackButton", "deleteTrackButton", "addCoverButton",
                                 "removeCoverButton"}) {
            auto *button = item(window->contentItem(), name);
            QVERIFY2(button, name);
            QVERIFY2(!button->property("text").toString().isEmpty(), name);
            const QUrl source = QQmlProperty(button, "icon.source").read().toUrl();
            QVERIFY2(source.toString().startsWith("qrc:/icons/"), qPrintable(source.toString()));
            QCOMPARE(QQmlProperty(button, "icon.width").read().toInt(), 24);
            QCOMPARE(QQmlProperty(button, "icon.height").read().toInt(), 24);
            auto *tip = window->findChild<QObject *>(QString(name) + "Tip");
            QVERIFY2(tip, name);
            auto *tipLabel = tip->property("contentItem").value<QQuickItem *>();
            QCOMPARE(tipLabel->property("text").toString(), button->property("text").toString());
        }
        auto *tip = window->findChild<QObject *>("newAlbumButtonTip");
        QVERIFY(tip);
        QTest::mouseMove(window, center.toPoint());
        QTRY_VERIFY(newAlbumButton->property("hovered").toBool());
        QTRY_VERIFY(tip->property("visible").toBool());
        QTRY_VERIFY(tip->property("opacity").toDouble() > 0.9);
        auto *tipItem = tip->property("contentItem").value<QQuickItem *>();
        QVERIFY(tipItem);
        const QPointF tipPos = tipItem->mapToScene(QPointF(0, 0));
        QVERIFY2(tipPos.x() >= 0 && tipPos.x() < window->width(),
                 qPrintable(QString("tip x %1").arg(tipPos.x())));
        QVERIFY2(tipPos.y() >= 0 && tipPos.y() < window->height(),
                 qPrintable(QString("tip y %1").arg(tipPos.y())));
        QVERIFY(QMetaObject::invokeMethod(newAlbumButton, "closeTip"));
        QTRY_VERIFY(!tip->property("visible").toBool());

        auto *trackDialog = window->findChild<QObject *>("trackDialog");
        QVERIFY(trackDialog);
        QVERIFY2(trackDialog->property("implicitHeight").toInt() >= 450,
                 qPrintable(QString::number(trackDialog->property("implicitHeight").toInt())));

        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center.toPoint());
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY2(dialog->property("width").toInt() >= 580, qPrintable(QString::number(dialog->property("width").toInt())));
        QVERIFY2(dialog->property("height").toInt() >= 600, qPrintable(QString::number(dialog->property("height").toInt())));
        auto *content = dialog->property("contentItem").value<QQuickItem *>();
        auto *titleField = item(content, "albumTitleField");
        auto *yearField = item(content, "albumYearField");
        QVERIFY(titleField && yearField);
        titleField->setProperty("text", "Kind of Blue");
        yearField->setProperty("text", "1975");
        QVERIFY(QMetaObject::invokeMethod(dialog, "accept"));
        QVERIFY2(backend.albumCount() == 2, qPrintable(backend.message()));
        QCOMPARE(backend.album().value("title").toString(), QString("Kind of Blue"));
        QCOMPARE(backend.album().value("year").toInt(), 1975);
        // A Material dialog animates out: `opened` drops at once, `visible` later.
        QTRY_VERIFY(!dialog->property("visible").toBool());

        auto *search = item(window->contentItem(), "searchField");
        QVERIFY(search);
        search->setProperty("text", "Dark");
        QCOMPARE(albumList->property("count").toInt(), 1);
        search->setProperty("text", "");

        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        auto *helpButton = item(window->contentItem(), "helpButton");
        QVERIFY(helpButton);
        const QPointF helpCenter = helpButton->mapToScene(
            QPointF(helpButton->width() / 2, helpButton->height() / 2));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, helpCenter.toPoint());
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        auto *mainMenu = window->findChild<QObject *>("mainMenu");
        auto *menuButton = item(window->contentItem(), "menuButton");
        auto *exportItem = window->findChild<QObject *>("exportCollectionMenuItem");
        auto *importItem = window->findChild<QObject *>("importCollectionMenuItem");
        auto *exportDialog = window->findChild<QObject *>("collectionExportDialog");
        auto *importDialog = window->findChild<QObject *>("collectionImportDialog");
        auto *importModeDialog = window->findChild<QObject *>("importModeDialog");
        auto *mergeImportRadio = window->findChild<QObject *>("mergeImportRadio");
        QVERIFY(mainMenu && menuButton && exportItem && importItem && exportDialog && importDialog
                && importModeDialog && mergeImportRadio);
        QVERIFY(mergeImportRadio->property("checked").toBool());
        QCOMPARE(exportDialog->property("defaultSuffix").toString(), QString("zip"));
        QVERIFY(exportDialog->property("nameFilters").toStringList().contains(QString("Vinyl collection (*.zip)")));
        QVERIFY(importDialog->property("nameFilters").toStringList().contains(QString("Vinyl collection (*.zip)")));
        const QPointF menuCenter = menuButton->mapToScene(
            QPointF(menuButton->width() / 2, menuButton->height() / 2));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, menuCenter.toPoint());
        QTRY_VERIFY(mainMenu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!mainMenu->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowImportsReleaseMetadataAndTracks() {
        StubLookupServer server;
        QVERIFY(server.listening());
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("Pink Floyd"));
        OnlineLookup lookup;
        lookup.setMusicbrainzUrl(QUrl(server.baseUrl().toString() + "/ws/2"));
        lookup.setCoverArtUrl(QUrl(server.baseUrl().toString() + "/caa/release"));
        QObject::connect(&lookup, &OnlineLookup::coverFetched,
                         &backend, &Backend::saveFetchedCover);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("lookup", &lookup);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *newAlbumButton = item(window->contentItem(), "newAlbumButton");
        QVERIFY(newAlbumButton);
        clickItem(window, newAlbumButton);
        auto *albumDialog = window->findChild<QObject *>("albumDialog");
        QVERIFY(albumDialog);
        QTRY_VERIFY(albumDialog->property("opened").toBool());
        auto *albumContent = albumDialog->property("contentItem").value<QQuickItem *>();
        QVERIFY(albumContent);
        auto *importButton = item(albumContent, "importMetadataButton");
        QVERIFY(importButton);
        clickItem(window, importButton);

        auto *importDialog = window->findChild<QObject *>("importDialog");
        QVERIFY(importDialog);
        QTRY_VERIFY(importDialog->property("opened").toBool());
        auto *importContent = importDialog->property("contentItem").value<QQuickItem *>();
        QVERIFY(importContent);
        auto *titleField = item(importContent, "importTitleField");
        auto *searchButton = item(importContent, "importSearchButton");
        QVERIFY(titleField && searchButton);
        titleField->setProperty("text", "The Wall");
        clickItem(window, searchButton);
        QTRY_VERIFY(importDialog->property("results").toList().size() >= 2);

        auto *row = item(importContent, "importResultRow");
        auto *selectButton = item(importContent, "importSelectButton");
        QVERIFY(row && selectButton);
        clickItem(window, row);
        QVERIFY(selectButton->property("enabled").toBool());
        clickItem(window, selectButton);
        QTRY_VERIFY(albumDialog->property("hasImported").toBool());
        QTRY_VERIFY(!importDialog->property("opened").toBool());

        auto *albumTitle = item(albumContent, "albumTitleField");
        auto *albumYear = item(albumContent, "albumYearField");
        auto *albumCatalog = item(albumContent, "albumCatalogField");
        auto *albumFeatures = item(albumContent, "albumFeaturesField");
        QVERIFY(albumTitle && albumYear && albumCatalog && albumFeatures);
        QCOMPARE(albumTitle->property("text").toString(), QString("The Wall"));
        QCOMPARE(albumYear->property("text").toString(), QString("1979"));
        QCOMPARE(albumCatalog->property("text").toString(), QString("SMAL 1"));
        QCOMPARE(albumFeatures->property("text").toString(), QString("180g vinyl"));

        QVERIFY(QMetaObject::invokeMethod(albumDialog, "accept"));
        QVERIFY2(backend.albumCount() == 1, qPrintable(backend.message()));
        QCOMPARE(backend.trackCount(), 4);
        QCOMPARE(backend.songsModel()->rowCount(), 4);
        QTRY_VERIFY2(backend.hasCover(), qPrintable(backend.message()));
        QVERIFY(backend.coverImageUrl().isLocalFile());
        QVERIFY(QFile::exists(backend.coverImageUrl().toLocalFile()));
        auto *coverImage = item(window->contentItem(), "albumCoverImage");
        QVERIFY(coverImage);
        QCOMPARE(coverImage->property("visible").toBool(), true);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowFetchesCoverFromUrl() {
        StubLookupServer server;
        QVERIFY(server.listening());
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("vinyl.db"));
        QVERIFY(backend.createArtist("Alice In Chains"));
        QVERIFY(backend.createAlbum(backend.artist().value("itemId").toInt(),
                                    "Dirt", 1992, "", ""));
        OnlineLookup lookup;
        QObject::connect(&lookup, &OnlineLookup::coverFetched,
                         &backend, &Backend::saveFetchedCover);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("lookup", &lookup);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *addButton = item(window->contentItem(), "addCoverButton");
        QVERIFY(addButton);
        clickItem(window, addButton);
        auto *coverDialog = window->findChild<QObject *>("coverDialog");
        QVERIFY(coverDialog);
        QTRY_VERIFY(coverDialog->property("opened").toBool());
        auto *content = coverDialog->property("contentItem").value<QQuickItem *>();
        auto *urlField = item(content, "coverUrlField");
        auto *fetchButton = item(content, "fetchCoverButton");
        auto *statusLabel = item(content, "coverStatusLabel");
        QVERIFY(urlField && fetchButton && statusLabel);

        urlField->setProperty("text", "ftp://example.com/cover.jpg");
        clickItem(window, fetchButton);
        QTRY_VERIFY(coverDialog->property("statusText").toString()
                        .contains("Cover URL must use HTTP or HTTPS"));
        QVERIFY(coverDialog->property("opened").toBool());
        QVERIFY(!backend.hasCover());
        QCOMPARE(statusLabel->property("text").toString(),
                 coverDialog->property("statusText").toString());

        urlField->setProperty("text", server.baseUrl().toString() + "/covers/broken.jpg");
        clickItem(window, fetchButton);
        QTRY_VERIFY(coverDialog->property("statusText").toString()
                        .contains("Cover download failed: No image at this URL"));
        QVERIFY(coverDialog->property("opened").toBool());
        QVERIFY(!backend.hasCover());

        urlField->setProperty("text", server.baseUrl().toString() + "/covers/dirt.jpg");
        clickItem(window, fetchButton);
        QTRY_VERIFY2(backend.hasCover(), qPrintable(backend.message()));
        QTRY_VERIFY(!coverDialog->property("opened").toBool());
        QVERIFY(backend.coverImageUrl().isLocalFile());
        QVERIFY(QFile::exists(backend.coverImageUrl().toLocalFile()));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(VinylRecordsTests)
#include "vinyl_tests.moc"
