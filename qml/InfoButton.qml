import QtQuick 2.0

// The entire label opens help. Each row ends this area before its control.
MouseArea {
    id: info
    property string topic: ""
    objectName: "info-" + topic
    visible: plane.helpText(topic) !== ""
    height: parent.height
    z: 1
    onClicked: plane.helpTopic = topic
    Rectangle {
        x: 8; anchors.verticalCenter: parent.verticalCenter
        width: 38; height: 38; radius: 19
        border.width: 2; border.color: plane.primary
        color: info.pressed ? plane.primary : "transparent"
        Text { anchors.centerIn: parent; text: "i"; font.pixelSize: 25; font.bold: true; color: info.pressed ? plane.overPrimary : plane.primary }
    }
}
