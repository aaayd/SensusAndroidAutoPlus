import QtQuick 2.0

// the car's radio, large: what plays, two buttons, and the stations to choose from. The phone's picture waits behind it
Rectangle {
    id: me
    color: plane.back
    property var rows: plane.radioRows === "" ? [] : plane.radioRows.split("\n")
    function show() { for (var i = 0; i < rows.length; i++) if (parseInt(rows[i]) === plane.radioNow) { list.positionViewAtIndex(i, GridView.Contain); return; } }
    onVisibleChanged: { about.visible = false; if (visible) show(); }
    onRowsChanged: show()
    MouseArea { anchors.fill: parent }             // nothing of it is for the phone
    Row {
        x: 16; y: 14; spacing: 10
        Press { objectName: "radioMap"; label: "Map"; width: 144; height: 60; onHit: plane.command(51, 0) }
        Press { objectName: "radioTab"; label: "Radio"; strong: true; width: 124; height: 60 }
    }
    Row {
        anchors.right: parent.right; anchors.rightMargin: 16; y: 14; spacing: 10
        Repeater {
            model: ["FM", "DAB", "Favourites"]
            Press {
                property bool there: (plane.stationLists & (1 << index)) !== 0
                objectName: "radio_" + modelData; label: modelData; strong: plane.stationList === index + 1; width: index === 2 ? 168 : 100; height: 60; enabled: there; opacity: there ? 1 : 0.45
                onHit: plane.command(49, index + 1)
            }
        }
    }
    Rectangle {
        id: card
        x: 16; y: 90; width: parent.width - 32; height: 272; radius: 28; clip: true
        gradient: Gradient { GradientStop { position: 0; color: Qt.darker(tile.tint, 1.5) } GradientStop { position: 1; color: plane.card } }
        StationArt { id: tile; objectName: "radioArt"; x: 26; y: 26; width: 220; name: plane.radioName; wanted: me.visible }
        Column {
            anchors { left: tile.right; leftMargin: 28; right: parent.right; rightMargin: 24; verticalCenter: parent.verticalCenter }
            spacing: 8
            Text { objectName: "radioName"; width: parent.width; text: plane.radioName; textFormat: Text.PlainText; elide: Text.ElideRight; color: "white"; font.pixelSize: 46; font.bold: true }
            Text { objectName: "radioText"; visible: text !== ""; width: parent.width; text: plane.radioText; textFormat: Text.PlainText; wrapMode: Text.Wrap; maximumLineCount: 3; elide: Text.ElideRight; color: plane.ink; font.pixelSize: 30 }
            Text { objectName: "radioLine"; width: parent.width; text: plane.radioState === 3 ? plane.tr("The radio did not follow") : plane.radioLine; textFormat: Text.PlainText; elide: Text.ElideRight; color: plane.radioState === 3 ? plane.wrong : plane.soft; font.pixelSize: 24 }
        }
    }
    Row {
        anchors.horizontalCenter: parent.horizontalCenter; y: 380; spacing: 32
        Repeater {
            model: ["previous", "next"]
            Rectangle {
                objectName: "radio_" + modelData; width: 200; height: 76; radius: 38; color: plane.chosen
                Rectangle { anchors.fill: parent; radius: parent.radius; color: plane.overChosen; opacity: way.pressed ? 0.18 : 0; Behavior on opacity { NumberAnimation { duration: 140 } } }
                Image { anchors.centerIn: parent; width: 48; height: 48; smooth: true; source: "icons/" + modelData + ".png" }
                MouseArea { id: way; anchors.fill: parent; onClicked: plane.command(46, index ? 1 : -1) }
            }
        }
    }
    Press { objectName: "radioLogos"; label: "Logos"; strong: plane.logosWanted === 1; anchors.right: parent.right; anchors.rightMargin: 16; y: 388; width: 130; height: 60; onHit: about.visible = true }
    GridView {
        id: list
        objectName: "radioList"; x: 16; y: 476; width: parent.width - 32 + 12; height: parent.height - y; clip: true; boundsBehavior: Flickable.StopAtBounds; cacheBuffer: 400
        cellWidth: Math.floor(width / 2); cellHeight: 100
        model: me.rows
        delegate: Item {
            width: list.cellWidth; height: list.cellHeight
            property var part: modelData.split("\t")
            property bool on: parseInt(part[0]) === plane.radioNow
            Rectangle {
                width: parent.width - 12; height: parent.height - 12; radius: 22; color: on ? plane.chosen : plane.raised
                Rectangle { anchors.fill: parent; radius: parent.radius; color: plane.overTonal; opacity: pick.pressed ? 0.18 : 0; Behavior on opacity { NumberAnimation { duration: 140 } } }
                StationArt { id: art; visible: plane.logosWanted === 1; x: 14; width: 60; anchors.verticalCenter: parent.verticalCenter; name: part[1]; wanted: me.visible }
                Column {
                    x: art.visible ? 88 : 22; width: parent.width - x - 22; anchors.verticalCenter: parent.verticalCenter
                    Text { width: parent.width; text: part[1]; textFormat: Text.PlainText; elide: Text.ElideRight; color: on ? plane.overChosen : plane.ink; font.pixelSize: 28 }
                    Text { width: parent.width; text: part[2]; textFormat: Text.PlainText; elide: Text.ElideRight; color: on ? plane.overChosen : plane.soft; font.pixelSize: 20 }
                }
                MouseArea { id: pick; anchors.fill: parent; onClicked: plane.command(50, parseInt(part[0])) }
            }
        }
    }
    Rectangle {                                    // what the logos are and what goes out for them, with the switch
        id: about
        objectName: "radioAbout"; visible: false; anchors.fill: parent; color: plane.back
        MouseArea { anchors.fill: parent }
        Press { objectName: "logosBack"; x: 16; y: 14; label: "Back"; width: 144; height: 60; onHit: about.visible = false }
        Column {
            x: 40; y: 120; width: parent.width - 80; spacing: 28
            Text { text: plane.tr("Station logos"); textFormat: Text.PlainText; color: plane.ink; font.pixelSize: 38; font.bold: true }
            Text { width: parent.width; wrapMode: Text.WordWrap; color: plane.soft; font.pixelSize: 26; textFormat: Text.PlainText
                   text: plane.tr("The car fetches the logos once from the stations' own servers on the internet and keeps them. To find those servers it asks Google's public address book (dns.google) for the FM stations that it receives, by code and frequency. Google can tell from that roughly where the car is. A station without a logo keeps its letter.") }
            Text { objectName: "radioAboutState"; visible: text !== ""; width: parent.width; wrapMode: Text.WordWrap; color: plane.ink; font.pixelSize: 26; textFormat: Text.PlainText
                   text: !plane.logosWanted ? "" : plane.logosState === 1 ? plane.tr("The logos are being fetched") : plane.logosState === 2 ? plane.tr("Not all logos are here yet. It is tried again.") : plane.logosHere.length > 1 ? plane.tr("The logos are here") : plane.logosState === 3 ? plane.tr("No logos were found") : "" }
            Row {
                spacing: 20
                Press { objectName: "logosOn"; width: 200; label: "Logos"; strong: plane.logosWanted === 1; onHit: plane.command(52, 1) }
                Press { objectName: "logosOff"; width: 200; label: "Letters"; strong: plane.logosWanted === 0; onHit: plane.command(52, 0) }
            }
        }
    }
}
