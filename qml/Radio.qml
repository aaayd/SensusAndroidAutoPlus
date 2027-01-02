import QtQuick 2.0

// the car's radio, large: what plays, two buttons, and the stations to choose from. The phone's picture waits behind it
Rectangle {
    id: me
    color: plane.back
    property var rows: plane.radioRows === "" ? [] : plane.radioRows.split("\n")
    property var tints: ["#8c1d2f", "#1f5f8b", "#2f6b3a", "#7a4a12", "#5b3390", "#0f6466", "#8a2f6b", "#4a5568"]
    property color tint: tints[sum(plane.radioName) % tints.length]
    function sum(s) { var n = 0; for (var i = 0; i < s.length; i++) n = (n * 31 + s.charCodeAt(i)) % 65521; return n; }
    function show() { for (var i = 0; i < rows.length; i++) if (parseInt(rows[i]) === plane.radioNow) { list.positionViewAtIndex(i, GridView.Contain); return; } }
    onVisibleChanged: if (visible) show()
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
        gradient: Gradient { GradientStop { position: 0; color: Qt.darker(me.tint, 1.5) } GradientStop { position: 1; color: plane.card } }
        Rectangle {
            id: tile
            x: 26; y: 26; width: 220; height: 220; radius: 26; color: me.tint
            Text { objectName: "radioLetter"; anchors.centerIn: parent; text: plane.radioName.charAt(0).toUpperCase(); textFormat: Text.PlainText; color: "white"; font.pixelSize: 140; font.bold: true }
        }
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
                objectName: "radio_" + modelData; width: 220; height: 76; radius: 38; color: plane.chosen
                Rectangle { anchors.fill: parent; radius: parent.radius; color: plane.overChosen; opacity: way.pressed ? 0.18 : 0; Behavior on opacity { NumberAnimation { duration: 140 } } }
                Image { anchors.centerIn: parent; width: 48; height: 48; smooth: true; source: "icons/" + modelData + ".png" }
                MouseArea { id: way; anchors.fill: parent; onClicked: plane.command(46, index ? 1 : -1) }
            }
        }
    }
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
                Column {
                    x: 22; width: parent.width - 44; anchors.verticalCenter: parent.verticalCenter
                    Text { width: parent.width; text: part[1]; textFormat: Text.PlainText; elide: Text.ElideRight; color: on ? plane.overChosen : plane.ink; font.pixelSize: 28 }
                    Text { width: parent.width; text: part[2]; textFormat: Text.PlainText; elide: Text.ElideRight; color: on ? plane.overChosen : plane.soft; font.pixelSize: 20 }
                }
                MouseArea { id: pick; anchors.fill: parent; onClicked: plane.command(50, parseInt(part[0])) }
            }
        }
    }
}
