import QtQuick 2.0

Item {
    visible: plane.helpTopic !== ""
    Rectangle { anchors.fill: parent; color: "black"; opacity: 0.72 }
    MouseArea { anchors.fill: parent; onClicked: plane.helpTopic = "" }
    Rectangle {
        objectName: "helpCard"
        anchors.centerIn: parent
        width: parent.width - 80; height: contents.height + 64
        radius: 32; color: plane.card
        MouseArea { anchors.fill: parent }
        Column {
            id: contents
            x: 32; y: 32; width: parent.width - 64; spacing: 24
            Text { objectName: "helpTitle"; text: plane.tr(plane.helpTopic); width: parent.width; wrapMode: Text.Wrap; color: plane.primary; font.pixelSize: 34 }
            Rectangle { width: parent.width; height: 1; color: plane.line }
            Text { objectName: "helpBody"; text: plane.helpText(plane.helpTopic); textFormat: Text.PlainText; width: parent.width; wrapMode: Text.Wrap; color: plane.ink; font.pixelSize: 26 }
            Press { objectName: "helpClose"; width: parent.width; height: 70; strong: true; label: "OK"; onHit: plane.helpTopic = "" }
        }
    }
}
