// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Particles
import Ember

// Snow falling over whatever is behind it, in three layers: a haze of soft
// dots far away, small flakes in the middle, and a few large ones drifting
// nearer and faster. No two flakes quite alike: each has its own size and
// one of four shapes (fern, classic, star, plate), six-fold like the real
// thing.
//
// |level| (0 to 1) is how hard it snows: 1 is a full fall, lower values
// thin out the new flakes.
Item {
    id: root

    property bool running: true
    property real level: 1

    clip: true

    // A random flake: its arms' width, the branches on each arm (|at| is
    // the branch's base, out from the centre, and |length| its length, both
    // as fractions of the flake's size), and its tips (0 plain, 1 a dot, 2
    // a crossbar).
    function randomShape() {
        const r = Math.random
        const kind = Math.floor(r() * 4)
        if (kind === 0) {
            // Fern: two or three pairs of branches, shorter toward the tip.
            const pairs = 2 + Math.floor(r() * 2)
            const angle = 40 + r() * 20
            const branches = []
            for (let i = 0; i < pairs; ++i) {
                const at = 0.12 + i * (0.3 / pairs)
                branches.push({ at: at, length: 0.2 * (1 - i / (pairs + 1)), angle: angle })
            }
            return { arm: 0.05, branches: branches, tip: 0 }
        }
        if (kind === 1)  // Classic: one pair of branches.
            return { arm: 0.07, branches: [{ at: 0.22 + r() * 0.08, length: 0.14 + r() * 0.06, angle: 45 }], tip: 0 }
        if (kind === 2)  // Star: bare arms with a bead at each tip.
            return { arm: 0.06 + r() * 0.03, branches: [], tip: 1 }
        // Plate: short wide branches near the centre and a crossbar at the tip.
        return { arm: 0.08, branches: [{ at: 0.1, length: 0.12, angle: 60 }], tip: 2 }
    }

    component Flake: Item {
        id: flake
        property real minSize: 20
        property real maxSize: 40
        // More small ones than large.
        readonly property real size: Theme.px(minSize + Math.pow(Math.random(), 1.6) * (maxSize - minSize))
        readonly property var shape: root.randomShape()
        readonly property real stroke: Math.max(1.5, size * shape.arm)
        width: size
        height: size

        // The particle owns the outer item (place, fade); the flake turns
        // within it.
        Item {
            anchors.fill: parent
            opacity: 0.6 + Math.random() * 0.35
            RotationAnimation on rotation {
                from: Math.random() * 60
                to: from + (Math.random() < 0.5 ? 360 : -360)
                duration: 6000 + Math.random() * 10000
                loops: Animation.Infinite
            }
            Repeater {
                model: 6
                // One arm, from the centre up.
                Item {
                    required property int index
                    anchors.fill: parent
                    rotation: index * 60
                    Rectangle {
                        x: (flake.size - width) / 2
                        y: 0
                        width: flake.stroke
                        height: flake.size / 2
                        radius: width / 2
                        color: "white"
                    }
                    // Branches, in pairs.
                    Repeater {
                        model: flake.shape.branches.length * 2
                        Rectangle {
                            required property int index
                            readonly property var branch: flake.shape.branches[Math.floor(index / 2)]
                            x: (flake.size - width) / 2
                            y: flake.size * (0.5 - branch.at - branch.length)
                            width: flake.stroke * 0.85
                            height: flake.size * branch.length
                            radius: width / 2
                            color: "white"
                            transformOrigin: Item.Bottom
                            rotation: index % 2 ? branch.angle : -branch.angle
                        }
                    }
                    // A bead at the tip.
                    Rectangle {
                        visible: flake.shape.tip === 1
                        width: flake.stroke * 2.4
                        height: width
                        radius: width / 2
                        x: (flake.size - width) / 2
                        y: 0
                        color: "white"
                    }
                    // A crossbar near the tip.
                    Rectangle {
                        visible: flake.shape.tip === 2
                        width: flake.size * 0.16
                        height: flake.stroke
                        radius: height / 2
                        x: (flake.size - width) / 2
                        y: flake.size * 0.06
                        color: "white"
                    }
                }
            }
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
            delegate: Flake { minSize: 10; maxSize: 22 }
        }

        ItemParticle {
            groups: ["near"]
            fade: true
            delegate: Flake { minSize: 22; maxSize: 64 }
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
