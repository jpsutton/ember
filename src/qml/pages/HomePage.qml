// SPDX-License-Identifier: GPL-3.0-only
import QtQuick
import Ember

// Amber's home screen with the vertical menu: a dark blade on the left with
// the libraries, fanart from the focused library behind it, and a submenu
// that slides in on Left.
FocusScope {
    id: page
    objectName: "home"

    property var app
    // The player this page covers (Home during playback), still playing;
    // Back returns to it.
    property var player: null
    readonly property bool overPlayer: player !== null && player.active

    readonly property var menuItems: {
        // Music libraries share one Music entry, where the first of them is.
        const items = []
        for (const library of Session.shownLibraries) {
            if (library.collectionType !== "music") items.push({ title: library.name, kind: "library", library: library })
            else if (!items.some(e => e.kind === "music")) items.push({ title: qsTr("Music"), kind: "music" })
        }
        // Music playing behind: a way back to it, after the libraries (so
        // the libraries keep their places).
        if (page.app.musicActive) items.push({ title: qsTr("Now playing"), kind: "nowplaying" })
        items.push({ title: qsTr("Search"), kind: "search" })
        items.push({ title: qsTr("Settings"), kind: "settings" })
        return items
    }
    readonly property var focused: menuItems[menu.currentIndex] || ({})
    // The library behind the focused entry (Music: the first music library).
    readonly property var focusedLibrary: focused.kind === "library" ? focused.library
                                          : focused.kind === "music" ? (page.app.musicLibraries()[0] || null) : null

    // The menu keeps its place when Now playing comes or goes: a new model
    // puts the highlight back on the first row, so remember the focused
    // entry and go back to it.
    property string focusedKey: ""
    property int focusedIndex: 0
    property int knownCount: 0
    function entryKey(entry) { return entry ? (entry.kind === "library" ? entry.library.id : entry.kind) : "" }
    onMenuItemsChanged: Qt.callLater(() => {
        const index = page.menuItems.findIndex(e => page.entryKey(e) === page.focusedKey)
        // Gone (Now playing itself): the row that took its place.
        menu.currentIndex = index >= 0 ? index : Math.min(page.focusedIndex, page.menuItems.length - 1)
        page.knownCount = page.menuItems.length
    })
    Component.onCompleted: knownCount = menuItems.length
    Connections {
        target: menu
        function onCurrentIndexChanged() {
            if (page.menuItems.length !== page.knownCount) return
            page.focusedKey = page.entryKey(page.menuItems[menu.currentIndex])
            page.focusedIndex = menu.currentIndex
        }
    }

    // Submenu entries for a library, by its type.
    function submenuFor(library) {
        const types = page.app.libraryTypes(library.collectionType)
        const context = { libraryId: library.id, collectionType: library.collectionType, viewKey: library.id }
        const all = { mode: "items", parentId: library.id, includeTypes: types, recursive: types !== "" }
        // The library's playable items (films, episodes) newest first: by
        // date added, or by the date they aired or became available.
        const leaves = { parentId: library.id, includeTypes: page.app.leafTypes(library.collectionType) }
        const added = Object.assign({ mode: "items", recursive: true, sortBy: "DateCreated", descending: true }, leaves)
        const aired = Object.assign({ mode: "aired" }, leaves)
        const entries = []
        function add(title, query, extra) {
            entries.push({ title: title, query: query, context: Object.assign({}, context, extra || {}) })
        }
        function addRecent() {
            add(qsTr("Recently added"), added, { viewKey: library.id + "-recent", fixedSort: true,
                                                 listTitle: library.name + " · " + qsTr("Recently added") })
            add(qsTr("Recently aired"), aired, { viewKey: library.id + "-aired", fixedSort: true,
                                                 listTitle: library.name + " · " + qsTr("Recently aired") })
        }
        if (library.collectionType === "movies") {
            add(qsTr("All movies"), all)
            addRecent()
            add(qsTr("In progress"), { mode: "resume", parentId: library.id, includeTypes: "Movie" }, { viewKey: "", fixedSort: true })
            add(qsTr("Unwatched"), Object.assign({}, all, { hideWatched: true }), { viewKey: library.id + "-unwatched" })
            add(qsTr("Genres"), { mode: "genres", parentId: library.id, includeTypes: "Movie" }, { viewKey: "", fixedSort: true })
            add(qsTr("Years"), { mode: "years", parentId: library.id, includeTypes: "Movie" }, { viewKey: "", fixedSort: true })
            add(qsTr("Collections"), { mode: "items", includeTypes: "BoxSet", recursive: true }, { viewKey: "collections" })
        } else if (library.collectionType === "tvshows") {
            add(qsTr("All shows"), all)
            add(qsTr("Next up"), { mode: "nextup", parentId: library.id }, { viewKey: "", fixedSort: true })
            addRecent()
            add(qsTr("In progress"), { mode: "resume", parentId: library.id, includeTypes: "Episode" }, { viewKey: "", fixedSort: true })
            add(qsTr("Unwatched shows"), Object.assign({}, all, { hideWatched: true }), { viewKey: library.id + "-unwatched" })
            add(qsTr("Genres"), { mode: "genres", parentId: library.id, includeTypes: "Series" }, { viewKey: "", fixedSort: true })
            add(qsTr("Years"), { mode: "years", parentId: library.id, includeTypes: "Series" }, { viewKey: "", fixedSort: true })
        } else if (library.collectionType === "music") {
            const songs = { mode: "items", parentId: library.id, includeTypes: "Audio", recursive: true }
            add(qsTr("Albums"), all)
            add(qsTr("Artists"), { mode: "artists", parentId: library.id }, { viewKey: library.id + "-artists" })
            add(qsTr("Songs"), songs, { viewKey: library.id + "-songs" })
            add(qsTr("Recently added"), Object.assign({}, all, { sortBy: "DateCreated", descending: true }),
                { viewKey: library.id + "-recent", fixedSort: true, listTitle: library.name + " · " + qsTr("Recently added") })
            add(qsTr("Recently played"), Object.assign({}, songs, { filters: "IsPlayed", sortBy: "DatePlayed", descending: true }),
                { viewKey: "", fixedSort: true, listTitle: library.name + " · " + qsTr("Recently played") })
            add(qsTr("Most played"), Object.assign({}, songs, { filters: "IsPlayed", sortBy: "PlayCount", descending: true }),
                { viewKey: "", fixedSort: true, listTitle: library.name + " · " + qsTr("Most played") })
            add(qsTr("Favourites"), Object.assign({}, songs, { filters: "IsFavorite" }), { viewKey: library.id + "-favourites" })
            add(qsTr("Genres"), { mode: "musicgenres", parentId: library.id }, { viewKey: "", fixedSort: true })
            add(qsTr("Years"), { mode: "years", parentId: library.id, includeTypes: "MusicAlbum" }, { viewKey: "", fixedSort: true })
            add(qsTr("Playlists"), { mode: "items", includeTypes: "Playlist", mediaTypes: "Audio", recursive: true },
                { viewKey: "playlists" })
            entries.push({ title: qsTr("Shuffle all"), action: () => page.app.playMusic(library, true) })
        } else {
            add(qsTr("Browse"), all)
            // A collection library's films aren't its descendants.
            if (library.collectionType !== "boxsets") addRecent()
            add(qsTr("In progress"), { mode: "resume", parentId: library.id }, { viewKey: "", fixedSort: true })
        }
        return entries
    }

    // Music's submenu: the library's, or with several music libraries, the
    // libraries, each opening its own.
    function musicSubmenu() {
        const libraries = page.app.musicLibraries()
        if (libraries.length === 1) return submenuFor(libraries[0])
        return libraries.map(l => ({ title: l.name, submenu: () => submenuFor(l) }))
    }

    function activate(entry) {
        if (entry.kind === "nowplaying") page.app.showMusicPlayer()
        else if (entry.kind === "music") page.app.openMusic()
        else if (entry.kind === "library" && entry.library.collectionType === "livetv") page.app.openLiveTv()
        else if (entry.kind === "library") page.app.openLibrary(entry.library)
        else if (entry.kind === "search") page.app.stack.push(page.app.searchPageComponent)
        else if (entry.kind === "settings") page.app.stack.push(page.app.settingsPageComponent)
    }

    // Settings' submenu: the settings page, and switching servers.
    function settingsSubmenu() {
        return [
            { title: qsTr("Settings"), action: () => page.app.stack.push(page.app.settingsPageComponent) },
            { title: qsTr("Switch server"), action: () => page.app.switchServer() },
        ]
    }

    function openSubmenu() {
        // Live TV opens straight to its guide.
        if (page.focused.kind === "library" && page.focused.library.collectionType === "livetv") return
        if (page.focused.kind === "library") submenuEntries = submenuFor(page.focused.library)
        else if (page.focused.kind === "music") submenuEntries = musicSubmenu()
        else if (page.focused.kind === "settings") submenuEntries = settingsSubmenu()
        else return
        submenuStack = []
        submenu.currentIndex = 0
        submenuOpen = true
        submenu.forceActiveFocus()
    }

    function closeSubmenu() {
        submenuOpen = false
        submenuStack = []
        menu.forceActiveFocus()
    }

    // Nested submenus (a music library's, under Music): the menus above the
    // one showing, to go back to.
    // The menus above the one showing (entries and highlight), and the
    // entries showing. Kept here rather than read back from the view, which
    // hands out its own copy of the model.
    property var submenuStack: []
    property var submenuEntries: []

    function enterSubmenu(entries) {
        submenuStack = submenuStack.concat([{ entries: submenuEntries, index: submenu.currentIndex }])
        submenuEntries = entries
        submenu.currentIndex = 0
    }

    // Back or Left: up one level, or shut.
    function leaveSubmenu() {
        if (submenuStack.length === 0) { closeSubmenu(); return }
        const previous = submenuStack[submenuStack.length - 1]
        submenuStack = submenuStack.slice(0, -1)
        submenuEntries = previous.entries
        submenu.currentIndex = previous.index
    }

    property bool submenuOpen: false

    // Random fanart from the focused library, changing every 20 s.
    ItemListModel {
        id: fanart
        // Collections and Live TV have no fanart of their own; use any film's.
        readonly property bool collections: page.focusedLibrary !== null
                                            && ["boxsets", "livetv"].indexOf(page.focusedLibrary.collectionType) >= 0
        mode: "items"
        parentId: page.focusedLibrary !== null && !collections ? page.focusedLibrary.id : ""
        includeTypes: page.focusedLibrary !== null && !collections
                      ? (page.app.libraryTypes(page.focusedLibrary.collectionType) || "Movie,Series") : "Movie,Series"
        recursive: true
        sortBy: "Random"
        onLoaded: backdropTimer.pick()
    }
    Timer {
        id: backdropTimer
        interval: 20000
        repeat: true
        running: page.visible
        property int cursor: 0
        function pick() {
            for (let i = 0; i < fanart.count; ++i) {
                const item = fanart.get((cursor + i) % fanart.count)
                if (item.backdrop) {
                    backdrop.source = item.backdrop
                    cursor = (cursor + i + 1) % fanart.count
                    return
                }
            }
        }
        onTriggered: pick()
    }

    Backdrop {
        id: backdrop
        anchors.fill: parent
        dim: 0.25
    }

    // Clock, top right, as on Amber's home.
    Text {
        id: clock
        anchors.right: parent.right
        anchors.rightMargin: Theme.px(60)
        anchors.top: parent.top
        anchors.topMargin: Theme.px(36)
        font.family: Theme.fontFamily
        font.pixelSize: Theme.px(44)
        color: Theme.text
        style: Text.Outline
        styleColor: "#80000000"
        function update() { text = Qt.formatTime(new Date(), Qt.locale().timeFormat(Locale.ShortFormat)) }
        Timer { interval: 10000; running: true; repeat: true; triggeredOnStart: true; onTriggered: clock.update() }
    }

    // The blade.
    Rectangle {
        id: blade
        width: Theme.px(440)
        height: parent.height
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0; color: "#f20c0d10" }
            GradientStop { position: 0.85; color: "#d90c0d10" }
            GradientStop { position: 1.0; color: "#a00c0d10" }
        }

        MenuList {
            id: menu
            x: Theme.px(30)
            y: Theme.px(60)
            width: Theme.px(380)
            height: parent.height - Theme.px(120)
            focus: true
            staticMode: EmberSettings.staticMenu
            // Amber's static menu starts on its third row.
            staticOffset: 2
            fontFamily: Theme.menuFontFamily
            model: page.menuItems
            dimmed: page.submenuOpen
            onActivated: (index) => page.activate(page.menuItems[index])
            Keys.onPressed: (event) => {
                // Left or Back opens the submenu, as in Amber; Home is the
                // root, so Back has nowhere else to go, unless a video plays
                // under this page.
                if (event.key === Qt.Key_Back && page.overPlayer) {
                    page.app.stack.pop()
                    event.accepted = true
                } else if (event.key === Qt.Key_Left || event.key === Qt.Key_Back) {
                    page.openSubmenu()
                    event.accepted = true
                } else if (event.key === Qt.Key_Menu) {
                    page.openSubmenu()
                    event.accepted = true
                }
            }
        }
    }

    // Library statistics under the clock.
    Text {
        anchors.right: parent.right
        anchors.rightMargin: Theme.px(60)
        anchors.top: clock.bottom
        anchors.topMargin: Theme.px(6)
        visible: page.focused.kind === "library" && fanart.totalCount > 0 && !fanart.collections
        text: (page.focused.title || "") + "  " + fanart.totalCount
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFont
        font.letterSpacing: Theme.px(1)
        color: Theme.dim
        style: Text.Outline
        styleColor: "#80000000"
    }

    // What plays under this page, bottom right.
    Text {
        anchors.right: parent.right
        anchors.rightMargin: Theme.px(60)
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.px(40)
        width: parent.width * 0.5
        horizontalAlignment: Text.AlignRight
        elide: Text.ElideMiddle
        visible: page.overPlayer
        text: {
            if (!page.overPlayer) return ""
            const playback = page.player.playback
            const name = playback.item.type === "Episode" && playback.subtitle !== ""
                ? playback.title + " · " + playback.subtitle : playback.title
            return qsTr("Playing %1 · Back returns to it").arg(name)
        }
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFont
        color: Theme.highlight
        style: Text.Outline
        styleColor: "#80000000"
    }

    // The submenu slides in over the blade.
    Rectangle {
        id: submenuPanel
        width: Theme.px(400)
        height: parent.height
        x: page.submenuOpen ? 0 : -width
        color: "#f2101116"
        visible: x > -width
        Behavior on x { NumberAnimation { duration: 250; easing.type: Easing.OutCubic } }

        // Short submenus sit in the middle of the screen, as in Amber.
        MenuList {
            id: submenu
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            height: Math.min(parent.height - Theme.px(120), rowHeight * count)
            staticMode: true
            barHighlight: true
            rowHeight: Theme.px(64)
            fontSize: Theme.rowFont
            horizontalAlignment: Text.AlignLeft
            dimmed: false
            model: page.submenuEntries
            onActivated: (index) => {
                const entry = page.submenuEntries[index]
                if (entry.submenu) { page.enterSubmenu(entry.submenu()); return }
                page.closeSubmenu()
                if (entry.action) entry.action()
                else page.app.openList(entry.context.listTitle || entry.title, entry.query, entry.context)
            }
            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_Right) {
                    page.closeSubmenu()
                    event.accepted = true
                } else if (event.key === Qt.Key_Back || event.key === Qt.Key_Left) {
                    page.leaveSubmenu()
                    event.accepted = true
                }
            }
        }
    }
}
