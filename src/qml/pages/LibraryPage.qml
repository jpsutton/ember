// SPDX-License-Identifier: GPL-3.0-only
import QtQuick
import QtQuick.Controls
import Ember

// Amber's list views: the list on the right third, the highlighted item's
// details on the left, its fanart behind (or, in Simple List, three columns
// of titles across the screen). OK opens folders and plays videos; Left
// opens the view options; Right goes to the scroll bar, whose Up and Down
// page the list, and on to the A-Z strip.
FocusScope {
    id: page
    objectName: "library"

    property var app
    property string title
    property var query: ({})
    property var context: ({})
    // The item last played from here, refreshed when the player closes.
    property string playedId
    property string restoreId
    property int restoreIndex: -1
    // The highlighted row is remembered per list. positionKey identifies the
    // list, so the same submenu entry gets the same saved row each time.
    property string positionKey: ""
    property bool positionFromSaved: false
    property bool findingPosition: false
    property string lastSavedPosition: ""

    // Amber's list styles:
    //   list    List: 12 rows beside the details
    //   low     Low List: 6 rows at the bottom, more of the fanart showing
    //   tall    Tall List: more, smaller rows
    //   big     Big List: two-line rows with a poster
    //   simple  Simple List: three columns of titles, no details
    property string viewType: "list"
    readonly property bool simple: viewType === "simple"
    readonly property real rowHeight: viewType === "tall" ? Theme.px(58) : viewType === "big" ? Theme.px(110)
                                      : simple ? Theme.px(64) : Theme.px(72)
    // The view that has the rows right now, how many rows it shows, and how
    // far a page moves.
    readonly property Item view: simple ? grid : list
    readonly property int visibleCount: simple ? grid.rows * 3 : list.rows
    readonly property int pageStep: visibleCount
    // The highlight shows while the scroll bar has focus too, since paging
    // moves it.
    readonly property bool rowsFocused: view.activeFocus || scrollBar.activeFocus

    // Re-read when any row changes. The revision has to be used in the
    // expression: the QML compiler drops a bare read, and the dependency
    // with it.
    readonly property var current: items.revision >= 0 && view.currentIndex >= 0 ? items.get(view.currentIndex) : ({})
    readonly property bool sortable: items.mode === "items" && !context.fixedSort
    // "Hide watched" is for this list and what is opened from it; it is not
    // saved, so it ends with the list (home pops them all).
    // Albums, artists, songs, playlists: no watched state, other sorts.
    readonly property bool musicList: context.collectionType === "music" || items.mode === "playlist"
                                      || items.mode === "artists" || items.mode === "musicgenres"
                                      || items.mode === "musiclibraries"
                                      || ["Audio", "MusicAlbum", "Playlist"].indexOf(items.includeTypes) >= 0
    // A list whose songs can be played all together (songs, albums, a playlist).
    readonly property bool playsAll: items.mode === "playlist"
                                     || (items.mode === "items" && ["Audio", "MusicAlbum"].indexOf(items.includeTypes) >= 0)
    readonly property bool filterable: (items.mode === "items" || items.mode === "aired"
                                        || items.mode === "seasons" || items.mode === "episodes") && !musicList
    readonly property var childContext: Object.assign({}, context, { hideWatched: items.hideWatched })
    readonly property string viewKey: context.viewKey || ""

    ItemListModel {
        id: items
        onLoaded: {
            // A show with a single season goes straight to its episodes.
            if (mode === "seasons" && unfilteredCount === 1) {
                seasonId = get(0).id
                mode = "episodes"
                return
            }
            if (page.restoreId !== "") {
                const index = indexOfId(page.restoreId)
                if (index >= 0) {
                    page.view.currentIndex = index
                    page.clearRestore()
                } else if (page.positionFromSaved && !page.findingPosition) {
                    // The remembered row may be on a page not loaded yet.
                    page.findingPosition = true
                    items.findId(page.restoreId, page.restoreIndex >= 0 ? page.restoreIndex + 100 : -1)
                } else {
                    // A row that left the list (watched, with them hidden)
                    // leaves the next row at its place.
                    if (page.restoreIndex >= 0 && count > 0) page.view.currentIndex = Math.min(page.restoreIndex, count - 1)
                    page.clearRestore()
                }
            }
        }
        onLetterFound: (index) => page.view.currentIndex = index
        onLastRowLoaded: (index) => page.view.currentIndex = index
        onIdFound: (index) => {
            page.findingPosition = false
            if (index >= 0) page.view.currentIndex = index
            else if (page.restoreIndex >= 0 && items.count > 0) page.view.currentIndex = Math.min(page.restoreIndex, items.count - 1)
            page.clearRestore()
        }
    }

    Component.onCompleted: {
        for (const key in query) items[key] = query[key]
        if (context.hideWatched) items.hideWatched = true
        positionKey = positionKeyFor(query, context)
        const savedPosition = ViewSettings.load("position-" + positionKey)
        if (savedPosition.id) {
            restoreId = savedPosition.id
            restoreIndex = savedPosition.index !== undefined ? Number(savedPosition.index) : -1
            positionFromSaved = true
        }
        // The list style is remembered per library, with a default for the
        // rest (seasons, episodes, genres).
        const defaults = ViewSettings.load("default")
        if (defaults.viewType) viewType = defaults.viewType
        if (viewKey !== "") {
            const saved = ViewSettings.load(viewKey)
            if (saved.viewType) viewType = saved.viewType
            if (sortable) {
                if (saved.sortBy) items.sortBy = saved.sortBy
                if (saved.descending !== undefined) items.descending = saved.descending === "true"
            }
        }
    }

    // Changes the list style, keeping the highlighted item.
    function setViewType(type) {
        const id = current.id || ""
        viewType = type
        saveView()
        // After the views have swapped models.
        Qt.callLater(() => {
            page.view.currentIndex = Math.max(0, items.indexOfId(id))
            page.view.forceActiveFocus()
        })
    }

    // A short, stable key for this list: the same submenu entry gets the
    // same key each time, and different lists (a show's seasons, an album's
    // songs) get different ones. Made once from the query as opened, so
    // changing the sort or view later keeps the same remembered row.
    function positionKeyFor(q, c) {
        const parts = []
        const fields = ["mode", "parentId", "seriesId", "seasonId", "includeTypes", "recursive",
                        "sortBy", "descending", "hideWatched", "genreId", "year", "searchTerm",
                        "artistId", "mediaTypes", "filters"]
        for (const field of fields) {
            const value = q[field]
            if (value === undefined || value === "" || value === false || value === 0) continue
            parts.push(field + "=" + value)
        }
        for (const field of ["libraryId", "collectionType", "genreId", "artistId"]) {
            if (c[field] !== undefined && c[field] !== "") parts.push("c." + field + "=" + c[field])
        }
        for (const field of ["series", "album", "playlist"]) {
            if (c[field] && c[field].id) parts.push("c." + field + "=" + c[field].id)
        }
        const text = parts.join("&")
        let hash = 0
        for (let i = 0; i < text.length; ++i) hash = (hash * 31 + text.charCodeAt(i)) >>> 0
        return hash.toString(16) + "-" + text.length
    }

    // Keeps the highlighted row for when this list opens again.
    function savePosition() {
        if (positionKey === "" || view.currentIndex < 0) return
        const item = current
        if (!item.id) return
        const value = item.id + ":" + view.currentIndex
        if (value === lastSavedPosition) return
        lastSavedPosition = value
        ViewSettings.save("position-" + positionKey, { id: item.id, index: String(view.currentIndex) })
    }

    function clearRestore() {
        restoreId = ""
        restoreIndex = -1
        positionFromSaved = false
    }

    // A reload keeps the highlighted row: by id, or by its old place if the
    // row is gone.
    function rememberCurrent() {
        restoreId = current.id || ""
        restoreIndex = view.currentIndex
        positionFromSaved = false
        findingPosition = false
    }

    // Re-sorts or re-filters, keeping the highlighted item when it stays.
    function requery(change) {
        rememberCurrent()
        change()
        saveView()
    }

    function saveView() {
        ViewSettings.save(viewKey !== "" ? viewKey : "default", sortable
            ? { sortBy: items.sortBy, descending: String(items.descending),
                viewType: viewType }
            : { viewType: viewType })
    }

    // When the page shows again: reload if the server's library changed
    // meanwhile, and refresh what the player changed.
    StackView.onActivated: {
        if (items.stale) {
            rememberCurrent()
            items.reload()
            playedId = ""
            return
        }
        if (playedId === "") return
        if (items.hideWatched || items.mode === "episodes" || items.mode === "seasons" || items.mode === "resume" || items.mode === "nextup") {
            rememberCurrent()
            items.reload()
        } else {
            items.refreshItem(playedId)
        }
        playedId = ""
    }

    // Coming back to this list later starts where it was left.
    StackView.onDeactivated: savePosition()
    Component.onDestruction: savePosition()

    function label2(item) {
        if (items.mode === "aired") return item.airedDate || ""
        if (item.type === "Audio") {
            if (context.album) return item.runtimeText || ""
            switch (items.sortBy) {
            case "Album,SortName": return item.album || ""
            case "PlayCount": case "DatePlayed": case "DateCreated": case "Random": case "SortName":
            default: return item.artists || ""
            }
        }
        if (item.type === "MusicAlbum") {
            if (items.sortBy === "ProductionYear" || context.artistId) return item.year ? String(item.year) : ""
            if (items.sortBy === "DateCreated") return item.dateCreated || ""
            return item.albumArtist || ""
        }
        if (item.type === "Playlist") return item.childCount ? qsTr("%1 songs").arg(item.childCount) : ""
        if (["MusicArtist", "MusicGenre", "AllGenres", "CollectionFolder"].indexOf(item.type) >= 0) return ""
        switch (items.sortBy) {
        case "DateCreated": return item.dateCreated || ""
        case "PremiereDate": return item.premiereDate || (item.year ? String(item.year) : "")
        case "CommunityRating": return item.communityRating ? "★ " + item.communityRating : ""
        case "Runtime": return item.runtimeText || ""
        }
        if (item.type === "Episode") return items.mode === "episodes" ? (item.runtimeText || "") : (item.episodeLabel || "")
        if (item.type === "Season") return item.childCount ? qsTr("%1 episodes").arg(item.childCount) : ""
        return item.year ? String(item.year) : ""
    }

    function rowTitle(item) {
        // An album's songs by number (disc and number on several discs).
        if (item.type === "Audio" && context.album) {
            const disc = item.parentIndexNumber !== undefined && item.parentIndexNumber > 1 ? item.parentIndexNumber + "-" : ""
            return (item.indexNumber !== undefined ? disc + item.indexNumber + ". " : "") + item.name
        }
        if (item.type === "Episode") {
            if (items.mode === "episodes") return (item.indexNumber !== undefined ? item.indexNumber + ". " : "") + item.name
            return (item.seriesName ? item.seriesName + " · " : "") + item.name
        }
        return item.name
    }

    // Plays this list's songs, from |startId| or the first.
    function playAll(startId, shuffle) {
        const request = items.trackRequest()
        if (request.path) page.app.playTracks(request, startId, shuffle)
    }

    function open() {
        if (view.currentIndex < 0) return
        const item = current
        // A song plays its list from there on.
        if (item.mediaType === "Audio") { playAll(item.id, false); return }
        if (item.playable) page.playedId = item.id
        if (item.type === "Series" || item.type === "Season") page.playedId = item.id
        page.app.openItem(item, Object.assign({}, page.childContext, { series: page.context.series }))
    }

    function viewOptions() {
        const options = []
        const actions = []
        function add(title, detail, action) { options.push({ title: title, detail: detail }); actions.push(action) }
        const sorts = items.includeTypes === "MusicAlbum" ? [
            ["SortName", qsTr("Name")], ["AlbumArtist,SortName", qsTr("Artist")], ["ProductionYear", qsTr("Year")],
            ["DateCreated", qsTr("Date added")], ["Random", qsTr("Random")]
        ] : items.includeTypes === "Audio" ? [
            ["SortName", qsTr("Name")], ["Artist,Album,SortName", qsTr("Artist")], ["Album,SortName", qsTr("Album")],
            ["DateCreated", qsTr("Date added")], ["PlayCount", qsTr("Play count")], ["Random", qsTr("Random")]
        ] : musicList ? [
            ["SortName", qsTr("Name")], ["DateCreated", qsTr("Date added")], ["Random", qsTr("Random")]
        ] : [
            ["SortName", qsTr("Name")], ["DateCreated", qsTr("Date added")], ["PremiereDate", qsTr("Release date")],
            ["CommunityRating", qsTr("Rating")], ["Runtime", qsTr("Runtime")], ["Random", qsTr("Random")]
        ]
        const views = [["list", qsTr("List")], ["low", qsTr("Low list")], ["tall", qsTr("Tall list")],
                       ["big", qsTr("Big list")], ["simple", qsTr("Simple list")]]
        // A show or one of its seasons plays in random order.
        if (items.mode === "seasons" || items.mode === "episodes") {
            add(qsTr("Shuffle"), "", () => {
                // Back here, the rows show what the shuffle watched.
                page.playedId = items.seriesId
                page.app.playShuffled(items.seriesId, items.mode === "episodes" ? items.seasonId : "")
            })
        }
        if (page.playsAll && items.count > 0) {
            add(qsTr("Play all"), "", () => page.playAll("", false))
            add(qsTr("Shuffle"), "", () => page.playAll("", true))
        }
        if (page.app.musicActive) add(qsTr("Now playing"), "", () => page.app.showMusicPlayer())
        add(qsTr("View"), (views.find(v => v[0] === page.viewType) || views[0])[1], () => {
            page.app.menu.open(qsTr("View"), views.map(v => ({ title: v[1], checked: v[0] === page.viewType })),
                               (i) => page.setViewType(views[i][0]), "left")
        })
        if (sortable) {
            const currentSort = sorts.find(s => s[0] === items.sortBy) || sorts[0]
            add(qsTr("Sort by"), currentSort[1], () => {
                page.app.menu.open(qsTr("Sort by"), sorts.map(s => ({ title: s[1], checked: s[0] === items.sortBy })),
                                   (i) => page.requery(() => items.sortBy = sorts[i][0]), "left")
            })
            add(qsTr("Order"), items.descending ? qsTr("Descending") : qsTr("Ascending"),
                () => page.requery(() => items.descending = !items.descending))
        }
        if (page.filterable) add(qsTr("Hide watched"), items.hideWatched ? qsTr("On") : qsTr("Off"),
            () => page.requery(() => items.hideWatched = !items.hideWatched))
        add(qsTr("Search"), "", () => page.app.stack.push(page.app.searchPageComponent))
        add(qsTr("Home"), "", () => page.app.goHome())
        page.app.menu.open(qsTr("View options"), options, (i) => actions[i](), "left", 0)
    }

    function canJumpByLetter() {
        return sortable && items.sortBy === "SortName" && !items.descending && items.count > 0
    }

    function pageBy(delta) {
        if (view.count > 0) view.currentIndex = Math.max(0, Math.min(view.count - 1, view.currentIndex + delta))
    }

    // Right from the rows: the scroll bar when the list is longer than the
    // screen, then (Right again) the A-Z strip.
    function toScrollBar() {
        if (scrollBar.visible) scrollBar.forceActiveFocus()
        else openLetters()
    }

    function openLetters() {
        if (canJumpByLetter()) alpha.open(current.sortName || current.name || "")
    }

    // Keys both views share. |step| is how far a page moves.
    function handleKey(event, step) {
        switch (event.key) {
        case Qt.Key_Return:
            // OK on an empty list that failed to load tries again.
            if (view.count === 0 && items.errorString !== "") items.reload()
            else open()
            break
        case Qt.Key_PageDown:
        case Qt.Key_ChannelDown:
            pageBy(step)
            break
        case Qt.Key_PageUp:
        case Qt.Key_ChannelUp:
            pageBy(-step)
            break
        case Qt.Key_Info:
            if (view.currentIndex >= 0 && ["Genre", "MusicGenre", "AllGenres", "Year"].indexOf(current.type) < 0 && current.collectionType !== "music") {
                app.openInfo(current, childContext)
            }
            break
        case Qt.Key_Menu:
            if (view.currentIndex >= 0) app.itemMenu(current, items, childContext)
            break
        case Qt.Key_MediaTogglePlayPause:
        case Qt.Key_MediaPlay:
            // On anything else, the key goes on to the music playing.
            if (current.mediaType === "Audio") playAll(current.id, false)
            else if (current.playable) { playedId = current.id; app.play(current, false) }
            else return false
            break
        default:
            return false
        }
        event.accepted = true
        return true
    }

    Backdrop {
        anchors.fill: parent
        source: page.current.backdrop || (page.context.series ? page.context.series.backdrop || "" : "")
                || (page.context.album ? page.context.album.backdrop || "" : "")
        dim: page.simple ? 0.82 : page.viewType === "low" ? 0.45 : 0.62
    }

    DetailsPane {
        x: Theme.px(70)
        y: page.viewType === "low" ? parent.height - Theme.px(770) : Theme.px(56)
        width: panel.x - x - Theme.px(70)
        height: parent.height - y - Theme.px(54)
        item: page.current
        visible: !page.simple && page.view.count > 0
    }

    Rectangle {
        id: panel
        x: page.simple ? 0 : Theme.px(1130)
        width: parent.width - x
        // Low List keeps the panel to the bottom part of the screen.
        y: page.viewType === "low" ? parent.height - height : 0
        height: page.viewType === "low" ? header.y + header.height + Theme.px(26) + list.height + Theme.px(30) : parent.height
        color: Theme.panel

        Text {
            id: header
            x: Theme.px(24)
            y: page.viewType === "low" ? Theme.px(24) : Theme.px(40)
            width: parent.width - Theme.px(48)
            text: page.title
            elide: Text.ElideRight
            font.family: Theme.fontFamily
            font.pixelSize: Theme.px(28)
            font.bold: true
            font.letterSpacing: Theme.px(1)
            color: Theme.highlight
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: Theme.px(24)
            anchors.baseline: header.baseline
            text: page.view.count > 0 ? (page.view.currentIndex + 1) + " / " + items.totalCount : ""
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFont
            color: Theme.dim
        }

        ListView {
            id: list
            visible: !page.simple
            anchors.top: header.bottom
            anchors.topMargin: Theme.px(26)
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.rightMargin: scrollBar.visible ? Theme.px(26) : 0
            // Whole rows only: about 12 at the default size, 6 in Low List.
            readonly property int rows: page.viewType === "low" ? 6 : Math.floor(Theme.px(870) / page.rowHeight)
            height: page.rowHeight * rows
            clip: true
            focus: !page.simple
            model: page.simple ? null : items
            keyNavigationWraps: true
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            highlightRangeMode: EmberSettings.centeredListFocus ? ListView.StrictlyEnforceRange : ListView.ApplyRange
            preferredHighlightBegin: page.rowHeight * (EmberSettings.centeredListFocus ? Math.floor(rows / 2) : Math.min(2, rows - 1))
            preferredHighlightEnd: page.rowHeight * (EmberSettings.centeredListFocus ? Math.floor(rows / 2) + 1 : Math.max(rows - 2, 1))
            cacheBuffer: height

            delegate: Loader {
                id: row
                required property int index
                required property var item
                readonly property bool isCurrent: ListView.isCurrentItem && page.rowsFocused
                width: list.width
                height: page.rowHeight
                sourceComponent: page.viewType === "big" ? bigRow : plainRow
            }

            Component {
                id: plainRow
                ItemRow {
                    current: parent.isCurrent
                    compact: page.viewType === "tall"
                    title: page.rowTitle(parent.item)
                    label2: page.label2(parent.item)
                    status: parent.item.status
                    unplayedCount: parent.item.unplayedCount
                    progress: parent.item.playedPercentage
                }
            }

            Component {
                id: bigRow
                BigRow {
                    current: parent.isCurrent
                    item: parent.item
                    title: page.rowTitle(parent.item)
                }
            }

            Keys.onPressed: (event) => {
                if (page.handleKey(event, page.pageStep)) return
                // A list still loading wraps to its real ends: Up at the top
                // loads the rest and goes to the last row, and Down at the
                // last row loaded waits for the next page.
                const partial = items.count < items.totalCount
                if (event.key === Qt.Key_Up && currentIndex === 0 && partial) {
                    items.loadToEnd()
                    event.accepted = true
                } else if (event.key === Qt.Key_Down && currentIndex === count - 1 && partial) {
                    event.accepted = true
                } else if (event.key === Qt.Key_Left) {
                    page.viewOptions()
                    event.accepted = true
                } else if (event.key === Qt.Key_Right) {
                    page.toScrollBar()
                    event.accepted = true
                }
            }
        }

        // Simple List: three columns, filled top to bottom.
        GridView {
            id: grid
            visible: page.simple
            anchors.top: header.bottom
            anchors.topMargin: Theme.px(26)
            anchors.left: parent.left
            anchors.leftMargin: Theme.px(40)
            anchors.right: parent.right
            anchors.rightMargin: Theme.px(110)
            readonly property int rows: Math.floor(Theme.px(900) / page.rowHeight)
            height: page.rowHeight * rows
            flow: GridView.FlowTopToBottom
            cellWidth: width / 3
            cellHeight: page.rowHeight
            clip: true
            focus: page.simple
            model: page.simple ? items : null
            keyNavigationWraps: false
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            cacheBuffer: width

            delegate: Item {
                id: cell
                required property int index
                required property var item
                readonly property bool isCurrent: GridView.isCurrentItem && page.rowsFocused
                width: grid.cellWidth
                height: grid.cellHeight
                ItemRow {
                    anchors.fill: parent
                    anchors.rightMargin: Theme.px(16)
                    current: cell.isCurrent
                    title: page.rowTitle(cell.item)
                    status: cell.item.status
                    unplayedCount: cell.item.unplayedCount
                    progress: cell.item.playedPercentage
                }
            }

            Keys.onPressed: (event) => {
                if (page.handleKey(event, page.pageStep)) return
                if (event.key === Qt.Key_Left) {
                    // From the first column, Left opens the view options.
                    if (currentIndex < rows) page.viewOptions()
                    else moveCurrentIndexLeft()
                    event.accepted = true
                } else if (event.key === Qt.Key_Right) {
                    // From the right-hand column on screen, Right goes to the
                    // scroll bar (Down at the foot of a column moves on to
                    // the next).
                    const column = Math.floor(currentIndex / rows)
                    const firstColumn = Math.round((contentX - originX) / cellWidth)
                    if (column >= firstColumn + 2 || currentIndex + rows >= count) {
                        page.toScrollBar()
                    } else {
                        moveCurrentIndexRight()
                    }
                    event.accepted = true
                }
            }
        }

        Text {
            anchors.centerIn: page.view
            visible: page.view.count === 0
            width: list.width - Theme.px(60)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: items.loading ? qsTr("Loading…")
                  : (items.errorString !== "" ? items.errorString + "\n" + qsTr("OK tries again.") : (items.hideWatched ? qsTr("Nothing unwatched here.") : qsTr("Nothing here.")))
            font.family: Theme.fontFamily
            font.pixelSize: Theme.bodyFont
            color: items.errorString !== "" ? Theme.error : Theme.dim
        }

        ListScrollBar {
            id: scrollBar
            anchors.right: parent.right
            anchors.rightMargin: Theme.px(8)
            anchors.top: page.view.top
            height: page.view.height
            visible: items.totalCount > page.visibleCount
            total: items.totalCount
            first: page.simple ? Math.round((grid.contentX - grid.originX) / grid.cellWidth) * grid.rows
                               : Math.round((list.contentY - list.originY) / page.rowHeight)
            visibleRows: page.visibleCount
            onPageUp: page.pageBy(-page.pageStep)
            onPageDown: page.pageBy(page.pageStep)
            onLeave: page.view.forceActiveFocus()
            onNext: page.openLetters()
        }

        // A-Z strip on the right edge (Right from the scroll bar, or from the
        // list when it fits on screen).
        FocusScope {
            id: alpha
            anchors.right: parent.right
            anchors.top: page.view.top
            width: Theme.px(70)
            height: page.view.height
            visible: activeFocus

            readonly property var letters: "#ABCDEFGHIJKLMNOPQRSTUVWXYZ".split("")
            property int index: 0

            function open(name) {
                const first = (name || "").charAt(0).toUpperCase()
                const at = letters.indexOf(first)
                index = at > 0 ? at : 0
                forceActiveFocus()
            }

            Rectangle { anchors.fill: parent; color: "#ee0b0c0f" }
            Column {
                anchors.centerIn: parent
                Repeater {
                    model: alpha.letters
                    Text {
                        required property int index
                        required property string modelData
                        width: alpha.width
                        horizontalAlignment: Text.AlignHCenter
                        text: modelData
                        font.family: Theme.fontFamily
                        font.pixelSize: index === alpha.index ? Theme.px(34) : Theme.px(24)
                        font.bold: index === alpha.index
                        color: index === alpha.index ? Theme.highlight : Theme.dim
                    }
                }
            }
            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                    index = (index + (event.key === Qt.Key_Down ? 1 : letters.length - 1)) % letters.length
                    items.findLetter(letters[index])
                } else if (event.key === Qt.Key_Left || event.key === Qt.Key_Back || event.key === Qt.Key_Return
                           || event.key === Qt.Key_Right) {
                    page.view.forceActiveFocus()
                }
                event.accepted = true
            }
        }
    }
}
