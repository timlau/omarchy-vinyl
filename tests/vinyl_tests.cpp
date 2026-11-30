#include <QDir>
#include <QFile>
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
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

#include "backend.h"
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

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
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

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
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
        for (const char *name : {"newAlbumButton", "newArtistButton", "helpButton",
                                 "editAlbumButton", "deleteAlbumButton", "addTrackButton",
                                 "editTrackButton", "deleteTrackButton"}) {
            auto *button = item(window->contentItem(), name);
            QVERIFY2(button, name);
            QVERIFY2(!button->property("text").toString().isEmpty(), name);
            const QUrl source = QQmlProperty(button, "icon.source").read().toUrl();
            QVERIFY2(source.toString().startsWith("qrc:/icons/"), qPrintable(source.toString()));
            QVERIFY2(QQmlProperty(button, "icon.width").read().toInt() >= 32, name);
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

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(VinylRecordsTests)
#include "vinyl_tests.moc"
