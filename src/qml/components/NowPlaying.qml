// SPDX-License-Identifier: GPL-3.0-only
import QtQuick
import Ember

// The player's screen for songs: the artist's fanart behind, the cover on
// the left, and on the right the song, its artist and album, progress, and
// what comes next.
//
// With |visualization| on, Kodi's Spectrum visualization fills the screen
// instead, and |infoVisible| makes room below it for a strip with the song
// and progress. For a Christmas song (by its title, album or genre) snow
// falls over the whole screen, visualization or not, and the
// visualization turns red and green.
Item {
    id: root

    property var playback
    property bool visualization: false
    property bool infoVisible: false
    // The visualization's settings (see Spectrum).
    property real barHeight: 1
    property real barSpeed: 0.0125
    property real turnSpeed: 0.5
    readonly property var item: playback ? playback.item : ({})
    readonly property bool loading: playback && (playback.state === Playback.Loading || playback.buffering)
    readonly property string progressText: !playback ? ""
        : Format.clock(playback.position) + "  /  " + Format.clock(playback.duration)
    // Whether the song is a Christmas one, going by words in its title,
    // album and genres. "Holiday" counts only as a genre (not Billie
    // Holiday's songs), and "Santa" not as a place.
    readonly property bool christmas: {
        const words = /(^|[^a-z])(christmas\w*|x-?mas|no[eë]l|navidad|weihnacht\w*|jingle|santa(?! (monica|fe|cruz|barbara|ana|clara|rosa|maria))|sleigh\w*|mistletoe|yule\w*|rudolph|holly jolly|silent night|holy night|let it snow|winter wonderland|deck the hall|little drummer boy|frosty the snowman)(?![a-z])/i
        const text = [item.name, item.album, item.genres].filter(Boolean).join(" \n ")
        return words.test(text) || /(^|[^a-z])holiday/i.test(item.genres || "")
    }
    readonly property string statusText: !playback ? "" : playback.paused ? "❚❚  " + qsTr("Paused")
                                         : loading ? qsTr("Loading…") : ""

    // The cover and details.
    Item {
        anchors.fill: parent
        visible: !root.visualization

        Backdrop {
            anchors.fill: parent
            source: root.item.backdrop || ""
            dim: 0.78
        }

        // The cover, or a note when there is none.
        Rectangle {
            id: coverBox
            x: Theme.px(130)
            anchors.verticalCenter: parent.verticalCenter
            anchors.verticalCenterOffset: -Theme.px(20)
            width: Theme.px(660)
            height: Theme.px(660)
            color: Theme.cell
            Text {
                anchors.centerIn: parent
                visible: cover.status !== Image.Ready
                text: "♪"
                font.pixelSize: Theme.px(220)
                color: Theme.faint
            }
            Image {
                id: cover
                anchors.fill: parent
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                sourceSize.height: Theme.px(660)
                source: root.item.poster || ""
            }
        }

        Column {
            id: details
            anchors.left: coverBox.right
            anchors.leftMargin: Theme.px(80)
            anchors.right: parent.right
            anchors.rightMargin: Theme.px(110)
            anchors.top: coverBox.top
            spacing: Theme.px(14)

            Row {
                spacing: Theme.px(20)
                Text {
                    text: qsTr("NOW PLAYING")
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFont
                    font.bold: true
                    font.letterSpacing: Theme.px(2)
                    color: Theme.highlight
                }
                Text {
                    visible: root.playback && root.playback.queueLength > 1
                    text: root.playback ? (root.playback.queueIndex + 1) + " / " + root.playback.queueLength : ""
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFont
                    color: Theme.dim
                }
            }

            Text {
                width: parent.width
                text: root.item.name || (root.loading ? qsTr("Loading…") : "")
                wrapMode: Text.WordWrap
                maximumLineCount: 2
                elide: Text.ElideRight
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(64)
                font.bold: true
                color: Theme.text
            }
            Text {
                width: parent.width
                visible: text !== ""
                text: root.item.artists || root.item.albumArtist || ""
                elide: Text.ElideRight
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(40)
                color: Theme.text
            }
            Text {
                width: parent.width
                visible: text !== ""
                text: [root.item.album, root.item.year ? String(root.item.year) : ""].filter(s => s).join("  ·  ")
                elide: Text.ElideRight
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(32)
                color: Theme.dim
            }

            Item { width: 1; height: Theme.px(10) }

            BadgeRow {
                width: parent.width
                badges: root.item.mediaBadges || []
            }

            Item { width: 1; height: Theme.px(30) }

            // Progress.
            Item {
                width: parent.width
                height: Theme.px(10)
                Rectangle { anchors.fill: parent; radius: height / 2; color: "#40ffffff" }
                Rectangle {
                    width: root.playback && root.playback.duration > 0
                           ? parent.width * Math.min(1, root.playback.position / root.playback.duration) : 0
                    height: parent.height
                    radius: height / 2
                    color: Theme.highlight
                }
            }
            Item {
                width: parent.width
                height: Theme.px(36)
                Text {
                    anchors.left: parent.left
                    text: root.playback ? Format.clock(root.playback.position) : ""
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.bodyFont
                    color: Theme.text
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: root.statusText
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.bodyFont
                    font.bold: true
                    color: Theme.highlight
                }
                Text {
                    anchors.right: parent.right
                    text: root.playback ? Format.clock(root.playback.duration) : ""
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.bodyFont
                    color: Theme.text
                }
            }

            // Shuffle and repeat, when on.
            Row {
                spacing: Theme.px(14)
                Repeater {
                    model: !root.playback ? [] : [
                        root.playback.queueShuffled ? qsTr("SHUFFLE") : "",
                        root.playback.repeatMode === "RepeatAll" ? qsTr("REPEAT ALL")
                            : root.playback.repeatMode === "RepeatOne" ? qsTr("REPEAT ONE") : ""
                    ].filter(s => s !== "")
                    Rectangle {
                        required property string modelData
                        width: label.implicitWidth + Theme.px(20)
                        height: Theme.px(36)
                        radius: Theme.px(4)
                        color: Theme.highlight
                        Text {
                            id: label
                            anchors.centerIn: parent
                            text: parent.modelData
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFont
                            font.bold: true
                            color: Theme.highlightText
                        }
                    }
                }
            }
        }

        // What comes next.
        Text {
            anchors.left: details.left
            anchors.right: details.right
            anchors.bottom: coverBox.bottom
            visible: root.playback && root.playback.nextItem.id !== undefined
            elide: Text.ElideRight
            text: !visible ? "" : qsTr("Next: %1").arg([root.playback.nextItem.name, root.playback.nextItem.artists]
                                                        .filter(s => s).join("  ·  "))
            font.family: Theme.fontFamily
            font.pixelSize: Theme.bodyFont
            color: Theme.dim
        }

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Theme.px(40)
            text: qsTr("OK: visualization  ·  Play/Pause: pause  ·  Left/Right: skip  ·  Up/Down: previous/next  ·  Menu: queue and options  ·  Back: browse")
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFont
            color: Theme.faint
        }
    }

    // Above the song's strip while it shows: the same scene, smaller, rather
    // than covered.
    Loader {
        id: scene
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: parent.height - (root.infoVisible ? info.height : 0)
        Behavior on height { NumberAnimation { duration: 250; easing.type: Easing.InOutQuad } }
        active: root.visualization
        sourceComponent: Spectrum {
            running: root.visible
            fullHeight: root.height
            barHeight: root.barHeight
            speed: root.barSpeed
            turnSpeed: root.turnSpeed
            christmas: root.christmas
        }
    }

    // The song, below the visualization.
    Rectangle {
        id: info
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: thumb.height + Theme.px(80)
        visible: root.visualization
        opacity: root.infoVisible ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 250 } }
        color: "black"

        Rectangle {
            id: thumb
            x: Theme.px(80)
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Theme.px(40)
            width: Theme.px(260)
            height: Theme.px(260)
            color: Theme.cell
            Text {
                anchors.centerIn: parent
                visible: thumbImage.status !== Image.Ready
                text: "♪"
                font.pixelSize: Theme.px(80)
                color: Theme.faint
            }
            Image {
                id: thumbImage
                anchors.fill: parent
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                sourceSize.height: Theme.px(260)
                source: root.item.poster || ""
            }
        }

        Column {
            anchors.left: thumb.right
            anchors.leftMargin: Theme.px(40)
            anchors.right: parent.right
            anchors.rightMargin: Theme.px(80)
            anchors.bottom: thumb.bottom
            spacing: Theme.px(8)

            // The title, with the song's place in the queue at the right.
            Item {
                width: parent.width
                height: title.height
                Text {
                    id: title
                    anchors.left: parent.left
                    anchors.right: queuePosition.visible ? queuePosition.left : parent.right
                    anchors.rightMargin: queuePosition.visible ? Theme.px(40) : 0
                    text: root.item.name || (root.loading ? qsTr("Loading…") : "")
                    elide: Text.ElideRight
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(56)
                    font.bold: true
                    color: Theme.text
                }
                Text {
                    id: queuePosition
                    anchors.right: parent.right
                    anchors.baseline: title.baseline
                    visible: root.playback && root.playback.queueLength > 1
                    text: root.playback ? (root.playback.queueIndex + 1) + " / " + root.playback.queueLength : ""
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.px(36)
                    color: Theme.dim
                }
            }
            Text {
                width: parent.width
                visible: text !== ""
                text: [root.item.artists || root.item.albumArtist, root.item.album].filter(s => s).join("  ·  ")
                elide: Text.ElideRight
                font.family: Theme.fontFamily
                font.pixelSize: Theme.px(36)
                color: Theme.dim
            }
            Item { width: 1; height: Theme.px(6) }
            Item {
                width: parent.width
                height: Theme.px(8)
                Rectangle { anchors.fill: parent; radius: height / 2; color: "#40ffffff" }
                Rectangle {
                    width: root.playback && root.playback.duration > 0
                           ? parent.width * Math.min(1, root.playback.position / root.playback.duration) : 0
                    height: parent.height
                    radius: height / 2
                    color: Theme.highlight
                }
            }
            Item {
                width: parent.width
                height: Theme.px(36)
                Text {
                    anchors.left: parent.left
                    text: root.progressText
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.bodyFont
                    color: Theme.text
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: root.statusText
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.bodyFont
                    font.bold: true
                    color: Theme.highlight
                }
                Text {
                    anchors.right: parent.right
                    visible: root.playback && root.playback.nextItem.id !== undefined
                    width: parent.width / 2 - Theme.px(120)
                    horizontalAlignment: Text.AlignRight
                    elide: Text.ElideRight
                    text: !visible ? "" : qsTr("Next: %1").arg(root.playback.nextItem.name || "")
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.bodyFont
                    color: Theme.dim
                }
            }
        }
    }

    // Snow over the whole screen (the visualization's strip included) for a
    // Christmas song. It snows harder the louder the music: from a light
    // fall at -40 dBFS(A) or below (and never less) to a full one at -14 and
    // above. The visualization measures the music while it shows; the cover
    // screen has a meter of its own.
    LoudnessMeter {
        id: meter
        running: root.visible && root.christmas && !root.visualization
    }
    Loader {
        anchors.fill: parent
        active: root.christmas
        sourceComponent: Snow {
            readonly property real loudness: root.visualization ? (scene.item ? scene.item.loudness : -100)
                                                                : meter.loudness
            running: root.visible
            level: Math.max(0.15, Math.min(1, (loudness + 40) / 26))
        }
    }
}
