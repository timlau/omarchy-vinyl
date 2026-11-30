import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1180
    height: 760
    minimumWidth: 900
    minimumHeight: 600
    visible: true
    title: qsTr("Omarchy Vinyl Manager")
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color card: theme.colors.lighter_background || Qt.lighter(theme.background, 1.06)
    readonly property color line: theme.colors.selection || Qt.darker(theme.foreground, 0.7)
    readonly property color dim: theme.colors.muted || theme.foreground
    readonly property color foreground: theme.foreground
    readonly property int fs: Math.max(11, theme.textSize)
    readonly property bool typing: albumDialog.opened || artistDialog.opened || trackDialog.opened
                                   || importDialog.opened || confirmDialog.opened || help.opened

    // Every action is an icon button; the old caption is kept as the accessible
    // name and shown in a themed popup so the icons stay discoverable.
    component IconButton: Button {
        id: control
        display: Button.IconOnly
        hoverEnabled: true
        focusPolicy: Qt.NoFocus
        Material.roundedScale: theme.radius
        Layout.preferredWidth: 48
        Layout.preferredHeight: 48
        icon.width: 36
        icon.height: 36
        property color iconColor: !enabled ? win.dim
                                   : highlighted ? theme.accentForeground
                                   : win.foreground
        icon.color: iconColor

        function showTip() {
            const below = control.mapToItem(Overlay.overlay, 0, control.height)
            tip.x = Math.max(4, Math.min(below.x + (control.width - tip.implicitWidth) / 2,
                                         Overlay.overlay.width - tip.implicitWidth - 4))
            let y = below.y + 6
            if (y + tip.implicitHeight > Overlay.overlay.height - 4)
                y = control.mapToItem(Overlay.overlay, 0, 0).y - tip.implicitHeight - 6
            tip.y = Math.max(4, y)
            tip.open()
        }
        function closeTip() {
            tipTimer.stop()
            tip.close()
        }
        onHoveredChanged: {
            if (hovered)
                tipTimer.start()
            else
                closeTip()
        }
        onPressed: closeTip()

        Timer {
            id: tipTimer
            interval: 450
            onTriggered: control.showTip()
        }
        Popup {
            id: tip
            objectName: control.objectName ? control.objectName + "Tip" : "iconTip"
            parent: Overlay.overlay
            focus: false
            padding: 8
            closePolicy: Popup.NoAutoClose
            background: Rectangle {
                color: win.card
                border.color: win.line
                radius: theme.radius
            }
            contentItem: Label {
                text: control.text
                color: win.foreground
                font.pixelSize: win.fs - 1
            }
        }
    }

    Shortcut { sequence: "F1"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+Shift+/"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+F"; onActivated: { searchField.forceActiveFocus(); searchField.selectAll() } }
    Shortcut { sequence: "Ctrl+N"; enabled: !win.typing; onActivated: openAlbumDialog(-1) }
    Shortcut { sequence: "Ctrl+Shift+A"; enabled: !win.typing; onActivated: openArtistDialog(false) }
    Shortcut { sequence: "Ctrl+E"; enabled: !win.typing && backend.album.itemId > 0; onActivated: openAlbumDialog(backend.album.itemId) }
    Shortcut { sequence: "Ctrl+R"; enabled: !win.typing && backend.artist.itemId > 0; onActivated: openArtistDialog(true) }
    Shortcut { sequence: "Ctrl+T"; enabled: !win.typing && backend.album.itemId > 0; onActivated: openTrackDialog(-1) }
    Shortcut { sequence: "Ctrl+D"; enabled: !win.typing && backend.album.itemId > 0; onActivated: askDeleteAlbum() }
    Shortcut { sequence: "Ctrl+Backspace"; enabled: !win.typing && backend.artist.itemId > 0; onActivated: askDeleteArtist() }

    function idAt(list, row) {
        return list.model.data(list.model.index(row, 0), backend.itemIdRole)
    }

    function syncLists() {
        artistList.currentIndex = -1
        for (let i = 0; i < artistList.count; ++i)
            if (idAt(artistList, i) === backend.artist.itemId) {
                artistList.currentIndex = i
                break
            }
        albumList.currentIndex = -1
        for (let j = 0; j < albumList.count; ++j)
            if (idAt(albumList, j) === backend.album.itemId) {
                albumList.currentIndex = j
                break
            }
        trackList.currentIndex = -1
        for (let k = 0; k < trackList.count; ++k)
            if (idAt(trackList, k) === backend.track.itemId) {
                trackList.currentIndex = k
                break
            }
    }

    function openAlbumDialog(id) {
        albumDialog.albumId = id > 0 ? id : -1
        albumDialog.open()
    }

    function openArtistDialog(renaming) {
        artistDialog.artistId = renaming ? backend.artist.itemId : -1
        artistDialog.renaming = renaming
        artistDialog.open()
    }

    function openTrackDialog(id) {
        trackDialog.trackId = id > 0 ? id : -1
        trackDialog.open()
    }

    function openImportDialog() {
        importDialog.sourceIndex = albumImportSourceCombo.currentIndex
        importArtistField.text = artistCombo.currentText
        importTitleField.text = albumTitleField.text
        importDialog.results = []
        importDialog.statusText = ""
        importDialog.open()
    }

    function askDeleteAlbum() {
        confirmDialog.kind = 0
        confirmDialog.targetId = backend.album.itemId
        confirmDialog.question = qsTr("Delete this album and all its tracks?")
        confirmDialog.open()
    }

    function askDeleteArtist() {
        confirmDialog.kind = 1
        confirmDialog.targetId = backend.artist.itemId
        confirmDialog.question = qsTr("Delete this artist?")
        confirmDialog.open()
    }

    function askDeleteTrack() {
        confirmDialog.kind = 2
        confirmDialog.targetId = backend.track.itemId
        confirmDialog.question = qsTr("Delete this track?")
        confirmDialog.open()
    }

    Connections {
        target: backend
        function onSelectionChanged() { win.syncLists() }
        function onCollectionChanged() { win.syncLists() }
    }

    // The content mirrors for Arabic, Hebrew, Persian, and Urdu.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            spacing: 12

            // Header
            RowLayout {
                Layout.fillWidth: true
                spacing: 14

                Image {
                    objectName: "appIcon"
                    Layout.preferredWidth: 46
                    Layout.preferredHeight: 46
                    source: "qrc:/vinyl.svg"
                    sourceSize: Qt.size(92, 92)
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                }

                ColumnLayout {
                    spacing: 0
                    Label {
                        objectName: "appTitleLabel"
                        text: qsTr("Omarchy Vinyl Manager")
                        font.pixelSize: win.fs + 6
                        font.bold: true
                    }
                    Label {
                        text: qsTr("Your collection")
                        color: win.dim
                        font.pixelSize: win.fs - 1
                    }
                }

                Item { Layout.fillWidth: true }

                TextField {
                    id: searchField
                    objectName: "searchField"
                    Layout.preferredWidth: 320
                    placeholderText: qsTr("Search albums or artists")
                    Material.roundedScale: theme.radius
                    onTextChanged: backend.searchText = text
                    Keys.onEscapePressed: {
                        if (text !== "")
                            text = ""
                        else
                            artistList.forceActiveFocus()
                    }
                }

                IconButton {
                    id: newAlbumButton
                    objectName: "newAlbumButton"
                    text: qsTr("New album")
                    icon.source: "qrc:/icons/add-record.svg"
                    highlighted: true
                    onClicked: openAlbumDialog(-1)
                }

                IconButton {
                    id: newArtistButton
                    objectName: "newArtistButton"
                    text: qsTr("New artist")
                    icon.source: "qrc:/icons/add-artist.svg"
                    onClicked: openArtistDialog(false)
                }

                IconButton {
                    id: helpButton
                    objectName: "helpButton"
                    text: qsTr("Shortcuts")
                    icon.source: "qrc:/icons/help.svg"
                    onClicked: help.opened ? help.close() : help.open()
                }
            }

            // Three panes: artists, albums, and the selected album's details.
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 12

                Rectangle {
                    Layout.preferredWidth: 240
                    Layout.fillHeight: true
                    color: win.card
                    radius: theme.radius
                    border.color: win.line
                    border.width: 1

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 8

                        Label {
                            text: qsTr("Artists")
                            color: win.dim
                            font.pixelSize: win.fs - 1
                            font.bold: true
                        }

                        ListView {
                            id: artistList
                            objectName: "artistList"
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            spacing: 4
                            model: backend.artists
                            currentIndex: 0
                            delegate: Rectangle {
                                required property int index
                                required property int itemId
                                required property string name
                                required property int count
                                readonly property bool selected: ListView.isCurrentItem

                                width: ListView.view.width
                                height: 48
                                radius: Math.min(4, theme.radius)
                                color: selected ? theme.accent : "transparent"

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.margins: 10
                                    spacing: 8
                                    Label {
                                        Layout.fillWidth: true
                                        text: name
                                        color: selected ? theme.accentForeground : win.foreground
                                        font.pixelSize: win.fs
                                        elide: Text.ElideRight
                                    }
                                    Rectangle {
                                        Layout.preferredWidth: 28
                                        Layout.preferredHeight: 20
                                        radius: 10
                                        color: selected ? Qt.lighter(theme.accent, 1.15) : win.line
                                        Label {
                                            anchors.centerIn: parent
                                            text: count
                                            color: selected ? theme.accentForeground : win.foreground
                                            font.pixelSize: win.fs - 2
                                        }
                                    }
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        artistList.currentIndex = index
                                        backend.selectArtist(itemId)
                                    }
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 350
                    Layout.fillHeight: true
                    color: win.card
                    radius: theme.radius
                    border.color: win.line
                    border.width: 1

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 8

                        Label {
                            text: qsTr("Albums")
                            color: win.dim
                            font.pixelSize: win.fs - 1
                            font.bold: true
                        }

                        ListView {
                            id: albumList
                            objectName: "albumList"
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            spacing: 4
                            model: backend.albums
                            delegate: Rectangle {
                                required property int index
                                required property int itemId
                                required property string artist
                                required property string title
                                required property int year
                                required property int songCount
                                readonly property bool selected: ListView.isCurrentItem

                                width: ListView.view.width
                                height: 64
                                radius: Math.min(4, theme.radius)
                                color: selected ? theme.accent : "transparent"

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 10
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        text: title
                                        color: selected ? theme.accentForeground : win.foreground
                                        font.pixelSize: win.fs
                                        font.bold: true
                                        elide: Text.ElideRight
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8
                                        Label {
                                            Layout.fillWidth: true
                                            text: backend.artist.itemId > 0 ? year : artist + " · " + year
                                            color: selected ? theme.accentForeground : win.dim
                                            font.pixelSize: win.fs - 2
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            text: songCount
                                            color: selected ? theme.accentForeground : win.dim
                                            font.pixelSize: win.fs - 2
                                        }
                                    }
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        albumList.currentIndex = index
                                        backend.selectAlbum(itemId)
                                    }
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignHCenter
                            visible: albumList.count === 0
                            text: qsTr("No albums yet")
                            color: win.dim
                            wrapMode: Text.Wrap
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: win.card
                    radius: theme.radius
                    border.color: win.line
                    border.width: 1

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 10

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                text: qsTr("Details")
                                font.pixelSize: win.fs + 4
                                font.bold: true
                            }
                            Item { Layout.fillWidth: true }
                            IconButton {
                                id: editAlbumButton
                                objectName: "editAlbumButton"
                                text: qsTr("Edit album")
                                icon.source: "qrc:/icons/edit.svg"
                                enabled: backend.album.itemId > 0
                                onClicked: openAlbumDialog(backend.album.itemId)
                            }
                            IconButton {
                                id: deleteAlbumButton
                                objectName: "deleteAlbumButton"
                                text: qsTr("Delete album")
                                icon.source: "qrc:/icons/delete.svg"
                                enabled: backend.album.itemId > 0
                                onClicked: askDeleteAlbum()
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            visible: backend.album.itemId <= 0
                            text: qsTr("Select an album to see its details")
                            color: win.dim
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            wrapMode: Text.Wrap
                        }

                        GridLayout {
                            Layout.fillWidth: true
                            visible: backend.album.itemId > 0
                            columns: 2
                            rowSpacing: 6
                            columnSpacing: 14

                            Label { text: qsTr("Artist"); color: win.dim; font.pixelSize: win.fs - 1 }
                            Label { Layout.fillWidth: true; text: backend.album.artist || ""; elide: Text.ElideRight; font.pixelSize: win.fs }
                            Label { text: qsTr("Title"); color: win.dim; font.pixelSize: win.fs - 1 }
                            Label { Layout.fillWidth: true; text: backend.album.title || ""; elide: Text.ElideRight; font.pixelSize: win.fs }
                            Label { text: qsTr("Year"); color: win.dim; font.pixelSize: win.fs - 1 }
                            Label { text: backend.album.year || ""; font.pixelSize: win.fs }
                            Label { text: qsTr("Catalog number"); color: win.dim; font.pixelSize: win.fs - 1 }
                            Label { Layout.fillWidth: true; text: backend.album.catalog || "—"; elide: Text.ElideRight; font.pixelSize: win.fs }
                            Label { text: qsTr("Features"); color: win.dim; font.pixelSize: win.fs - 1 }
                            Label { Layout.fillWidth: true; text: backend.album.features || "—"; wrapMode: Text.Wrap; font.pixelSize: win.fs }
                            Label { text: qsTr("Added"); color: win.dim; font.pixelSize: win.fs - 1 }
                            Label { Layout.fillWidth: true; text: (backend.album.added || "").slice(0, 10); font.pixelSize: win.fs }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            visible: backend.album.itemId > 0
                            spacing: 8
                            Label {
                                text: qsTr("Tracks")
                                font.pixelSize: win.fs + 1
                                font.bold: true
                            }
                            Item { Layout.fillWidth: true }
                            IconButton {
                                id: addTrackButton
                                objectName: "addTrackButton"
                                text: qsTr("Add track")
                                icon.source: "qrc:/icons/add-track.svg"
                                onClicked: openTrackDialog(-1)
                            }
                            IconButton {
                                id: editTrackButton
                                objectName: "editTrackButton"
                                text: qsTr("Edit track")
                                icon.source: "qrc:/icons/edit.svg"
                                enabled: backend.track.itemId > 0
                                onClicked: openTrackDialog(backend.track.itemId)
                            }
                            IconButton {
                                id: deleteTrackButton
                                objectName: "deleteTrackButton"
                                text: qsTr("Delete track")
                                icon.source: "qrc:/icons/delete.svg"
                                enabled: backend.track.itemId > 0
                                onClicked: askDeleteTrack()
                            }
                        }

                        ListView {
                            id: trackList
                            objectName: "trackList"
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            visible: backend.album.itemId > 0
                            clip: true
                            spacing: 3
                            model: backend.songs
                            delegate: Rectangle {
                                required property int index
                                required property int itemId
                                required property string title
                                required property string side
                                required property int disc
                                required property int placement
                                required property string playtime
                                readonly property bool selected: ListView.isCurrentItem

                                width: ListView.view.width
                                height: 42
                                radius: Math.min(4, theme.radius)
                                color: selected ? theme.accent : "transparent"
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.margins: 10
                                    spacing: 10
                                    Label {
                                        Layout.preferredWidth: 42
                                        text: side + placement
                                        font.bold: true
                                        color: selected ? theme.accentForeground : theme.accent
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: title
                                        color: selected ? theme.accentForeground : win.foreground
                                        elide: Text.ElideRight
                                        font.pixelSize: win.fs
                                    }
                                    Label {
                                        text: playtime
                                        color: selected ? theme.accentForeground : win.dim
                                        font.pixelSize: win.fs - 2
                                    }
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        trackList.currentIndex = index
                                        backend.selectTrack(itemId)
                                    }
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            visible: backend.album.itemId > 0 && trackList.count === 0
                            text: qsTr("No tracks yet")
                            color: win.dim
                            horizontalAlignment: Text.AlignHCenter
                        }
                    }
                }
            }

            // Status and totals
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    text: backend.message || qsTr("Ready")
                    color: win.dim
                    font.pixelSize: win.fs - 2
                    elide: Text.ElideRight
                }
                Label {
                    text: qsTr("%Ln artists", "", backend.artistCount)
                    color: win.dim
                    font.pixelSize: win.fs - 2
                }
                Label {
                    text: qsTr("%Ln albums", "", backend.albumCount)
                    color: win.dim
                    font.pixelSize: win.fs - 2
                }
                Label {
                    text: qsTr("%Ln tracks", "", backend.trackCount)
                    color: win.dim
                    font.pixelSize: win.fs - 2
                }
            }
        }
    }

    Dialog {
        id: albumDialog
        objectName: "albumDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: albumId > 0 ? qsTr("Edit album") : qsTr("New album")
        Material.roundedScale: theme.radius
        implicitWidth: 640
        implicitHeight: Math.min(win.height - 60, Math.max(700, 440 + win.fs * 12))
        property int albumId: -1
        property bool hasImported: false
        property var importedTracks: []
        standardButtons: Dialog.Ok | Dialog.Cancel

        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: theme.radius
        }

        onOpened: {
            var i, index = 1
            albumDialog.hasImported = false
            albumDialog.importedTracks = []
            if (albumDialog.albumId > 0) {
                albumTitleField.text = backend.album.title || ""
                albumYearField.text = String(backend.album.year || 1900)
                albumCatalogField.text = backend.album.catalog || ""
                albumFeaturesField.text = backend.album.features || ""
                for (i = 0; i < artistCombo.count; ++i)
                    if (artistCombo.valueAt(i) === backend.album.artistId) {
                        index = i
                        break
                    }
            } else {
                albumTitleField.text = ""
                albumYearField.text = String(new Date().getFullYear())
                albumCatalogField.text = ""
                albumFeaturesField.text = ""
                if (backend.artist.itemId > 0)
                    for (i = 0; i < artistCombo.count; ++i)
                        if (artistCombo.valueAt(i) === backend.artist.itemId) {
                            index = i
                            break
                        }
            }
            artistCombo.currentIndex = Math.min(index, Math.max(0, artistCombo.count - 1))
            albumTitleField.forceActiveFocus()
        }

        onAccepted: {
            const year = Number(albumYearField.text)
            const ok = albumDialog.albumId > 0
                ? backend.updateAlbum(albumDialog.albumId, artistCombo.currentValue, albumTitleField.text,
                                      year, albumCatalogField.text, albumFeaturesField.text)
                : backend.createAlbum(artistCombo.currentValue, albumTitleField.text,
                                      year, albumCatalogField.text, albumFeaturesField.text)
            if (ok) {
                // Keep retrying on the same album if the track import fails.
                albumDialog.albumId = backend.album.itemId
                if (albumDialog.hasImported
                        && !backend.setSongs(albumDialog.albumId, albumDialog.importedTracks))
                    return
                albumDialog.close()
            }
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label { text: qsTr("Artist"); color: win.dim; font.pixelSize: win.fs - 1 }
            ComboBox {
                id: artistCombo
                Layout.fillWidth: true
                model: backend.artists
                textRole: "name"
                valueRole: "itemId"
                Material.roundedScale: theme.radius
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                ComboBox {
                    id: albumImportSourceCombo
                    objectName: "albumImportSourceCombo"
                    Layout.fillWidth: true
                    model: [qsTr("MusicBrainz"), qsTr("Discogs")]
                    Material.roundedScale: theme.radius
                }
                Button {
                    id: importMetadataButton
                    objectName: "importMetadataButton"
                    text: qsTr("Import metadata")
                    onClicked: win.openImportDialog()
                    Material.roundedScale: theme.radius
                }
            }
            TextField {
                id: albumTitleField
                objectName: "albumTitleField"
                Layout.fillWidth: true
                placeholderText: qsTr("Title")
                Material.roundedScale: theme.radius
            }
            TextField {
                id: albumYearField
                objectName: "albumYearField"
                Layout.fillWidth: true
                placeholderText: qsTr("Year")
                validator: IntValidator { bottom: 1900; top: 2100 }
                Material.roundedScale: theme.radius
            }
            TextField {
                id: albumCatalogField
                objectName: "albumCatalogField"
                Layout.fillWidth: true
                placeholderText: qsTr("Catalog number (optional)")
                Material.roundedScale: theme.radius
            }
            TextField {
                id: albumFeaturesField
                objectName: "albumFeaturesField"
                Layout.fillWidth: true
                placeholderText: qsTr("Features (comma separated)")
                Material.roundedScale: theme.radius
            }
            Item { Layout.fillHeight: true }
        }
    }

    Dialog {
        id: importDialog
        objectName: "importDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Import album metadata")
        Material.roundedScale: theme.radius
        implicitWidth: 680
        implicitHeight: 560

        property int sourceIndex: 0
        property var results: []
        property string statusText: ""

        function sourceName() {
            return importDialog.sourceIndex === 0 ? "MusicBrainz" : "Discogs"
        }

        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: theme.radius
        }

        Connections {
            target: lookup
            function onSearchFinished(releases, error) {
                if (error) {
                    importDialog.results = []
                    importDialog.statusText = qsTr("Import failed: %1").arg(error)
                    return
                }
                importDialog.results = releases
                importDialog.statusText = releases.length
                    ? qsTr("Found %1 release(s)").arg(releases.length)
                    : qsTr("No releases found")
                if (releases.length === 1) {
                    importDialog.statusText = qsTr("Loading %1...").arg(importDialog.sourceName())
                    lookup.loadRelease(importDialog.sourceName(), releases[0].id)
                }
            }
            function onReleaseFinished(release, tracks, error) {
                if (error) {
                    importDialog.statusText = qsTr("Import failed: %1").arg(error)
                    return
                }
                if (!tracks.length) {
                    importDialog.statusText = qsTr("No tracks found in this release")
                    return
                }
                albumTitleField.text = release.title || albumTitleField.text
                albumYearField.text = release.year > 0 ? String(release.year) : albumYearField.text
                albumCatalogField.text = release.catalog || ""
                albumFeaturesField.text = release.features || ""
                albumDialog.importedTracks = tracks
                albumDialog.hasImported = true
                importDialog.close()
            }
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Label {
                    text: qsTr("Source")
                    color: win.dim
                    font.pixelSize: win.fs - 1
                }
                ComboBox {
                    id: importSourceCombo
                    objectName: "importSourceCombo"
                    Layout.fillWidth: true
                    model: [qsTr("MusicBrainz"), qsTr("Discogs")]
                    currentIndex: importDialog.sourceIndex
                    onCurrentIndexChanged: importDialog.sourceIndex = currentIndex
                    Material.roundedScale: theme.radius
                }
            }
            TextField {
                id: importArtistField
                objectName: "importArtistField"
                Layout.fillWidth: true
                placeholderText: qsTr("Artist")
                Material.roundedScale: theme.radius
            }
            TextField {
                id: importTitleField
                objectName: "importTitleField"
                Layout.fillWidth: true
                placeholderText: qsTr("Title")
                Material.roundedScale: theme.radius
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Button {
                    id: importSearchButton
                    objectName: "importSearchButton"
                    text: qsTr("Search")
                    onClicked: {
                        importDialog.results = []
                        importDialog.statusText = qsTr("Searching %1...").arg(importDialog.sourceName())
                        lookup.searchReleases(importDialog.sourceName(),
                                              importArtistField.text, importTitleField.text)
                    }
                    Material.roundedScale: theme.radius
                }
                Label {
                    id: importStatusLabel
                    objectName: "importStatusLabel"
                    Layout.fillWidth: true
                    text: importDialog.statusText
                    color: win.dim
                    font.pixelSize: win.fs - 1
                    wrapMode: Text.Wrap
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: win.card
                border.color: win.line
                radius: theme.radius
                ListView {
                    id: importResultsList
                    objectName: "importResultsList"
                    anchors.fill: parent
                    anchors.margins: 4
                    clip: true
                    model: importDialog.results
                    currentIndex: -1
                    delegate: Item {
                        objectName: "importResultRow"
                        required property int index
                        required property var modelData
                        width: ListView.view.width
                        height: 58
                        Rectangle {
                            anchors.fill: parent
                            color: ListView.isCurrentItem ? (theme.colors.selection || theme.accent) : "transparent"
                            radius: theme.radius
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: importResultsList.currentIndex = index
                        }
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                text: modelData.title || qsTr("Unknown")
                                font.bold: true
                                font.pixelSize: win.fs
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("%1 (%2) — %3").arg(modelData.year || qsTr("Unknown"))
                                      .arg(modelData.format || qsTr("Unknown"))
                                      .arg(modelData.tracks || 0)
                                color: win.dim
                                font.pixelSize: win.fs - 2
                                elide: Text.ElideRight
                            }
                        }
                    }
                    Label {
                        anchors.centerIn: parent
                        visible: importResultsList.count === 0
                        text: qsTr("No releases found")
                        color: win.dim
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Cancel")
                    onClicked: importDialog.reject()
                    Material.roundedScale: theme.radius
                }
                Button {
                    id: importSelectButton
                    objectName: "importSelectButton"
                    text: qsTr("Import selected")
                    enabled: importResultsList.currentIndex >= 0 && importDialog.results.length > 0
                    onClicked: {
                        const selected = importDialog.results[importResultsList.currentIndex]
                        importDialog.statusText = qsTr("Loading %1...").arg(importDialog.sourceName())
                        lookup.loadRelease(importDialog.sourceName(), selected.id)
                    }
                    Material.roundedScale: theme.radius
                }
            }
        }
    }

    Dialog {
        id: artistDialog
        objectName: "artistDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: renaming ? qsTr("Edit artist") : qsTr("New artist")
        Material.roundedScale: theme.radius
        property int artistId: -1
        property bool renaming: false
        standardButtons: Dialog.Ok | Dialog.Cancel

        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: theme.radius
        }

        onOpened: {
            artistNameField.text = artistDialog.renaming ? backend.artist.name || "" : ""
            artistNameField.forceActiveFocus()
        }
        onAccepted: {
            const ok = artistDialog.renaming
                ? backend.renameArtist(artistDialog.artistId, artistNameField.text)
                : backend.createArtist(artistNameField.text)
            if (ok)
                artistDialog.close()
        }

        TextField {
            id: artistNameField
            objectName: "artistNameField"
            implicitWidth: 340
            placeholderText: qsTr("Name")
            Material.roundedScale: theme.radius
            onAccepted: artistDialog.accept()
        }
    }

    Dialog {
        id: trackDialog
        objectName: "trackDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: trackId > 0 ? qsTr("Edit track") : qsTr("Add track")
        Material.roundedScale: theme.radius
        implicitWidth: 560
        implicitHeight: Math.min(win.height - 60, Math.max(480, 340 + win.fs * 10))
        property int trackId: -1
        standardButtons: Dialog.Ok | Dialog.Cancel

        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: theme.radius
        }

        onOpened: {
            if (trackDialog.trackId > 0) {
                trackTitleField.text = backend.track.title || ""
                trackDiscField.value = backend.track.disc || 1
                trackSideCombo.currentIndex = backend.track.side === "B" ? 1 : 0
                trackPlacementField.value = backend.track.placement || 1
                trackPlaytimeField.text = backend.track.playtime || ""
            } else {
                trackTitleField.text = ""
                trackDiscField.value = 1
                trackSideCombo.currentIndex = 0
                trackPlacementField.value = 1
                trackPlaytimeField.text = ""
            }
            trackTitleField.forceActiveFocus()
        }

        onAccepted: {
            const ok = trackDialog.trackId > 0
                ? backend.updateSong(trackDialog.trackId, trackTitleField.text, trackDiscField.value,
                                     trackSideCombo.currentText, trackPlacementField.value, trackPlaytimeField.text)
                : backend.createSong(backend.album.itemId, trackTitleField.text, trackDiscField.value,
                                     trackSideCombo.currentText, trackPlacementField.value, trackPlaytimeField.text)
            if (ok)
                trackDialog.close()
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            GridLayout {
                Layout.fillWidth: true
                columns: 2
                rowSpacing: 10
                columnSpacing: 14
                LayoutMirroring.enabled: win.rightToLeft
                LayoutMirroring.childrenInherit: true

                Label { text: qsTr("Title"); color: win.dim; font.pixelSize: win.fs - 1 }
                TextField {
                    id: trackTitleField
                    objectName: "trackTitleField"
                    Layout.fillWidth: true
                    Material.roundedScale: theme.radius
                }
                Label { text: qsTr("Disc"); color: win.dim; font.pixelSize: win.fs - 1 }
                SpinBox {
                    id: trackDiscField
                    Layout.fillWidth: true
                    from: 1
                    to: 20
                    Material.roundedScale: theme.radius
                }
                Label { text: qsTr("Side"); color: win.dim; font.pixelSize: win.fs - 1 }
                ComboBox {
                    id: trackSideCombo
                    Layout.fillWidth: true
                    model: ["A", "B"]
                    Material.roundedScale: theme.radius
                }
                Label { text: qsTr("Placement"); color: win.dim; font.pixelSize: win.fs - 1 }
                SpinBox {
                    id: trackPlacementField
                    Layout.fillWidth: true
                    from: 1
                    to: 99
                    Material.roundedScale: theme.radius
                }
                Label { text: qsTr("Playtime (M:SS)"); color: win.dim; font.pixelSize: win.fs - 1 }
                TextField {
                    id: trackPlaytimeField
                    objectName: "trackPlaytimeField"
                    Layout.fillWidth: true
                    Material.roundedScale: theme.radius
                }
            }
            Item { Layout.fillHeight: true }
        }
    }

    Dialog {
        id: confirmDialog
        objectName: "confirmDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        title: qsTr("Are you sure?")
        Material.roundedScale: theme.radius
        property string question: ""
        property int targetId: -1
        property int kind: 0
        contentWidth: 340
        standardButtons: Dialog.Ok | Dialog.Cancel

        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: theme.radius
        }

        onAccepted: {
            if (confirmDialog.kind === 0)
                backend.deleteAlbum(confirmDialog.targetId)
            else if (confirmDialog.kind === 1)
                backend.deleteArtist(confirmDialog.targetId)
            else
                backend.deleteSong(confirmDialog.targetId)
        }

        Label {
            text: confirmDialog.question
            wrapMode: Text.Wrap
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Shortcuts")
                font.pixelSize: win.fs + 4
                font.bold: true
            }

            Repeater {
                model: [
                    { keys: "F1", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Ctrl+Shift+/", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Ctrl+F", action: qsTr("Focus search") },
                    { keys: "Ctrl+N", action: qsTr("New album") },
                    { keys: "Ctrl+Shift+A", action: qsTr("New artist") },
                    { keys: "Ctrl+E", action: qsTr("Edit album") },
                    { keys: "Ctrl+R", action: qsTr("Edit artist") },
                    { keys: "Ctrl+T", action: qsTr("Add track") },
                    { keys: "Ctrl+D", action: qsTr("Delete album") },
                    { keys: "Ctrl+Backspace", action: qsTr("Delete artist") },
                    { keys: "Ctrl+Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24
                    Label {
                        Layout.preferredWidth: 120
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
