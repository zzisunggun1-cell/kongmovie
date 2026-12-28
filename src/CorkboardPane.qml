import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import KongMovie 1.0

Rectangle {
    id: pane
    objectName: "corkboardPane"

    property bool rightToLeft: false
    property bool focusNextCreated: false
    property bool hasNoteFocus: false

    signal closeRequested()

    color: theme.light ? Qt.darker(theme.background, 1.03) : Qt.darker(theme.background, 1.12)

    readonly property color dividerColor: theme.colors.selection || (theme.light ? "#d4d4d4" : "#303038")
    readonly property color mutedColor: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, theme.light ? 0.58 : 0.55)
    readonly property var paletteColors: ["#FFF3A8", "#FFD1DC", "#CBE8FF", "#CCF3D8", "#E6D6FF"]

    function createNoteAt(x, y) {
        pane.focusNextCreated = true
        backend.addNote(x, y)
        pane.focusNextCreated = false
    }

    // Left (or mirrored right) border separating corkboard from editor.
    Rectangle {
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        width: 1
        color: pane.dividerColor
        z: 5
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 1
        spacing: 0
        LayoutMirroring.enabled: pane.rightToLeft
        LayoutMirroring.childrenInherit: true

        // Corkboard header bar
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 36
            color: theme.light ? Qt.darker(theme.background, 1.04) : Qt.lighter(theme.background, 1.12)

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 8
                spacing: 6

                Label {
                    text: qsTr("Corkboard")
                    font.pixelSize: 12
                    font.bold: true
                    color: theme.foreground
                }

                Label {
                    visible: backend.noteCount > 0
                    text: Number(backend.noteCount).toLocaleString(Qt.locale(), 'f', 0)
                    font.pixelSize: 11
                    color: pane.mutedColor
                }

                Item { Layout.fillWidth: true }

                ToolButton {
                    objectName: "addNoteBtn"
                    implicitWidth: 26
                    implicitHeight: 26
                    padding: 0
                    focusPolicy: Qt.NoFocus
                    text: "+"
                    font.pixelSize: 15
                    onClicked: {
                        pane.focusNextCreated = true
                        backend.addNote(boardFlick.contentX + 120, boardFlick.contentY + 60)
                        pane.focusNextCreated = false
                    }
                    ToolTip.visible: hovered
                    ToolTip.delay: 400
                    ToolTip.text: qsTr("Add sticky note")
                }

                ToolButton {
                    objectName: "closeCorkboardBtn"
                    implicitWidth: 26
                    implicitHeight: 26
                    padding: 0
                    focusPolicy: Qt.NoFocus
                    text: "×"
                    font.pixelSize: 15
                    onClicked: pane.closeRequested()
                    ToolTip.visible: hovered
                    ToolTip.delay: 400
                    ToolTip.text: qsTr("Close corkboard")
                }
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: pane.dividerColor
            }
        }

        // Scrollable gridded corkboard canvas (10x width × 10x height = 9600 × 12000)
        Flickable {
            id: boardFlick
            objectName: "corkboardFlick"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: false

            contentWidth: Math.max(width, 9600, backend.notesMaxRight + 480)
            contentHeight: Math.max(height, 12000, backend.notesMaxBottom + 480)

            ScrollBar.vertical: ScrollBar {
                id: corkVBar
                objectName: "corkboardVScrollBar"
                policy: ScrollBar.AlwaysOn
                interactive: true
                hoverEnabled: true
                implicitWidth: 12
                padding: 2
                bottomPadding: 14
                contentItem: Rectangle {
                    implicitWidth: 8
                    radius: 4
                    color: corkVBar.pressed
                           ? theme.accent
                           : (corkVBar.hovered
                              ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.48)
                              : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.28))
                }
                background: Rectangle {
                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                }
            }

            ScrollBar.horizontal: ScrollBar {
                id: corkHBar
                objectName: "corkboardHScrollBar"
                policy: ScrollBar.AlwaysOn
                interactive: true
                hoverEnabled: true
                implicitHeight: 12
                padding: 2
                rightPadding: 14
                contentItem: Rectangle {
                    implicitHeight: 8
                    radius: 4
                    color: corkHBar.pressed
                           ? theme.accent
                           : (corkHBar.hovered
                              ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.48)
                              : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.28))
                }
                background: Rectangle {
                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                }
            }

            // Two-axis touchpad (horizontal + vertical with kinetic glide & 2-finger stop)
            // and direct zero-inertia mouse-wheel scrolling (Shift+Wheel for horizontal).
            SmoothScroller {
                id: boardScroller
                objectName: "corkboardScroller"
                target: boardFlick
                enabled: pane.visible
                horizontalEnabled: true
                contentScale: 1.0
            }

            Item {
                id: canvasRoot
                width: boardFlick.contentWidth
                height: boardFlick.contentHeight

                // Viewport-sized grid canvas anchored to scroll offset so a 9600×12000
                // corkboard stays crisp and lightweight without huge GPU textures.
                Canvas {
                    id: gridCanvas
                    x: boardFlick.contentX
                    y: boardFlick.contentY
                    width: Math.max(1, boardFlick.width)
                    height: Math.max(1, boardFlick.height)
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()

                    Connections {
                        target: boardFlick
                        function onContentXChanged() { gridCanvas.requestPaint() }
                        function onContentYChanged() { gridCanvas.requestPaint() }
                    }

                    Connections {
                        target: theme
                        function onChanged() { gridCanvas.requestPaint() }
                    }

                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        const step = 24
                        const majorStep = step * 5
                        const minor = theme.light ? "rgba(0,0,0,0.06)" : "rgba(255,255,255,0.055)"
                        const major = theme.light ? "rgba(0,0,0,0.12)" : "rgba(255,255,255,0.11)"

                        const originX = boardFlick.contentX
                        const originY = boardFlick.contentY
                        const firstX = Math.floor(originX / step) * step
                        const firstY = Math.floor(originY / step) * step

                        ctx.lineWidth = 1
                        for (let wx = firstX; wx <= originX + width + step; wx += step) {
                            const lx = wx - originX
                            ctx.strokeStyle = (wx % majorStep === 0) ? major : minor
                            ctx.beginPath()
                            ctx.moveTo(lx + 0.5, 0)
                            ctx.lineTo(lx + 0.5, height)
                            ctx.stroke()
                        }
                        for (let wy = firstY; wy <= originY + height + step; wy += step) {
                            const ly = wy - originY
                            ctx.strokeStyle = (wy % majorStep === 0) ? major : minor
                            ctx.beginPath()
                            ctx.moveTo(0, ly + 0.5)
                            ctx.lineTo(width, ly + 0.5)
                            ctx.stroke()
                        }
                    }
                }

                // Drag empty grid to pan across the large corkboard; double-click to add a sticky note.
                MouseArea {
                    id: boardMouse
                    objectName: "corkboardGridArea"
                    anchors.fill: parent
                    cursorShape: draggingPan ? Qt.ClosedHandCursor : Qt.ArrowCursor

                    property bool draggingPan: false
                    property real pressViewX: 0
                    property real pressViewY: 0
                    property real startContentX: 0
                    property real startContentY: 0

                    onPressed: (mouse) => {
                        boardScroller.stop()
                        const p = boardMouse.mapToItem(boardFlick, mouse.x, mouse.y)
                        pressViewX = p.x
                        pressViewY = p.y
                        startContentX = boardFlick.contentX
                        startContentY = boardFlick.contentY
                        draggingPan = false
                    }
                    onPositionChanged: (mouse) => {
                        if (!pressed)
                            return
                        const p = boardMouse.mapToItem(boardFlick, mouse.x, mouse.y)
                        const dx = p.x - pressViewX
                        const dy = p.y - pressViewY
                        if (!draggingPan && (Math.abs(dx) > 4 || Math.abs(dy) > 4))
                            draggingPan = true
                        if (draggingPan) {
                            const maxX = Math.max(0, boardFlick.contentWidth - boardFlick.width)
                            const maxY = Math.max(0, boardFlick.contentHeight - boardFlick.height)
                            boardFlick.contentX = Math.max(0, Math.min(maxX, startContentX - dx))
                            boardFlick.contentY = Math.max(0, Math.min(maxY, startContentY - dy))
                        }
                    }
                    onReleased: draggingPan = false
                    onCanceled: draggingPan = false
                    onDoubleClicked: (mouse) => {
                        pane.createNoteAt(mouse.x, mouse.y)
                    }
                }

                // Empty-state prompt
                Label {
                    visible: backend.noteCount === 0
                    x: boardFlick.contentX + Math.max(20, (boardFlick.width - implicitWidth) / 2)
                    y: boardFlick.contentY + Math.max(40, (boardFlick.height - implicitHeight) / 2)
                    text: qsTr("Double-click anywhere to add a note")
                    font.pixelSize: 12
                    color: pane.mutedColor
                }

                // Sticky note cards
                Repeater {
                    id: noteRepeater
                    model: backend.noteModel

                    delegate: Rectangle {
                        id: card
                        objectName: "noteCard_" + index

                        required property int index
                        required property string noteId
                        required property real noteX
                        required property real noteY
                        required property real noteWidth
                        required property real noteHeight
                        required property string noteTitle
                        required property string noteBody
                        required property string noteColor
                        required property int noteZ

                        property bool syncing: false
                        property bool ready: false

                        x: noteX
                        y: noteY
                        width: noteWidth
                        height: noteHeight
                        z: noteZ + (titleInput.activeFocus || bodyEdit.activeFocus ? 1000 : 0)
                        radius: Math.min(5, Math.max(2, theme.radius))
                        color: noteColor
                        border.color: Qt.darker(noteColor, 1.24)
                        border.width: 1

                        // Subtle drop-shadow outline under sticky note
                        Rectangle {
                            anchors.fill: parent
                            anchors.topMargin: 2
                            anchors.leftMargin: 2
                            anchors.rightMargin: -2
                            anchors.bottomMargin: -2
                            radius: parent.radius
                            color: theme.light ? Qt.rgba(0, 0, 0, 0.08) : Qt.rgba(0, 0, 0, 0.35)
                            z: -1
                        }

                        onNoteXChanged: if (!dragMouse.drag.active) x = noteX
                        onNoteYChanged: if (!dragMouse.drag.active) y = noteY
                        onNoteWidthChanged: if (!resizeMouse.pressed) width = noteWidth
                        onNoteHeightChanged: if (!resizeMouse.pressed) height = noteHeight

                        onNoteTitleChanged: {
                            if (titleInput.text !== noteTitle && !titleInput.inputMethodComposing) {
                                syncing = true
                                titleInput.text = noteTitle
                                syncing = false
                            }
                        }
                        onNoteBodyChanged: {
                            if (bodyEdit.text !== noteBody && !bodyEdit.inputMethodComposing) {
                                syncing = true
                                bodyEdit.text = noteBody
                                syncing = false
                            }
                        }

                        Component.onCompleted: {
                            syncing = true
                            titleInput.text = noteTitle
                            bodyEdit.text = noteBody
                            syncing = false
                            Qt.callLater(() => {
                                card.ready = true
                                card.ensureFitsContent()
                            })
                            if (pane.focusNextCreated)
                                Qt.callLater(() => titleInput.forceActiveFocus())
                        }

                        function ensureFitsContent() {
                            if (resizeMouse.pressed || card.syncing || !card.ready || bodyEdit.width < 40)
                                return
                            // Header (24) + title margins/divider (9) + body margins (15) + bottom pad (6) = 54
                            const titleH = Math.max(16, Math.ceil(titleInput.implicitHeight))
                            const bodyH = Math.ceil(bodyEdit.contentHeight)
                            const neededH = Math.ceil(54 + titleH + bodyH)
                            if (neededH > card.height + 1)
                                backend.resizeNote(card.noteId, card.width, neededH)
                        }

                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 0

                            // Sticky note header strip: drag handle + color swatches + delete button
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 24
                                topLeftRadius: card.radius
                                topRightRadius: card.radius
                                color: Qt.darker(card.noteColor, 1.07)

                                MouseArea {
                                    id: dragMouse
                                    anchors.fill: parent
                                    preventStealing: true
                                    cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                    drag.target: card
                                    drag.minimumX: 8
                                    drag.minimumY: 8
                                    drag.maximumX: Math.max(8, canvasRoot.width - card.width - 8)
                                    drag.maximumY: Math.max(8, canvasRoot.height - card.height - 8)
                                    onPressed: backend.bringNoteToFront(card.noteId)
                                    onReleased: backend.moveNote(card.noteId, card.x, card.y)
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 6
                                    anchors.rightMargin: 4
                                    spacing: 4

                                    // 5 sticky-note color swatches
                                    Repeater {
                                        model: pane.paletteColors
                                        delegate: Rectangle {
                                            required property string modelData
                                            Layout.preferredWidth: 10
                                            Layout.preferredHeight: 10
                                            radius: 5
                                            color: modelData
                                            border.color: card.noteColor.toLowerCase() === modelData.toLowerCase()
                                                          ? "#1E2026"
                                                          : Qt.rgba(0, 0, 0, 0.28)
                                            border.width: card.noteColor.toLowerCase() === modelData.toLowerCase() ? 1.5 : 1

                                            MouseArea {
                                                anchors.fill: parent
                                                anchors.margins: -2
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: backend.setNoteColor(card.noteId, modelData)
                                            }
                                        }
                                    }

                                    Item { Layout.fillWidth: true }

                                    Rectangle {
                                        objectName: "deleteNoteBtn_" + card.index
                                        Layout.preferredWidth: 18
                                        Layout.preferredHeight: 18
                                        radius: 3
                                        color: delMouse.containsMouse ? Qt.rgba(0, 0, 0, 0.12) : "transparent"

                                        Label {
                                            anchors.centerIn: parent
                                            text: "×"
                                            font.pixelSize: 13
                                            color: "#33353D"
                                        }

                                        MouseArea {
                                            id: delMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: backend.removeNote(card.noteId)
                                        }

                                        ToolTip.visible: delMouse.containsMouse
                                        ToolTip.delay: 400
                                        ToolTip.text: qsTr("Delete note")
                                    }
                                }
                            }

                            // Editable title line
                            TextInput {
                                id: titleInput
                                objectName: "noteTitle_" + card.index
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                Layout.rightMargin: 8
                                Layout.topMargin: 5
                                Layout.bottomMargin: 3
                                font.pixelSize: 12
                                font.bold: true
                                color: "#1E2026"
                                selectionColor: theme.accent
                                selectedTextColor: theme.accentForeground
                                selectByMouse: true
                                clip: true

                                onActiveFocusChanged: {
                                    pane.hasNoteFocus = activeFocus || bodyEdit.activeFocus
                                    if (activeFocus)
                                        backend.bringNoteToFront(card.noteId)
                                }
                                onTextChanged: {
                                    if (!card.syncing && text !== card.noteTitle)
                                        backend.updateNoteText(card.noteId, text, bodyEdit.text)
                                }
                                Keys.onReturnPressed: bodyEdit.forceActiveFocus()

                                Label {
                                    anchors.fill: parent
                                    visible: titleInput.text.length === 0 && !titleInput.inputMethodComposing
                                    text: qsTr("Note title")
                                    font: titleInput.font
                                    color: Qt.rgba(0.12, 0.13, 0.15, 0.42)
                                    elide: Text.ElideRight
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                Layout.rightMargin: 8
                                Layout.preferredHeight: 1
                                color: Qt.rgba(0, 0, 0, 0.10)
                            }

                            // Editable body area
                            Flickable {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                Layout.leftMargin: 8
                                Layout.rightMargin: 8
                                Layout.topMargin: 5
                                Layout.bottomMargin: 10
                                clip: true
                                contentWidth: width
                                contentHeight: Math.max(height, Math.ceil(bodyEdit.contentHeight))
                                boundsBehavior: Flickable.StopAtBounds

                                TextEdit {
                                    id: bodyEdit
                                    objectName: "noteBody_" + card.index
                                    width: Math.max(40, card.width - 16)
                                    height: Math.max(parent.height, Math.ceil(contentHeight))
                                    wrapMode: TextEdit.Wrap
                                    font.pixelSize: 12
                                    color: "#1E2026"
                                    selectionColor: theme.accent
                                    selectedTextColor: theme.accentForeground
                                    selectByMouse: true

                                    onActiveFocusChanged: {
                                        pane.hasNoteFocus = activeFocus || titleInput.activeFocus
                                        if (activeFocus)
                                            backend.bringNoteToFront(card.noteId)
                                    }
                                    onTextChanged: {
                                        if (!card.syncing && text !== card.noteBody)
                                            backend.updateNoteText(card.noteId, titleInput.text, text)
                                    }
                                    onContentHeightChanged: card.ensureFitsContent()

                                    Label {
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        visible: bodyEdit.text.length === 0 && !bodyEdit.inputMethodComposing
                                        text: qsTr("Write a note...")
                                        font: bodyEdit.font
                                        color: Qt.rgba(0.12, 0.13, 0.15, 0.42)
                                        wrapMode: Text.Wrap
                                    }
                                }
                            }
                        }

                        // Bottom-right corner resize grip
                        Item {
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            width: 14
                            height: 14

                            Canvas {
                                anchors.fill: parent
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.clearRect(0, 0, width, height)
                                    ctx.strokeStyle = "rgba(0,0,0,0.28)"
                                    ctx.lineWidth = 1.2
                                    ctx.beginPath()
                                    ctx.moveTo(4, 11); ctx.lineTo(11, 4)
                                    ctx.moveTo(8, 11); ctx.lineTo(11, 8)
                                    ctx.stroke()
                                }
                            }

                            MouseArea {
                                id: resizeMouse
                                anchors.fill: parent
                                preventStealing: true
                                cursorShape: Qt.SizeFDiagCursor
                                property real startX: 0
                                property real startY: 0
                                property real startW: 0
                                property real startH: 0

                                onPressed: (mouse) => {
                                    backend.bringNoteToFront(card.noteId)
                                    const pt = mapToItem(canvasRoot, mouse.x, mouse.y)
                                    startX = pt.x
                                    startY = pt.y
                                    startW = card.width
                                    startH = card.height
                                }
                                onPositionChanged: (mouse) => {
                                    if (!pressed)
                                        return
                                    const pt = mapToItem(canvasRoot, mouse.x, mouse.y)
                                    card.width = Math.max(150, Math.min(540, startW + (pt.x - startX)))
                                    card.height = Math.max(110, Math.min(2000, startH + (pt.y - startY)))
                                }
                                onReleased: backend.resizeNote(card.noteId, card.width, card.height)
                            }
                        }
                    }
                }
            }
        }
    }
}
