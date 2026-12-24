// SPDX-License-Identifier: GPL-3.0-only
import QtQuick
import QtQuick.Particles
import Ember

// Snow falling over whatever is behind it: a haze of small soft flakes far
// away and a few larger six-armed ones drifting nearer and faster.
Item {
    id: root

    property bool running: true

    clip: true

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

        // The near flakes.
        ItemParticle {
            groups: ["near"]
            fade: true
            // The particle owns the outer item (place, fade); the flake
            // turns within it.
            delegate: Item {
                id: flake
                readonly property real size: Theme.px(22 + Math.random() * 26)
                width: size
                height: size
                Item {
                    anchors.fill: parent
                    opacity: 0.6 + Math.random() * 0.3
                    RotationAnimation on rotation {
                        from: 0
                        to: Math.random() < 0.5 ? 360 : -360
                        duration: 6000 + Math.random() * 8000
                        loops: Animation.Infinite
                    }
                    Repeater {
                        model: 6
                        // One arm, from the centre up, with a pair of branches.
                        Item {
                            required property int index
                            anchors.fill: parent
                            rotation: index * 60
                            Rectangle {
                                x: (parent.width - width) / 2
                                y: 0
                                width: Math.max(1.5, parent.width * 0.07)
                                height: parent.width / 2
                                radius: width / 2
                                color: "white"
                            }
                            Repeater {
                                model: [-45, 45]
                                Rectangle {
                                    required property real modelData
                                    x: (parent.width - width) / 2
                                    y: parent.width * 0.06
                                    width: Math.max(1.5, parent.width * 0.06)
                                    height: parent.width * 0.16
                                    radius: width / 2
                                    color: "white"
                                    transformOrigin: Item.Bottom
                                    rotation: modelData
                                }
                            }
                        }
                    }
                }
            }
        }

        Emitter {
            group: "far"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.top
            height: Theme.px(10)
            emitRate: Math.max(1, root.width / Theme.px(32))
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
            group: "near"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.top
            height: Theme.px(10)
            emitRate: Math.max(0.5, root.width / Theme.px(220))
            lifeSpan: (root.height + Theme.px(80)) / Theme.px(100) * 1000
            // Already falling when the snow starts.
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
