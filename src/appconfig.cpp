#include "appconfig.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>

QString AppConfig::path() {
    return QDir::homePath() + "/.config/omarchy-vinyl/config.toml";
}

QString AppConfig::value(const QString &key, const QString &fallback) {
    if (key == "discogs_token" || key == "musicbrainz_user_agent") {
        const char *environment = key == "discogs_token"
            ? "DISCOGS_TOKEN" : "MUSICBRAINZ_USER_AGENT";
        const QString fromEnvironment = qEnvironmentVariable(environment);
        if (!fromEnvironment.isEmpty())
            return fromEnvironment;
    }

    QFile file(path());
    if (!file.open(QIODevice::ReadOnly))
        return fallback;
    const QString contents = QString::fromUtf8(file.readAll());
    // TOML strings, then a bare value. Commented lines never match because the
    // key must start the line.
    const QRegularExpression entry(
        "^\\s*" + QRegularExpression::escape(key)
            + "\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^#\\s]+))",
        QRegularExpression::MultilineOption);
    const auto match = entry.match(contents);
    if (!match.hasMatch())
        return fallback;
    const QStringList captured = match.capturedTexts();
    for (int i = 1; i < captured.size(); ++i)
        if (!captured.at(i).isEmpty())
            return captured.at(i);
    return fallback;
}

QString AppConfig::databasePath() {
    if (!qEnvironmentVariableIsEmpty("VINYL_DB"))
        return QDir::cleanPath(qEnvironmentVariable("VINYL_DB"));

    QString path = value("database_path",
                         QDir::homePath() + "/.local/share/omarchy-vinyl/vinyl.db");
    if (path.startsWith("~/"))
        path = QDir::homePath() + path.mid(1);
    return QDir::cleanPath(path);
}
