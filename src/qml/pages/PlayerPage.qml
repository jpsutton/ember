// SPDX-License-Identifier: GPL-3.0-only
import QtQuick
import QtQuick.Controls
import Ember
import Ember.Player

// Full-screen playback. The video shows through the transparent window;
// everything here is drawn over it.
//
// Keys: OK or Play/Pause pauses, Left/Right skip back and forward (at once,
// with a running total at that side), Up/Down and Channel +/-
// jump chapters, Menu opens audio, subtitle and audio offset choices, Info
// toggles the panel, Back or Stop ends playback. Home leaves it playing under a home
// page of its own, and Back there comes back to it (see Main.goHome).
//
// Songs show a Now playing screen instead of the picture. The music player
// (music: true) is made by Main and outlives the page stack: Back leaves the
// music playing, Up and Down go to the previous and next song, and Menu has
// the queue, shuffle, repeat and the visualization. OK turns the
// visualization on and off there (Play/Pause pauses); with it on, Info shows
// or hides the song's details below it.
FocusScope {
    id: page
    objectName: "player"

    property var app
    property alias playback: playback
    // Main's music player: started through its playback, not itemId, and
    // Back leaves it playing.
    property bool music: false
    // Songs: the Now playing screen instead of the picture.
    readonly property bool audio: music || playback.music
    // Under a home page that Home put on top: the sound plays on.
    property bool backgrounded: false
    // Stopped for good under other pages (something else started playing,
    // or it ended in the background); it pops itself when uncovered.
    property bool retired: false
    readonly property bool active: !retired && (playback.state === Playback.Playing || playback.state === Playback.Loading)
    property string itemId
    property bool fromStart: false
    // Set by a remote "Play On" request: where to start, and what follows.
    property real startSeconds: -1
    property var queue: []
    // Set by Shuffle in a show's or season's view options: play its
    // episodes in random order instead of itemId.
    property string shuffleSeriesId
    property string shuffleSeasonId
    property bool osdVisible: true
    // The Up Next card was dismissed for this item.
    property bool nextDismissed: false
    property bool introDismissed: false
    property real nextCountdown: 0
    // Skipping with Left/Right (as Plezy does): each press seeks at once,
    // and a readout at that side of the picture adds up a run of presses in
    // one direction. skipTarget is where the last press went, since the
    // position lags a seek in flight.
    property real skipTotal: 0
    property bool skipForward: true
    property real skipTarget: -1

    readonly property bool inIntro: playback.introStart >= 0 && playback.position >= playback.introStart
                                    && playback.position < playback.introEnd - 1
    readonly property bool showSkipIntro: inIntro && !EmberSettings.autoSkipIntro && !introDismissed

    // Height of the black bar below a letterboxed picture (mpv fits the video
    // inside the full-screen item); 0 when the picture fills the screen.
    readonly property real letterboxBottom: playback.videoAspect > 0
        ? Math.max(0, (height - width / playback.videoAspect) / 2) : 0
    readonly property bool nearEnd: playback.duration > 0 && (playback.creditsStart > 0
                                    ? playback.position >= playback.creditsStart
                                    : playback.duration - playback.position <= 30)
    readonly property bool showNext: playback.nextItem.id !== undefined && nearEnd && !nextDismissed
                                     && playback.state === Playback.Playing && !audio
    readonly property bool hasNext: playback.nextItem.id !== undefined

    Playback {
        id: playback
        video: videoLoader.item
        background: page.backgrounded
        onFinished: (completed) => {
            // A queue (songs, or Play On) runs on whatever the setting says.
            if (completed && page.hasNext && (page.audio || playback.queueIndex + 1 < playback.queueLength
                                              || playback.repeatMode === "RepeatAll")) {
                page.startNext()
            } else if (page.music) {
                page.app.stopMusic()
            } else if (completed && playback.nextItem.id !== undefined && EmberSettings.autoPlayNext && !page.nextDismissed) {
                page.startNext()
            } else if (page.backgrounded) {
                page.retire()
            } else {
                page.close()
            }
        }
        onItemChanged: { page.nextDismissed = false; page.introDismissed = false }
        onSeeked: mpris.notifySeeked()
        // Show the panel briefly when playback starts.
        onStateChanged: if (state === Playback.Playing) page.showOsd()
    }

    function startNext() {
        nextDismissed = false
        introDismissed = false
        nextTimer.stop()
        playback.playNext()
        showOsd()
    }

    function close() {
        if (page.app.stack.currentItem === page) page.app.stack.pop()
    }

    // Stops playback and lets go of mpv and the MPRIS name, for the player
    // that starts next.
    function retire() {
        if (retired) return
        if (playback.state === Playback.Playing || playback.state === Playback.Loading) playback.stop()
        retired = true
        backgrounded = false
    }

    StackView.onActivated: {
        if (retired) {
            Qt.callLater(() => { if (page.app.stack.currentItem === page) page.app.stack.pop() })
        } else if (backgrounded) {
            backgrounded = false
            showOsd()
        }
    }

    // A "Play On" request while the player is already up.
    function playQueue(ids, startIndex, startSeconds, command) {
        if (command === "PlayNext" || command === "PlayLast") {
            playback.enqueueIds(ids, command === "PlayNext")
        } else {
            playback.playIds(ids, startIndex, startSeconds > 0 ? startSeconds : -1)
            showOsd()
        }
    }

    // Playstate commands from another Jellyfin client.
    function remoteControl(command, seekSeconds) {
        switch (command) {
        case "Stop": playback.stop(); break
        case "Pause": playback.setPaused(true); break
        case "Unpause": playback.setPaused(false); break
        case "PlayPause": playback.togglePause(); break
        case "Seek": playback.seekTo(seekSeconds); break
        case "Rewind": skip(-EmberSettings.seekStepSeconds); break
        case "FastForward": skip(EmberSettings.seekStepSeconds); break
        case "PreviousTrack": playback.playPrevious(); break
        case "NextTrack":
            if (hasNext) startNext()
            break
        }
        showOsd()
    }

    function remoteTrack(name, index) {
        if (name === "SetAudioStreamIndex") playback.selectAudio(index)
        else if (name === "SetSubtitleStreamIndex") playback.selectSubtitle(index)
    }

    function showOsd() {
        osdVisible = true
        osdTimer.restart()
    }

    function skip(seconds) {
        if (playback.state !== Playback.Playing || (playback.duration <= 0 && !playback.live)) return
        const forward = seconds > 0
        // A press the other way, or after the readout went, starts a new run.
        const continuing = skipBadgeTimer.running && skipForward === forward
        const base = continuing && skipTarget >= 0 ? skipTarget : playback.position
        // A channel skips within its cache, short of the live edge.
        const target = playback.live ? Math.max(playback.seekableStart, Math.min(playback.liveEdge - 3, base + seconds))
                                     : Math.max(0, Math.min(playback.duration - 1, base + seconds))
        // At either end, a fresh run has nothing to announce; a run already
        // showing stays up at its total.
        if (!continuing && Math.round(Math.abs(target - base)) === 0) return
        skipTotal = (continuing ? skipTotal : 0) + Math.abs(target - base)
        skipForward = forward
        skipTarget = target
        playback.seekTo(target)
        skipBadgeTimer.restart()
        // The bar stays up while skipping, to see where it lands.
        showOsd()
    }

    function jumpChapter(direction) {
        const chapters = playback.chapters
        if (chapters.length === 0) { skip(direction * 60); return }
        let target = -1
        if (direction > 0) {
            for (const c of chapters) if (c.start > playback.position + 1) { target = c.start; break }
        } else {
            for (let i = chapters.length - 1; i >= 0; --i) if (chapters[i].start < playback.position - 3) { target = chapters[i].start; break }
            if (target < 0) target = 0
        }
        if (target >= 0) playback.seekTo(target)
        showOsd()
    }

    // Leaves the music playing and goes back to browsing.
    function leaveMusic() {
        if (page.app.stack.currentItem === page) page.app.stack.pop()
    }

    function toggleVisualization() {
        EmberSettings.musicVisualization = !EmberSettings.musicVisualization
        EmberSettings.save()
    }

    // Kodi's Spectrum settings, less its line and point modes: each a short
    // list of choices, the current one checked.
    readonly property var visualizationChoices: [
        { title: qsTr("Bar height"), key: "musicVisualizationBarHeight", choices: [
            { title: qsTr("Small"), value: 0.5 }, { title: qsTr("Standard"), value: 1 },
            { title: qsTr("Big"), value: 2 }, { title: qsTr("Very big"), value: 3 } ] },
        { title: qsTr("Speed"), key: "musicVisualizationSpeed", choices: [
            { title: qsTr("Standard"), value: 0.0125 }, { title: qsTr("Fast"), value: 0.025 },
            { title: qsTr("Faster"), value: 0.05 }, { title: qsTr("Very fast"), value: 0.1 },
            { title: qsTr("Fastest"), value: 0.2 } ] },
        { title: qsTr("Rotation"), key: "musicVisualizationRotation", choices: [
            { title: qsTr("Off"), value: 0 }, { title: qsTr("Slow"), value: 0.25 },
            { title: qsTr("Standard"), value: 0.5 }, { title: qsTr("Fast"), value: 1 } ] }
    ]

    // |start| is the setting to highlight, after coming back from one.
    function visualizationMenu(start) {
        const settings = visualizationChoices
        // The choice nearest the saved value, so a hand-edited one still shows.
        function current(setting) {
            const value = EmberSettings[setting.key]
            let best = 0
            setting.choices.forEach((c, i) => {
                if (Math.abs(c.value - value) < Math.abs(setting.choices[best].value - value)) best = i
            })
            return best
        }
        page.app.menu.open(qsTr("Visualization"), settings.map(s => ({ title: s.title, detail: s.choices[current(s)].title })), (i) => {
            const setting = settings[i]
            const selected = current(setting)
            page.app.menu.open(setting.title, setting.choices.map((c, j) => ({ title: c.title, checked: j === selected })), (j) => {
                EmberSettings[setting.key] = setting.choices[j].value
                EmberSettings.save()
                visualizationMenu(i)
            }, "center", selected)
        }, undefined, start || 0)
    }

    function repeatLabel(mode) {
        return mode === "RepeatAll" ? qsTr("All") : mode === "RepeatOne" ? qsTr("One") : qsTr("Off")
    }

    // Menu on a song: the queue, shuffle, repeat, going to the album or
    // artist, stopping.
    function musicMenu() {
        const options = []
        const actions = []
        function add(title, detail, action) { options.push({ title: title, detail: detail }); actions.push(action) }
        const item = playback.item
        add(qsTr("Queue"), playback.queueLength > 0 ? (playback.queueIndex + 1) + " / " + playback.queueLength : "", () => {
            const entries = playback.queue
            page.app.menu.open(qsTr("Queue"), entries.map((e, i) => ({
                title: (e.name || "…"), detail: e.artists || e.runtimeText || "", checked: i === playback.queueIndex
            })), (i) => playback.playQueueIndex(i), "center", Math.max(0, playback.queueIndex))
        })
        add(qsTr("Shuffle"), playback.queueShuffled ? qsTr("On") : qsTr("Off"),
            () => playback.queueShuffled = !playback.queueShuffled)
        add(qsTr("Repeat"), repeatLabel(playback.repeatMode), () => {
            const modes = ["RepeatNone", "RepeatAll", "RepeatOne"]
            page.app.menu.open(qsTr("Repeat"), modes.map(m => ({ title: repeatLabel(m), checked: m === playback.repeatMode })),
                               (i) => playback.repeatMode = modes[i])
        })
        if (item.albumId) add(qsTr("Go to album"), item.album || "", () => {
            const album = { type: "MusicAlbum", id: item.albumId, name: item.album }
            if (page.music) leaveMusic()
            page.app.openItem(album, {})
        })
        if (item.artistId) add(qsTr("Go to artist"), item.albumArtist || item.artists || "", () => {
            const artist = { type: "MusicArtist", id: item.artistId, name: item.albumArtist || item.artists }
            if (page.music) leaveMusic()
            page.app.openItem(artist, {})
        })
        add(qsTr("Visualization"), EmberSettings.musicVisualization ? qsTr("On") : qsTr("Off"), toggleVisualization)
        if (EmberSettings.musicVisualization) add(qsTr("Visualization settings"), "", () => visualizationMenu(0))
        add(qsTr("Audio offset"), audioOffset.label(playback.audioDelay), () => audioOffset.open())
        add(qsTr("Stop"), "", () => playback.stop())
        page.app.menu.open(qsTr("Now playing"), options, (i) => actions[i]())
    }

    function trackMenu() {
        if (page.audio) { page.musicMenu(); return }
        const options = []
        const actions = []
        const audio = playback.audioTracks
        const subs = playback.subtitleTracks
        const currentAudio = audio.find(t => t.selected)
        const currentSub = subs.find(t => t.selected)
        options.push({ title: qsTr("Audio"), detail: currentAudio ? currentAudio.title : "" })
        actions.push(() => page.app.menu.open(qsTr("Audio"), audio.map(t => ({ title: t.title, checked: t.selected })),
                                              (i) => playback.selectAudio(audio[i].index)))
        options.push({ title: qsTr("Subtitles"), detail: currentSub ? currentSub.title : qsTr("Off") })
        actions.push(() => {
            const list = [{ title: qsTr("Off"), checked: !currentSub }].concat(subs.map(t => ({ title: t.title, checked: t.selected })))
            page.app.menu.open(qsTr("Subtitles"), list, (i) => playback.selectSubtitle(i === 0 ? -1 : subs[i - 1].index))
        })
        options.push({ title: qsTr("Audio offset"), detail: audioOffset.label(playback.audioDelay) })
        actions.push(() => audioOffset.open())
        if (playback.chapters.length > 0) {
            options.push({ title: qsTr("Chapters"), detail: String(playback.chapters.length) })
            actions.push(() => page.app.menu.open(qsTr("Chapters"),
                                                  playback.chapters.map(c => ({ title: c.title, detail: Format.clock(c.start) })),
                                                  (i) => playback.seekTo(playback.chapters[i].start)))
        }
        options.push({ title: qsTr("Stop"), detail: "" })
        actions.push(() => playback.stop())
        page.app.menu.open(qsTr("Playback"), options, (i) => actions[i]())
    }

    Component.onCompleted: {
        if (music) return
        if (shuffleSeriesId !== "") playback.shuffle(shuffleSeriesId, shuffleSeasonId)
        else if (queue.length > 0) playback.playIds([itemId].concat(queue), 0, startSeconds)
        else if (startSeconds >= 0) playback.playAt(itemId, startSeconds)
        else playback.play(itemId, fromStart)
    }
    Component.onDestruction: if (playback.state === Playback.Playing || playback.state === Playback.Loading) playback.stop()

    // Music off screen lets the screen sleep.
    ScreenInhibitor {
        active: playback.state === Playback.Playing && !playback.paused && (!page.audio || page.visible)
    }

    Mpris {
        id: mpris
        enabled: !page.retired
        status: playback.state === Playback.Playing ? (playback.paused ? "Paused" : "Playing") : "Stopped"
        title: playback.subtitle !== "" && playback.item.type === "Episode" ? playback.subtitle : playback.title
        subtitle: playback.item.type === "Episode" ? playback.title : page.audio ? (playback.item.artists || "") : ""
        album: page.audio ? (playback.item.album || "") : ""
        trackNumber: page.audio && playback.item.indexNumber !== undefined ? playback.item.indexNumber : 0
        artUrl: playback.item.poster || ""
        duration: playback.duration
        position: playback.position
        canGoNext: page.hasNext
        canGoPrevious: page.audio || playback.queueIndex > 0
        onPreviousRequested: playback.playPrevious()
        onPlayRequested: playback.setPaused(false)
        onPauseRequested: playback.setPaused(true)
        onPlayPauseRequested: playback.togglePause()
        onStopRequested: playback.stop()
        onNextRequested: page.startNext()
        onSeekRequested: (s) => playback.seekRelative(s)
        onSetPositionRequested: (s) => playback.seekTo(s)
    }

    // Black until the first frame, so nothing behind the window shows.
    Rectangle {
        anchors.fill: parent
        color: "black"
        visible: !playback.videoShown && !page.audio
    }

    // Gone once retired, which frees its mpv.
    Loader {
        id: videoLoader
        anchors.fill: parent
        active: !page.retired
        sourceComponent: MpvVideo {}
    }

    NowPlaying {
        anchors.fill: parent
        visible: page.audio
        playback: playback
        visualization: EmberSettings.musicVisualization
        infoVisible: EmberSettings.musicVisualizationInfo
        barHeight: EmberSettings.musicVisualizationBarHeight
        barSpeed: EmberSettings.musicVisualizationSpeed
        turnSpeed: EmberSettings.musicVisualizationRotation
    }

    Timer {
        id: osdTimer
        interval: 5000
        // Up while paused or a run of skips is still showing.
        onTriggered: {
            if (playback.paused) return
            if (skipBadgeTimer.running) restart()
            else page.osdVisible = false
        }
    }

    // The skip readout stays this long after the last press, then fades.
    Timer {
        id: skipBadgeTimer
        interval: 1200
        onTriggered: page.skipTarget = -1
    }

    Timer {
        id: nextTimer
        interval: 250
        repeat: true
        running: page.showNext && EmberSettings.autoPlayNext
        onRunningChanged: if (running) page.nextCountdown = EmberSettings.nextUpSeconds
        onTriggered: {
            page.nextCountdown -= 0.25
            if (page.nextCountdown <= 0) page.startNext()
        }
    }

    // Skips the intro on its own when that's switched on.
    Connections {
        target: playback
        function onPositionChanged() {
            if (EmberSettings.autoSkipIntro && page.inIntro) playback.seekTo(playback.introEnd)
        }
    }

    Text {
        anchors.centerIn: parent
        visible: (playback.state === Playback.Loading || playback.buffering) && !page.audio
        text: playback.state === Playback.Loading ? qsTr("Loading…") : qsTr("Buffering…")
        font.family: Theme.fontFamily
        font.pixelSize: Theme.rowFont
        color: Theme.text
        style: Text.Outline
        styleColor: "black"
    }

    Column {
        anchors.centerIn: parent
        width: parent.width * 0.6
        spacing: Theme.px(20)
        visible: playback.state === Playback.Failed
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: playback.errorString
            font.family: Theme.fontFamily
            font.pixelSize: Theme.rowFont
            color: Theme.error
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Press Back to return.")
            font.family: Theme.fontFamily
            font.pixelSize: Theme.bodyFont
            color: Theme.dim
        }
    }

    // Skip intro.
    Rectangle {
        anchors.right: parent.right
        anchors.rightMargin: Theme.px(80)
        // In the letterbox bar under the picture when it has room, else above
        // the on-screen display.
        readonly property bool inBar: page.letterboxBottom >= height + Theme.px(30)
        anchors.bottom: parent.bottom
        anchors.bottomMargin: inBar ? (page.letterboxBottom - height) / 2
                                    : (osd.visible ? osd.height + Theme.px(30) : Theme.px(60))
        visible: page.showSkipIntro
        width: skipText.implicitWidth + Theme.px(60)
        height: Theme.px(70)
        radius: Theme.px(8)
        color: Theme.highlight
        Text {
            id: skipText
            anchors.centerIn: parent
            text: qsTr("OK: Skip intro  ·  Back: Dismiss")
            font.family: Theme.fontFamily
            font.pixelSize: Theme.rowFont
            font.bold: true
            color: Theme.highlightText
        }
    }

    // Up next.
    Rectangle {
        anchors.right: parent.right
        anchors.rightMargin: Theme.px(80)
        anchors.bottom: osd.visible ? osd.top : parent.bottom
        anchors.bottomMargin: Theme.px(40)
        visible: page.showNext
        width: Theme.px(720)
        height: Theme.px(190)
        radius: Theme.px(12)
        color: Theme.blade
        border.color: Theme.highlight
        border.width: Theme.px(2)
        Image {
            id: nextThumb
            x: Theme.px(16)
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.px(256)
            height: Theme.px(144)
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            source: playback.nextItem.thumb || playback.nextItem.poster || ""
        }
        Column {
            anchors.left: nextThumb.right
            anchors.leftMargin: Theme.px(20)
            anchors.right: parent.right
            anchors.rightMargin: Theme.px(20)
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.px(6)
            Text {
                text: (playback.shuffling ? qsTr("Shuffle") + " · " : "")
                      + (EmberSettings.autoPlayNext ? qsTr("Up next in %1").arg(Math.ceil(page.nextCountdown)) : qsTr("Up next"))
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFont
                font.bold: true
                color: Theme.highlight
            }
            Text {
                width: parent.width
                elide: Text.ElideRight
                text: (playback.nextItem.episodeLabel || "") + "  " + (playback.nextItem.name || "")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.rowFont
                color: Theme.text
            }
            Text {
                text: qsTr("OK: play now · Back: keep watching")
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFont
                color: Theme.dim
            }
        }
    }

    SkipReadout {
        anchors.verticalCenter: parent.verticalCenter
        total: page.skipTotal
        forward: page.skipForward
        shown: skipBadgeTimer.running
    }

    AudioOffset {
        id: audioOffset
        playback: playback
    }

    // The on-screen display.
    Item {
        id: osd
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: Theme.px(360)
        visible: page.osdVisible && playback.state === Playback.Playing && !page.audio

        // The file's badges, and the ratings among the item's.
        readonly property var badges: (playback.item.mediaBadges || []).concat((playback.item.infoBadges || []).filter(
            b => b.icon === "star" || b.icon === "critic" || (b.tag !== "" && b.icon === "" && b.value === "")))

        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0.0; color: "#00000000" }
                GradientStop { position: 0.45; color: "#b0000000" }
                GradientStop { position: 1.0; color: "#e6000000" }
            }
        }

        Text {
            id: osdTitle
            x: Theme.px(80)
            y: Theme.px(70)
            width: parent.width - Theme.px(560)
            elide: Text.ElideRight
            text: playback.title
            font.family: Theme.fontFamily
            font.pixelSize: Theme.px(44)
            font.bold: true
            color: Theme.text
        }
        Text {
            anchors.left: osdTitle.left
            anchors.top: osdTitle.bottom
            width: osdTitle.width
            elide: Text.ElideRight
            text: playback.subtitle
            font.family: Theme.fontFamily
            font.pixelSize: Theme.bodyFont
            color: Theme.dim
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: Theme.px(80)
            anchors.bottom: osdTitle.bottom
            horizontalAlignment: Text.AlignRight
            // A channel (sent with Play On) has no end: say how live it is.
            text: (playback.paused ? "❚❚  " : "")
                  + (playback.live ? (playback.behindLive > 1 ? qsTr("%1 behind live").arg(Format.clock(playback.behindLive)) : qsTr("Live"))
                                   : qsTr("Ends at %1").arg(Format.timeOfDay(playback.duration - playback.position)))
            font.family: Theme.fontFamily
            font.pixelSize: Theme.bodyFont
            color: Theme.text
        }

        BadgeRow {
            x: Theme.px(80)
            y: Theme.px(166)
            width: parent.width - Theme.px(160)
            height: Theme.px(42)
            clip: true
            badges: osd.badges
        }

        // Seek bar.
        Item {
            id: bar
            visible: !playback.live
            x: Theme.px(80)
            y: Theme.px(250)
            width: parent.width - Theme.px(160)
            height: Theme.px(10)
            Rectangle { anchors.fill: parent; radius: height / 2; color: "#40ffffff" }
            Rectangle {
                width: playback.duration > 0 ? parent.width * Math.min(1, playback.position / playback.duration) : 0
                height: parent.height
                radius: height / 2
                color: Theme.highlight
            }
            Repeater {
                model: playback.chapters
                Rectangle {
                    required property var modelData
                    visible: playback.duration > 0 && modelData.start > 0
                    x: bar.width * modelData.start / Math.max(1, playback.duration)
                    width: Theme.px(3)
                    height: bar.height
                    color: "#c0000000"
                }
            }
        }

        Text {
            anchors.left: bar.left
            anchors.top: bar.bottom
            anchors.topMargin: Theme.px(16)
            visible: !playback.live
            text: Format.clock(playback.position)
            font.family: Theme.fontFamily
            font.pixelSize: Theme.bodyFont
            color: Theme.text
        }
        Text {
            anchors.right: bar.right
            anchors.top: bar.bottom
            anchors.topMargin: Theme.px(16)
            visible: !playback.live
            text: "-" + Format.clock(Math.max(0, playback.duration - playback.position)) + "  /  " + Format.clock(playback.duration)
            font.family: Theme.fontFamily
            font.pixelSize: Theme.bodyFont
            color: Theme.text
        }
    }

    Keys.onPressed: (event) => {
        const step = EmberSettings.seekStepSeconds
        switch (event.key) {
        case Qt.Key_Back:
            if (page.music) { page.leaveMusic(); break }
            if (page.showNext) { page.nextDismissed = true; break }
            if (page.showSkipIntro) { page.introDismissed = true; break }
            if (playback.state === Playback.Failed || playback.state === Playback.Idle) { page.close(); break }
            playback.stop()
            break
        case Qt.Key_MediaStop:
            playback.stop()
            if (playback.state !== Playback.Playing && !page.music) page.close()
            break
        case Qt.Key_Return:
            if (page.audio) page.toggleVisualization()
            else if (page.showNext) page.startNext()
            else if (page.showSkipIntro) playback.seekTo(playback.introEnd)
            else { playback.togglePause(); page.showOsd() }
            break
        case Qt.Key_MediaTogglePlayPause:
        case Qt.Key_Space:
            playback.togglePause()
            page.showOsd()
            break
        case Qt.Key_MediaPlay:
            playback.setPaused(false)
            page.showOsd()
            break
        case Qt.Key_MediaPause:
            playback.setPaused(true)
            page.showOsd()
            break
        case Qt.Key_MediaPrevious:
            if (page.audio) { playback.playPrevious(); break }
            page.skip(-step)
            break
        case Qt.Key_Left:
        case Qt.Key_AudioRewind:
            page.skip(-step)
            break
        case Qt.Key_Right:
        case Qt.Key_AudioForward:
            page.skip(step)
            break
        case Qt.Key_MediaNext:
            if (page.hasNext) page.startNext()
            else if (!page.audio) page.jumpChapter(1)
            break
        case Qt.Key_Up:
        case Qt.Key_ChannelUp:
            // Songs: Up is the previous one, as in a list.
            if (page.audio) playback.playPrevious()
            else page.jumpChapter(1)
            break
        case Qt.Key_Down:
        case Qt.Key_ChannelDown:
            if (page.audio) { if (page.hasNext) page.startNext() }
            else page.jumpChapter(-1)
            break
        case Qt.Key_Menu:
            page.trackMenu()
            break
        case Qt.Key_Info:
            if (page.audio && EmberSettings.musicVisualization) {
                EmberSettings.musicVisualizationInfo = !EmberSettings.musicVisualizationInfo
                EmberSettings.save()
            } else if (page.osdVisible) page.osdVisible = false
            else page.showOsd()
            break
        default:
            page.showOsd()
            return
        }
        event.accepted = true
    }
}
