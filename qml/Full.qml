import QtQml
import IVX.Catalog

// The pane's second step and the whole width (the room the shell grants, in its pixels): the phone's own screen (the catalog's Projection, on
// the bridge's frame socket), and nothing of ours over it. While there is none: what to do, or what went wrong, in words.
// Its size is the shell's grant (Show); a step of the pane is another Show of the same session, or the other face, and
// when the face goes the screen is given back (Withdraw), never the session ended: that is the person's (Disconnect).
Content {
    id: full
    readonly property var s: full.model.state
    readonly property bool session: full.model.available && full.s.session === true
    readonly property bool shows: full.session && picture.showing
    readonly property string token: String(Math.random()).slice(2)   // this face, not another of its class
    property string granted                     // the last grant asked: generation, width and height
    line: full.session ? "" : qsTr("Not connected")    // in a session no head: the face is the room, from edge to edge

    // The grant is the room the shell gave (the Frame's: the one with a kind), which the manager knows as the pane's sizes
    function room() {
        for (let at = full.parent; at; at = at.parent) if (at.kind !== undefined && at.headless !== undefined) return at
        return full
    }
    function grant() {
        const r = full.room(), w = Math.round(r.width), h = Math.round(r.height)
        if (!full.session || w < 1 || h < 1) return
        const asked = [full.s.generation, w, h].join(" ")
        if (asked === full.granted) return
        full.granted = asked
        full.model.call("show", {shown: "full", width: w, height: h, token: full.token})
    }
    onWidthChanged: settle.restart()
    onHeightChanged: settle.restart()
    onSessionChanged: { full.granted = ""; settle.restart() }
    Component.onCompleted: { full.model.call("face", {shown: "full", token: full.token}); settle.restart() }    // the face that goes after it sees this one shown
    Component.onDestruction: full.model.call("withdraw", {token: full.token})

    Timer { id: settle; interval: 150; onTriggered: full.grant() }     // a step of the pane moves through many sizes
    Connections {
        target: full.model
        function onRevisionChanged() { if (full.session && !full.granted.startsWith(full.s.generation + " ")) settle.restart() }
    }

    Heading {
        objectName: "android-auto.say"
        visible: !full.shows
        text: full.s.headline ?? ""
    }
    Note {
        objectName: "android-auto.advice"
        visible: !full.shows && (full.s.advice ?? "") !== ""
        text: full.s.advice ?? ""
    }
    Button {
        objectName: "android-auto.end"
        visible: !full.shows && full.s.attached === true
        text: qsTr("Disconnect")
        enabled: full.model.available
        onPressed: full.model.call("end", {})
    }
    Button {
        objectName: "android-auto.connect"
        visible: !full.shows && full.s.connectable === true   // after Disconnect, the phone still plugged in
        text: qsTr("Connect")
        enabled: full.model.available
        onPressed: full.model.call("connect", {})
    }
    Projection {
        id: picture
        objectName: "android-auto.picture"
        visible: full.session
        width: full.width
        height: full.shows ? full.height : 0     // until the first frame, the words have the room
        socket: full.s.frames ?? ""
        generation: full.session ? (full.s.generation ?? 0) : 0
    }
}
