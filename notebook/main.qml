import QtQuick 2.15
import QtQuick.Window 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

Window {
    id: root
    width: 1180
    height: 820
    minimumWidth: 900
    minimumHeight: 600
    visible: true
    title: "Ijr++ Notebook"
    color: bg

    property color bg: "#0e1016"
    property color panel: "#151a24"
    property color panel2: "#0b0e14"
    property color accent: "#7c5cff"
    property color accent2: "#3ddc97"
    property color amber: "#f2c46d"
    property color txt: "#e9ecf5"
    property color muted: "#8b91a4"
    property color line: "#232838"
    property string notebookPath: "notebook.ijrnb"

    function addCell(code, kind, note, output, exec, images) {
        cells.append({
            "code": code,
            "output": output ? output : "",
            "kind": kind ? kind : "main",
            "note": note ? note : "",
            "exec": exec ? exec : 0,
            "images": images ? images.join("\n") : ""
        })
    }

    // Save a base64 image next to the notebook and return an Image source.
    function pngSource(cellIndex, imgIndex, entry) {
        var tab = entry.indexOf("\t")
        var name = entry.substring(0, tab).replace(/[^A-Za-z0-9_.-]/g, "_")
        var data = entry.substring(tab + 1)
        var path = ijr.SavePng(data, "cell" + cellIndex + "-" + imgIndex + "-" + name)
        return path.length > 0 ? "file://" + path : ""
    }

    function runCell(i) {
        if (i < 0 || i >= cells.count) return
        var cell = cells.get(i)
        if (cell.kind === "markdown") return
        var out = ijr.RunCellAs(cell.code, cell.kind)
        cells.setProperty(i, "images", "")
        cells.setProperty(i, "output", out)
        var m = /^\[(\d+)\]/.exec(out)
        if (m) cells.setProperty(i, "exec", parseInt(m[1]))
    }

    function checkCell(i) {
        if (i < 0 || i >= cells.count) return
        var cell = cells.get(i)
        if (cell.kind === "markdown") return
        cells.setProperty(i, "images", "")
        cells.setProperty(i, "output", ijr.CheckCellAs(cell.code, cell.kind))
    }

    function runAll() {
        for (var i = 0; i < cells.count; i++) runCell(i)
    }

    // Notebook file: "---cell--- <kind>[ exec=N]" then the code, optionally
    // followed by "---out--- <JSON string>", "---img--- <base64>" (output
    // image) and "---att--- {name,data}" (markdown attachment) lines.
    function serialize() {
        var parts = []
        for (var i = 0; i < cells.count; i++) {
            var c = cells.get(i)
            var head = "---cell--- " + c.kind
            if (c.exec > 0) head += " exec=" + c.exec
            var block = head + "\n" + c.code
            if (c.output.length > 0) block += "\n---out--- " + JSON.stringify(c.output)
            var imgs = c.images.length > 0 ? c.images.split("\n") : []
            for (var k = 0; k < imgs.length; k++) {
                var entry = imgs[k]
                var tab = entry.indexOf("\t")
                var name = entry.substring(0, tab)
                var data = entry.substring(tab + 1)
                if (name.length === 0) block += "\n---img--- " + data
                else block += "\n---att--- " + JSON.stringify({ "name": name, "data": data })
            }
            parts.push(block)
        }
        return parts.join("\n")
    }

    function deserialize(text) {
        cells.clear()
        var lines = text.split("\n")
        var kind = "normal"
        var legacy = true
        var code = []
        var output = ""
        var exec = 0
        var images = []
        var started = false
        for (var i = 0; i < lines.length; i++) {
            var ln = lines[i]
            if (ln.indexOf("---cell---") === 0) {
                if (started) addLegacyCell(code.join("\n"), kind, legacy, output, exec, images)
                var rest = ln.substring(10).trim()
                var parts = rest.length > 0 ? rest.split(" ") : []
                legacy = (parts.length === 0)   // old separator: no cell kind at all
                kind = (parts.length > 0 && (parts[0] === "main" || parts[0] === "markdown")) ? parts[0] : "normal"
                exec = 0
                for (var j = 1; j < parts.length; j++) {
                    if (parts[j].indexOf("exec=") === 0) exec = parseInt(parts[j].substring(5))
                }
                code = []
                output = ""
                images = []
                started = true
            } else if (started && ln.indexOf("---out--- ") === 0) {
                try { output = JSON.parse(ln.substring(10)) } catch (e) { code.push(ln) }
            } else if (started && ln.indexOf("---img--- ") === 0) {
                images.push("\t" + ln.substring(10))
            } else if (started && ln.indexOf("---att--- ") === 0) {
                try {
                    var att = JSON.parse(ln.substring(10))
                    images.push((att.name || "") + "\t" + (att.data || ""))
                } catch (e) { code.push(ln) }
            } else {
                if (!started) started = true   // legacy file: no kind markers
                code.push(ln)
            }
        }
        if (started) addLegacyCell(code.join("\n"), kind, legacy, output, exec, images)
        if (cells.count === 0) addCell("", "main")
    }

    // Old notebooks can hold a whole program with its own main(): keep it as
    // a Normal cell and warn instead of silently doing nothing on Run.
    function addLegacyCell(code, kind, legacy, output, exec, images) {
        if (legacy) addCell(code, "normal", ijr.LegacyNote(code), output, exec, images)
        else addCell(code, kind, "", output, exec, images)
    }

    ListModel {
        id: cells
        Component.onCompleted: addCell("\"hello from the Ijr kernel\"\n", "main")
    }

    Timer {
        id: shotTimer
        interval: 400
        property string target
        onTriggered: root.contentItem.grabToImage(function (result) {
            result.saveToFile(target)
            Qt.quit()
        })
    }

    Component.onCompleted: {
        var shot = ijr.Env("NOTEBOOK_SHOT")
        if (shot.length > 0) {
            shotTimer.target = shot
            shotTimer.start()
        }
        var open = ijr.Env("NOTEBOOK_OPEN")
        if (open.length > 0) {
            notebookPath.text = open
            openNote()
        }
    }

    Shortcut { sequence: "Ctrl+Return"; onActivated: root.runAll() }
    Shortcut { sequence: "Ctrl+N"; onActivated: root.addCell("") }
    Shortcut { sequence: "Ctrl+S"; onActivated: saveNote() }

    function saveNote() {
        status.text = ijr.SaveNotebookAs(notebookPath.text, serialize())
    }

    function openNote() {
        var text = ijr.OpenNotebook(notebookPath.text)
        if (text.length === 0) {
            status.text = "cannot read " + notebookPath.text
            return
        }
        deserialize(text)
        status.text = "loaded " + notebookPath.text
    }

    component ActionButton: Button {
        id: b
        property bool primary: false
        padding: 10
        background: Rectangle {
            radius: 8
            color: b.primary ? (b.down ? "#6a4ce0" : (b.hovered ? "#8a6dff" : root.accent))
                             : (b.down ? "#1b2130" : (b.hovered ? "#202737" : "#171d29"))
            border.width: b.primary ? 0 : 1
            border.color: "#2a3042"
            Behavior on color { ColorAnimation { duration: 120 } }
        }
        contentItem: Text {
            text: b.text
            color: b.primary ? "white" : root.txt
            font.pixelSize: 13
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0; color: "#131628" }
            GradientStop { position: 1; color: "#0a0c12" }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
        spacing: 12

        // ---- header ----
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Rectangle {
                width: 42; height: 42; radius: 12
                gradient: Gradient {
                    GradientStop { position: 0; color: root.accent }
                    GradientStop { position: 1; color: "#4aa8ff" }
                }
                Text { anchors.centerIn: parent; text: "Ijr"; color: "white"; font.bold: true; font.pixelSize: 15 }
            }
            Column {
                Text { text: "Ijr++ Notebook"; color: root.txt; font.pixelSize: 20; font.weight: Font.Bold }
                Text { text: ijr.KernelInfo(); color: root.muted; font.pixelSize: 11 }
            }
            Item { Layout.fillWidth: true }
            TextField {
                id: notebookPath
                text: root.notebookPath
                Layout.preferredWidth: 240
                color: root.txt
                font.pixelSize: 12
                background: Rectangle { radius: 7; color: root.panel; border.width: 1; border.color: root.line }
                onEditingFinished: root.notebookPath = text
            }
            ActionButton { text: "Open"; onClicked: openNote() }
            ActionButton { text: "Save"; onClicked: saveNote() }
            ActionButton { text: "＋ Cell"; onClicked: root.addCell("") }
            ActionButton { text: "Clear"; onClicked: { cells.clear(); root.addCell("") } }
            ActionButton { text: "⟲ Restart"; onClicked: status.text = ijr.RestartKernel() }
            ActionButton { text: "▶ Run all"; primary: true; onClicked: root.runAll() }
        }

        // ---- cells ----
        ListView {
            id: cellList
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: cells
            spacing: 12
            clip: true

            delegate: Rectangle {
                width: ListView.view.width - 8
                height: cellColumn.implicitHeight + 24
                radius: 10
                color: root.panel2
                border.width: 1
                border.color: model.kind === "main" ? root.accent
                            : (model.kind === "markdown" ? root.amber : root.accent2)
                property int cellIndex: index
                property string cellImages: model.images

                ColumnLayout {
                    id: cellColumn
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8

                    RowLayout {
                        spacing: 8
                        Rectangle {
                            width: 8; height: 8; radius: 4
                            color: model.kind === "main" ? root.accent
                                 : (model.kind === "markdown" ? root.amber : root.accent2)
                        }
                        Text { text: "Cell " + (index + 1); color: root.muted; font.pixelSize: 12; font.weight: Font.DemiBold }
                        ActionButton {
                            text: "Main"
                            primary: model.kind === "main"
                            onClicked: cells.setProperty(index, "kind", "main")
                        }
                        ActionButton {
                            text: "Normal"
                            primary: model.kind === "normal"
                            onClicked: cells.setProperty(index, "kind", "normal")
                        }
                        ActionButton {
                            text: "Markdown"
                            primary: model.kind === "markdown"
                            onClicked: cells.setProperty(index, "kind", "markdown")
                        }
                        Item { Layout.fillWidth: true }
                        ActionButton { text: "Check"; visible: model.kind !== "markdown"; onClicked: root.checkCell(index) }
                        ActionButton { text: "▶ Run"; primary: true; visible: model.kind !== "markdown"; onClicked: root.runCell(index) }
                        ActionButton {
                            text: "✕"
                            onClicked: {
                                if (cells.count > 1) cells.remove(index)
                                else cells.setProperty(index, "code", "")
                            }
                        }
                    }

                    Text {
                        visible: model.note.length > 0
                        Layout.fillWidth: true
                        text: "⚠ " + model.note
                        color: root.amber
                        font.pixelSize: 11
                        wrapMode: Text.Wrap
                    }

                    TextArea {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(64, Math.min(220, contentHeight + 16))
                        text: model.code
                        color: "#dbe2f0"
                        font.family: "monospace"
                        font.pixelSize: 13
                        wrapMode: TextEdit.NoWrap
                        selectByMouse: true
                        selectionColor: root.accent
                        background: Rectangle {
                            radius: 6
                            color: "#0a0d13"
                            border.width: 1
                            border.color: model.kind === "markdown" ? root.amber : "#1c2230"
                        }
                        onTextChanged: if (model.code !== text) { model.code = text; cells.setProperty(index, "note", "") }
                    }

                    // Markdown preview: Qt's Text.MarkdownText renders the
                    // common Markdown subset (headings, emphasis, links, code).
                    Rectangle {
                        visible: model.kind === "markdown"
                        Layout.fillWidth: true
                        Layout.preferredHeight: preview.implicitHeight + 16
                        radius: 6
                        color: "#12100a"
                        border.width: 1
                        border.color: "#3a3220"
                        Text {
                            id: preview
                            anchors.fill: parent
                            anchors.margins: 8
                            // attachment: images are shown below the preview
                            text: model.code.replace(/!\[([^\]]*)\]\(attachment:[^)]*\)/g, "")
                            textFormat: Text.MarkdownText
                            color: "#f0e6c8"
                            font.pixelSize: 14
                            wrapMode: Text.Wrap
                        }
                    }

                    Rectangle {
                        visible: model.kind !== "markdown" && model.output.length > 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(28, Math.min(240, outText.implicitHeight + 16))
                        radius: 6
                        color: "#0a0d13"
                        border.width: 1
                        border.color: "#1c2230"
                        Text {
                            id: outText
                            anchors.fill: parent
                            anchors.margins: 8
                            // ANSI escapes become rich text colors; everything
                            // else is HTML-escaped by AnsiHtml.
                            text: ijr.AnsiHtml(model.output)
                            textFormat: Text.RichText
                            color: model.output.indexOf("error") >= 0 ? "#ff9c9c" : "#cfe9da"
                            font.family: "monospace"
                            font.pixelSize: 12
                            wrapMode: Text.Wrap
                        }
                    }

                    // Image outputs (and markdown attachments): each entry is
                    // "<name>\t<base64 png>" and is written to a temp file.
                    Repeater {
                        model: cellImages.length > 0 ? cellImages.split("\n") : []
                        Image {
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(320, implicitHeight)
                            fillMode: Image.PreserveAspectFit
                            horizontalAlignment: Image.AlignLeft
                            source: root.pngSource(cellIndex, index, modelData)
                        }
                    }
                }
            }
        }

        // ---- status ----
        Text {
            id: status
            Layout.fillWidth: true
            color: root.muted
            font.pixelSize: 11
            text: "Main = body of main() - Normal = top-level - Markdown = shown, not run - Ctrl+Enter runs all - Ctrl+N adds a cell - Ctrl+S saves"
            elide: Text.ElideRight
        }
    }
}
