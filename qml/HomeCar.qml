import QtQuick 2.0

// the small view with the clock and the car, until the phone's picture comes: the date, the time, the user's own picture of the car (car.png, brought on a stick,
// src/log.c) or the drawn one, and below them how far the connection is
Item {
    id: me
    property date now: new Date()
    property bool bad: plane.stage === 8
    property bool under: plane.connected > 0 && plane.stage < 6
    property bool told: plane.detail !== "" && plane.detail !== plane.tr("Plug it in with a USB cable and unlock it.") && plane.detail !== plane.tr("Plug it in and unlock it, or put the car on the phone's Wi-Fi hotspot.")      // how to plug a phone in need not be read every time; all else is said
    signal hit()
    Timer { interval: 1000; repeat: true; triggeredOnStart: true; running: me.visible; onTriggered: { var d = new Date(); if (d.getMinutes() !== me.now.getMinutes() || d.getHours() !== me.now.getHours() || d.getDate() !== me.now.getDate()) me.now = d; } }
    function day() {
        var l = plane.tongue.toLowerCase(), f = l === "lt" ? "dddd, MMMM d 'd.'" : l.substring(0, 2) === "zh" ? "M\u6708d\u65e5 dddd" : l === "" || l === "en" ? "dddd, MMMM d" : "dddd, d MMMM";
        var s = me.now.toLocaleDateString(Qt.locale(l === "" ? "en" : l.replace("-", "_")), f);
        return s.charAt(0).toUpperCase() + s.substring(1);
    }
    MouseArea { anchors.fill: parent; onClicked: me.hit() }
    Item {
        id: room
        width: parent.width; height: parent.height - bar.height
        Image {                                    // the drawn one also if the other cannot be read
            objectName: "drawnCar"; visible: plane.carPicture === 0 || own.status === Image.Error
            x: parent.width - width; y: parent.height - height - 10
            source: me.visible && visible ? "icons/car.png" : ""
        }
        Image {
            id: own
            objectName: "ownCar"; visible: status === Image.Ready
            x: 226; y: 40; width: parent.width - x; height: parent.height - y - 12
            source: me.visible && plane.carPicture > 0 ? "../../data/car" + plane.carPicture + ".png" : ""
            sourceSize.width: 940; cache: false; asynchronous: true; smooth: true
            fillMode: Image.PreserveAspectFit; horizontalAlignment: Image.AlignRight; verticalAlignment: Image.AlignBottom
        }
        Text { objectName: "homeDay"; id: date; x: 4; y: 2; width: parent.width - 8; elide: Text.ElideRight; text: me.day(); textFormat: Text.PlainText; color: plane.soft; font.pixelSize: 26 }
        Text { objectName: "homeClock"; x: 2; anchors.top: date.bottom; width: 222; fontSizeMode: Text.HorizontalFit; minimumPixelSize: 50; text: Qt.formatTime(me.now, "hh:mm"); color: plane.ink; font.pixelSize: 84 }
        Knob { objectName: "homeAudio"; visible: plane.carAudio > 0; strong: true; width: 84; height: 84; x: 2; y: 150; sign: plane.carAudio === 1 ? "smartphone" : "radio"; onHit: plane.command(36, plane.carAudio === 1 ? 2 : 1) }      // whose sound plays; a tap brings the other, as on the phone's picture
    }
    Rectangle {
        id: bar
        objectName: "homeBar"
        anchors.bottom: parent.bottom; width: parent.width - 104; height: Math.max(92, words.height + 20); radius: 26; color: plane.raised
        Rectangle { visible: me.under; x: 26; anchors { bottom: parent.bottom; bottomMargin: 4 } height: 4; radius: 2; width: (parent.width - 52) * Math.max(plane.got, 1) / 6; color: plane.primary; Behavior on width { NumberAnimation { duration: 300 } } }
        Column {
            id: words
            x: 26; width: parent.width - 52; anchors.verticalCenter: parent.verticalCenter
            Text { text: plane.carlife ? "CarLife" : "Android Auto"; color: plane.ink; font.pixelSize: 28 }
            Text { objectName: "homeState"; width: parent.width; wrapMode: Text.WordWrap; maximumLineCount: 3; elide: Text.ElideRight; text: me.told ? plane.head + ": " + plane.detail : plane.head; textFormat: Text.PlainText; color: me.bad ? plane.wrong : plane.soft; font.pixelSize: 22 }
        }
        Rectangle { anchors.fill: parent; radius: 26; color: plane.overTonal; opacity: area.pressed ? 0.18 : 0; Behavior on opacity { NumberAnimation { duration: 140 } } }
        MouseArea { id: area; anchors.fill: parent; onClicked: me.hit() }
    }
    Rectangle {
        anchors { right: parent.right; bottom: parent.bottom } width: 92; height: bar.height; radius: 26; color: plane.raised
        Knob { objectName: "homeGear"; anchors.fill: parent; sign: "settings"; onHit: plane.openSettings() }
    }
}
