#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QVariantList>

// One read-only list model serves artists, albums, and songs. The backend
// rebuilds a list with setRows() after a change; QML binds to the named roles.
class RecordListModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        ItemIdRole = Qt::UserRole + 1,
        ArtistIdRole,
        NameRole,
        CountRole,
        TitleRole,
        YearRole,
        CatalogRole,
        FeaturesRole,
        ArtistRole,
        AddedRole,
        SongCountRole,
        DiscRole,
        SideRole,
        PlacementRole,
        AlbumRole,
        PlaytimeRole
    };
    Q_ENUM(Role)

    explicit RecordListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override { return m_roles; }

    void setRows(const QVariantList &rows);

private:
    QVariantList m_rows;
    QHash<int, QByteArray> m_roles;
};
