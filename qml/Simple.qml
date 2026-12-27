import QtQml
import IVX.Catalog

// The pane's first step (the room the shell grants, in its pixels): never the phone's screen (AA-T01), only what the phone tells. Who is
// connected, what plays, the next turn; Play or Pause, and Disconnect, which only a person presses, as Connect after it. Shown, it is the
// shell's grant of the simple class (Show, no frames); gone, the screen is given back, never the session ended.
Content {
    id: simple
    readonly property var s: simple.model.state
    readonly property bool session: simple.model.available && simple.s.session === true
    readonly property string token: String(Math.random()).slice(2)   // this face, not another of its class
    property string granted
    line: simple.session ? (simple.s.phone ?? "") : qsTr("Not connected")

    // The grant is the room the shell gave (the Frame's: the one with a kind), not what is left of it under the head
    function room() {
        for (let at = simple.parent; at; at = at.parent) if (at.kind !== undefined && at.headless !== undefined) return at
        return simple
    }
    function grant() {
        const r = simple.room(), w = Math.round(r.width), h = Math.round(r.height)
        if (!simple.session || w < 1 || h < 1) return
        const asked = [simple.s.generation, w, h].join(" ")
        if (asked === simple.granted) return
        simple.granted = asked
        simple.model.call("show", {shown: "simple", width: w, height: h, token: simple.token})
    }
    onSessionChanged: { simple.granted = ""; settle.restart() }
    onWidthChanged: settle.restart()
    onHeightChanged: settle.restart()
    Component.onCompleted: { simple.model.call("face", {shown: "simple", token: simple.token}); settle.restart() }    // the face that goes after it sees this one shown
    Component.onDestruction: simple.model.call("withdraw", {token: simple.token})
    Timer { id: settle; interval: 150; onTriggered: simple.grant() }

    Heading {
        objectName: "android-auto.say"
        visible: !simple.session
        text: simple.s.headline ?? ""
    }
    Note {
        objectName: "android-auto.advice"
        visible: !simple.session && (simple.s.advice ?? "") !== ""
        text: simple.s.advice ?? ""
    }
    Heading {
        objectName: "android-auto.playing"
        visible: simple.session && (simple.s.title ?? "") !== ""
        text: simple.s.title ?? ""
    }
    Text {
        objectName: "android-auto.artist"
        visible: simple.session && (simple.s.artist ?? "") !== ""
        text: simple.s.artist ?? ""
    }
    Text {
        objectName: "android-auto.next"
        visible: simple.session && (simple.s.next ?? "") !== ""
        text: simple.s.next ?? ""
    }
    Controls {
        Button {
            objectName: "android-auto.play"
            visible: simple.session
            icon: simple.s.playing ? "pause" : "play"
            onPressed: simple.model.call("media", {play: !simple.s.playing})
        }
        Button {
            objectName: "android-auto.end"
            visible: simple.model.available && simple.s.attached === true
            text: qsTr("Disconnect")
            ghost: true
            onPressed: simple.model.call("end", {})
        }
        Button {
            objectName: "android-auto.connect"
            visible: simple.model.available && simple.s.connectable === true   // after Disconnect, the phone still plugged in
            text: qsTr("Connect")
            onPressed: simple.model.call("connect", {})
        }
    }
}
