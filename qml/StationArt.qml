import QtQuick 2.0

// a station's logo, or its first letter: that is there at once, and stays if there is no logo or it cannot be read. The pictures are read beside the drawing, which never waits for them
Item {
    id: me
    property string name: ""
    property bool wanted: true                 // false: nothing is held in memory
    property string file: wanted ? plane.logoFor(name) : ""
    property alias letter: first.text
    property var tints: ["#8c1d2f", "#1f5f8b", "#2f6b3a", "#7a4a12", "#5b3390", "#0f6466", "#8a2f6b", "#4a5568"]
    property color tint: tints[sum(name) % tints.length]
    function sum(s) { var n = 0; for (var i = 0; i < s.length; i++) n = (n * 31 + s.charCodeAt(i)) % 65521; return n; }
    height: width
    Rectangle {
        anchors.fill: parent; visible: art.status !== Image.Ready; radius: me.width * 0.12; color: me.tint
        Text { id: first; anchors.centerIn: parent; text: me.name.charAt(0).toUpperCase(); textFormat: Text.PlainText; color: "white"; font.pixelSize: me.width * 0.63; font.bold: true }
    }
    Image { id: art; anchors.fill: parent; asynchronous: true; smooth: true; source: me.file }
}
