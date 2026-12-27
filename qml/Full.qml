import IVX.Catalog

// The pane's second step and the whole width (910 or 1280): the phone's picture, through the frame socket (WP04). Until
// then, the state and the one key that ends the session.
Content {
    id: full
    line: full.model.state.session ? (full.model.state.phone ?? "") : qsTr("Android Auto")

    Heading {
        objectName: "android-auto.phase"
        text: full.model.state.phase ?? ""
    }
    Button {
        objectName: "android-auto.end"
        text: qsTr("Disconnect")
        enabled: full.model.available && full.model.state.active === true
        onPressed: full.model.call("end", {})
    }
}
