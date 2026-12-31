// AAProdigy - the pages around the phone's picture, and the fingers on it, always dark, in Material Design 3 with the colours of SPAppstore. The program draws the
// picture itself, over everything here (src/screen.c), and sets the properties below from what it knows (src/shell.cpp).
import QtQuick 2.0

Item {
    id: plane
    width: 768; height: 1024

    // ---- set by the program ----
    property int safeX: 0
    property int safeY: 0
    property int safeWidth: 0
    property int safeHeight: 0
    property int freeY: 0                          // on the home screen a banner of the unit covers what is above
    property int viewX: 0                          // the phone's picture: the whole place, in the small view all that is free
    property int viewY: 0
    property int viewWidth: 0
    property int viewHeight: 0
    property int knobSize: 76                      // the two buttons on it in the small view; the program leaves holes in the picture for them
    property int knobY: 0
    property int gearX: 0
    property int fullX: 0
    property int layoutState: 0                    // 3: a place on the home screen, 4: full screen
    property int mouseOnly: 0
    property int stage: 0                          // 1 to 6: how far the connection is, 7 ended, 8 failed
    property int got: 0                            // the last step reached, kept when it fails there
    property int connected: 0
    property int projecting: 0
    property int videoBad: 0                       // 1: the decoder does not work, 2: it is left alone until the user wants it, 3: an IHU 3.0's does not start
    property int planeRows: 0                      // an IHU 3.0: the unit itself draws the picture under this window, so many rows from the top of the place
    property int stockApp: 0
    property int identity: 0                       // 1: the certificate is good, 2: it cannot be used, 3: there is none, 0: not looked yet
    property bool lacking: identity > 1
    property int guiding: 0
    property int sign: 0
    property int playing: 0
    property string head: ""
    property string detail: ""
    property string turn: ""
    property string distance: ""
    property string songTitle: ""
    property string songArtist: ""
    property string cover: ""                      // the file of the song's picture
    property string phone: ""
    property string lines: ""
    property string version: ""
    property int resolution: 720
    property int fps: 30
    property int size: 100
    property int dpi: 0                            // a size of the user's own, 0: as "size" says
    property int dpiNormal: 134                    // what size 100 is in dpi
    property int dpiNew: 0
    property int asking: 0                         // a question over the settings, 1: how many dpi, 2: connect the phone anew?, 3: maps on a weak unit?
    function pickSize(v) {
        if (v === 0) { dpiNew = dpi > 0 ? dpi : Math.round(dpiNormal * size / 100); asking = 1; }
        else if (dpi > 0 || v !== size) { command(5, v); askAnew(); }
    }
    function pickDpi() { if (dpiNew !== dpi) { command(15, dpiNew); askAnew(); } else asking = 0; }
    // the driver display: the map, the song, both or none. The song alone is the map's stream too, painted dark (strip.c), so it goes from one to the other at once
    property bool mapThere: display > 0 && map > 0 && !(songAlone && mapSong)
    property bool songThere: display > 0 && map === 3 && mapSong > 0
    property bool songNext: false                  // what the warning on a weak unit is about: the song alone
    function pickMaps(on) {
        if (!on) command(songThere ? 27 : 12, songThere ? 1 : 0);
        else if (songThere) {
            command(27, 0);
            if (mapHeld) command(12, 3);           // tried again
        }
        else { songNext = false; if (oldUnit) asking = 3; else mapsOn(); }
    }
    function pickSong(on) {
        if (on && mapThere && map === 3) { if (songAlone) command(27, 0); command(26, 1); }      // at once, over the map's lower edge; from the next connection on the phone draws its map higher
        else if (on && mapThere) { command(26, 1); command(12, 3); askAnew(); }      // the old still map: the live one takes its place
        else if (on) { songNext = true; if (oldUnit) asking = 3; else mapsOn(); }
        else if (mapThere) command(26, 0);         // at once; the phone keeps the song's place free until the next connection
        else command(12, 0);                       // no more: the song taken away first would show the map for a moment
    }
    function mapsOn() {                            // the phone is told of the map at the start as well
        var s = songNext;
        if (s) { command(26, 1); command(27, 1); }
        else { if (mapSong) command(26, 0); if (songAlone) command(27, 0); }      // the switch showed it off
        command(12, 3); askAnew();
    }
    function askAnew() { asking = connected ? 2 : 0; }      // the phone is told these things once, at the start
    function connectAnew() { asking = 0; hudPage = false; advanced = false; leaf = 0; command(1, 0); if (pages) command(13, 0); }
    function step(n) { dpiNew = Math.max(60, Math.min(400, dpiNew + n)); }
    property int night0: 0                         // the colours of Android Auto itself, not of these pages
    property int mic: 1
    property int wireless: 1
    property int display: 2
    property int fullScreen: 1                     // by itself, when it is opened and when the car starts
    property int oldUnit: 0                        // 1: an IHU 3.0
    property int mapHeld: 0                        // the live map is left alone, as a run ended while it was starting
    property int smallDisplay: 0                   // 1: not the 12.3-inch driver display, which alone shows a map
    property int mapView: -1                       // what the car has the driver display show, 2 is taken for the map, -1: not known
    property int map: 0                            // a small map on the driver display, 1: when no route runs, 2: always, 3: a live one
    property int mapSong: 0                        // 1: the song is below that live map
    property int songAlone: 0                      // 1: and no map, the song alone
    property int songRoom: 0                       // 1: the phone that is connected keeps its map above the song's place
    property int side: 0                           // the settings' two pages. 0: the center screen, 1: the driver display
    property int transparency: 20                  // of the card with the next turn on that live map, in percent
    property int mapWidth: 0                        // the live map's picture in a size of its own, for a driver display theme that shows more; 0: 640x480
    property int mapHeight: 0
    property int turnCard: 1                        // the next turn on the live map: 0 our card, 1 the one the phone draws itself
    property int mapZoom: 100                       // of the live map, in percent: more is nearer
    property int mapTouch: 0                        // 1: a test, the zoom is two buttons that send a pinch to the phone at once
    property int hudGuidance: 0                     // 1: the next turn on the windscreen's head-up display, in a car that has one
    property int hudWay: 0                          // 0: DLL helper (hud.c), 1: FunctionDB Queue (hudq.c), 2: Q-Test (parked test)
    property string hudStatus: ""                   // live status line from Queue HUD (hudq.c)
    property int hudPreload: 1                      // 1: pre-draw 7 common HUD arrows ahead
    property int hudDistMode: 0                     // 0: always, 1: <=1 km, 2: <=500 m, 3: never
    property int hudLanes: 0                        // 1: send TbTPic_LaneInfo on Queue HUD
    property int hudShortText: 1                    // 1: smart 20-codepoint HUD street compaction
    property int dimTbtMode: 1                      // 0: show, 1: HUD only, 2: no DIM text
    property int hudMapMargin: 1                    // 0: off, 1: static bottom inset while Queue HUD is enabled
    property int hudMapBottom: 136                  // 72..224 px inset above bottom bar
    property bool hudPage: false                    // dedicated Head-up display options overlay
    property int carPosition: 0                     // 1: the phone is offered the position from the car's own GPS; not on an IHU 3.0
    property int turnPictures: 1                    // 1: a roundabout is shown with the navigation app's own picture
    property int voiceVolume: 175                   // how loud directions and the assistant are beside the music, in percent of how the phone sends them
    property int voiceSource: 0                     // 1: directions and the assistant on the car's own source for them, with its own volume
    property int oldUnit30: 0                       // an IHU 3.0, which has none of that
    property int fixedPicture: 0                    // 1: the picture is on an IHU 3.0's video plane, always 1280x720 at 30
    property int mapArea: 0                         // how much of the live map the driver display's theme leaves free: 0 as the car's own, 1 larger, 2 all of it
    property int picturesAhead: 4                   // how many pictures the phone sends over a cable before an answer; fewer is quicker to the touch
    property int pages: 0                          // 1: these pages although the phone's picture could be shown, from the small view's gear

    signal fullScreenAsked()
    signal command(int what, int value)            // 1 try again, 2 back to Android Auto, 3 resolution (1280: upright, 720 x 1280), 4 fps, 5 size, 6 colours, 7 microphone, 8 wireless, 9 the decoder all the same, 10 a key, 11 the driver display, 12 its map, 13 the pages instead of the phone's picture, 14 full screen by itself, 15 the size in dpi, 16 how transparent the turn card on the live map is, 26 the song below that map
    signal finger(int kind, int id, int x, int y)  // 0 down, 1 up, 2 moved, 3 that was all of a move; 1/10000 of the picture

    property bool full: layoutState === 4
    property bool small: layoutState === 3
    property bool showing: (full || (small && planeRows === 0)) && projecting === 1 && videoBad === 0 && pages === 0
    property int leaf: 0                           // 0 home, 1 settings, 2 log
    property bool advanced: false                   // the advanced settings, over everything, from a button on the settings
    function openSettings() { leaf = 1; command(13, 1); fullScreenAsked(); }
    function openPhone() { if (pages) command(13, 0); else command(2, 0); }
    function openFull() { if (stage === 6 && projecting === 0 && pages === 0) command(2, 0); fullScreenAsked(); }      // left in the phone's menu: back to it at once
    onStageChanged: { if (stage < 7) got = stage; }
    onConnectedChanged: { if (!connected) { got = 0; if (asking === 2) asking = 0; } }
    onLeafChanged: { asking = 0; sizeKeys.visible = false; }
    onFullChanged: { asking = 0; sizeKeys.visible = false; if (!full) { advanced = false; hudPage = false; } }      // the advanced settings do not stay open over the small view
    onShowingChanged: { sizeKeys.visible = false; if (showing) { leaf = 0; side = 0; advanced = false; hudPage = false; } }

    // ---- the colours, by the role they play: Material Design 3, dark, as SPAppstore ----
    property color back: "#131314"
    property color card: "#1e1f20"
    property color raised: "#2b2c2e"               // what can be pressed, and is not the main thing
    property color line: "#444746"
    property color ink: "#e3e3e3"
    property color soft: "#c4c7c5"
    property color primary: "#a8c7fa"              // the main thing to do
    property color overPrimary: "#062e6f"
    property color tonal: "#364050"
    property color overTonal: "#d7e3f8"
    property color chosen: "#004a77"               // the one that is used, and signs
    property color overChosen: "#c2e7ff"
    property color wrong: "#f2b8b5"

    Rectangle {                                    // everything outside of the app's place stays see-through
        x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight
        color: plane.showing && plane.full ? (plane.planeRows > 0 ? "transparent" : "black") : plane.back
    }

    // ---- above the small view ----
    Banner { objectName: "banner"; visible: plane.small && height >= 110; x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.freeY - plane.safeY }

    // ---- the phone's picture: only the fingers on it ----
    Item {
        id: glass
        visible: plane.showing
        x: plane.viewX; y: plane.viewY; width: plane.viewWidth; height: plane.planeRows > 0 ? plane.planeRows : plane.viewHeight
        Rectangle { anchors.fill: parent; color: "black"; visible: plane.planeRows === 0 }
        function tell(kind, id, x, y) {
            plane.finger(kind, id, Math.round(x * 10000 / Math.max(1, width)), Math.round(y * 10000 / Math.max(1, height)));
        }
        MultiPointTouchArea {
            anchors.fill: parent
            enabled: plane.showing && plane.mouseOnly === 0
            minimumTouchPoints: 1; maximumTouchPoints: 5
            onPressed: { for (var i = 0; i < touchPoints.length; i++) glass.tell(0, touchPoints[i].pointId, touchPoints[i].x, touchPoints[i].y); }
            onUpdated: {
                for (var i = 0; i < touchPoints.length; i++) glass.tell(2, touchPoints[i].pointId, touchPoints[i].x, touchPoints[i].y);
                glass.tell(3, 0, 0, 0);
            }
            onReleased: { for (var i = 0; i < touchPoints.length; i++) glass.tell(1, touchPoints[i].pointId, touchPoints[i].x, touchPoints[i].y); }
            onCanceled: { for (var i = 0; i < touchPoints.length; i++) glass.tell(1, touchPoints[i].pointId, touchPoints[i].x, touchPoints[i].y); }
        }
        MouseArea {
            anchors.fill: parent
            enabled: plane.showing && plane.mouseOnly === 1
            visible: enabled
            onPressed: glass.tell(0, 0, mouse.x, mouse.y)
            onPositionChanged: { glass.tell(2, 0, mouse.x, mouse.y); glass.tell(3, 0, 0, 0); }
            onReleased: glass.tell(1, 0, mouse.x, mouse.y)
            onCanceled: glass.tell(1, 0, 0, 0)
        }
    }

    // ---- the small view with the phone's picture in it: two buttons on it, at the top right ----
    Item {
        visible: plane.showing && plane.small
        Knob { objectName: "smallGear"; strong: true; width: plane.knobSize; height: width; sign: "settings"; x: plane.gearX; y: plane.knobY; onHit: plane.openSettings() }
        Knob { objectName: "smallFull"; strong: true; width: plane.knobSize; height: width; sign: "full"; x: plane.fullX; y: plane.knobY; onHit: plane.openFull() }
    }

    // ---- the small view without it ----
    Item {
        id: tile
        visible: plane.small && !plane.showing
        x: plane.safeX + 28; y: plane.freeY + 16; width: plane.safeWidth - 56; height: plane.safeY + plane.safeHeight - plane.freeY - 32
        property bool live: plane.stage === 6
        property bool song: live && plane.songTitle !== ""
        MouseArea { anchors.fill: parent; onClicked: plane.openFull() }
        Turn { visible: tile.live && plane.guiding === 1; width: parent.width - 108; height: tile.song ? parent.height - 130 : parent.height; large: 60 }
        Column {
            visible: !(tile.live && plane.guiding === 1)
            width: parent.width - 108; spacing: 10
            y: ((tile.song ? parent.height - 130 : parent.height) - height) / 2
            Text { width: parent.width; elide: Text.ElideRight; font.pixelSize: 40; color: plane.ink; textFormat: Text.PlainText
                   text: tile.live ? "Android Auto" : plane.lacking ? "One thing is missing" : plane.head }
            Text { width: parent.width; visible: text !== ""; wrapMode: Text.WordWrap; maximumLineCount: 4; elide: Text.ElideRight; font.pixelSize: 26; color: plane.soft; textFormat: Text.PlainText
                   text: tile.live ? "Tap to open it" + (plane.phone !== "" ? ". " + plane.phone : "") : plane.lacking ? "Tap to see what" : plane.detail }
        }
        Song { visible: tile.song; anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
               height: 110 }
        Knob { objectName: "gear"; strong: true; width: 92; height: 92; sign: "settings"; anchors { right: parent.right; top: parent.top } onHit: plane.openSettings() }
    }

    // ---- in full screen, as long as there is no picture ----
    Item {
        id: page
        property int touched: -1                   // of the bar below
        visible: plane.full && !plane.showing
        x: plane.safeX + 24; y: plane.safeY + 20; width: plane.safeWidth - 48; height: plane.safeHeight - 20 - 116

        // -- home --
        Item {
            anchors.fill: parent
            visible: plane.leaf === 0
            Card {
                id: status
                width: parent.width; height: plane.lacking ? parent.height : 416
                Rectangle {
                    id: badge
                    x: 28; y: 28; width: 112; height: 112; radius: 28; color: plane.chosen
                    Image { anchors.centerIn: parent; width: 88; height: 88; source: "icons/android-on.png" }
                }
                Column {
                    anchors { left: badge.right; leftMargin: 24; right: parent.right; rightMargin: 24; verticalCenter: badge.verticalCenter }
                    Text { text: plane.phone !== "" && plane.connected ? plane.phone : "Android Auto"; textFormat: Text.PlainText; width: parent.width; elide: Text.ElideRight; color: plane.soft; font.pixelSize: 24 }
                    Text {
                        width: parent.width; wrapMode: Text.WordWrap; maximumLineCount: 2; elide: Text.ElideRight; textFormat: Text.PlainText
                        text: plane.identity === 3 ? "No certificate could be loaded" : plane.identity === 2 ? "Your certificate cannot be used"
                            : plane.videoBad ? "Connected, but there is no picture" : plane.stage === 6 && plane.projecting === 0 ? "Android Auto is connected" : plane.head
                        color: plane.stage === 8 || plane.lacking || plane.videoBad ? plane.wrong : plane.ink; font.pixelSize: 36
                    }
                }
                Text {
                    x: 28; y: 160; width: parent.width - 56; height: 104; visible: !plane.lacking
                    wrapMode: Text.WordWrap; maximumLineCount: 3; elide: Text.ElideRight; textFormat: Text.PlainText
                    text: plane.videoBad === 2 ? "The last run ended while the car's video decoder was starting, so it is left alone. Try it only when parked."
                        : plane.videoBad === 3 ? "The car's video decoder does not start. Unplug the phone, wait ten seconds and plug it in again."
                        : plane.videoBad ? "The car's video decoder could not be used. The log says at which step." : plane.detail
                    color: plane.soft; font.pixelSize: 25
                }
                Row {                              // how far the connection is
                    x: 28; y: 268; spacing: 8; visible: !plane.lacking
                    Repeater {
                        model: ["Link", "Hello", "Secure", "Consent", "Setup", "Open", "Run"]
                        Item {
                            width: (status.width - 56 - 48) / 7; height: 32
                            property int reached: plane.stage === 6 ? 7 : Math.max(plane.got, plane.connected)
                            Rectangle {
                                id: bar
                                width: parent.width; height: 6; radius: 3
                                property bool here: index === parent.reached && plane.connected > 0 && plane.stage < 7
                                color: index < parent.reached || (index === 0 && plane.connected) || here ? plane.primary : plane.line
                                SequentialAnimation on opacity {
                                    running: bar.here && page.visible; loops: Animation.Infinite
                                    onRunningChanged: { if (!running) bar.opacity = 1; }
                                    NumberAnimation { from: 1; to: 0.3; duration: 700 }
                                    NumberAnimation { from: 0.3; to: 1; duration: 700 }
                                }
                            }
                            Text { y: 10; text: modelData; color: plane.soft; font.pixelSize: 20 }
                        }
                    }
                }
                Row {
                    x: 28; y: 322; spacing: 16; visible: !plane.lacking
                    Press { visible: plane.videoBad === 2; width: 300; strong: true; label: "Try anyway"; onHit: plane.command(9, 0) }
                    Press { visible: plane.stage === 6 && (plane.projecting === 0 || plane.pages === 1) && plane.videoBad === 0; width: 360; strong: true; label: "Back to Android Auto"; onHit: plane.openPhone() }
                    Press { width: 240; strong: plane.stage > 6; label: "Try again"; onHit: plane.command(1, 0) }
                }
                Column {                           // the one thing the user has to bring
                    visible: plane.lacking
                    x: 28; y: 176; width: parent.width - 56; spacing: 18
                    Text { width: parent.width; wrapMode: Text.WordWrap; color: plane.ink; font.pixelSize: 26
                           text: plane.identity === 2 ? "The two certificate files you put on the USB stick do not belong together, or are damaged. The log says more."
                                                      : "The built-in certificate could not be loaded. The app file may be damaged; reinstalling it should help. The log says more." }
                    Text { width: parent.width; wrapMode: Text.WordWrap; color: plane.soft; font.pixelSize: 26; lineHeight: 1.25; textFormat: Text.PlainText
                           text: plane.identity === 2 ? "Take those two files off the stick to fall back to the built-in certificate, or replace them with a matching headunit.crt and headunit.key."
                                                      : "Android Auto+ ships with a certificate, so normally you need bring nothing. To use your own instead, put a matching headunit.crt and headunit.key in a folder named AAProdigy on a USB stick." }
                }
            }
            Card {
                id: way
                visible: !plane.lacking && plane.stage === 6 && plane.guiding === 1
                anchors { top: status.bottom; topMargin: 16 }
                width: parent.width; height: 150
                Turn { x: 24; width: parent.width - 48; height: parent.height }
            }
            Card {
                visible: !plane.lacking && plane.stage === 6 && plane.songTitle !== ""
                anchors { bottom: parent.bottom }
                width: parent.width; height: 124
                Song { x: 24; width: parent.width - 40; height: parent.height }
            }
            Card {                                 // nothing connected: the two ways
                visible: !plane.lacking && !plane.connected
                anchors { top: status.bottom; topMargin: 16; bottom: parent.bottom }
                width: parent.width; clip: true
                Text { x: 28; y: 20; width: parent.width - 56; wrapMode: Text.WordWrap; color: plane.soft; font.pixelSize: 24; lineHeight: 1.15; textFormat: Text.PlainText
                       text: "By cable: plug the phone in and unlock it." + " It does not matter if it is plugged in already. While this app is open, the car's own Android Auto leaves the phone alone."
                           + (plane.wireless ? "\n\nBy Wi-Fi: join the car to the phone's hotspot. In Android Auto's settings on the phone, tap Version ten times for the developer mode, then menu: Start head unit server." : "") }
            }
        }

        // -- settings --
        Column {
            objectName: "settings"; visible: plane.leaf === 1
            property bool mapped: plane.mapThere && plane.map === 3 && !plane.smallDisplay      // the live map, and what belongs to it
            property int more: plane.mic ? 0 : 1
            property int lineHeight: 88
            property int cardHeight: [112, 100][more]
            id: rows
            width: parent.width; spacing: 12
            Item {
                width: parent.width; height: 60
                Text { anchors.verticalCenter: parent.verticalCenter; text: "Settings"; color: plane.ink; font.pixelSize: 38 }
                Press { visible: plane.stage === 6 && plane.videoBad === 0; anchors.right: parent.right; width: 330; height: 60; strong: true; label: "Open Android Auto"; onHit: plane.openPhone() }
                Press { objectName: "advancedOpen"; anchors.right: parent.right; anchors.rightMargin: plane.stage === 6 && plane.videoBad === 0 ? 342 : 0; width: 160; height: 60; label: "Advanced"; onHit: plane.advanced = true }
            }
            Rectangle {                            // which display the settings below are for
                width: parent.width; height: 68; radius: 34; color: plane.card
                Repeater {
                    model: ["Center screen", "Driver display"]
                    Rectangle {
                        x: 4 + index * (parent.width - 8) / 2; y: 4; width: (parent.width - 8) / 2; height: 60; radius: 30; color: plane.side === index ? plane.chosen : "transparent"
                        Text { anchors.centerIn: parent; text: modelData; color: plane.side === index ? plane.overChosen : plane.soft; font.pixelSize: 27 }
                        MouseArea { anchors.fill: parent; onClicked: plane.side = index }
                    }
                }
            }
            Column {
                objectName: "centerRows"; visible: plane.side === 0
                width: parent.width; spacing: 12
                Card {                                 // how Android Auto looks
                    width: parent.width; height: looks.height + 8
                    Column {
                        id: looks
                        y: 4; width: parent.width
                        Choice { width: parent.width; height: rows.lineHeight; name: "Theme"; values: [0, 1, 2]; texts: ["Auto", "Light", "Dark"]; now: plane.night0; onPicked: plane.command(6, value) }
                        Choice { width: parent.width; height: rows.lineHeight; name: "Size"; values: [80, 100, 125, 0]; texts: ["Small", "Normal", "Large", plane.dpi > 0 ? plane.dpi + " dpi" : "DPI"]; now: plane.dpi > 0 ? 0 : plane.size; onPicked: plane.pickSize(value) }
                        Choice { visible: plane.fixedPicture === 0; width: parent.width; height: rows.lineHeight; name: "Resolution"; values: plane.oldUnit ? [480, 720, 1080] : [480, 720, 1080, 1280]; texts: ["480p", "720p", "1080p", "Portrait"]; now: plane.resolution; onPicked: { if (value !== now) { plane.command(3, value); plane.askAnew(); } } }
                        Choice { visible: plane.fixedPicture === 0; width: parent.width; height: rows.lineHeight; name: "FPS"; values: [30, 60]; texts: ["30", "60"]; now: plane.fps; onPicked: { if (value !== now) { plane.command(4, value); plane.askAnew(); } } }
                    }
                }
                Row {
                    width: parent.width; spacing: parent.spacing
                    Flip { objectName: "wifi"; visible: !plane.wireless; width: (parent.width - parent.spacing) / 2; height: rows.cardHeight; name: "Wi-Fi"; hint: "Cable only"; now: plane.wireless; onPicked: plane.command(8, value) }      // as the microphone below
                    Flip { objectName: "fullScreen"; width: plane.wireless ? parent.width : (parent.width - parent.spacing) / 2; height: rows.cardHeight; name: "Full screen"; hint: "At start"; now: plane.fullScreen; onPicked: plane.command(14, value) }
                }
                Flip { objectName: "microphone"; visible: !plane.mic; width: parent.width; height: rows.cardHeight; name: "Microphone"; now: plane.mic; onPicked: plane.command(7, value) }      // only for who had it off: else there is no way back
            }
            Column {
                objectName: "driverRows"; visible: plane.side === 1
                width: parent.width; spacing: 12
                Flip { objectName: "maps"; width: parent.width; height: 96; name: "Map"; now: plane.mapThere ? 1 : 0; onPicked: plane.pickMaps(value)
                       hint: plane.smallDisplay ? "Only the turns: a map needs the 12.3-inch display" : now && plane.mapHeld ? "Stopped after a restart. Turn off and on to retry."
                       : now && plane.mapView >= 0 && plane.mapView !== 2 ? "No map there? Set its application to Map in the car" : "Set the driver display application to Map" }
                Flip { objectName: "song"; visible: !plane.smallDisplay; width: parent.width; height: 96; name: "Music"; hint: rows.mapped ? "The song, below the map" : now && plane.mapHeld ? "Stopped after a restart. Turn off and on to retry." : "The song with its cover"; now: plane.songThere ? 1 : 0; onPicked: plane.pickSong(value) }
                Slide { objectName: "mapZoom"; visible: rows.mapped && plane.mapTouch === 0; width: parent.width; height: 80; name: "Map zoom"; hint: "Lower: more road"; now: plane.mapZoom; lo: 60; hi: 170; by: 5; onPicked: { plane.command(30, value); plane.askAnew(); } }
                Card {
                    objectName: "mapPinch"; visible: rows.mapped && plane.mapTouch === 1; width: parent.width; height: 80
                    Text { x: 24; height: parent.height; verticalAlignment: Text.AlignVCenter; text: "Map zoom (test)"; color: plane.ink; font.pixelSize: 27 }
                    Row {
                        anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter } spacing: 12
                        Press { width: 130; height: 60; label: "\u2212"; onHit: plane.command(31, 0) }
                        Press { width: 130; height: 60; label: "+"; onHit: plane.command(31, 1) }
                    }
                }
                Slide { objectName: "transparency"; visible: rows.mapped && plane.turnCard === 0; width: parent.width; height: 80; name: "Transparency"; hint: "Turn card on the map"; now: plane.transparency; onPicked: plane.command(16, value) }
                Card {
                    objectName: "turnCard"; visible: rows.mapped; width: parent.width; height: 80
                    Choice { width: parent.width; height: 80; name: "Turn by turn"; values: [0, 1, 2]; texts: ["Ours", "App's", "None"]; now: plane.turnCard; onPicked: plane.command(25, value) }
                }
                Flip {
                    objectName: "hudGuidance"; width: parent.width; height: 84; name: "Head-up display"
                    hint: plane.hudGuidance && plane.hudWay > 0 && plane.hudStatus !== "" ? plane.hudStatus : "The next turn, in a car that has one"
                    now: plane.hudGuidance; onPicked: plane.command(29, value)
                    Press { objectName: "hudOptions"; visible: plane.hudGuidance === 1; anchors { right: parent.right; rightMargin: 128; verticalCenter: parent.verticalCenter } width: 148; height: 56; label: "Options"; onHit: plane.hudPage = true }
                }
            }
        }

        // -- the last lines of the log --
        Item {
            visible: plane.leaf === 2
            anchors.fill: parent
            Text { id: logs; text: "Log"; color: plane.ink; font.pixelSize: 38 }
            Text { anchors { right: parent.right; baseline: logs.baseline }
                   text: "Android Auto+ " + plane.version; color: plane.soft; font.pixelSize: 22 }
            Card {
                anchors { top: logs.bottom; topMargin: 12; bottom: parent.bottom }
                width: parent.width; clip: true
                Text { anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 16 }
                       text: plane.lines; textFormat: Text.PlainText; color: plane.soft; font.pixelSize: 18; wrapMode: Text.WrapAnywhere }
            }
        }
    }

    // ---- the bar at the bottom ----
    Rectangle {
        visible: page.visible
        x: plane.safeX; y: plane.safeY + plane.safeHeight - 100; width: plane.safeWidth; height: 100
        color: plane.card
        Row {
            anchors.fill: parent
            Repeater {
                model: ["home", "settings", "log"]
                Item {
                    width: plane.safeWidth / 3; height: 100
                    Rectangle { x: (parent.width - width) / 2; y: 9; width: 116; height: 52; radius: 26; color: plane.leaf === index ? plane.chosen : page.touched === index ? plane.raised : "transparent" }
                    Image { x: (parent.width - width) / 2; y: 15; width: 40; height: 40; smooth: true; source: "icons/" + modelData + ".png" }
                    Text { y: 65; width: parent.width; horizontalAlignment: Text.AlignHCenter; text: ["Home", "Settings", "Log"][index]; font.pixelSize: 20; font.bold: plane.leaf === index; color: plane.leaf === index ? plane.ink : plane.soft }
                    MouseArea { anchors.fill: parent; onPressed: page.touched = index; onReleased: page.touched = -1; onCanceled: page.touched = -1; onClicked: { plane.leaf = index; if (index === 0 && plane.stage !== 6 && plane.pages) plane.command(13, 0); } }
                }
            }
        }
    }

    // ---- a question over all of it ----
    Item {
        z: 10
        visible: page.visible && plane.asking > 0
        x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight
        Rectangle { anchors.fill: parent; color: "black"; opacity: 0.6 }
        MouseArea { objectName: "beside"; anchors.fill: parent; onClicked: plane.asking = 0 }
        Rectangle {
            anchors.centerIn: parent
            width: 660; height: words.height + 56; radius: 28; color: plane.raised
            MouseArea { anchors.fill: parent }     // ask: a finger between the buttons does not close it
            Column {
                id: words
                x: 28; y: 28; width: parent.width - 56; spacing: 24
                Text { width: parent.width; color: plane.ink; font.pixelSize: 34; text: plane.asking === 1 ? "Size in dpi" : plane.asking === 3 ? "This head unit lacks power" : "Reconnect the phone?" }
                Text { width: parent.width; wrapMode: Text.WordWrap; color: plane.soft; font.pixelSize: 25
                       text: plane.asking === 1 ? "Higher is larger. Normal is " + plane.dpiNormal + "."
                           : plane.asking === 3 ? "Don't expect good performance with maps on the driver display."
                           : "The change shows after that. Music stops for a few seconds." }
                Row {
                    visible: plane.asking === 1; spacing: 12
                    Press { width: 104; label: "-10"; onHit: plane.step(-10) }
                    Press { width: 104; label: "-1"; onHit: plane.step(-1) }
                    Text { width: 140; height: 76; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; text: plane.dpiNew; color: plane.ink; font.pixelSize: 46 }
                    Press { width: 104; label: "+1"; onHit: plane.step(1) }
                    Press { width: 104; label: "+10"; onHit: plane.step(10) }
                }
                Row {
                    spacing: 16
                    Press { width: 294; label: plane.asking === 2 ? "Later" : "Cancel"; onHit: plane.asking = 0 }
                    Press { width: 294; strong: true; label: plane.asking === 1 ? "Use this size" : plane.asking === 3 ? "Turn on anyway" : "Reconnect"
                            onHit: { if (plane.asking === 1) plane.pickDpi(); else if (plane.asking === 3) plane.mapsOn(); else plane.connectAnew(); } }
                }
            }
        }
    }

    // ---- the advanced settings, over all of it (reached from a button on the settings) ----
    Item {
        objectName: "advancedPage"
        visible: page.visible && plane.advanced
        x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight
        Rectangle { anchors.fill: parent; color: plane.back }
        MouseArea { anchors.fill: parent }     // nothing leaks through to the page behind
        Column {
            objectName: "advancedRows"
            x: 24; y: 20; width: parent.width - 48; spacing: 14
            Item {
                width: parent.width; height: 60
                Press { width: 120; height: 60; label: "Back"; onHit: plane.advanced = false }
                Text { anchors { left: parent.left; leftMargin: 140; verticalCenter: parent.verticalCenter } text: "Advanced"; color: plane.ink; font.pixelSize: 38 }
            }
            Step { objectName: "picturesAhead"; width: parent.width; height: 100; name: "Frames ahead (cable)"; hint: "Fewer: quicker to the touch. More: smoother."; now: plane.picturesAhead; lo: 1; hi: 12; onPicked: plane.command(17, value) }
            Slide { objectName: "voiceVolume"; width: parent.width; height: 100; name: "Voice volume"; hint: "Directions, assistant"; now: plane.voiceVolume; lo: 50; hi: 300; by: 5; onPicked: plane.command(23, value) }
            Card {
                objectName: "voiceSource"; visible: plane.oldUnit30 === 0
                width: parent.width; height: 88
                Choice { width: parent.width; height: 88; name: "Voice channel"; values: [0, 1]; texts: ["With music", "Car's own"]; now: plane.voiceSource; onPicked: plane.command(22, value) }
            }
            Card {
                objectName: "carPosition"; visible: plane.oldUnit30 === 0
                width: parent.width; height: 88
                Choice { width: parent.width; height: 88; name: "Position"; values: [0, 1]; texts: ["Phone", "Car"]; now: plane.carPosition; onPicked: { if (value !== now) { plane.command(28, value); plane.askAnew(); } } }
            }
            Text { text: "Driver display"; color: plane.soft; font.pixelSize: 27 }
            Card {
                objectName: "turnPictures"; width: parent.width; height: 88
                Choice { width: parent.width; height: 88; name: "Roundabouts"; values: [0, 1]; texts: ["Drawn here", "App's picture"]; now: plane.turnPictures; onPicked: plane.command(24, value) }
            }
            Card {                                 // the live map: as the car has it, all of what the unit sends, or a picture of one's own size
                objectName: "liveMap"; visible: rows.mapped
                width: parent.width; height: plane.mapArea === 3 ? 88 + 80 : 88
                Choice { width: parent.width; height: 88; name: "Live map"; values: [0, 2, 3]; texts: ["Standard", "Full", "Custom"]; now: plane.mapArea === 1 ? 0 : plane.mapArea; onPicked: plane.command(18, value) }
                Item {
                    visible: plane.mapArea === 3
                    y: 88; width: parent.width; height: 80
                    Text { x: 24; height: 64; verticalAlignment: Text.AlignVCenter; text: "Resolution"; color: plane.ink; font.pixelSize: 27 }
                    Rectangle {
                        objectName: "mapSize"
                        anchors.right: parent.right; anchors.rightMargin: 16
                        width: 480; height: 64; radius: 32; color: plane.back
                        Text { anchors.centerIn: parent; text: plane.mapWidth > 0 && plane.mapHeight > 0 ? plane.mapWidth + " \u00d7 " + plane.mapHeight : "Tap to enter"; color: plane.mapWidth > 0 && plane.mapHeight > 0 ? plane.ink : plane.soft; font.pixelSize: 26 }
                        MouseArea { anchors.fill: parent; onClicked: sizeKeys.open(plane.mapWidth, plane.mapHeight) }
                    }
                }
            }
        }
    }

    // ---- the keys for the live map's size, over all of it ----
    NumberKeys { id: sizeKeys; objectName: "sizeKeys"; x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight; onAccepted: { plane.command(19, w); plane.command(20, h) } }

    // ---- head-up display options, over all of it (reached from Options on the Driver display tab) ----
    Item {
        objectName: "hudPage"
        visible: page.visible && plane.hudPage
        x: plane.safeX; y: plane.safeY; width: plane.safeWidth; height: plane.safeHeight
        Rectangle { anchors.fill: parent; color: plane.back }
        MouseArea { anchors.fill: parent }     // nothing leaks through to the page behind
        Column {
            objectName: "hudRows"
            x: 24; y: 16; width: parent.width - 48; spacing: 10
            Item {
                width: parent.width; height: 60
                Press { width: 120; height: 60; label: "Back"; onHit: plane.hudPage = false }
                Text { anchors { left: parent.left; leftMargin: 140; verticalCenter: parent.verticalCenter } text: "Head-up display"; color: plane.ink; font.pixelSize: 36 }
            }
            Text {
                width: parent.width; elide: Text.ElideRight; color: plane.soft; font.pixelSize: 21
                text: plane.hudWay === 0 ? "Helper: loads AAProdigyHud.dll inside DIMManager"
                    : plane.hudStatus !== "" ? plane.hudStatus
                    : plane.hudWay === 1 ? "Queue: live Android Auto over DIMManager FunctionDB" : "Q-Test: parked RIGHT/LEFT arrow test"
            }
            Card {
                objectName: "hudWay"; width: parent.width; height: 76
                Choice { width: parent.width; height: 76; name: "Method"; values: [0, 1, 2]; texts: ["Helper", "Queue", "Q-Test"]; now: plane.hudWay; onPicked: plane.command(32, value) }
            }
            Card {
                objectName: "hudDistMode"; visible: plane.hudWay > 0; width: parent.width; height: 76
                Choice { width: parent.width; height: 76; name: "HUD turns"; values: [0, 1, 2, 3]; texts: ["Always", "1 km", "500 m", "Never"]; now: plane.hudDistMode; onPicked: plane.command(34, value) }
            }
            Card {
                objectName: "dimTbtMode"; visible: plane.hudWay > 0; width: parent.width; height: 76
                Choice { width: parent.width; height: 76; name: "Sensus DIM nav"; values: [1, 2, 0]; texts: ["HUD only", "No text", "Show"]; now: plane.dimTbtMode; onPicked: plane.command(37, value) }
            }
            Flip { objectName: "hudPreload"; visible: plane.hudWay > 0; width: parent.width; height: 78; name: "Pre-draw arrows"; hint: "Keep 7 common arrows ready for instant turns"; now: plane.hudPreload; onPicked: plane.command(33, value) }
            Flip { objectName: "hudShortText"; visible: plane.hudWay > 0; width: parent.width; height: 78; name: "Compact text"; hint: "Shorten long street names to fit the HUD"; now: plane.hudShortText; onPicked: plane.command(36, value) }
            Flip { objectName: "hudLanes"; visible: plane.hudWay > 0; width: parent.width; height: 78; name: "DIM lane guidance"; hint: "Send lane arrows (with Sensus DIM nav: Show)"; now: plane.hudLanes; onPicked: plane.command(35, value) }
            Card {
                objectName: "hudMapMargin"; visible: plane.hudWay > 0 && rows.mapped; width: parent.width; height: 76
                Choice { width: parent.width; height: 76; name: "HUD map margin"; values: [1, 0]; texts: ["Static", "Off"]; now: plane.hudMapMargin; onPicked: { if (value !== now) { plane.command(38, value); plane.askAnew(); } } }
            }
            Slide { objectName: "hudMapBottom"; visible: plane.hudWay > 0 && rows.mapped && plane.hudMapMargin === 1; width: parent.width; height: 84; name: "HUD bottom margin"; hint: "Inset above bar"; now: plane.hudMapBottom; lo: 72; hi: 224; by: 8; unit: " px"; onPicked: { plane.command(39, value); plane.askAnew(); } }
        }
    }
}
