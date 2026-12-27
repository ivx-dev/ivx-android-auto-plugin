import QtQml
import IVX.Catalog

// Home: never the phone's screen (AA-T01). The phone's name; under it one row, read at a glance: the next turn in words
// first, then what plays; or, without a session, why. A tap on the card opens the view (the shell's: a compact card is
// all one key), so nothing here takes it.
Content {
    id: card
    readonly property var s: card.model.state
    readonly property bool session: card.model.available && card.s.session === true
    line: card.session ? (card.s.phone ?? "") : (card.s.headline ?? qsTr("Android Auto"))

    Text {
        objectName: "android-auto.glance"
        visible: text !== ""
        maximumLineCount: 1
        text: card.session ? [card.s.next ?? "", card.s.title ?? "", card.s.artist ?? ""].filter(t => t !== "").join(" · ") : ""
    }
}
