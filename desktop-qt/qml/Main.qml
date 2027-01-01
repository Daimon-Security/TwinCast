import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: win
    visible: true
    width: 1680
    height: 980
    title: "TwinCast Radio Suite Pro — Consola Broadcast"
    color: "#090B10"

    property int activeTab: 0
    property string selectedClockId: "clk_afternoon"
    property int selectedCartBank: 0
    property bool sacEnabled: false
    property string loadTargetDeck: "deck_a"
    property string currentTimeStr: Qt.formatTime(new Date(), "hh:mm:ss")
    property string currentDateStr: Qt.formatDate(new Date(), "dddd, dd MMM yyyy")

    Dialog {
        id: deckLoadDialog
        title: "Cargar en " + win.loadTargetDeck.toUpperCase()
        modal: true
        width: 420; height: 340
        anchors.centerIn: parent
        Item {
            anchors.fill: parent
            Text {
                anchors.centerIn: parent
                visible: engineClient.mediaItems.length === 0
                text: "Biblioteca vacía.\nImporta una carpeta de audio en Biblioteca Media."
                color: "#A0A9BA"; horizontalAlignment: Text.AlignHCenter
            }
            ListView {
                anchors.fill: parent; clip: true
                visible: engineClient.mediaItems.length > 0
                model: engineClient.mediaItems
                delegate: ItemDelegate {
                    width: ListView.view.width
                    text: modelData.title + " — " + modelData.artist
                    onClicked: {
                        engineClient.sendPost("/api/v1/decks/" + win.loadTargetDeck + "/load", JSON.stringify({ media_id: modelData.id }))
                        deckLoadDialog.close()
                    }
                }
            }
        }
    }

    Dialog {
        id: setupDialog
        title: "Configuración Inicial de Emisora"
        modal: true
        width: 480; height: 390
        anchors.centerIn: parent
        ColumnLayout {
            anchors.fill: parent; spacing: 8
            Text { text: "Nombre de la radio, carpeta base de música (local o //Equipo/Carpeta), HTH ZaraRadio y nowplaying.txt:"; color: "#A0A9BA"; wrapMode: Text.WordWrap; Layout.fillWidth: true; font.pixelSize: 11 }
            TextField { id: qSetupName; Layout.fillWidth: true; placeholderText: "Nombre de la Radio (ej. Twin FM 96.9)" }
            TextField { id: qSetupFreq; Layout.fillWidth: true; placeholderText: "Frecuencia (ej. 96.9 FM)" }
            TextField { id: qSetupMusic; Layout.fillWidth: true; placeholderText: "Carpeta base música (ej. //Equipo/Musica)" }
            TextField { id: qSetupHth; Layout.fillWidth: true; placeholderText: "Carpeta HTH ZaraRadio (HRS00..HRS23.mp3)" }
            CheckBox { id: qSetupHthEn; text: "Anunciar hora HTH automáticamente a las :00"; checked: true }
            TextField { id: qSetupNp; Layout.fillWidth: true; text: "data/nowplaying.txt"; placeholderText: "Ruta nowplaying.txt" }
            Button {
                Layout.fillWidth: true; text: "Guardar e Importar por Categorías"
                onClicked: {
                    engineClient.sendPost("/api/v1/station/setup", JSON.stringify({
                        station_name: qSetupName.text.trim(),
                        frequency: qSetupFreq.text.trim(),
                        music_base_dir: qSetupMusic.text.trim(),
                        hth_folder: qSetupHth.text.trim(),
                        hth_enabled: qSetupHthEn.checked,
                        nowplaying_path: qSetupNp.text.trim()
                    }));
                    setupDialog.close();
                }
            }
        }
    }

    Dialog {
        id: sourceCreateDialog
        title: "Agregar Enlace IP / Satélite / Streaming"
        modal: true
        width: 420; height: 300
        anchors.centerIn: parent
        ColumnLayout {
            anchors.fill: parent; spacing: 8
            TextField { id: srcNameField; Layout.fillWidth: true; placeholderText: "Nombre (ej. Satélite o Streaming Icecast)" }
            ComboBox {
                id: srcProtoBox; Layout.fillWidth: true
                model: ["shoutcast", "icecast", "audio_input", "rtp_opus", "rtp_pcm", "tcp_pcm", "srt", "rtmp", "qpsk"]
                onCurrentTextChanged: {
                    if (currentText === "audio_input") srcEndpointField.text = "default";
                    else if (currentText === "shoutcast" || currentText === "icecast") srcEndpointField.text = "http://";
                    else srcEndpointField.text = "5004";
                }
            }
            ComboBox { id: srcChanBox; Layout.fillWidth: true; model: ["sat", "ip1", "ip2", "mic1", "mic2", "pc"] }
            TextField { id: srcEndpointField; Layout.fillWidth: true; text: "http://"; placeholderText: "URL, URI SRT o puerto (ej. 5004)" }
            Button {
                Layout.fillWidth: true; text: "Crear y Conectar"
                onClicked: {
                    var nm = srcNameField.text.trim();
                    if (nm.length === 0) nm = "Enlace " + srcProtoBox.currentText;
                    var ep = srcEndpointField.text.trim();
                    var pMatch = ep.match(/:(\d{2,5})(?:\/|$)/);
                    var portNum = /^\d+$/.test(ep) ? parseInt(ep, 10) : (pMatch ? parseInt(pMatch[1], 10) : 5004);
                    engineClient.createAndConnectSource(
                        nm,
                        srcProtoBox.currentText === "qpsk" ? "satellite" : srcProtoBox.currentText,
                        srcChanBox.currentText,
                        ep,
                        srcProtoBox.currentText,
                        portNum
                    );
                    sourceCreateDialog.close();
                }
            }
        }
    }

    Dialog {
        id: cartAssignDialog
        title: "Asignar Efecto a Cartuchera (Banco " + (win.selectedCartBank + 1) + ")"
        modal: true
        width: 440; height: 380
        anchors.centerIn: parent
        ColumnLayout {
            anchors.fill: parent; spacing: 8
            TextField { id: cartPadLabelField; Layout.fillWidth: true; placeholderText: "Etiqueta del Pad (ej. ID Estación)" }
            Text {
                visible: engineClient.mediaItems.length === 0
                text: "No hay audios en la biblioteca. Importa archivos en Biblioteca Media primero."
                color: "#F59E0B"; wrapMode: Text.WordWrap; Layout.fillWidth: true
            }
            ListView {
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                model: engineClient.mediaItems
                delegate: ItemDelegate {
                    width: ListView.view.width
                    text: modelData.title + " — " + modelData.artist
                    onClicked: {
                        var colors = ["#EF4444", "#F59E0B", "#10B981", "#3B82F6", "#8B5CF6", "#EC4899"];
                        var slot = engineClient.cartPads.filter(function(p) { return (p.bank || 0) === win.selectedCartBank }).length;
                        var lbl = cartPadLabelField.text.trim().length > 0 ? cartPadLabelField.text.trim() : modelData.title;
                        engineClient.sendPost("/api/v1/cart/assign", JSON.stringify({
                            media_id: modelData.id,
                            label: lbl,
                            bank: win.selectedCartBank,
                            slot: slot,
                            category: "SFX",
                            color: colors[slot % colors.length],
                            shortcut: slot < 12 ? ("F" + (slot + 1)) : ""
                        }));
                        cartPadLabelField.text = "";
                        cartAssignDialog.close();
                    }
                }
            }
        }
    }

    Dialog {
        id: stopConfirmDialog
        title: "Confirmar Detención"
        modal: true
        anchors.centerIn: parent
        standardButtons: Dialog.Yes | Dialog.No
        Label { text: "¿Confirmas detener la emisión principal al aire?"; color: "#F1F3F8" }
        onAccepted: engineClient.sendPost("/api/v1/playback/stop")
    }

    property bool setupPrompted: false
    Connections {
        target: engineClient
        function onSecondaryChanged() {
            if (engineClient.connected && !engineClient.setupCompleted && !win.setupPrompted) {
                win.setupPrompted = true
                qSetupName.text = engineClient.stationSetup.station_name || ""
                qSetupFreq.text = engineClient.stationSetup.frequency || ""
                qSetupMusic.text = engineClient.stationSetup.music_base_dir || ""
                qSetupHth.text = engineClient.stationSetup.hth_folder || ""
                qSetupHthEn.checked = engineClient.stationSetup.hth_enabled === true
                qSetupNp.text = engineClient.stationSetup.nowplaying_path || "data/nowplaying.txt"
                setupDialog.open()
            }
        }
    }

    Timer {
        interval: 1000; running: true; repeat: true
        onTriggered: {
            var d = new Date()
            win.currentTimeStr = Qt.formatTime(d, "hh:mm:ss")
            win.currentDateStr = Qt.formatDate(d, "dddd, dd MMM yyyy")
        }
    }

    function fmtMs(ms, tenths) {
        var total = Math.max(0, ms / 1000.0)
        var m = Math.floor(total / 60)
        var s = Math.floor(total % 60)
        var base = (m < 10 ? "0" : "") + m + ":" + (s < 10 ? "0" : "") + s
        if (!tenths) return base
        var t = Math.floor((ms % 1000) / 100)
        return base + "." + t
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // 1. TOP BAR
        Rectangle {
            Layout.fillWidth: true; height: 44; color: "#10131B"; border.color: "#293044"
            RowLayout {
                anchors.fill: parent; anchors.leftMargin: 12; anchors.rightMargin: 12; spacing: 10
                Rectangle {
                    width: 28; height: 28; radius: 6; color: "#8B5CF6"
                    Text { anchors.centerIn: parent; text: "((•))"; color: "#FFF"; font.bold: true; font.pixelSize: 10 }
                }
                Column {
                    Text { text: "TwinCast Radio Suite Pro"; color: "#F1F3F8"; font.bold: true; font.pixelSize: 14 }
                    Text { text: "Automatización • Playout • Enlaces • Satélite • Cadena"; color: "#6F7A8E"; font.pixelSize: 9 }
                }
                Item { Layout.fillWidth: true }
                Rectangle {
                    radius: 5; color: "#141824"; border.color: "#293044"
                    implicitWidth: stLbl.implicitWidth + 20; implicitHeight: 28
                    Text { id: stLbl; anchors.centerIn: parent; text: "● Estación: " + engineClient.stationName; color: "#22C55E"; font.pixelSize: 11; font.bold: true }
                }
                Button {
                    height: 28
                    text: "🕒 HTH Hora"
                    onClicked: engineClient.sendPost("/api/v1/hth/announce", "{}")
                }
                Button {
                    height: 28
                    text: "⚙ Setup"
                    onClicked: {
                        qSetupName.text = engineClient.stationSetup.station_name || ""
                        qSetupFreq.text = engineClient.stationSetup.frequency || ""
                        qSetupMusic.text = engineClient.stationSetup.music_base_dir || ""
                        qSetupHth.text = engineClient.stationSetup.hth_folder || ""
                        qSetupHthEn.checked = engineClient.stationSetup.hth_enabled === true
                        qSetupNp.text = engineClient.stationSetup.nowplaying_path || "data/nowplaying.txt"
                        setupDialog.open()
                    }
                }
                Button {
                    height: 28
                    text: "Modo: " + engineClient.automationMode
                    onClicked: engineClient.sendPost("/api/v1/automation/mode",
                        JSON.stringify({ mode: engineClient.automationMode === "AUTO" ? "MANUAL" : "AUTO" }))
                }
                Rectangle {
                    radius: 5; color: "#141824"; border.color: "#293044"
                    implicitWidth: wsLbl.implicitWidth + 18; implicitHeight: 28
                    Text {
                        id: wsLbl; anchors.centerIn: parent
                        text: engineClient.connected ? "● Motor Conectado" : "● Reconectando..."
                        color: engineClient.connected ? "#22C55E" : "#EF4444"; font.pixelSize: 11
                    }
                }
            }
        }

        // 2. WORKSPACE: LEFT SIDEBAR + MAIN CONTENT
        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: 0

            // LEFT SIDEBAR (matching maquetacion.png)
            Rectangle {
                Layout.fillHeight: true; width: 184; color: "#0D1018"; border.color: "#293044"
                ColumnLayout {
                    anchors.fill: parent; anchors.margins: 8; spacing: 4
                    Repeater {
                        model: [
                            "Emisión", "Programación", "Playlist Maker", "Relojes / Esqueletos",
                            "Rotación Musical", "Comerciales (Pauta)", "Biblioteca Media",
                            "Grabación & Podcast", "Reportes & Auditoría", "Multiestación", "Configuración & Plugins"
                        ]
                        Button {
                            Layout.fillWidth: true; height: 32
                            text: modelData
                            highlighted: win.activeTab === index
                            onClicked: { win.activeTab = index; engineClient.refreshAll() }
                        }
                    }
                    Item { Layout.fillHeight: true }
                    // Station Status Card at bottom of sidebar
                    Rectangle {
                        Layout.fillWidth: true; height: 108; radius: 7; color: "#141824"; border.color: "#293044"
                        ColumnLayout {
                            anchors.fill: parent; anchors.margins: 8; spacing: 3
                            RowLayout {
                                Text { text: engineClient.stationName; color: "#F1F3F8"; font.bold: true; font.pixelSize: 11; Layout.fillWidth: true }
                                Text { text: engineClient.onAir ? "● En Aire" : "● Espera"; color: engineClient.onAir ? "#22C55E" : "#6F7A8E"; font.pixelSize: 10; font.bold: true }
                            }
                            Text { text: "Sistema: " + (engineClient.connected ? "Operativo" : "Desconectado"); color: engineClient.connected ? "#22C55E" : "#EF4444"; font.pixelSize: 10 }
                            Text { text: "Automatización: " + engineClient.automationMode; color: "#A0A9BA"; font.pixelSize: 10 }
                            Text { text: "Audio Engine: " + engineClient.audioBackend; color: "#A0A9BA"; font.pixelSize: 10 }
                            Text { text: "Modo: Continuidad 24/7"; color: "#6F7A8E"; font.pixelSize: 10 }
                        }
                    }
                }
            }

            // MAIN CONSOLE AREA
            StackLayout {
                Layout.fillWidth: true; Layout.fillHeight: true
                currentIndex: win.activeTab

                // TAB 0: CONSOLA PRINCIPAL DE EMISION (4-ROW PANORAMIC LAYOUT)
                ColumnLayout {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    anchors.margins: 8; spacing: 8

                    // ROW 1: CLOCK | ON AIR | NOW PLAYING + REAL WAVEFORM | TIMERS | TRANSPORT | REAL VU METER
                    Rectangle {
                        Layout.fillWidth: true; Layout.leftMargin: 8; Layout.rightMargin: 8; Layout.topMargin: 8
                        height: 92; radius: 7; color: "#141824"; border.color: "#293044"
                        RowLayout {
                            anchors.fill: parent; anchors.margins: 10; spacing: 12

                            // Real System Clock
                            Column {
                                width: 145
                                Text { text: win.currentTimeStr; color: "#F1F3F8"; font.family: "monospace"; font.pixelSize: 21; font.bold: true }
                                Text { text: win.currentDateStr; color: "#A0A9BA"; font.pixelSize: 10 }
                            }

                            // Real ON AIR Indicator
                            Column {
                                spacing: 3
                                Rectangle {
                                    width: 112; height: 34; radius: 5
                                    color: engineClient.onAir ? "#EF4444" : "#111621"
                                    border.color: "#293044"
                                    Text { anchors.centerIn: parent; text: engineClient.onAir ? "((•)) EN AIRE" : "ESPERA"; color: "#FFF"; font.bold: true; font.pixelSize: 12 }
                                }
                                Text { text: engineClient.stationName; color: "#F1F3F8"; font.pixelSize: 10; font.bold: true }
                            }

                            // Real Track + Real Waveform Canvas
                            RowLayout {
                                Layout.fillWidth: true; spacing: 10
                                Rectangle {
                                    width: 52; height: 52; radius: 6; color: "#7C3AED"
                                    Text { anchors.centerIn: parent; text: "♪"; color: "#FFF"; font.pixelSize: 22 }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 2
                                    Text { text: engineClient.nowArtist; color: "#A0A9BA"; font.pixelSize: 11 }
                                    Text { text: engineClient.nowTitle; color: "#F1F3F8"; font.pixelSize: 18; font.bold: true; elide: Text.ElideRight; Layout.fillWidth: true }
                                    Canvas {
                                        id: wfCanvas
                                        Layout.fillWidth: true; height: 24
                                        property var peaks: engineClient.waveform
                                        property real prog: engineClient.durationMs > 0 ? (engineClient.positionMs / engineClient.durationMs) : 0
                                        onPeaksChanged: requestPaint()
                                        onProgChanged: requestPaint()
                                        onPaint: {
                                            var ctx = getContext("2d")
                                            ctx.clearRect(0, 0, width, height)
                                            ctx.fillStyle = "#111621"
                                            ctx.fillRect(0, 0, width, height)
                                            if (!peaks || peaks.length === 0) return
                                            var bw = width / peaks.length
                                            for (var i = 0; i < peaks.length; i++) {
                                                var bh = Math.max(2, peaks[i] * (height - 4))
                                                ctx.fillStyle = (i / peaks.length) <= prog ? "#A78BFA" : "#37415B"
                                                ctx.fillRect(i * bw, (height - bh) / 2, Math.max(1, bw - 1), bh)
                                            }
                                        }
                                    }
                                }
                            }

                            // Real Elapsed & Remaining
                            Row {
                                spacing: 12
                                Column {
                                    Text { text: fmtMs(engineClient.positionMs, true); color: "#F1F3F8"; font.family: "monospace"; font.pixelSize: 15; font.bold: true }
                                    Text { text: "Transcurrido"; color: "#6F7A8E"; font.pixelSize: 10 }
                                }
                                Column {
                                    Text { text: fmtMs(Math.max(0, engineClient.durationMs - engineClient.positionMs), true); color: "#F1F3F8"; font.family: "monospace"; font.pixelSize: 15; font.bold: true }
                                    Text { text: "Restante"; color: "#6F7A8E"; font.pixelSize: 10 }
                                }
                            }

                            // Transport
                            Row {
                                spacing: 4
                                Button { text: "|◀"; onClicked: engineClient.sendPost("/api/v1/playback/seek", "{\"position_ms\":0}") }
                                Button { text: "■"; onClicked: stopConfirmDialog.open() }
                                Button { text: engineClient.playbackState === "playing" ? "⏸" : "▶"; onClicked: engineClient.sendPost(engineClient.playbackState === "playing" ? "/api/v1/playback/pause" : "/api/v1/playback/play") }
                                Button { text: "▶|"; onClicked: engineClient.sendPost("/api/v1/playback/next") }
                                Button { text: "FADE"; onClicked: engineClient.sendPost("/api/v1/playback/fade") }
                                Button { text: "SEGUE"; onClicked: engineClient.sendPost("/api/v1/playback/segue") }
                                Button {
                                    text: "SAC"; highlighted: engineClient.sacEnabled
                                    onClicked: engineClient.sendPost("/api/v1/playback/stop-after-current", JSON.stringify({ enabled: !engineClient.sacEnabled }))
                                }
                            }

                            // Real LED VU Meter L/R
                            Canvas {
                                id: vuCanvas
                                width: 56; height: 68
                                property real pL: engineClient.peakLDb
                                property real pR: engineClient.peakRDb
                                onPLChanged: requestPaint()
                                onPRChanged: requestPaint()
                                onPaint: {
                                    var ctx = getContext("2d")
                                    ctx.clearRect(0, 0, width, height)
                                    var segs = 12
                                    var segH = (height - 14) / segs
                                    var cols = [pL, pR]
                                    for (var c = 0; c < 2; c++) {
                                        var norm = Math.max(0, Math.min(1, (cols[c] + 48) / 48))
                                        var lit = Math.round(norm * segs)
                                        for (var i = 0; i < segs; i++) {
                                            ctx.fillStyle = i < lit ? (i >= 10 ? "#EF4444" : (i >= 7 ? "#F59E0B" : "#22C55E")) : "#1E2536"
                                            ctx.fillRect(6 + c * 24, height - 12 - (i + 1) * segH, 18, segH - 2)
                                        }
                                    }
                                    ctx.fillStyle = "#A0A9BA"; ctx.font = "9px monospace"
                                    ctx.fillText("L", 12, height - 2); ctx.fillText("R", 36, height - 2)
                                }
                            }
                        }
                    }

                    // ROW 2: PLAYLIST | CARTUCHERA | ENLACES
                    RowLayout {
                        Layout.fillWidth: true; Layout.fillHeight: true; Layout.leftMargin: 8; Layout.rightMargin: 8; spacing: 8

                        // PLAYLIST
                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: 42
                            radius: 7; color: "#141824"; border.color: "#293044"
                            ColumnLayout {
                                anchors.fill: parent; anchors.margins: 8
                                Text { text: "Playlist / Continuidad (" + engineClient.playlist.length + ")"; color: "#A78BFA"; font.bold: true; font.pixelSize: 12 }
                                ListView {
                                    Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                                    model: engineClient.playlist
                                    delegate: Rectangle {
                                        width: ListView.view.width; height: 30
                                        color: modelData.status === "playing" ? "#1A3324" : (index % 2 === 0 ? "#111621" : "#151B28")
                                        RowLayout {
                                            anchors.fill: parent; anchors.margins: 5; spacing: 5
                                            Text { text: modelData.scheduled_time; color: "#A0A9BA"; font.family: "monospace"; font.pixelSize: 10 }
                                            Text { text: modelData.content_type.toUpperCase(); color: "#22D3EE"; font.pixelSize: 9; font.bold: true }
                                            Text { text: modelData.title + (modelData.is_locked ? " 🔒" : ""); color: "#F1F3F8"; Layout.fillWidth: true; elide: Text.ElideRight; font.pixelSize: 11 }
                                            Text { text: fmtMs(modelData.duration_ms, false); color: "#A0A9BA"; font.family: "monospace"; font.pixelSize: 10 }
                                            Text { text: modelData.status === "playing" ? "EN AIRE" : modelData.status.toUpperCase(); color: modelData.status === "playing" ? "#22C55E" : "#A0A9BA"; font.pixelSize: 9; font.bold: true }
                                            Button { text: "▶"; implicitWidth: 26; implicitHeight: 22; onClicked: engineClient.sendPost("/api/v1/playlist/play-item", JSON.stringify({ item_id: modelData.id })) }
                                            Button { text: "↑"; implicitWidth: 24; implicitHeight: 22; onClicked: engineClient.sendPost("/api/v1/playlist/move", JSON.stringify({ item_id: modelData.id, position: Math.max(1, modelData.position - 1) })) }
                                            Button { text: "↓"; implicitWidth: 24; implicitHeight: 22; onClicked: engineClient.sendPost("/api/v1/playlist/move", JSON.stringify({ item_id: modelData.id, position: modelData.position + 1 })) }
                                            Button { text: "🔒"; implicitWidth: 26; implicitHeight: 22; onClicked: engineClient.sendPost("/api/v1/playlist/lock", JSON.stringify({ item_id: modelData.id, locked: !modelData.is_locked })) }
                                            Button { text: "✕"; implicitWidth: 24; implicitHeight: 22; onClicked: engineClient.sendPost("/api/v1/playlist/delete", JSON.stringify({ item_id: modelData.id })) }
                                        }
                                    }
                                }
                            }
                        }

                        // CARTUCHERA (real colors & shortcuts from DB)
                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: 28
                            radius: 7; color: "#141824"; border.color: "#293044"
                            ColumnLayout {
                                anchors.fill: parent; anchors.margins: 8
                                RowLayout {
                                    Text { text: "Cartuchera / Efectos"; color: "#F1F3F8"; font.bold: true; font.pixelSize: 12; Layout.fillWidth: true }
                                    ComboBox { model: ["Banco 1", "Banco 2"]; onCurrentIndexChanged: win.selectedCartBank = currentIndex }
                                    Button { text: "+ Pad"; onClicked: cartAssignDialog.open() }
                                    Button { text: "Stop All"; onClicked: engineClient.sendPost("/api/v1/cart/stop", "{}") }
                                }
                                Text {
                                    visible: engineClient.cartPads.filter(function(p) { return (p.bank || 0) === win.selectedCartBank }).length === 0
                                    text: "Sin pads en este banco. Pulsa '+ Pad' para asignar tus efectos."
                                    color: "#6F7A8E"; font.pixelSize: 11; Layout.fillWidth: true; wrapMode: Text.WordWrap
                                }
                                GridView {
                                    Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                                    cellWidth: width / 4; cellHeight: 54
                                    model: engineClient.cartPads.filter(function(p) { return (p.bank || 0) === win.selectedCartBank })
                                    delegate: Item {
                                        width: GridView.view.cellWidth; height: GridView.view.cellHeight
                                        Rectangle {
                                            anchors.fill: parent; anchors.margins: 3; radius: 5
                                            color: modelData.color || "#3B82F6"
                                            border.color: engineClient.activePads.indexOf(modelData.id) >= 0 ? "#FFFFFF" : "#30FFFFFF"
                                            border.width: engineClient.activePads.indexOf(modelData.id) >= 0 ? 2 : 1
                                            Column {
                                                anchors.centerIn: parent
                                                Text { text: "▶ " + modelData.label; color: "#FFF"; font.bold: true; font.pixelSize: 10 }
                                                Text { text: modelData.shortcut || ""; color: "#E0FFFFFF"; font.pixelSize: 9; anchors.horizontalCenter: parent.horizontalCenter }
                                            }
                                            MouseArea {
                                                anchors.fill: parent
                                                onClicked: engineClient.sendPost("/api/v1/cart/trigger", JSON.stringify({ pad_id: modelData.id }))
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // ENLACES, SATELITE Y FUENTES
                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: 30
                            radius: 7; color: "#141824"; border.color: "#293044"
                            ColumnLayout {
                                anchors.fill: parent; anchors.margins: 8
                                RowLayout {
                                    Text { text: "Enlaces, Satélite y Fuentes"; color: "#F1F3F8"; font.bold: true; font.pixelSize: 12; Layout.fillWidth: true }
                                    Button { text: "+ Fuente"; onClicked: sourceCreateDialog.open() }
                                }
                                Text {
                                    visible: engineClient.sources.length === 0
                                    text: "Sin enlaces configurados. Pulsa '+ Fuente' para agregar RTP/Opus, SRT, TCP o RTMP."
                                    color: "#6F7A8E"; font.pixelSize: 10; Layout.fillWidth: true; wrapMode: Text.WordWrap
                                }
                                ListView {
                                    Layout.fillWidth: true; Layout.fillHeight: true; clip: true; spacing: 5
                                    model: engineClient.sources
                                    delegate: Rectangle {
                                        width: ListView.view.width; height: 48; radius: 5; color: "#111621"
                                        border.color: modelData.status === "on_air" ? "#22C55E" : (modelData.status === "cued" ? "#22D3EE" : "#293044")
                                        RowLayout {
                                            anchors.fill: parent; anchors.margins: 6; spacing: 4
                                            Column {
                                                Layout.fillWidth: true
                                                Text { text: modelData.name; color: "#F1F3F8"; font.bold: true; font.pixelSize: 11 }
                                                Text { text: modelData.endpoint + " • " + modelData.latency_ms + " ms"; color: "#6F7A8E"; font.pixelSize: 9 }
                                            }
                                            Text { text: modelData.status.toUpperCase(); color: modelData.status === "on_air" ? "#22C55E" : "#A0A9BA"; font.bold: true; font.pixelSize: 9 }
                                            Button { text: "CUE"; onClicked: engineClient.sendPost("/api/v1/sources/cue", JSON.stringify({ source_id: modelData.id })) }
                                            Button { text: "STBY"; onClicked: engineClient.sendPost("/api/v1/sources/standby", JSON.stringify({ source_id: modelData.id })) }
                                            Button { text: "AIR"; onClicked: engineClient.sendPost("/api/v1/sources/to-air", JSON.stringify({ source_id: modelData.id })) }
                                            Button { text: "SWAP"; onClicked: engineClient.sendPost("/api/v1/sources/swap-to-air", JSON.stringify({ source_id: modelData.id })) }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // ROW 3: DECKS A/B | MIXER | MONITOR & RECORDING
                    RowLayout {
                        Layout.fillWidth: true; height: 155; Layout.leftMargin: 8; Layout.rightMargin: 8; spacing: 8

                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: 32
                            radius: 7; color: "#141824"; border.color: "#293044"
                            RowLayout {
                                anchors.fill: parent; anchors.margins: 8; spacing: 8
                                Repeater {
                                    model: [ { id: "deck_a", label: "A", data: engineClient.deckA }, { id: "deck_b", label: "B", data: engineClient.deckB } ]
                                    Rectangle {
                                        Layout.fillWidth: true; Layout.fillHeight: true; radius: 6; color: "#111621"; border.color: "#293044"
                                        ColumnLayout {
                                            anchors.fill: parent; anchors.margins: 6
                                            Text { text: modelData.label + ": " + (modelData.data.title || "--"); color: "#F1F3F8"; font.bold: true; font.pixelSize: 11; elide: Text.ElideRight; Layout.fillWidth: true }
                                            Text { text: fmtMs(modelData.data.position_ms || 0, false) + " / " + fmtMs(modelData.data.duration_ms || 0, false); color: "#A0A9BA"; font.family: "monospace"; font.pixelSize: 10 }
                                            Row {
                                                spacing: 3
                                                Button { text: "■"; onClicked: engineClient.sendPost("/api/v1/decks/" + modelData.id + "/stop") }
                                                Button { text: "▶"; onClicked: engineClient.sendPost("/api/v1/decks/" + modelData.id + "/play") }
                                                Button { text: "⏸"; onClicked: engineClient.sendPost("/api/v1/decks/" + modelData.id + "/pause") }
                                                Button { text: "CUE"; onClicked: engineClient.sendPost("/api/v1/decks/" + modelData.id + "/cue", "{\"pfl\":true}") }
                                                Button { text: "Load"; onClicked: { win.loadTargetDeck = modelData.id; engineClient.refreshAll(); deckLoadDialog.open() } }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: 42
                            radius: 7; color: "#141824"; border.color: "#293044"
                            RowLayout {
                                anchors.fill: parent; anchors.margins: 6; spacing: 4
                                Repeater {
                                    model: engineClient.mixerChannels
                                    Rectangle {
                                        Layout.fillWidth: true; Layout.fillHeight: true; radius: 5; color: "#111621"; border.color: modelData.key === "air" ? "#8B5CF6" : "#293044"
                                        ColumnLayout {
                                            anchors.fill: parent; anchors.margins: 4; spacing: 2
                                            Text { text: modelData.label; color: "#A0A9BA"; font.pixelSize: 9; Layout.alignment: Qt.AlignHCenter }
                                            RowLayout {
                                                Layout.fillHeight: true; Layout.alignment: Qt.AlignHCenter; spacing: 3
                                                Rectangle {
                                                    width: 5; Layout.fillHeight: true; color: "#0B0E14"; radius: 2
                                                    Rectangle {
                                                        width: parent.width
                                                        height: Math.max(0, Math.min(parent.height, (((modelData.peak_l_db || -60) + 60) / 60) * parent.height))
                                                        anchors.bottom: parent.bottom; color: "#22C55E"
                                                    }
                                                }
                                                Slider {
                                                    Layout.fillHeight: true
                                                    orientation: Qt.Vertical; from: -60; to: 6; value: modelData.fader_db
                                                    onMoved: engineClient.sendPost("/api/v1/mixer/channel", JSON.stringify({ key: modelData.key, fader_db: value }))
                                                }
                                            }
                                            Text { text: modelData.fader_db.toFixed(1) + "dB"; color: "#6F7A8E"; font.family: "monospace"; font.pixelSize: 8; Layout.alignment: Qt.AlignHCenter }
                                            Row {
                                                Layout.alignment: Qt.AlignHCenter; spacing: 2
                                                Button { text: "M"; implicitWidth: 22; implicitHeight: 20; highlighted: modelData.muted; onClicked: engineClient.sendPost("/api/v1/mixer/channel", JSON.stringify({ key: modelData.key, muted: !modelData.muted })) }
                                                Button { text: "P"; implicitWidth: 22; implicitHeight: 20; highlighted: modelData.pfl; onClicked: engineClient.sendPost("/api/v1/mixer/channel", JSON.stringify({ key: modelData.key, pfl: !modelData.pfl })) }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: 26
                            radius: 7; color: "#141824"; border.color: "#293044"
                            ColumnLayout {
                                anchors.fill: parent; anchors.margins: 8; spacing: 4
                                Text { text: "Monitor FFT & Grabación"; color: "#22D3EE"; font.bold: true; font.pixelSize: 11 }
                                Row {
                                    Layout.fillWidth: true; Layout.fillHeight: true; spacing: 2
                                    Repeater {
                                        model: engineClient.spectrum
                                        Rectangle { width: 5; height: Math.max(3, modelData * 48); anchors.bottom: parent.bottom; color: index > 18 ? "#8B5CF6" : "#22D3EE" }
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    Text { text: engineClient.recordingActive ? ("● REC " + fmtMs(engineClient.recordingMs, false)) : ("Aire: " + engineClient.rmsLDb.toFixed(1) + " dB"); color: engineClient.recordingActive ? "#EF4444" : "#A0A9BA"; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                                    Button { text: "WAV"; onClicked: engineClient.sendPost("/api/v1/recording/start", "{\"format\":\"wav\"}") }
                                    Button { text: "MP3"; onClicked: engineClient.sendPost("/api/v1/recording/start", "{\"format\":\"mp3\"}") }
                                    Button { text: "⏸"; highlighted: engineClient.recordingPaused; onClicked: engineClient.sendPost("/api/v1/recording/pause", JSON.stringify({ paused: !engineClient.recordingPaused })) }
                                    Button { text: "■"; onClicked: engineClient.sendPost("/api/v1/recording/stop") }
                                }
                            }
                        }
                    }

                    // ROW 4: 5 BOTTOM MODULES (matching maquetacion.png, 100% real data)
                    RowLayout {
                        Layout.fillWidth: true; height: 145; Layout.leftMargin: 8; Layout.rightMargin: 8; Layout.bottomMargin: 8; spacing: 8

                        // 1. Playlist Maker
                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; radius: 7; color: "#141824"; border.color: "#293044"
                            ColumnLayout {
                                anchors.fill: parent; anchors.margins: 8; spacing: 6
                                Text { text: "Playlist Maker"; color: "#F1F3F8"; font.bold: true; font.pixelSize: 11 }
                                ComboBox {
                                    id: pmGenreBox; Layout.fillWidth: true
                                    model: {
                                        var g = ["Todos"];
                                        for (var i = 0; i < engineClient.mediaItems.length; ++i) {
                                            var gen = engineClient.mediaItems[i].genre;
                                            if (gen && g.indexOf(gen) < 0) g.push(gen);
                                        }
                                        return g;
                                    }
                                }
                                Button {
                                    Layout.fillWidth: true; text: "Generar Playlist"
                                    onClicked: engineClient.sendPost("/api/v1/playlist/generate",
                                        JSON.stringify({ mode: "by_genre", genre: pmGenreBox.currentText, duration_min: 60, apply: true }))
                                }
                                Item { Layout.fillHeight: true }
                            }
                        }

                        // 2. Relojes
                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; radius: 7; color: "#141824"; border.color: "#293044"
                            ColumnLayout {
                                anchors.fill: parent; anchors.margins: 8
                                Text { text: "Relojes / Esqueletos"; color: "#F1F3F8"; font.bold: true; font.pixelSize: 11 }
                                ListView {
                                    Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                                    model: engineClient.clocks
                                    delegate: Rectangle {
                                        width: ListView.view.width; height: 26; color: modelData.id === win.selectedClockId ? "#2A1F4D" : "transparent"
                                        Text { anchors.verticalCenter: parent.verticalCenter; text: modelData.name + " (" + modelData.time_range + ")"; color: "#F1F3F8"; font.pixelSize: 10 }
                                        MouseArea { anchors.fill: parent; onClicked: win.selectedClockId = modelData.id }
                                    }
                                }
                            }
                        }

                        // 3. Editor de Reloj (5th panel matching maquetacion.png)
                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; radius: 7; color: "#141824"; border.color: "#293044"
                            ColumnLayout {
                                anchors.fill: parent; anchors.margins: 8
                                Text { text: "Editor de Reloj"; color: "#A78BFA"; font.bold: true; font.pixelSize: 11 }
                                ListView {
                                    Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                                    model: {
                                        for (var i = 0; i < engineClient.clocks.length; i++) {
                                            if (engineClient.clocks[i].id === win.selectedClockId) return engineClient.clocks[i].slots || []
                                        }
                                        return engineClient.clocks.length > 0 ? (engineClient.clocks[0].slots || []) : []
                                    }
                                    delegate: RowLayout {
                                        width: ListView.view.width; height: 22
                                        Text { text: modelData.content_type.toUpperCase(); color: "#22D3EE"; font.pixelSize: 9; font.bold: true }
                                        Text { text: modelData.label; color: "#F1F3F8"; font.pixelSize: 10; Layout.fillWidth: true; elide: Text.ElideRight }
                                        Text { text: fmtMs(modelData.duration_ms, false); color: "#A0A9BA"; font.family: "monospace"; font.pixelSize: 9 }
                                        Button { text: "✕"; implicitWidth: 22; implicitHeight: 18; onClicked: engineClient.sendPost("/api/v1/clocks/slots/delete", JSON.stringify({ slot_id: modelData.id })) }
                                    }
                                }
                            }
                        }

                        // 3. Programacion (Grilla real)
                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; radius: 7; color: "#141824"; border.color: "#293044"
                            ColumnLayout {
                                anchors.fill: parent; anchors.margins: 8
                                Text { text: "Programación (Grilla)"; color: "#F1F3F8"; font.bold: true; font.pixelSize: 11 }
                                ListView {
                                    Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                                    model: engineClient.schedule
                                    delegate: RowLayout {
                                        width: ListView.view.width; height: 22
                                        Text { text: modelData.start_time + "-" + modelData.end_time; color: "#A0A9BA"; font.family: "monospace"; font.pixelSize: 10 }
                                        Text { text: modelData.name; color: "#F1F3F8"; font.pixelSize: 10; Layout.fillWidth: true; elide: Text.ElideRight }
                                        Text { text: modelData.mode; color: "#A78BFA"; font.pixelSize: 9; font.bold: true }
                                    }
                                }
                            }
                        }

                        // 4. Rotacion Musical (real switches)
                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; radius: 7; color: "#141824"; border.color: "#293044"
                            ColumnLayout {
                                anchors.fill: parent; anchors.margins: 8; spacing: 3
                                Text { text: "Rotación Musical"; color: "#F1F3F8"; font.bold: true; font.pixelSize: 11 }
                                CheckBox {
                                    text: "Rotación por categoría"; checked: engineClient.rotation.rotate_by_category === true
                                    onToggled: engineClient.sendPost("/api/v1/rotation", JSON.stringify({ rotate_by_category: checked }))
                                }
                                CheckBox {
                                    text: "Nivelar volumen (Loudness)"; checked: engineClient.rotation.normalize_loudness === true
                                    onToggled: engineClient.sendPost("/api/v1/rotation", JSON.stringify({ normalize_loudness: checked }))
                                }
                                CheckBox {
                                    text: "Insertar ID automático"; checked: engineClient.rotation.auto_insert_id === true
                                    onToggled: engineClient.sendPost("/api/v1/rotation", JSON.stringify({ auto_insert_id: checked }))
                                }
                            }
                        }
                    }
                }

                // TAB 1: PROGRAMACION
                Rectangle {
                    color: "#141824"; border.color: "#293044"; radius: 7
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 12; spacing: 8
                        Text { text: "Programación General — Grilla Horaria"; color: "#A78BFA"; font.bold: true; font.pixelSize: 15 }
                        RowLayout {
                            spacing: 6
                            TextField { id: qSchStart; placeholderText: "Inicio (20:00)"; implicitWidth: 100 }
                            TextField { id: qSchEnd; placeholderText: "Fin (22:00)"; implicitWidth: 100 }
                            TextField { id: qSchName; placeholderText: "Nombre programa"; Layout.fillWidth: true }
                            ComboBox { id: qSchMode; model: ["AUTO", "MANUAL", "LIVE"] }
                            Button {
                                text: "+ Agregar Bloque"
                                onClicked: {
                                    engineClient.sendPost("/api/v1/schedule", JSON.stringify({
                                        clock_id: win.selectedClockId, start_time: qSchStart.text, end_time: qSchEnd.text,
                                        name: qSchName.text, mode: qSchMode.currentText, host_name: "Operador"
                                    }))
                                    engineClient.refreshAll()
                                }
                            }
                        }
                        ListView {
                            Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                            model: engineClient.schedule
                            delegate: Rectangle {
                                width: ListView.view.width; height: 32; color: index % 2 === 0 ? "#111621" : "#151B28"
                                RowLayout {
                                    anchors.fill: parent; anchors.margins: 6
                                    Text { text: modelData.start_time + " - " + modelData.end_time; color: "#22D3EE"; font.family: "monospace" }
                                    Text { text: modelData.name; color: "#F1F3F8"; Layout.fillWidth: true }
                                    Text { text: modelData.mode; color: "#A78BFA"; font.bold: true }
                                    Button { text: "✕"; onClicked: { engineClient.sendPost("/api/v1/schedule/delete", JSON.stringify({ id: modelData.id })); engineClient.refreshAll() } }
                                }
                            }
                        }
                    }
                }

                // TAB 2: PLAYLIST MAKER
                Rectangle {
                    color: "#141824"; border.color: "#293044"; radius: 7
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 12; spacing: 10
                        Text { text: "Playlist Maker — Generador Automático"; color: "#A78BFA"; font.bold: true; font.pixelSize: 15 }
                        RowLayout {
                            spacing: 8
                            ComboBox { id: qPmMode; model: ["by_genre", "by_category", "by_clock", "by_rules"] }
                            ComboBox { id: qPmGenre; model: ["Pop Internacional", "Rock", "Electrónica", "Todos"] }
                            Button {
                                text: "Generar y Aplicar a Continuidad"
                                onClicked: engineClient.sendPost("/api/v1/playlist/generate",
                                    JSON.stringify({ mode: qPmMode.currentText, genre: qPmGenre.currentText, clock_id: win.selectedClockId, duration_min: 60, apply: true }))
                            }
                        }
                        ListView {
                            Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                            model: engineClient.playlist
                            delegate: Rectangle {
                                width: ListView.view.width; height: 28; color: index % 2 === 0 ? "#111621" : "#151B28"
                                Text { anchors.verticalCenter: parent.verticalCenter; anchors.left: parent.left; anchors.leftMargin: 8; color: "#F1F3F8"; text: modelData.scheduled_time + " | " + modelData.title + " [" + modelData.category + "]" }
                            }
                        }
                    }
                }

                // TAB 3: RELOJES / ESQUELETOS
                Rectangle {
                    color: "#141824"; border.color: "#293044"; radius: 7
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 12; spacing: 8
                        Text { text: "Relojes y Esqueletos de Programación"; color: "#A78BFA"; font.bold: true; font.pixelSize: 15 }
                        ListView {
                            Layout.fillWidth: true; Layout.fillHeight: true; clip: true; spacing: 8
                            model: engineClient.clocks
                            delegate: Rectangle {
                                width: ListView.view.width; height: 110; radius: 6; color: "#111621"; border.color: "#293044"
                                ColumnLayout {
                                    anchors.fill: parent; anchors.margins: 8
                                    Text { text: modelData.name + " (" + modelData.time_range + ") — " + modelData.genre_desc; color: "#F1F3F8"; font.bold: true }
                                    Text { text: "Slots configurados: " + (modelData.slots ? modelData.slots.length : 0); color: "#22D3EE"; font.pixelSize: 11 }
                                    Button { text: "+ Agregar Slot Música A (3m)"; onClicked: { engineClient.sendPost("/api/v1/clocks/slots", JSON.stringify({ clock_id: modelData.id, label: "Música A", content_type: "music", category: "Música A", duration_ms: 180000 })); engineClient.refreshAll() } }
                                }
                            }
                        }
                    }
                }

                // TAB 4: ROTACION MUSICAL
                Rectangle {
                    color: "#141824"; border.color: "#293044"; radius: 7
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 12; spacing: 8
                        Text { text: "Reglas de Rotación Musical"; color: "#A78BFA"; font.bold: true; font.pixelSize: 15 }
                        CheckBox { text: "Rotación por categoría"; checked: engineClient.rotation.rotate_by_category === true; onToggled: engineClient.sendPost("/api/v1/rotation", JSON.stringify({ rotate_by_category: checked })) }
                        CheckBox { text: "Nivelar volumen (Loudness)"; checked: engineClient.rotation.normalize_loudness === true; onToggled: engineClient.sendPost("/api/v1/rotation", JSON.stringify({ normalize_loudness: checked })) }
                        CheckBox { text: "Insertar ID automático"; checked: engineClient.rotation.auto_insert_id === true; onToggled: engineClient.sendPost("/api/v1/rotation", JSON.stringify({ auto_insert_id: checked })) }
                        CheckBox { text: "Incluir nuevos lanzamientos"; checked: engineClient.rotation.include_new_releases === true; onToggled: engineClient.sendPost("/api/v1/rotation", JSON.stringify({ include_new_releases: checked })) }
                        Item { Layout.fillHeight: true }
                    }
                }

                // TAB 5: COMERCIALES (TRAFFIC REAL + PROOF OF PLAY)
                Rectangle {
                    color: "#141824"; border.color: "#293044"; radius: 7
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 12; spacing: 8
                        RowLayout {
                            Text { text: "Tráfico Comercial y Proof of Play Verificable"; color: "#A78BFA"; font.bold: true; font.pixelSize: 15; Layout.fillWidth: true }
                            Button { text: "⚙ Setup Emisora"; onClicked: setupDialog.open() }
                            Button { text: "🕒 HTH Hora"; onClicked: engineClient.sendPost("/api/v1/hth/announce", "{}") }
                            Button { text: "▶ Insertar Tanda"; onClicked: engineClient.sendPost("/api/v1/commercials/insert-block", "{}") }
                        }
                        RowLayout {
                            spacing: 6
                            TextField { id: qComClient; placeholderText: "Cliente"; Layout.preferredWidth: 140 }
                            TextField { id: qComCamp; placeholderText: "Campaña"; Layout.preferredWidth: 140 }
                            TextField { id: qComTitle; placeholderText: "Título Spot"; Layout.preferredWidth: 160 }
                            ComboBox {
                                id: qComMedia; Layout.fillWidth: true
                                textRole: "title"
                                model: engineClient.mediaItems
                            }
                            TextField { id: qComSched; text: "10"; Layout.preferredWidth: 60 }
                            Button {
                                text: "+ Programar Pauta"
                                onClicked: {
                                    if (qComMedia.currentIndex < 0 || engineClient.mediaItems.length === 0) return;
                                    var m = engineClient.mediaItems[qComMedia.currentIndex];
                                    var schedCount = parseInt(qComSched.text, 10);
                                    if (isNaN(schedCount) || schedCount <= 0) schedCount = 10;
                                    engineClient.sendPost("/api/v1/commercials", JSON.stringify({
                                        client: qComClient.text || "Anunciante",
                                        campaign: qComCamp.text || "Campaña",
                                        title: qComTitle.text || m.title,
                                        media_id: m.id,
                                        scheduled: schedCount
                                    }));
                                    qComClient.text = ""; qComCamp.text = ""; qComTitle.text = "";
                                }
                            }
                        }
                        ListView {
                            Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                            model: engineClient.commercials
                            delegate: Rectangle {
                                width: ListView.view.width; height: 32; color: index % 2 === 0 ? "#111621" : "#151B28"
                                RowLayout {
                                    anchors.fill: parent; anchors.margins: 6
                                    Text { Layout.fillWidth: true; color: "#F1F3F8"; text: modelData.client + " (" + modelData.campaign + ") — " + modelData.title + " | Confirmados: " + modelData.confirmed + " / " + modelData.scheduled }
                                    Button { text: "✕"; onClicked: engineClient.sendPost("/api/v1/commercials/delete", JSON.stringify({ id: modelData.id })) }
                                }
                            }
                        }
                    }
                }

                // TAB 6: BIBLIOTECA MEDIA
                Rectangle {
                    color: "#141824"; border.color: "#293044"; radius: 7
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 12; spacing: 8
                        RowLayout {
                            Text { text: "Biblioteca Multimedia"; color: "#A78BFA"; font.bold: true; font.pixelSize: 15; Layout.fillWidth: true }
                            TextField { id: scanDirField; Layout.preferredWidth: 260; placeholderText: "Ruta carpeta de música (ej. /Musica)" }
                            Button { text: "Verificar Archivos"; onClicked: { engineClient.sendPost("/api/v1/media/verify"); engineClient.refreshAll() } }
                            Button { text: "Importar Carpeta"; onClicked: { var d = scanDirField.text.trim(); engineClient.sendPost("/api/v1/media/scan", JSON.stringify({ dir: d.length > 0 ? d : "data/media" })); engineClient.refreshAll() } }
                        }
                        ListView {
                            Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                            model: engineClient.mediaItems
                            delegate: Rectangle {
                                width: ListView.view.width; height: 32; color: index % 2 === 0 ? "#111621" : "#151B28"
                                RowLayout {
                                    anchors.fill: parent; anchors.margins: 6
                                    Text { text: modelData.title + " — " + modelData.artist; color: "#F1F3F8"; Layout.fillWidth: true }
                                    Text { text: modelData.file_status; color: modelData.file_status === "ok" ? "#22C55E" : "#EF4444"; font.bold: true }
                                    Button { text: "PFL"; onClicked: engineClient.pflMedia(modelData.id) }
                                    Button { text: "+ Cola"; onClicked: engineClient.sendPost("/api/v1/playlist/insert", JSON.stringify({ media_id: modelData.id })) }
                                }
                            }
                        }
                    }
                }

                // TAB 7: GRABACION & PODCAST
                Rectangle {
                    color: "#141824"; border.color: "#293044"; radius: 7
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 12; spacing: 8
                        RowLayout {
                            Text { text: "Grabación & Podcast"; color: "#A78BFA"; font.bold: true; font.pixelSize: 15; Layout.fillWidth: true }
                            Button { text: "● Grabar WAV"; onClicked: engineClient.sendPost("/api/v1/recording/start", "{\"format\":\"wav\"}") }
                            Button { text: "● Grabar MP3"; onClicked: engineClient.sendPost("/api/v1/recording/start", "{\"format\":\"mp3\"}") }
                            Button { text: "■ Detener"; onClicked: { engineClient.sendPost("/api/v1/recording/stop"); engineClient.refreshAll() } }
                        }
                        ListView {
                            Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                            model: engineClient.recordings
                            delegate: Rectangle {
                                width: ListView.view.width; height: 30; color: index % 2 === 0 ? "#111621" : "#151B28"
                                Text { anchors.verticalCenter: parent.verticalCenter; anchors.left: parent.left; anchors.leftMargin: 8; color: "#F1F3F8"; text: modelData.file_path + " | " + modelData.format.toUpperCase() + " | " + modelData.size_bytes + " bytes | " + modelData.status }
                            }
                        }
                    }
                }

                // TAB 8: REPORTES & AUDITORIA
                Rectangle {
                    color: "#141824"; border.color: "#293044"; radius: 7
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 12; spacing: 8
                        Text { text: "Reportes y Auditoría de Emisión"; color: "#A78BFA"; font.bold: true; font.pixelSize: 15 }
                        ListView {
                            Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                            model: engineClient.logs
                            delegate: Rectangle {
                                width: ListView.view.width; height: 28; color: index % 2 === 0 ? "#111621" : "#151B28"
                                Text { anchors.verticalCenter: parent.verticalCenter; anchors.left: parent.left; anchors.leftMargin: 8; color: "#F1F3F8"; text: modelData.actor + " | " + modelData.action + " | " + modelData.detail }
                            }
                        }
                    }
                }

                // TAB 9: MULTIESTACION
                Rectangle {
                    color: "#141824"; border.color: "#293044"; radius: 7
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 12; spacing: 8
                        Text { text: "Administración Multiestación"; color: "#A78BFA"; font.bold: true; font.pixelSize: 15 }
                        RowLayout {
                            spacing: 6
                            TextField { id: qNewStId; placeholderText: "ID (ej. twin_hits)" }
                            TextField { id: qNewStName; placeholderText: "Nombre (Twin Hits 99.1)"; Layout.fillWidth: true }
                            Button { text: "+ Nueva Estación"; onClicked: engineClient.sendPost("/api/v1/stations", JSON.stringify({ id: qNewStId.text, name: qNewStName.text })) }
                        }
                        ListView {
                            Layout.fillWidth: true; Layout.fillHeight: true; clip: true; spacing: 6
                            model: engineClient.stations
                            delegate: Rectangle {
                                width: ListView.view.width; height: 48; radius: 5; color: "#111621"; border.color: modelData.active ? "#22C55E" : "#293044"
                                RowLayout {
                                    anchors.fill: parent; anchors.margins: 8
                                    Text { text: modelData.name + " (" + modelData.studio_name + ") — " + modelData.automation_mode; color: "#F1F3F8"; Layout.fillWidth: true }
                                    Button { text: modelData.active ? "Activa" : "Cambiar"; onClicked: { engineClient.sendPost("/api/v1/stations/switch", JSON.stringify({ station_id: modelData.id })); engineClient.refreshAll() } }
                                }
                            }
                        }
                    }
                }

                // TAB 10: CONFIGURACION & PLUGINS
                Rectangle {
                    color: "#141824"; border.color: "#293044"; radius: 7
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 12; spacing: 8
                        Text { text: "Plugins y Tokens API (RBAC)"; color: "#A78BFA"; font.bold: true; font.pixelSize: 15 }
                        ListView {
                            Layout.fillWidth: true; height: 140; clip: true
                            model: engineClient.plugins
                            delegate: RowLayout {
                                width: ListView.view.width; height: 32
                                Text { text: modelData.name + " v" + modelData.version; color: "#F1F3F8"; Layout.fillWidth: true }
                                Button { text: modelData.enabled ? "Desactivar" : "Activar"; onClicked: { engineClient.sendPost("/api/v1/plugins/toggle", JSON.stringify({ id: modelData.id, enabled: !modelData.enabled })); engineClient.refreshAll() } }
                            }
                        }
                        Button { text: "Generar Token API (Operator)"; onClicked: { engineClient.sendPost("/api/v1/auth/tokens", "{\"name\":\"QtDesktopClient\",\"role\":\"operator\"}"); engineClient.refreshAll() } }
                        Text { text: engineClient.lastGeneratedToken !== "" ? ("Token generado: " + engineClient.lastGeneratedToken) : ""; color: "#22D3EE"; font.family: "monospace"; font.pixelSize: 11 }
                        ListView {
                            Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                            model: engineClient.apiTokens
                            delegate: RowLayout {
                                width: ListView.view.width; height: 28
                                Text { color: "#A0A9BA"; text: modelData.name + " — Rol: " + modelData.role; Layout.fillWidth: true }
                                Button { text: modelData.revoked ? "Revocado" : "Revocar"; enabled: !modelData.revoked; onClicked: engineClient.sendPost("/api/v1/auth/tokens/revoke", JSON.stringify({ id: modelData.id })) }
                            }
                        }
                    }
                }
            }
        }

        // 3. BOTTOM STATUS BAR (100% real telemetry)
        Rectangle {
            Layout.fillWidth: true; height: 26; color: "#10131B"; border.color: "#293044"
            RowLayout {
                anchors.fill: parent; anchors.leftMargin: 12; anchors.rightMargin: 12; spacing: 18
                Text { text: "CPU: " + engineClient.cpuPercent + "%"; color: "#A0A9BA"; font.family: "monospace"; font.pixelSize: 11 }
                Text { text: "RAM: " + engineClient.ramPercent + "%"; color: "#A0A9BA"; font.family: "monospace"; font.pixelSize: 11 }
                Text { text: "Disco: " + engineClient.diskPercent + "%"; color: "#A0A9BA"; font.family: "monospace"; font.pixelSize: 11 }
                Text { text: "Audio: " + engineClient.audioBackend + " (" + engineClient.sampleRate + " Hz)"; color: "#22C55E"; font.family: "monospace"; font.pixelSize: 11 }
                Text { text: "Underruns: " + engineClient.underruns; color: "#A0A9BA"; font.family: "monospace"; font.pixelSize: 11 }
                Text { text: engineClient.recordingActive ? ("Grabando: " + fmtMs(engineClient.recordingMs, false)) : "Grabación: Inactiva"; color: engineClient.recordingActive ? "#EF4444" : "#A0A9BA"; font.family: "monospace"; font.pixelSize: 11 }
                Text { text: engineClient.lastError; color: "#EF4444"; font.pixelSize: 11 }
                Item { Layout.fillWidth: true }
                Text { text: "TwinCast v4.2.0 Pro (Qt6)"; color: "#6F7A8E"; font.pixelSize: 11 }
            }
        }
    }
}
