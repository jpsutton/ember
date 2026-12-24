// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Particles
import Ember

// Snow falling over whatever is behind it, in three layers: a haze of soft
// dots far away, small flakes in the middle, and a few large ones drifting
// nearer and faster. The flakes are grown like real ice crystals (see
// Snowflake), from needle stars to lacy plates.
//
// |level| (0 to 1) is how hard it snows: 1 is a full fall, lower values
// thin out the new flakes.
Item {
    id: root

    property bool running: true
    property real level: 1

    clip: true

    // How many different flakes are grown (see Snowflake); each falling
    // flake is one of them, at its own size and turn.
    readonly property int kinds: 64

    component Flake: Item {
        property real minSize: 20
        property real maxSize: 40
        // More small ones than large.
        readonly property real size: Theme.px(minSize + Math.pow(Math.random(), 1.6) * (maxSize - minSize))
        width: size
        height: size

        // The particle owns the outer item (place, fade); the flake turns
        // within it.
        Image {
            anchors.fill: parent
            source: "image://snowflake/" + Math.floor(Math.random() * root.kinds)
            asynchronous: true
            smooth: true
            mipmap: true
            opacity: 0.65 + Math.random() * 0.35
            RotationAnimation on rotation {
                from: Math.random() * 60
                to: from + (Math.random() < 0.5 ? 360 : -360)
                duration: 8000 + Math.random() * 12000
                loops: Animation.Infinite
            }
        }
    }

    // Grows every kind of flake up front, so none falls blank.
    Repeater {
        model: root.kinds
        Image {
            required property int index
            visible: false
            asynchronous: true
            source: "image://snowflake/" + index
        }
    }

    ParticleSystem {
        id: system
        anchors.fill: parent
        running: root.running && root.visible && root.width > 0

        // The far flakes: soft dots.
        ImageParticle {
            groups: ["far"]
            source: "qrc:///particleresources/glowdot.png"
            color: "white"
            alpha: 0.7
            colorVariation: 0
        }

        ItemParticle {
            groups: ["mid"]
            fade: true
            delegate: Flake { minSize: 16; maxSize: 32 }
        }

        ItemParticle {
            groups: ["near"]
            fade: true
            delegate: Flake { minSize: 32; maxSize: 90 }
        }

        Emitter {
            group: "far"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.top
            height: Theme.px(10)
            emitRate: Math.max(0.2, root.level * root.width / Theme.px(64))
            lifeSpan: (root.height + Theme.px(40)) / Theme.px(55) * 1000
            // Already falling when the snow starts.
            startTime: lifeSpan
            size: Theme.px(10)
            sizeVariation: Theme.px(6)
            velocity: AngleDirection {
                angle: 90
                angleVariation: 8
                magnitude: Theme.px(70)
                magnitudeVariation: Theme.px(15)
            }
        }

        Emitter {
            group: "mid"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.top
            height: Theme.px(10)
            emitRate: Math.max(0.1, root.level * root.width / Theme.px(400))
            lifeSpan: (root.height + Theme.px(60)) / Theme.px(75) * 1000
            startTime: lifeSpan
            velocity: AngleDirection {
                angle: 90
                angleVariation: 8
                magnitude: Theme.px(95)
                magnitudeVariation: Theme.px(20)
            }
        }

        Emitter {
            group: "near"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.top
            height: Theme.px(10)
            emitRate: Math.max(0.05, root.level * root.width / Theme.px(440))
            lifeSpan: (root.height + Theme.px(80)) / Theme.px(100) * 1000
            startTime: lifeSpan
            velocity: AngleDirection {
                angle: 90
                angleVariation: 10
                magnitude: Theme.px(130)
                magnitudeVariation: Theme.px(30)
            }
        }

        // Flakes drift from side to side as they fall.
        Wander {
            anchors.fill: parent
            xVariance: Theme.px(60)
            pace: Theme.px(60)
            affectedParameter: Wander.Velocity
        }
    }
}
