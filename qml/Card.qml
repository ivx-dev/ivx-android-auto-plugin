import IVX.Catalog

// Home: never the phone's screen (AA-T01). One line, as every compact card: the phone's name, or the next turn in words while it
// guides, and then what plays; or, without a session, why. A tap on the card opens the view (the shell's: a
// compact card is all one key), so nothing here takes it.
Content {
    id: card
    readonly property var s: card.model.state
    readonly property bool session: card.model.available && card.s.session === true
    line: card.session ? (card.s.next ? [card.s.next, card.s.title] : [card.s.phone, card.s.title, card.s.artist]).filter(t => t).join(" · ")
                       : (card.s.headline ?? qsTr("Android Auto"))
}
