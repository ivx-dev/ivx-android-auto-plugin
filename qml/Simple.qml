import IVX.Catalog

// The pane's first step (455 or 640 wide): never the phone's picture (AA-T01). The first form only: the faces are
// IVX-PRJ-001's WP04. What plays and the next turn are the manager's state as the phone reports them.
Content {
    id: simple
    line: simple.model.state.session ? (simple.model.state.phone ?? "") : qsTr("Android Auto")

    Heading {
        objectName: "android-auto.playing"
        text: simple.model.state.title ?? ""
    }
    Button {
        objectName: "android-auto.play"
        text: simple.model.state.playing ? qsTr("Pause") : qsTr("Play")
        enabled: simple.model.available && simple.model.state.session === true
        onPressed: simple.model.call("media", {play: !simple.model.state.playing})
    }
    Button {
        objectName: "android-auto.end"
        text: qsTr("Disconnect")
        enabled: simple.model.available && simple.model.state.active === true
        onPressed: simple.model.call("end", {})
    }
}
