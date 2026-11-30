#include "recordlistmodel.h"

RecordListModel::RecordListModel(QObject *parent) : QAbstractListModel(parent) {
    m_roles = {
        {ItemIdRole, "itemId"},       {ArtistIdRole, "artistId"}, {NameRole, "name"},
        {CountRole, "count"},         {TitleRole, "title"},       {YearRole, "year"},
        {CatalogRole, "catalog"},     {FeaturesRole, "features"}, {ArtistRole, "artist"},
        {AddedRole, "added"},         {SongCountRole, "songCount"}, {DiscRole, "disc"},
        {SideRole, "side"},           {PlacementRole, "placement"}, {AlbumRole, "album"},
        {PlaytimeRole, "playtime"},
    };
}

int RecordListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_rows.size();
}

QVariant RecordListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    const QByteArray name = m_roles.value(role);
    if (name.isEmpty())
        return {};
    return m_rows.at(index.row()).toMap().value(QString::fromUtf8(name));
}

void RecordListModel::setRows(const QVariantList &rows) {
    beginResetModel();
    m_rows = rows;
    endResetModel();
}
