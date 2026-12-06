/*
 * Copyright (C) 2026 SFG545
 *
 * This file is part of Orchard.
 *
 * Orchard is free software: you can redistribute it and/or modify it under the
 * terms of the GNU Affero General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option) any
 * later version.
 *
 * Orchard is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR
 * A PARTICULAR PURPOSE. See the GNU Affero General Public License for more
 * details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with Orchard. If not, see <https://www.gnu.org/licenses/>.
 */

import Orchard
import QtQuick
import QtQuick.Controls
import "../../components"
import "../../components/home"

Item {
    id: root
    property string query: ""
    property string filter: "all"
    property bool loading: false
    property string errorMessage: ""
    property var sections: []
    property var soundcloudSections: []
    property bool soundcloudLoading: false
    property string soundcloudError: ""
    property bool soundcloudActive: false
    // Offline search covers downloaded and local songs and playlists only.
    readonly property var filters: OrchardNetwork.offline
        ? [{label: qsTr("All"), value: "all"}, {label: qsTr("Songs"), value: "songs"}, {label: qsTr("Playlists"), value: "playlists"}]
        : [
            {label: qsTr("All"), value: "all"}, {label: qsTr("Songs"), value: "songs"},
            {label: qsTr("Videos"), value: "videos"}, {label: qsTr("Albums"), value: "albums"},
            {label: qsTr("Artists"), value: "artists"}, {label: qsTr("Playlists"), value: "playlists"}
        ]
    readonly property int primaryCount: sections.reduce((n, s) => n + (s.items || []).length, 0)
    readonly property int soundcloudCount: soundcloudSections.reduce((n, s) => n + (s.items || []).length, 0)
    readonly property int resultCount: primaryCount + soundcloudCount
    readonly property bool anyLoading: loading || soundcloudLoading
    readonly property var topResult: ((sections.find(s => s.key === "songs") || sections[0] || soundcloudSections.find(s => s.key === "songs") || soundcloudSections[0] || {}).items || [])[0] || ({})
    signal filterRequested(string filter)
    signal retryRequested
    signal songRequested(var song)
    signal unsupportedRequested(var media)
    signal albumRequested(var album)
    signal artistRequested(var artist)
    signal playlistRequested(var playlist)
    function credit(m) { return (m.artists || []).join(", ") || m.artist || m.subtitle || ""; }
    function activate(m, category) {
        if (category === "videos" || m.type === "video") unsupportedRequested(m);
        else if (m.type === "album") albumRequested(m);
        else if (m.type === "artist") artistRequested(m);
        else if (m.type === "playlist") playlistRequested(m);
        else if (m.id && !m.unplayable) songRequested(m);
    }
    onSectionsChanged: { scroll.contentY = 0; if (resultCount > 0) resultsEntrance.restart(); }
    // Results arrive in one batch; lift the column in, then let rows trickle after it.
    ParallelAnimation {
        id: resultsEntrance
        NumberAnimation { target: content; property: "opacity"; from: 0; to: 1; duration: Motion.normal; easing.type: Motion.enter }
        NumberAnimation { target: contentShift; property: "y"; from: Motion.rise; to: 0; duration: Motion.slow; easing.type: Motion.enter }
    }

    component Caption: Text {
        color: "#f2f0eb"; font.family: "Inter"; font.pixelSize: 12; elide: Text.ElideRight
    }
    component Panel: Rectangle { radius: 13; color: "#10ffffff"; border.color: "#14ffffff" }
    component Options: Button {
        id: options
        property var media: ({})
        width: 26; height: 32
        Accessible.name: qsTr("More options for %1").arg(media.title || "")
        onClicked: menu.popup(options, 0, height)
        background: Rectangle { radius: 7; color: options.hovered || options.activeFocus ? "#20ffffff" : "transparent" }
        contentItem: Caption { text: "⋮"; font.pixelSize: 22; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
        MediaMenuHost {
            id: menu; media: options.media
            onAlbumRequested: album => root.albumRequested(album)
            onArtistRequested: artist => root.artistRequested(artist)
            onPlaylistRequested: playlist => root.playlistRequested(playlist)
        }
    }
    component Duration: Rectangle {
        property string text: ""
        visible: Boolean(text); width: clockLabel.implicitWidth + 8; height: 18; radius: 4; color: "#d9000000"
        Caption { id: clockLabel; anchors.centerIn: parent; text: parent.text; font.pixelSize: 10; font.weight: Font.DemiBold }
    }
    component SourceHeading: Row {
        property string label: ""
        property color badgeColor: "#fa2d48"
        property int count: 0
        property bool busy: false
        property string errorText: ""
        spacing: 10
        height: 30
        Rectangle { width: 8; height: 8; radius: 4; anchors.verticalCenter: parent.verticalCenter; color: parent.badgeColor }
        Caption { text: parent.label; font.pixelSize: 15; font.weight: Font.DemiBold; anchors.verticalCenter: parent.verticalCenter }
        Caption {
            visible: parent.busy || parent.count > 0 || Boolean(parent.errorText)
            text: parent.busy ? qsTr("Searching…") : parent.errorText ? parent.errorText : qsTr("%1 results").arg(parent.count)
            color: parent.errorText ? "#e6a197" : "#a9aba4"
            font.pixelSize: 11
            anchors.verticalCenter: parent.verticalCenter
        }
    }
    component SectionBlocks: Column {
        id: blocksRoot
        property var sourceSections: []
        width: parent ? parent.width : 0
        spacing: 10
        Repeater {
            model: [
                blocksRoot.sourceSections.filter(s => ["songs", "videos", "artists"].includes(s.key)),
                blocksRoot.sourceSections.filter(s => ["albums", "playlists"].includes(s.key))
            ]
            Flow {
                id: group
                required property var modelData
                width: blocksRoot.width; spacing: 10
                visible: group.modelData.length > 0
                Repeater {
                    model: group.modelData
                    Panel {
                        id: panel
                        required property var modelData
                        readonly property bool tiles: ["albums", "playlists"].includes(modelData.key)
                        readonly property bool coverGrid: tiles && root.filter !== "all"
                        readonly property var entries: root.filter === "all" ? modelData.items.slice(0, 5) : modelData.items
                        readonly property int columns: tiles ? (coverGrid ? Math.max(2, Math.floor((width - 14) / 220)) : 5) : 1
                        width: root.filter === "all" && root.width >= 900
                            ? (group.width - (group.modelData.length - 1) * group.spacing) / Math.max(1, group.modelData.length)
                            : group.width
                        height: !tiles && root.filter === "all" ? 320 : results.y + results.height + 10
                        Caption { x: 12; y: 10; text: panel.modelData.title; font.pixelSize: 18; font.weight: Font.DemiBold }
                        Button {
                            id: viewAll
                            anchors.right: parent.right; anchors.rightMargin: 10; y: 8; height: 26
                            visible: root.filter === "all"
                            onClicked: root.filterRequested(panel.modelData.key)
                            background: Rectangle { radius: 7; color: viewAll.hovered || viewAll.activeFocus ? "#18ffffff" : "transparent" }
                            contentItem: Caption { text: qsTr("View all  ›"); color: "#c9cac2"; font.pixelSize: 11; verticalAlignment: Text.AlignVCenter }
                        }
                        Item {
                            id: results
                            x: panel.tiles ? 14 : 6; y: 40; width: parent.width - x * 2
                            readonly property real spacing: panel.tiles ? 14 : 0
                            readonly property real entryWidth: panel.tiles ? (width - (panel.columns - 1) * spacing) / panel.columns : width
                            readonly property real entryHeight: panel.tiles ? entryWidth * (panel.coverGrid ? 1 : 0.66) + 70 : 54
                            readonly property real stride: entryHeight + spacing
                            readonly property int rows: Math.ceil(panel.entries.length / panel.columns)
                            readonly property real viewportTop: scroll.contentY - blocksRoot.y - group.y - panel.y - y
                            readonly property int firstRow: Math.min(rows, Math.max(0, Math.floor(viewportTop / stride) - 1))
                            readonly property int endRow: Math.min(rows, Math.max(firstRow, Math.ceil((viewportTop + scroll.height) / stride) + 1))
                            readonly property int firstIndex: Math.min(panel.entries.length, firstRow * panel.columns)
                            readonly property int endIndex: Math.min(panel.entries.length, endRow * panel.columns)
                            property int loadedFirst: 0
                            height: Math.max(0, rows * stride - spacing)
                            onFirstIndexChanged: Qt.callLater(syncWindow)
                            onEndIndexChanged: Qt.callLater(syncWindow)
                            Component.onCompleted: syncWindow()

                            function syncWindow() {
                                if (firstIndex >= loadedFirst + visibleEntries.count || endIndex <= loadedFirst) {
                                    visibleEntries.clear();
                                    loadedFirst = firstIndex;
                                }
                                if (firstIndex > loadedFirst) {
                                    visibleEntries.remove(0, firstIndex - loadedFirst);
                                    loadedFirst = firstIndex;
                                }
                                while (loadedFirst > firstIndex) {
                                    --loadedFirst;
                                    visibleEntries.insert(0, {entryIndex: loadedFirst});
                                }
                                const count = endIndex - firstIndex;
                                if (visibleEntries.count > count)
                                    visibleEntries.remove(count, visibleEntries.count - count);
                                while (visibleEntries.count < count)
                                    visibleEntries.append({entryIndex: firstIndex + visibleEntries.count});
                            }

                            ListModel { id: visibleEntries }
                            Repeater {
                                model: visibleEntries
                                Item {
                                    id: entry
                                    required property int entryIndex
                                    readonly property var modelData: panel.entries[entryIndex] || ({})
                                    x: (entryIndex % panel.columns) * (results.entryWidth + results.spacing)
                                    y: Math.floor(entryIndex / panel.columns) * results.stride
                                    Component.onCompleted: if (resultsEntrance.running) { opacity = 0; entryEntrance.start(); }
                                    SequentialAnimation {
                                        id: entryEntrance
                                        PauseAnimation { duration: Math.min(entry.entryIndex, 8) * Motion.stagger }
                                        NumberAnimation { target: entry; property: "opacity"; to: 1; duration: Motion.normal; easing.type: Motion.enter }
                                    }
                                    readonly property bool video: panel.modelData.key === "videos"
                                    readonly property bool artist: panel.modelData.key === "artists"
                                    width: results.entryWidth
                                    height: results.entryHeight
                                    Button {
                                        id: itemButton
                                        anchors.fill: parent; padding: 0
                                        onClicked: root.activate(entry.modelData, panel.modelData.key)
                                        Accessible.name: entry.modelData.title || ""
                                        background: Rectangle { radius: 8; color: itemButton.hovered ? "#23ffffff" : "transparent"; border.color: itemButton.activeFocus ? OrchardAppearance.accentStrong : "transparent" }
                                        contentItem: Item {
                                            RoundedArtwork {
                                                id: art
                                                x: panel.tiles ? 0 : 5; y: panel.tiles ? 0 : 5
                                                width: panel.tiles ? parent.width : entry.video ? 88 : 44
                                                height: panel.tiles ? width * (panel.coverGrid ? 1 : 0.66) : 44
                                                radius: entry.artist ? 22 : 6; source: entry.modelData.thumbnail || ""
                                                Duration { anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: 2; text: entry.video ? entry.modelData.duration || "" : "" }
                                            }
                                            Column {
                                                x: panel.tiles ? 0 : art.x + art.width + 12
                                                y: panel.tiles ? art.height + 7 : 12
                                                width: panel.tiles ? parent.width : parent.width - x - (entry.video || entry.artist ? 28 : (entry.modelData.snipped ? 112 : 63))
                                                spacing: 5
                                                Caption { width: parent.width; text: entry.modelData.title || ""; font.pixelSize: panel.coverGrid ? 14 : panel.tiles || entry.video ? 11 : 12; font.weight: Font.DemiBold }
                                                Caption { width: parent.width; text: root.credit(entry.modelData); font.pixelSize: panel.coverGrid ? 12 : 10; color: "#b8b9b2" }
                                                Caption {
                                                    width: parent.width; visible: panel.tiles
                                                    text: entry.modelData.itemCount || [entry.modelData.releaseType || "", entry.modelData.year || ""].filter(Boolean).join(" • ")
                                                    font.pixelSize: 10; color: "#999e94"
                                                }
                                            }
                                            Rectangle {
                                                visible: !panel.tiles && !entry.video && !entry.artist && Boolean(entry.modelData.snipped)
                                                anchors.right: durationLabel.left; anchors.rightMargin: 6; anchors.verticalCenter: parent.verticalCenter
                                                width: snipText.implicitWidth + 10; height: 17; radius: 4; color: "#33ff5500"; border.color: "#66ff5500"
                                                Caption { id: snipText; anchors.centerIn: parent; text: "Go+ 30s"; font.pixelSize: 9; font.weight: Font.DemiBold; color: "#ffb28a" }
                                            }
                                            Caption {
                                                id: durationLabel
                                                anchors.right: parent.right; anchors.rightMargin: 29; anchors.verticalCenter: parent.verticalCenter
                                                visible: !panel.tiles && !entry.video && !entry.artist
                                                text: entry.modelData.duration || ""; font.pixelSize: 10; color: "#c4c5bd"
                                            }
                                        }
                                    }
                                    Options { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; visible: !panel.tiles; media: entry.modelData }
                                    TapHandler { acceptedButtons: Qt.RightButton; onTapped: entryMenu.popup(entry, 0, entry.height) }
                                    MediaMenuHost {
                                        id: entryMenu; media: entry.modelData
                                        onAlbumRequested: album => root.albumRequested(album)
                                        onArtistRequested: artist => root.artistRequested(artist)
                                        onPlaylistRequested: playlist => root.playlistRequested(playlist)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    Row {
        id: tabs
        height: 48; spacing: 8
        Repeater {
            model: root.filters
            Button {
                id: tab
                required property var modelData
                implicitWidth: tabText.implicitWidth + 30; height: 32
                onClicked: root.filterRequested(modelData.value)
                background: Rectangle {
                    radius: 16
                    color: root.filter === tab.modelData.value ? "#f1f0ec" : tab.hovered ? "#20ffffff" : "#08ffffff"
                    border.color: tab.activeFocus ? OrchardAppearance.accentStrong : "#18ffffff"
                    Behavior on color { ColorAnimation { duration: Motion.normal } }
                }
                contentItem: Caption {
                    id: tabText; text: tab.modelData.label
                    color: root.filter === tab.modelData.value ? "#171b17" : "#d2d1cc"
                    Behavior on color { ColorAnimation { duration: Motion.normal } }
                    horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }
    Caption {
        anchors.right: parent.right; y: 10; visible: root.width > 780
        text: root.anyLoading ? qsTr("Searching…") : root.resultCount ? qsTr("%1 results").arg(root.resultCount) : ""
        color: "#b8b9b3"; font.pixelSize: 11
    }
    DetailFlickable {
        id: scroll
        anchors.top: tabs.bottom; anchors.bottom: parent.bottom; anchors.left: parent.left; anchors.right: parent.right
        contentWidth: width; contentHeight: content.height + 24; visible: root.resultCount > 0 || (root.soundcloudActive && (root.loading || root.soundcloudLoading) && root.query.trim().length > 0)
        Column {
            id: content
            width: scroll.width; spacing: 14
            transform: Translate { id: contentShift }
            SourceHeading {
                visible: root.soundcloudActive && (root.primaryCount > 0 || root.loading || Boolean(root.errorMessage))
                label: OrchardHome.homeSource === "apple_music" ? qsTr("Apple Music") : qsTr("YouTube Music")
                badgeColor: OrchardHome.homeSource === "apple_music" ? "#fa2d48" : "#ff4444"
                count: root.primaryCount
                busy: root.loading
                errorText: root.errorMessage
            }
            Panel {
                width: parent.width; height: root.width > 1000 ? 174 : 154; visible: root.filter === "all" && root.primaryCount > 0
                Button {
                    id: hero
                    anchors.fill: parent; anchors.margins: 12
                    onClicked: root.activate(root.topResult, "")
                    Accessible.name: root.topResult.title || ""
                    background: Rectangle { radius: 8; color: hero.hovered ? "#08ffffff" : "transparent"; border.color: hero.activeFocus ? OrchardAppearance.accentStrong : "transparent" }
                    contentItem: Item {
                        RoundedArtwork {
                            id: heroArt
                            width: root.topResult.type === "video" ? height * 16 / 9 : height
                            height: parent.height; radius: root.topResult.type === "artist" ? height / 2 : 8
                            source: root.topResult.thumbnail || ""
                            Rectangle {
                                anchors.centerIn: parent; width: 48; height: 48; radius: 24; color: "#88504a38"
                                LucideIcon { anchors.centerIn: parent; width: 23; height: 23; name: "play"; color: "#ffffff" }
                            }
                            Duration { anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: 6; text: root.topResult.duration || "" }
                        }
                        Column {
                            anchors.left: heroArt.right; anchors.leftMargin: 26; anchors.right: parent.right; anchors.rightMargin: 32
                            anchors.verticalCenter: parent.verticalCenter; spacing: 6
                            Caption { text: qsTr("Top result"); color: "#bdbdb5"; font.pixelSize: 11 }
                            Caption { width: parent.width; text: root.topResult.title || ""; font.pixelSize: 24; font.weight: Font.DemiBold }
                            Caption { width: parent.width; text: root.credit(root.topResult); font.pixelSize: 17; color: "#dfdfd8" }
                            Caption { width: parent.width; text: [root.topResult.views, root.topResult.year].filter(Boolean).join(" • "); visible: Boolean(text); color: "#bcbdb6" }
                            Caption { width: parent.width; text: root.topResult.description || root.topResult.album || ""; visible: Boolean(text); color: "#bcbdb6"; maximumLineCount: 2; wrapMode: Text.Wrap }
                        }
                    }
                }
                Options { anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: 10; media: root.topResult }
            }
            SectionBlocks {
                visible: root.primaryCount > 0
                sourceSections: root.sections
            }
            SourceHeading {
                visible: root.soundcloudActive && root.filter !== "videos" && (root.soundcloudCount > 0 || root.soundcloudLoading || Boolean(root.soundcloudError))
                label: qsTr("SoundCloud")
                badgeColor: "#ff5500"
                count: root.soundcloudCount
                busy: root.soundcloudLoading
                errorText: root.soundcloudError
            }
            SectionBlocks {
                visible: root.soundcloudCount > 0
                sourceSections: root.soundcloudSections
            }
        }
    }
    Column {
        anchors.centerIn: parent; width: Math.min(parent.width - 48, 420); spacing: 14
        opacity: root.resultCount === 0 && !scroll.visible ? 1 : 0; visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Motion.normal; easing.type: Motion.enter } }
        BusyIndicator { anchors.horizontalCenter: parent.horizontalCenter; running: root.anyLoading; visible: running }
        Caption {
            width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
            text: root.anyLoading
                ? (root.soundcloudActive ? qsTr("Searching Apple Music & SoundCloud…")
                    : (OrchardHome.homeSource === "apple_music" ? qsTr("Searching Apple Music…") : qsTr("Searching YouTube Music…")))
                : (root.errorMessage || root.soundcloudError)
                || (root.query.trim() ? (OrchardNetwork.offline ? qsTr("Nothing downloaded matches “%1”").arg(root.query.trim()) : qsTr("No results for “%1”").arg(root.query.trim()))
                    : OrchardNetwork.offline ? qsTr("Search the songs and playlists saved on this computer")
                    : qsTr("Search for songs, videos, albums, artists, and playlists"))
            color: (root.errorMessage || root.soundcloudError) ? "#e6a197" : "#b8b9b2"
        }
        Button { anchors.horizontalCenter: parent.horizontalCenter; text: qsTr("Try again"); visible: !root.anyLoading && Boolean(root.errorMessage || root.soundcloudError); onClicked: root.retryRequested() }
    }
}
