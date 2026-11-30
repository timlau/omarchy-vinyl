#pragma once

#include <QString>

// The GUI's config lives under its own name, next to the Omarchy config.
// One parser is shared by the database path and the online lookups.
class AppConfig {
public:
    static QString path();
    static QString value(const QString &key, const QString &fallback = QString());
    static QString databasePath();
};
