import QtQuick 2.0

// Only the switch changes the value. Leave a gap between the two touch areas.
Card {
    id: me
    property string name: ""
    property string hint: ""
    property int now: 0
    signal picked(int value)
    height: 108
    Rectangle { anchors.fill: parent; radius: parent.radius; color: plane.overTonal; opacity: area.pressed ? 0.08 : 0; Behavior on opacity { NumberAnimation { duration: 140 } } }
    Column {
        anchors { left: parent.left; leftMargin: 54; right: knob.left; rightMargin: 16; verticalCenter: parent.verticalCenter }
        spacing: 2
        Text { width: parent.width; elide: Text.ElideRight; text: plane.tr(me.name); color: plane.ink; font.pixelSize: 27 }
        Text { objectName: me.objectName + "Hint"; visible: text !== ""; width: parent.width; elide: Text.ElideRight; text: plane.tr(me.hint); color: plane.soft; font.pixelSize: 21 }
    }
    Rectangle {
        id: knob
        anchors { right: parent.right; rightMargin: 24; verticalCenter: parent.verticalCenter }
        width: 88; height: 50; radius: 25; color: me.now ? plane.primary : plane.raised; border.color: plane.soft; border.width: me.now ? 0 : 2
        Rectangle {
            x: me.now ? parent.width - width - 6 : 10; anchors.verticalCenter: parent.verticalCenter
            width: me.now ? 38 : 28; height: width; radius: width / 2; color: me.now ? plane.overPrimary : plane.soft
            Behavior on x { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
        }
    }
    MouseArea {
        id: area
        x: knob.x - 10; width: parent.width - x; height: parent.height
        onClicked: me.picked(me.now ? 0 : 1)
    }
    InfoButton { width: area.x - 12; topic: me.name }
}
