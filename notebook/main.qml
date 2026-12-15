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

    function addCell(code, kind, note, exec, blocks, atts) {
        cells.append({
            "code": code,
            "kind": kind ? kind : "main",
            "note": note ? note : "",
            "exec": exec ? exec : 0,
            "blocks": blocks ? JSON.stringify(blocks) : "",
            "attachments": atts ? JSON.stringify(atts) : "",
            "collapsed": false
        })
    }

    function parseJsonList(text) {
        if (!text || text.length === 0) return []
        try { return JSON.parse(text) } catch (e) { return [] }
    }

    function parseBlocks(text) { return parseJsonList(text) }
    function parseAtts(text) { return parseJsonList(text) }

    function isImageMime(mime) {
        return mime === "image/png" || mime === "image/jpeg" || mime === "image/svg+xml" ||
               mime === "image/gif" || mime === "image/webp"
    }

    // Rich mimes that Qt can render as rich text (plain kernel text goes
    // through the ANSI -> HTML converter).
    function isRichText(mime) {
        return mime === "text/html" || mime === undefined || mime === ""
    }

    function textFormat(mime) {
        if (mime === "text/markdown") return Text.MarkdownText
        if (mime === "text/x-python") return Text.RichText
        return isRichText(mime) ? Text.RichText : Text.PlainText
    }

    // Cheap Python highlighting: escape first (via the ANSI converter with no
    // escapes), then wrap whole keywords. Strings/comments are not parsed.
    function pythonHtml(code) {
        var html = ijr.AnsiHtml(code)
        var words = ["def", "class", "import", "from", "return", "if", "elif", "else",
                     "for", "while", "in", "not", "and", "or", "try", "except",
                     "finally", "with", "as", "pass", "raise", "lambda", "yield",
                     "None", "True", "False"]
        for (var i = 0; i < words.length; i++) {
            var re = new RegExp("\\b" + words[i] + "\\b", "g")
            html = html.replace(re, "<font color=\"#c792ea\">" + words[i] + "</font>")
        }
        return html
    }

    function padRight(s, n) {
        var r = s
        while (r.length < n) r = r + " "
        return r
    }

    // A simple CSV aligner: monospace columns padded to their widest cell.
    function csvTable(text) {
        var rows = text.split("\n")
        var grid = []
        var widths = []
        for (var r = 0; r < rows.length; r++) {
            if (rows[r].length === 0) { grid.push([]); continue }
            var cols = rows[r].split(",")
            grid.push(cols)
            for (var c = 0; c < cols.length; c++) {
                var w = Math.min(40, cols[c].length)
                if (widths[c] === undefined || w > widths[c]) widths[c] = w
            }
        }
        var out = []
        for (var i = 0; i < grid.length; i++) {
            var line = ""
            for (var k = 0; k < grid[i].length; k++) {
                if (k < grid[i].length - 1) line += padRight(grid[i][k], widths[k] + 2)
                else line += grid[i][k]
            }
            out.push(line)
        }
        return out.join("\n")
    }

    // What to display for one text block.
    function blockText(b) {
        if (b.m === "text/html" || b.m === "text/markdown") return b.s
        if (b.m === "application/json") {
            // Pretty-print when it is valid JSON, show it verbatim otherwise.
            try { return JSON.stringify(JSON.parse(b.s), null, 2) } catch (e) { return b.s }
        }
        if (b.m === "text/csv") return csvTable(b.s)
        if (b.m === "text/x-python") return pythonHtml(b.s)
        if (b.m === undefined || b.m === "") return ijr.AnsiHtml(b.s)
        return b.s          // text/latex, application/javascript: monospace
    }

    // What to display for a markdown attachment that is not an image.
    function attachmentText(a) {
        if (a.m === "text/html" || a.m === "text/markdown") return a.s
        if (a.m === "text/csv") return csvTable(a.s)
        if (a.m === "text/x-python") return pythonHtml(a.s)
        return "[" + a.m + "]\n" + a.s
    }

    // Long text blocks start truncated ("show all" expands them).
    function isLong(b) {
        return b.s.length > 2000 || b.s.split("\n").length > 20
    }

    // Write an image payload to a temp file and return an Image source.
    // png/jpeg payloads are base64, svg payloads are the XML text.
    function imageSource(payload, mime, name) {
        if (!isImageMime(mime)) return ""
        var path = ijr.SaveImage(payload, name.replace(/[^A-Za-z0-9_.-]/g, "_"), mime)
        return path.length > 0 ? "file://" + path : ""
    }

    // Markdown preview with inline attachments: ![alt](attachment:name)
    // becomes ![alt](file:///...png) (Qt renders file images). Only image
    // attachments can be inlined; the rest are shown under the preview.
    function inlineAttachments(code, attsText) {
        var atts = parseAtts(attsText)
        for (var i = 0; i < atts.length; i++) {
            var a = atts[i]
            if (!isImageMime(a.m)) continue
            var src = imageSource(a.s, a.m, "md-" + i + "-" + a.n)
            if (src.length === 0) continue
            code = code.split("](attachment:" + a.n + ")").join("](" + src + ")")
        }
        return code
    }

    // Attachments not inlined into the markdown preview.
    function attachmentList(code, attsText) {
        var atts = parseAtts(attsText)
        var rest = []
        for (var i = 0; i < atts.length; i++) {
            var a = atts[i]
            if (isImageMime(a.m) && code.indexOf("attachment:" + a.n) >= 0) continue
            rest.push(a)
        }
        return rest
    }

    // The cell keyboard commands act on (set when a cell's editor gets focus).
    property int focusedCell: 0

    function scrollToCell(i) {
        if (i < 0 || i >= cells.count) return
        cellList.positionViewAtIndex(i, ListView.Beginning)
    }

    // ---- running cells, one at a time, with streamed output ----
    // The kernel runs in another process: BeginCell starts a cell, a Timer
    // polls the streamed OUTPUT chunks and appends them, and the final
    // RESULT replaces them (it is the complete output).

    property int runningCell: -1
    property bool cellRunning: false
    property var runQueue: []
    property int advanceAfter: -1
    // Bounds for the live stream: each chunk is a scene-graph item, so a very
    // long output keeps only the newest chunks/bytes and shows a marker.
    property int streamChunkLimit: 300
    property int streamByteLimit: 262144
    property int streamBytes: 0
    property bool streamTruncated: false
    // The running cell's output: each streamed chunk becomes one item with its
    // already-rendered rich text, so a repaint never re-joins or re-converts
    // the whole output. Only one cell runs at a time.

    function rangeCells(from, to) {
        var r = []
        for (var i = from; i < to; i++) r.push(i)
        return r
    }

    function resetStream() {
        streamModel.clear()
        streamBytes = 0
        streamTruncated = false
    }

    // Append one rendered chunk, dropping the oldest while over a limit.
    function appendStreamChunk(raw, html) {
        streamModel.append({ "html": html, "bytes": raw.length })
        streamBytes = streamBytes + raw.length
        while (streamModel.count > 1 &&
               (streamModel.count > streamChunkLimit || streamBytes > streamByteLimit)) {
            var first = streamModel.get(0)
            streamBytes = streamBytes - first.bytes
            streamModel.remove(0)
            streamTruncated = true
        }
    }

    // Dev measurement (NOTEBOOK_STREAM_BENCH=n): the old per-poll full
    // concat of the buffer vs one join vs appending n rendered chunks.
    function benchStream(n) {
        var chunk = "the quick brown fox jumps over the lazy dog 0123456789\n"
        var t0 = Date.now()
        var text = ""
        for (var i = 0; i < n; i++) text = text + chunk
        var concatMs = Date.now() - t0

        var t1 = Date.now()
        var chunks = []
        for (var j = 0; j < n; j++) chunks.push(chunk)
        var joined = chunks.join("")
        var joinMs = Date.now() - t1

        var t2 = Date.now()
        var html = ""
        for (var k = 0; k < n; k++) html = html + ijr.AnsiHtml(chunk)
        var ansiMs = Date.now() - t2

        var t3 = Date.now()
        streamModel.clear()
        for (var m = 0; m < n; m++) streamModel.append({ "html": ijr.AnsiHtml(chunk) })
        var modelMs = Date.now() - t3

        // The old display path: re-join and re-convert everything each poll.
        // Capped so the benchmark stays short.
        var oldN = n > 300 ? 300 : n
        var t4 = Date.now()
        var oldHtml = ""
        for (var q = 1; q <= oldN; q++) oldHtml = ijr.AnsiHtml(chunks.slice(0, q).join(""))
        var oldMs = Date.now() - t4

        console.log("stream-bench n=" + n + " bytes=" + text.length +
                    " concat=" + concatMs + "ms join=" + joinMs + "ms ansi=" + ansiMs +
                    "ms model+ansi=" + modelMs + "ms old(" + oldN + ")=" + oldMs + "ms")
    }

    function startCell(i) {
        if (cellRunning || i < 0 || i >= cells.count) return false
        var cell = cells.get(i)
        if (cell.kind === "markdown") return false
        focusedCell = i
        runningCell = i
        cellRunning = true
        resetStream()
        ijr.AnsiStreamReset()
        cells.setProperty(i, "blocks", "")
        // The tag lets the history entry find this cell again.
        ijr.BeginCellAt(cell.code, cell.kind, i)
        if (ijr.CellBusy()) cellPoll.start()
        else pollCell()
        return true
    }

    function pollCell() {
        if (!cellRunning) return
        var i = runningCell
        var chunk = ijr.PollCell()
        // Render just this chunk and append one delegate: O(chunk), not
        // O(all output so far).
        if (chunk.length > 0) appendStreamChunk(chunk, ijr.AnsiStreamHtml(chunk))
        if (ijr.CellBusy()) return
        cellPoll.stop()
        stopWatch.stop()
        var out = ijr.CellResult()
        cells.setProperty(i, "blocks", out.length > 0 ? JSON.stringify([{ "t": "text", "s": out }]) : "")
        var m = /^\[(\d+)\]/.exec(out)
        if (m) cells.setProperty(i, "exec", parseInt(m[1]))
        resetStream()
        finishCell(i)
    }

    function finishCell(i) {
        cellRunning = false
        runningCell = -1
        refreshHistory()
        if (advanceAfter === i) {
            var next = Math.min(i + 1, cells.count - 1)
            focusedCell = next
            scrollToCell(next)
            advanceAfter = -1
        }
        pumpQueue()
    }

    function pumpQueue() {
        if (cellRunning) return
        while (runQueue.length > 0) {
            var i = runQueue.shift()
            if (i >= 0 && i < cells.count && cells.get(i).kind !== "markdown") {
                startCell(i)
                return
            }
        }
    }

    function enqueue(indices) {
        runQueue = runQueue.concat(indices)
        pumpQueue()
    }

    function runCell(i) {
        enqueue([i])
    }

    function runAbove(i) {
        enqueue(rangeCells(0, Math.min(i, cells.count)))
    }

    function runBelow(i) {
        enqueue(rangeCells(i + 1, cells.count))
    }

    // Shift+Enter: run the focused cell, then move to the next one.
    function runAndAdvance(i) {
        if (i < 0 || i >= cells.count || cells.get(i).kind === "markdown") return
        advanceAfter = i
        enqueue([i])
    }

    // Abandon a running cell / queue (restart, clear, open).
    function stopRunning() {
        cellPoll.stop()
        stopWatch.stop()
        cellRunning = false
        runningCell = -1
        runQueue = []
        advanceAfter = -1
        resetStream()
    }

    function checkCell(i) {
        if (i < 0 || i >= cells.count) return
        var cell = cells.get(i)
        if (cell.kind === "markdown") return
        var out = ijr.CheckCellAs(cell.code, cell.kind)
        cells.setProperty(i, "blocks", out.length > 0 ? JSON.stringify([{ "t": "text", "s": out }]) : "")
    }

    function runAll() {
        enqueue(rangeCells(0, cells.count))
    }

    // ---- executed-cell history (backed by the kernel) ----

    function refreshHistory() {
        historyModel.clear()
        var n = ijr.HistorySize()
        for (var i = 0; i < n; i++) {
            historyModel.append({
                "code": ijr.HistoryCode(i),
                "kind": ijr.HistoryKind(i),
                "exec": ijr.HistoryExec(i),
                "tag": ijr.HistoryTag(i)
            })
        }
    }

    function firstLine(text) {
        var ln = text.split("\n")[0]
        return ln.length > 64 ? ln.substring(0, 64) + "…" : ln
    }

    // Clicking a history entry scrolls to the cell it ran. Older entries may
    // have no (or a stale) tag: fall back to the first cell with that code.
    function gotoHistory(i) {
        if (i < 0 || i >= historyModel.count) return
        var e = historyModel.get(i)
        var target = e.tag
        // A tag can go stale when cells were removed or edited: fall back to
        // the first cell with the code the entry ran.
        if (target < 0 || target >= cells.count || cells.get(target).code !== e.code) {
            target = -1
            for (var k = 0; k < cells.count; k++) {
                if (cells.get(k).code === e.code) { target = k; break }
            }
        }
        if (target >= 0) {
            focusedCell = target
            scrollToCell(target)
        }
    }

    // Notebook file: "---cell--- <kind>[ exec=N]" then the code, followed by
    // the output blocks in order ("---out--- <JSON string>" for text,
    // "---img--- {mime,data}" for images) and "---att--- {name,mime,data}"
    // for markdown attachments.
    function serialize() {
        var parts = []
        for (var i = 0; i < cells.count; i++) {
            var c = cells.get(i)
            var head = "---cell--- " + c.kind
            if (c.exec > 0) head += " exec=" + c.exec
            var block = head + "\n" + c.code
            var blocks = parseBlocks(c.blocks)
            for (var k = 0; k < blocks.length; k++) {
                var b = blocks[k]
                if (b.t === "text") {
                    if (b.s.length === 0) continue
                    if (b.m === undefined || b.m === "") block += "\n---out--- " + JSON.stringify(b.s)
                    else block += "\n---out--- " + JSON.stringify({ "mime": b.m, "text": b.s })
                } else {
                    if (b.s.length === 0) continue
                    block += "\n---img--- " + JSON.stringify({ "mime": b.m, "data": b.s })
                }
            }
            var atts = parseAtts(c.attachments)
            for (var a = 0; a < atts.length; a++) {
                block += "\n---att--- " + JSON.stringify({ "name": atts[a].n, "mime": atts[a].m, "data": atts[a].s })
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
        var exec = 0
        var blocks = []
        var atts = []
        var started = false
        for (var i = 0; i < lines.length; i++) {
            var ln = lines[i]
            if (ln.indexOf("---cell---") === 0) {
                if (started) addLegacyCell(code.join("\n"), kind, legacy, exec, blocks, atts)
                var rest = ln.substring(10).trim()
                var parts = rest.length > 0 ? rest.split(" ") : []
                legacy = (parts.length === 0)   // old separator: no cell kind at all
                kind = (parts.length > 0 && (parts[0] === "main" || parts[0] === "markdown")) ? parts[0] : "normal"
                exec = 0
                for (var j = 1; j < parts.length; j++) {
                    if (parts[j].indexOf("exec=") === 0) exec = parseInt(parts[j].substring(5))
                }
                code = []
                blocks = []
                atts = []
                started = true
            } else if (started && kind !== "markdown" && ln.indexOf("---out--- ") === 0) {
                try {
                    var txt = JSON.parse(ln.substring(10))
                    if (typeof txt === "string") {
                        if (txt.length > 0) blocks.push({ "t": "text", "s": txt })
                    } else if (txt && txt.mime) {
                        blocks.push({ "t": "text", "m": txt.mime, "s": txt.text || "" })
                    }
                } catch (e) { code.push(ln) }
            } else if (started && kind !== "markdown" && ln.indexOf("---img--- ") === 0) {
                var img = ln.substring(10)
                try {
                    var im = JSON.parse(img)
                    blocks.push({ "t": "image", "m": im.mime || "image/png", "s": im.data || "" })
                } catch (e) {
                    blocks.push({ "t": "image", "m": "image/png", "s": img })   // old bare base64
                }
            } else if (started && ln.indexOf("---att--- ") === 0) {
                try {
                    var att = JSON.parse(ln.substring(10))
                    atts.push({ "n": att.name || "", "m": att.mime || "image/png", "s": att.data || "" })
                } catch (e) { code.push(ln) }
            } else {
                if (!started) started = true   // legacy file: no kind markers
                code.push(ln)
            }
        }
        if (started) addLegacyCell(code.join("\n"), kind, legacy, exec, blocks, atts)
        if (cells.count === 0) addCell("", "main")
    }

    // Old notebooks can hold a whole program with its own main(): keep it as
    // a Normal cell and warn instead of silently doing nothing on Run.
    function addLegacyCell(code, kind, legacy, exec, blocks, atts) {
        if (legacy) addCell(code, "normal", ijr.LegacyNote(code), exec, blocks, atts)
        else addCell(code, kind, "", exec, blocks, atts)
    }

    ListModel {
        id: cells
        Component.onCompleted: addCell("\"hello from the Ijr kernel\"\n", "main")
    }

    ListModel { id: historyModel }
    // Streamed output of the running cell: one rendered HTML chunk per item.
    ListModel { id: streamModel }

    // Polls the kernel while a cell runs, so streamed output shows up live.
    Timer {
        id: cellPoll
        interval: 30
        repeat: true
        onTriggered: root.pollCell()
    }

    // SIGINT only stops interpreted statements. If the cell is stuck in a
    // native call, kill the kernel after a grace period.
    Timer {
        id: stopWatch
        interval: 2500
        onTriggered: {
            if (root.cellRunning) status.text = ijr.ForceStopKernel()
        }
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
        var bench = ijr.Env("NOTEBOOK_STREAM_BENCH")
        if (bench.length > 0) {
            benchStream(parseInt(bench))
            Qt.quit()
            return
        }
        // NOTEBOOK_STREAM_PAINT=n fills the running cell with n rendered
        // chunks so QSG_RENDER_TIMING can measure the real frame cost.
        var paint = ijr.Env("NOTEBOOK_STREAM_PAINT")
        if (paint.length > 0) {
            var pn = parseInt(paint)
            var pchunk = "the quick brown fox jumps over the lazy dog 0123456789\n"
            runningCell = 0
            for (var pi = 0; pi < pn; pi++) appendStreamChunk(pchunk, ijr.AnsiHtml(pchunk))
        }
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

    // Shift+Enter / Ctrl+Enter are handled by the focused cell editor
    // (see its Keys.onPressed), so they act on that cell.
    Shortcut { sequence: "Ctrl+Shift+Return"; onActivated: root.runAll() }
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
        stopRunning()
        deserialize(text)
        ijr.ClearHistory()
        refreshHistory()
        focusedCell = 0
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
            ActionButton { text: "Clear"; onClicked: { root.stopRunning(); cells.clear(); root.addCell(""); ijr.ClearHistory(); root.refreshHistory() } }
            ActionButton { text: "⟲ Restart"; onClicked: { root.stopRunning(); status.text = ijr.RestartKernel(); root.refreshHistory() } }
            ActionButton {
                text: "■ Stop"
                visible: root.cellRunning
                onClicked: { status.text = ijr.InterruptKernel(); stopWatch.restart() }
            }
            ActionButton { text: "▶ Run all"; primary: true; onClicked: root.runAll() }
        }

        // ---- executed-cell history: newest first, click to jump to the cell ----
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? 64 : 0
            visible: historyModel.count > 0
            radius: 8
            color: root.panel
            border.width: 1
            border.color: root.line

            RowLayout {
                anchors.fill: parent
                anchors.margins: 8
                spacing: 8
                Text {
                    text: "History"
                    color: root.muted
                    font.pixelSize: 11
                    font.weight: Font.DemiBold
                }
                ListView {
                    id: historyList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    orientation: ListView.Horizontal
                    spacing: 6
                    clip: true
                    model: historyModel
                    delegate: Rectangle {
                        width: Math.min(230, histText.implicitWidth + 20)
                        height: historyList.height
                        radius: 6
                        color: histMouse.containsMouse ? "#202737" : "#171d29"
                        border.width: 1
                        border.color: "#2a3042"
                        Text {
                            id: histText
                            anchors.fill: parent
                            anchors.margins: 6
                            text: "[" + model.exec + "] " + root.firstLine(model.code)
                            color: root.txt
                            font.pixelSize: 11
                            font.family: "monospace"
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }
                        MouseArea {
                            id: histMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: root.gotoHistory(index)
                        }
                    }
                }
                ActionButton {
                    text: "⌫"
                    onClicked: { ijr.ClearHistory(); root.refreshHistory() }
                }
            }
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
                border.width: root.focusedCell === index ? 2 : 1
                border.color: model.kind === "main" ? root.accent
                            : (model.kind === "markdown" ? root.amber : root.accent2)
                property int cellIndex: index
                property string cellCode: model.code
                property string cellBlocks: model.blocks
                property string cellAtts: model.attachments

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
                        ActionButton {
                            text: "↑"
                            visible: index > 0
                            ToolTip.visible: hovered
                            ToolTip.text: "Run all cells above"
                            onClicked: { root.focusedCell = index; root.runAbove(index) }
                        }
                        ActionButton {
                            text: "↓"
                            visible: index < cells.count - 1
                            ToolTip.visible: hovered
                            ToolTip.text: "Run all cells below"
                            onClicked: { root.focusedCell = index; root.runBelow(index) }
                        }
                        Item { Layout.fillWidth: true }
                        ActionButton {
                            text: model.collapsed ? "▸ out" : "▾ out"
                            visible: model.kind !== "markdown"
                            onClicked: cells.setProperty(index, "collapsed", !model.collapsed)
                        }
                        ActionButton {
                            text: "⌫ out"
                            visible: model.kind !== "markdown"
                            onClicked: { cells.setProperty(index, "blocks", ""); cells.setProperty(index, "exec", 0) }
                        }
                        Text {
                            visible: root.runningCell === index
                            text: "● running"
                            color: root.accent2
                            font.pixelSize: 11
                        }
                        ActionButton { text: "Check"; visible: model.kind !== "markdown"; onClicked: root.checkCell(index) }
                        ActionButton { text: "▶ Run"; primary: true; visible: model.kind !== "markdown"; onClicked: { root.focusedCell = index; root.runCell(index) } }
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
                        onActiveFocusChanged: if (activeFocus) root.focusedCell = index
                        Keys.onPressed: function (event) {
                            if (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter) return
                            if (event.modifiers & Qt.ShiftModifier) {
                                root.runAndAdvance(index)
                                event.accepted = true
                            } else if (event.modifiers & Qt.ControlModifier) {
                                root.runCell(index)
                                event.accepted = true
                            }
                        }
                    }

                    // Markdown preview: Qt's Text.MarkdownText renders the
                    // common Markdown subset; attachment: images are inlined
                    // as file URLs where Qt can load them.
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
                            text: root.inlineAttachments(cellCode, cellAtts)
                            textFormat: Text.MarkdownText
                            color: "#f0e6c8"
                            font.pixelSize: 14
                            wrapMode: Text.Wrap
                        }
                    }

                    // Attachments not inlined into the preview: images are
                    // shown, text/html as rich text, the rest as monospace.
                    Repeater {
                        model: root.attachmentList(cellCode, cellAtts)
                        Column {
                            width: parent.width
                            spacing: 4
                            Text {
                                visible: !root.isImageMime(modelData.m)
                                width: parent.width
                                text: root.attachmentText(modelData)
                                textFormat: root.textFormat(modelData.m)
                                color: "#cfe9da"
                                font.family: "monospace"
                                font.pixelSize: 12
                                wrapMode: Text.Wrap
                            }
                            Image {
                                visible: root.isImageMime(modelData.m)
                                width: Math.min(parent.width, sourceSize.width > 0 ? sourceSize.width : parent.width)
                                height: visible ? Math.min(320, sourceSize.width > 0 ? width * sourceSize.height / sourceSize.width : 160) : 0
                                fillMode: Image.PreserveAspectFit
                                horizontalAlignment: Image.AlignLeft
                                source: visible ? root.imageSource(modelData.s, modelData.m, "att-" + cellIndex + "-" + index) : ""
                            }
                        }
                    }

                    // Output blocks in order: text and images interleaved.
                    Column {
                        Layout.fillWidth: true
                        spacing: 8
                        visible: !model.collapsed
                        // Live output of the running cell (the final RESULT
                        // replaces it, so nothing is shown twice).
                        Rectangle {
                            visible: root.runningCell === index && streamModel.count > 0
                            width: parent.width
                            height: streamColumn.implicitHeight + 16
                            radius: 6
                            color: "#0a0d13"
                            border.width: 1
                            border.color: "#1c2230"
                            Column {
                                id: streamColumn
                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 0
                                Text {
                                    visible: root.streamTruncated
                                    text: "… earlier output truncated (showing the last " + streamModel.count + " chunks)"
                                    color: root.muted
                                    font.pixelSize: 11
                                    font.family: "monospace"
                                }
                                Repeater {
                                    model: streamModel
                                    Text {
                                        width: streamColumn.width
                                        text: model.html
                                        textFormat: Text.RichText
                                        color: "#cfe9da"
                                        font.family: "monospace"
                                        font.pixelSize: 12
                                        wrapMode: Text.Wrap
                                    }
                                }
                            }
                        }
                        Repeater {
                            model: root.parseBlocks(cellBlocks)
                            Column {
                                id: blockColumn
                                width: parent.width
                                spacing: 4
                                property bool expanded: false
                                Rectangle {
                                    visible: modelData.t === "text"
                                    width: parent.width
                                    height: blockText.implicitHeight + 16
                                    radius: 6
                                    color: "#0a0d13"
                                    border.width: 1
                                    border.color: "#1c2230"
                                    Text {
                                        id: blockText
                                        anchors.fill: parent
                                        anchors.margins: 8
                                        // html stays html, plain text gets its
                                        // ANSI colors, the rest is monospace.
                                        text: root.blockText(modelData)
                                        textFormat: root.textFormat(modelData.m)
                                        color: modelData.s.indexOf("error") >= 0 ? "#ff9c9c" : "#cfe9da"
                                        font.family: "monospace"
                                        font.pixelSize: 12
                                        wrapMode: Text.Wrap
                                        maximumLineCount: blockColumn.expanded ? 0 : 20
                                        elide: Text.ElideRight
                                    }
                                }
                                Text {
                                    visible: modelData.t === "text" && root.isLong(modelData)
                                    text: blockColumn.expanded ? "▴ collapse" : "▾ show all (" + modelData.s.length + " chars)"
                                    color: root.muted
                                    font.pixelSize: 11
                                    MouseArea { anchors.fill: parent; onClicked: blockColumn.expanded = !blockColumn.expanded }
                                }
                                Image {
                                    visible: modelData.t === "image"
                                    width: Math.min(parent.width, sourceSize.width > 0 ? sourceSize.width : parent.width)
                                    height: visible ? Math.min(320, sourceSize.width > 0 ? width * sourceSize.height / sourceSize.width : 160) : 0
                                    fillMode: Image.PreserveAspectFit
                                    horizontalAlignment: Image.AlignLeft
                                    source: visible ? root.imageSource(modelData.s, modelData.m, "blk-" + cellIndex + "-" + index) : ""
                                }
                            }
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
            text: "Main = body of main() - Normal = top-level - Markdown = shown, not run - Shift+Enter runs and advances - Ctrl+Enter runs the focused cell - Ctrl+Shift+Enter runs all - Ctrl+N adds a cell - Ctrl+S saves"
            elide: Text.ElideRight
        }
    }
}
