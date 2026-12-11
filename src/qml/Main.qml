// SPDX-License-Identifier: GPL-3.0-only
import QtQuick
import QtQuick.Controls
import QtQuick.Window
import Ember

Window {
    id: window

    required property bool windowed

    width: 1280
    height: 720
    visibility: windowed ? Window.Windowed : Window.FullScreen
    visible: true
    // Transparent: the video plane sits below the window.
    color: "transparent"
    title: "Ember"

    Binding { target: Theme; property: "screenHeight"; value: window.height }
    Binding { target: Theme; property: "scale"; value: EmberSettings.uiScale }
    Binding { target: Theme; property: "accent"; value: EmberSettings.accent }

    // What a library's lists contain, by collection type.
    function libraryTypes(collectionType) {
        switch (collectionType) {
        case "movies": return "Movie"
        case "tvshows": return "Series"
        case "boxsets": return "BoxSet"
        case "musicvideos": return "MusicVideo"
        case "music": return "MusicAlbum"
        default: return ""
        }
    }

    // The playable items a library holds, for its Recently added and
    // Recently aired submenu entries.
    function leafTypes(collectionType) {
        switch (collectionType) {
        case "movies": return "Movie"
        case "tvshows": return "Episode"
        case "musicvideos": return "MusicVideo"
        case "music": return "MusicAlbum"
        default: return "Movie,Episode,Video,MusicVideo"
        }
    }

    // The page for a whole library (OK on a home menu item).
    function openLibrary(library) {
        const types = libraryTypes(library.collectionType)
        openList(library.name, {
            mode: "items", parentId: library.id, includeTypes: types, recursive: types !== ""
        }, { libraryId: library.id, collectionType: library.collectionType, viewKey: library.id })
    }

    // The music libraries on the home menu, in its order.
    function musicLibraries() {
        return Session.shownLibraries.filter(l => l.collectionType === "music")
    }

    // Music on the home menu: Library → Genre → Artist → Album → songs. With
    // one music library, its genres come first.
    function openMusic() {
        const libraries = musicLibraries()
        if (libraries.length === 1) openMusicLibrary(libraries[0])
        else if (libraries.length > 1) openList(qsTr("Music"), { mode: "musiclibraries" },
                                                { collectionType: "music", viewKey: "", fixedSort: true })
    }

    function openMusicLibrary(library) {
        openList(library.name, { mode: "musicgenres", parentId: library.id },
                 { libraryId: library.id, collectionType: "music", viewKey: "", fixedSort: true })
    }

    function openList(title, query, context) {
        stack.push(libraryPage, { title: title, query: query, context: context || {} })
    }

    // OK on a list row: open folders, play everything else.
    function openItem(item, context) {
        context = context || {}
        switch (item.type) {
        case "Series":
            stack.push(libraryPage, {
                title: item.name, query: { mode: "seasons", seriesId: item.id },
                context: Object.assign({}, context, { series: item, viewKey: "" })
            })
            return
        case "Season":
            stack.push(libraryPage, {
                title: (item.seriesName ? item.seriesName + " · " : "") + item.name,
                query: { mode: "episodes", seriesId: item.seriesId, seasonId: item.id },
                context: Object.assign({}, context, { viewKey: "" })
            })
            return
        case "MusicArtist":
            // Reached through a genre: that genre's albums only.
            openList(item.name, {
                mode: "items", artistId: item.id, includeTypes: "MusicAlbum", recursive: true,
                genreId: context.genreId || "", sortBy: "ProductionYear", descending: true
            }, Object.assign({}, context, { collectionType: "music", artistId: item.id, viewKey: "artist" }))
            return
        case "MusicGenre":
            openList(item.name, { mode: "artists", parentId: context.libraryId || "", genreId: item.id },
                     Object.assign({}, context, { collectionType: "music", genreId: item.id,
                                                  viewKey: (context.libraryId || "") + "-artists" }))
            return
        case "AllGenres":
            openList(qsTr("All genres"), { mode: "artists", parentId: context.libraryId || "" },
                     Object.assign({}, context, { collectionType: "music", genreId: "",
                                                  viewKey: (context.libraryId || "") + "-artists" }))
            return
        case "MusicAlbum":
            openList(item.name, {
                mode: "items", parentId: item.id, includeTypes: "Audio", recursive: true,
                sortBy: "ParentIndexNumber,IndexNumber,SortName"
            }, Object.assign({}, context, { collectionType: "music", album: item, viewKey: "album", fixedSort: true }))
            return
        case "Playlist":
            openList(item.name, { mode: "playlist", parentId: item.id },
                     Object.assign({}, context, { playlist: item, viewKey: "playlist", fixedSort: true }))
            return
        case "Genre":
            openList(item.name, {
                mode: "items", parentId: context.libraryId || "", genreId: item.id,
                includeTypes: libraryTypes(context.collectionType) || "Movie,Series", recursive: true
            }, Object.assign({}, context, { viewKey: (context.libraryId || "") + "-genre" }))
            return
        case "Year":
            openList(item.name, {
                mode: "items", parentId: context.libraryId || "", year: item.year,
                includeTypes: libraryTypes(context.collectionType) || "Movie,Series", recursive: true
            }, Object.assign({}, context, { viewKey: (context.libraryId || "") + "-year" }))
            return
        }
        if (item.collectionType === "music") {
            openMusicLibrary(item)
        } else if (item.playable) {
            play(item, false)
        } else {
            openList(item.name, { mode: "items", parentId: item.id }, Object.assign({}, context, { viewKey: item.id }))
        }
    }

    function play(item, fromStart) {
        if (item.mediaType === "Audio") {
            playMusic(item, false)
            return
        }
        stopMusic()
        retireBackgroundPlayer()
        stack.push(playerPage, { itemId: item.id, fromStart: fromStart === true })
    }

    // Music has a player of its own that outlives the page stack: Back on it
    // leaves it playing, and Now playing (on the home menu, or in a list's
    // view options) brings it back. It is only ever on top of the stack, or
    // off it.
    property var musicPlayer: null
    readonly property bool musicActive: musicPlayer !== null && musicPlayer.active

    function ensureMusicPlayer() {
        if (musicPlayer === null) {
            retireBackgroundPlayer()
            musicPlayer = playerPage.createObject(root, { music: true, visible: false })
        }
        return musicPlayer
    }

    function showMusicPlayer() {
        if (musicPlayer !== null && stack.currentItem !== musicPlayer) stack.push(musicPlayer)
    }

    // Songs from a request ({path, query}, as ItemListModel.trackRequest
    // gives), starting with startId.
    function playTracks(request, startId, shuffle) {
        ensureMusicPlayer().playback.playRequest(request, startId || "", shuffle === true)
        showMusicPlayer()
    }

    // The songs of a song, album, artist, playlist, genre or music library.
    function playMusic(item, shuffle) {
        ensureMusicPlayer().playback.playMusic(item, shuffle === true)
        showMusicPlayer()
    }

    // Adds to what is playing: next, or at the end.
    function queueMusic(item, next) {
        if (musicActive) musicPlayer.playback.enqueueMusic(item, next)
        else playMusic(item, false)
    }

    // Before a video plays, or once the music has ended.
    function stopMusic() {
        if (musicPlayer === null) return
        const player = musicPlayer
        musicPlayer = null
        if (stack.currentItem === player) stack.pop()
        if (player.active) player.playback.stop()
        Qt.callLater(() => player.destroy())
    }

    // A show's episodes in random order, or one season's.
    function playShuffled(seriesId, seasonId) {
        stopMusic()
        retireBackgroundPlayer()
        stack.push(playerPage, { shuffleSeriesId: seriesId, shuffleSeasonId: seasonId || "" })
    }

    function openInfo(item, context) {
        stack.push(infoPage, { itemId: item.id, context: context || {} })
    }

    // The saved servers to switch to, adding another, and removing one.
    function switchServer() {
        const accounts = Session.accounts
        const options = accounts.map(a => ({
            title: a.name, checked: a.active,
            detail: a.signedIn ? a.userName : qsTr("Not signed in")
        }))
        options.push({ title: qsTr("Add a server") })
        if (accounts.length > 0) options.push({ title: qsTr("Remove a server") })
        menu.open(qsTr("Switch server"), options, (i) => {
            if (i < accounts.length) Session.switchAccount(accounts[i].serverId)
            else if (i === accounts.length) Session.addServer()
            else removeServer()
        }, "left", Math.max(0, accounts.findIndex(a => a.active)))
    }

    // Which saved server to forget, then a confirmation (Cancel first).
    function removeServer() {
        const accounts = Session.accounts
        menu.open(qsTr("Remove a server"), accounts.map(a => ({
            title: a.name, detail: a.signedIn ? a.userName : qsTr("Not signed in")
        })), (i) => {
            const account = accounts[i]
            menu.open(qsTr("Remove %1?").arg(account.name), [
                { title: qsTr("Remove"), detail: qsTr("Signs out and forgets it") },
                { title: qsTr("Cancel") },
            ], (choice) => { if (choice === 0) Session.removeAccount(account.serverId) }, "left", 1)
        }, "left")
    }

    // The channel guide, when the server has Live TV.
    function liveTvAvailable() {
        return Session.libraries.some(l => l.collectionType === "livetv")
    }

    function openLiveTv() {
        const top = stack.currentItem
        if (top && top.objectName === "livetv") return
        stopMusic()
        retireBackgroundPlayer()
        stack.push(liveTvPage)
    }

    // Home during playback puts a home page over the player and leaves it
    // playing; Back on that page returns to it. Home again goes back to that
    // page, not the first one, so the player stays reachable.
    function goHome() {
        if (Session.state !== Session.SignedIn || !Session.librariesChosen) return
        const top = stack.currentItem
        if (top && top === musicPlayer) {
            stack.pop(null)
            return
        }
        if (top && top.objectName === "player" && top.active) {
            top.backgrounded = true
            stack.push(homePage, { player: top })
            return
        }
        const background = backgroundPlayer()
        if (background) stack.pop(stack.get(background.StackView.index + 1))
        else if (stack.depth > 1) stack.pop(null)
    }

    // The player left playing under other pages, or null.
    function backgroundPlayer() {
        for (let i = stack.depth - 2; i >= 0; --i) {
            const page = stack.get(i, StackView.DontLoad)
            if (page && page.objectName === "player" && page.backgrounded && page.active) return page
        }
        return null
    }

    // Before something else plays: one player at a time.
    function retireBackgroundPlayer() {
        const background = backgroundPlayer()
        if (background) background.retire()
    }

    // Music items: albums, artists, playlists, songs, genres.
    function isMusic(item) {
        return item.mediaType === "Audio" || item.collectionType === "music"
               || ["MusicAlbum", "MusicArtist", "MusicGenre", "AllGenres", "Playlist"].indexOf(item.type) >= 0
    }

    // The context menu for an item (Menu key, or OK held).
    function itemMenu(item, model, context) {
        const options = []
        const actions = []
        function add(title, action) { options.push({ title: title }); actions.push(action) }
        if (isMusic(item)) {
            const musicItem = Object.assign({ libraryId: (context || {}).libraryId || "" }, item)
            // A song in a list plays the list from there.
            const request = item.mediaType === "Audio" && model ? model.trackRequest() : null
            add(qsTr("Play"), () => request && request.path ? playTracks(request, item.id, false) : playMusic(musicItem, false))
            if (item.mediaType !== "Audio") add(qsTr("Shuffle"), () => playMusic(musicItem, true))
            if (musicActive) {
                add(qsTr("Play next"), () => queueMusic(musicItem, true))
                add(qsTr("Add to queue"), () => queueMusic(musicItem, false))
            }
            if (item.type !== "MusicAlbum" && item.albumId) {
                add(qsTr("Go to album"), () => openItem({ type: "MusicAlbum", id: item.albumId, name: item.album }, context))
            }
            if (item.artistId) {
                // All the artist's albums, not just one genre's.
                add(qsTr("Go to artist"), () => openItem({ type: "MusicArtist", id: item.artistId,
                                                          name: item.albumArtist || item.artists },
                                                        Object.assign({}, context, { genreId: "" })))
            }
            if (["MusicGenre", "AllGenres"].indexOf(item.type) < 0 && item.collectionType !== "music") {
                add(qsTr("Information"), () => openInfo(item, context))
            }
            menu.open(item.name, options, (index) => actions[index]())
            return
        }
        if (item.playable) {
            add(item.status === "inProgress" ? qsTr("Resume from %1").arg(item.resumeText) : qsTr("Play"),
                () => play(item, false))
            if (item.status === "inProgress") add(qsTr("Play from beginning"), () => play(item, true))
        } else if (item.type !== "Genre" && item.type !== "Year") {
            add(qsTr("Open"), () => openItem(item, context))
        }
        if (item.type !== "Genre" && item.type !== "Year") {
            add(qsTr("Information"), () => openInfo(item, context))
            if (item.played) {
                add(qsTr("Mark as unwatched"), () => model.setPlayed(item.id, false))
            } else {
                add(qsTr("Mark as watched"), () => model.setPlayed(item.id, true))
            }
        }
        if (item.type === "Episode" && item.seriesId) {
            add(qsTr("Go to season"), () => openItem({ type: "Season", id: item.seasonId, name: item.seasonName,
                                                        seriesId: item.seriesId, seriesName: item.seriesName }, context))
            add(qsTr("Go to show"), () => openItem({ type: "Series", id: item.seriesId, name: item.seriesName }, context))
        }
        if (options.length === 0) return
        menu.open(item.name, options, (index) => actions[index]())
    }

    // Puts the right first page up for the session's state.
    function resetFlow() {
        if (Session.state === Session.NoServer) stack.replace(null, serverPage)
        else if (Session.state === Session.SignedOut) stack.replace(null, signInPage)
        else if (!Session.librariesChosen) stack.replace(null, libraryPickerPage, { firstRun: true })
        else stack.replace(null, homePage)
    }

    // The player page on screen, else the one playing in the background.
    function player() {
        const top = stack.currentItem
        if (top && top.objectName === "player" && !top.retired) return top
        const background = backgroundPlayer()
        if (background) return background
        return musicActive ? musicPlayer : null
    }

    Connections {
        target: Session
        function onStateChanged() { window.resetFlow() }
        function onAccountSwitched() { window.resetFlow() }

        // "Play On" from another Jellyfin client.
        function onRemotePlay(itemIds, startSeconds, startIndex, command, mediaType) {
            if (itemIds.length === 0 || !Session.librariesChosen) return
            const index = Math.max(0, Math.min(itemIds.length - 1, startIndex))
            if (mediaType === "Audio") {
                if (window.musicActive && (command === "PlayNext" || command === "PlayLast")) {
                    window.musicPlayer.playback.enqueueIds(itemIds, command === "PlayNext")
                } else {
                    window.ensureMusicPlayer().playback.playIds(itemIds, index, startSeconds > 0 ? startSeconds : -1)
                    window.showMusicPlayer()
                }
                window.raise()
                window.requestActivate()
                return
            }
            if (command !== "PlayNext" && command !== "PlayLast") window.stopMusic()
            const current = window.player()
            if (current) {
                // Play Now brings a background player back to the front.
                if (current !== stack.currentItem && command !== "PlayNext" && command !== "PlayLast") stack.pop(current)
                current.playQueue(itemIds, index, startSeconds, command)
            } else {
                stack.push(playerPage, { itemId: itemIds[index], startSeconds: startSeconds > 0 ? startSeconds : -1,
                                         queue: itemIds.slice(index + 1) })
            }
            window.raise()
            window.requestActivate()
        }
        function onRemotePlaystate(command, seekSeconds) {
            const current = window.player()
            if (current) current.remoteControl(command, seekSeconds)
        }
        function onRemoteCommand(name, args) {
            const keys = {
                MoveUp: Qt.Key_Up, MoveDown: Qt.Key_Down, MoveLeft: Qt.Key_Left, MoveRight: Qt.Key_Right,
                PageUp: Qt.Key_PageUp, PageDown: Qt.Key_PageDown, Select: Qt.Key_Return, Back: Qt.Key_Back,
                GoHome: Qt.Key_HomePage, ToggleContextMenu: Qt.Key_Menu, ToggleOsd: Qt.Key_Info
            }
            if (keys[name] !== undefined) {
                KeyInjector.press(keys[name])
            } else if (name === "DisplayMessage") {
                toast.show(args.Header || "", args.Text || "", Number(args.TimeoutMs) || 5000)
            } else if (name === "SetAudioStreamIndex" || name === "SetSubtitleStreamIndex") {
                const current = window.player()
                if (current) current.remoteTrack(name, Number(args.Index))
            } else if (name === "SetRepeatMode" || name === "SetShuffleQueue") {
                const current = window.player()
                if (!current) return
                if (name === "SetRepeatMode") current.playback.repeatMode = args.RepeatMode || "RepeatNone"
                else current.playback.queueShuffled = args.ShuffleMode === "Shuffle"
            }
        }
        function onLibrariesChanged() {
            if (Session.state === Session.SignedIn && Session.librariesChosen && stack.currentItem
                    && stack.currentItem.objectName === "libraryPicker" && stack.currentItem.firstRun) {
                window.resetFlow()
            }
        }
    }

    Item {
        id: root
        anchors.fill: parent
        focus: true

        StackView {
            id: stack
            anchors.fill: parent
            focus: true
            pushEnter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.animation } }
            pushExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.animation } }
            popEnter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.animation } }
            popExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.animation } }
            replaceEnter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.animation } }
            replaceExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.animation } }
            onCurrentItemChanged: if (currentItem) currentItem.forceActiveFocus()
        }

        PopupMenu {
            id: menu
        }

        // A message sent from another Jellyfin client.
        Rectangle {
            id: toast
            z: 200
            anchors.horizontalCenter: parent.horizontalCenter
            y: Theme.px(60)
            width: toastColumn.width + Theme.px(80)
            height: toastColumn.implicitHeight + Theme.px(40)
            radius: Theme.px(12)
            color: Theme.blade
            border.color: Theme.highlight
            border.width: Theme.px(2)
            visible: false

            function show(header, text, timeout) {
                toastHeader.text = header
                toastText.text = text
                visible = true
                toastTimer.interval = Math.max(2000, Math.min(timeout, 30000))
                toastTimer.restart()
            }

            Timer {
                id: toastTimer
                onTriggered: toast.visible = false
            }

            Column {
                id: toastColumn
                anchors.centerIn: parent
                // A wrapped Text's implicit width is its unwrapped width, so
                // this has no loop through the children's widths.
                width: Math.min(Math.max(toastHeader.implicitWidth, toastText.implicitWidth), root.width * 0.6)
                spacing: Theme.px(6)
                Text {
                    id: toastHeader
                    visible: text !== ""
                    width: parent.width
                    wrapMode: Text.WordWrap
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.rowFont
                    font.bold: true
                    color: Theme.highlight
                }
                Text {
                    id: toastText
                    width: parent.width
                    wrapMode: Text.WordWrap
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.bodyFont
                    color: Theme.text
                }
            }
        }

        // Keys no page took. Media keys reach the music playing behind.
        Keys.onPressed: (event) => {
            if (window.musicActive && window.musicMediaKey(event.key)) {
                event.accepted = true
            } else if (event.key === Qt.Key_Back) {
                if (stack.depth > 1) stack.pop()
                event.accepted = true
            } else if (event.key === Qt.Key_HomePage) {
                window.goHome()
                event.accepted = true
            } else if (event.key === Qt.Key_Guide && Session.state === Session.SignedIn
                       && Session.librariesChosen && window.liveTvAvailable()) {
                window.openLiveTv()
                event.accepted = true
            }
        }
    }

    // Media keys for the music player while it is off screen.
    function musicMediaKey(key) {
        const playback = musicPlayer.playback
        switch (key) {
        case Qt.Key_MediaTogglePlayPause: playback.togglePause(); return true
        case Qt.Key_MediaPlay: playback.setPaused(false); return true
        case Qt.Key_MediaPause: playback.setPaused(true); return true
        case Qt.Key_MediaStop: stopMusic(); return true
        case Qt.Key_MediaNext: playback.playNext(); return true
        case Qt.Key_MediaPrevious: playback.playPrevious(); return true
        }
        return false
    }

    // What the music player plays, while it is off screen.
    Rectangle {
        id: nowPlayingBar
        parent: root
        z: 150
        // On the browsing pages only; elsewhere it would cover the page.
        readonly property bool shown: window.musicActive && stack.currentItem !== null
                                      && ["home", "library", "info"].indexOf(stack.currentItem.objectName) >= 0
        readonly property var playback: window.musicPlayer ? window.musicPlayer.playback : null
        visible: shown
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.px(30)
        width: Theme.px(560)
        height: Theme.px(110)
        radius: Theme.px(10)
        color: Theme.blade
        border.color: Theme.bladeEdge
        border.width: Theme.px(1)
        Image {
            id: barCover
            x: Theme.px(10)
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.px(90)
            height: Theme.px(90)
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            sourceSize.height: Theme.px(90)
            source: nowPlayingBar.shown ? nowPlayingBar.playback.item.poster || "" : ""
        }
        Column {
            anchors.left: barCover.right
            anchors.leftMargin: Theme.px(16)
            anchors.right: parent.right
            anchors.rightMargin: Theme.px(16)
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.px(2)
            Text {
                width: parent.width
                elide: Text.ElideRight
                text: nowPlayingBar.shown ? (nowPlayingBar.playback.paused ? "❚❚  " : "♪  ") + nowPlayingBar.playback.title : ""
                font.family: Theme.fontFamily
                font.pixelSize: Theme.bodyFont
                font.bold: true
                color: Theme.text
            }
            Text {
                width: parent.width
                elide: Text.ElideRight
                text: nowPlayingBar.shown ? nowPlayingBar.playback.subtitle : ""
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFont
                color: Theme.dim
            }
            Item {
                width: parent.width
                height: Theme.px(14)
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    height: Theme.px(4)
                    radius: height / 2
                    color: "#40ffffff"
                    Rectangle {
                        height: parent.height
                        radius: height / 2
                        color: Theme.highlight
                        width: nowPlayingBar.shown && nowPlayingBar.playback.duration > 0
                               ? parent.width * Math.min(1, nowPlayingBar.playback.position / nowPlayingBar.playback.duration) : 0
                    }
                }
            }
        }
    }

    Component { id: serverPage; ServerPage { app: window } }
    Component { id: signInPage; SignInPage { app: window } }
    Component { id: libraryPickerPage; LibraryPickerPage { app: window } }
    Component { id: homePage; HomePage { app: window } }
    Component { id: libraryPage; LibraryPage { app: window } }
    Component { id: infoPage; InfoPage { app: window } }
    Component { id: playerPage; PlayerPage { app: window } }
    Component { id: settingsPage; SettingsPage { app: window } }
    Component { id: searchPage; SearchPage { app: window } }
    Component { id: liveTvPage; LiveTvPage { app: window } }

    property alias stack: stack
    property alias menu: menu
    property alias settingsPageComponent: settingsPage
    property alias searchPageComponent: searchPage
    property alias libraryPickerComponent: libraryPickerPage

    Component.onCompleted: resetFlow()
}
