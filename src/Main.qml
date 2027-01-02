import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import KongMovie 1.0

ApplicationWindow {
    id: win
    width: 1180
    height: 760
    minimumWidth: 780
    minimumHeight: 520
    visible: true
    title: (backend.dirty ? "• " : "") + backend.fileName + " — " + qsTr("KongMovie")
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color chromeColor: theme.light ? Qt.darker(theme.background, 1.04) : Qt.lighter(theme.background, 1.15)
    readonly property color paperColor: theme.light ? "#FFFFFF" : Qt.lighter(theme.background, 1.08)
    readonly property color dividerColor: theme.colors.selection || (theme.light ? "#d8d8d8" : "#2f2f35")
    readonly property color mutedColor: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, theme.light ? 0.62 : 0.60)

    property int mode: 0 // 0 = Editor, 1 = Print Preview
    property int previewPage: 0
    property string pendingAction: ""
    property bool findBarOpen: false
    property bool replaceRowVisible: false
    readonly property bool findHasFocus: findInput.activeFocus || replaceInput.activeFocus

    readonly property bool modalOpen: helpPopup.opened || titleDialog.opened || synopsisDialog.opened || unsavedDialog.opened || pageNumberPopup.opened || themeModePopup.opened || spellCheckPopup.opened

    function openFindBar(showReplace) {
        if (win.mode !== 0)
            win.mode = 0
        win.findBarOpen = true
        if (showReplace)
            win.replaceRowVisible = true
        Qt.callLater(() => {
            if (showReplace && findInput.text.length > 0) {
                replaceInput.forceActiveFocus()
                replaceInput.selectAll()
            } else {
                findInput.forceActiveFocus()
                findInput.selectAll()
            }
        })
    }

    function closeFindBar() {
        if (!win.findBarOpen)
            return
        const targetBlock = backend.findActiveBlock >= 0 ? backend.findActiveBlock : backend.activeBlock
        const targetCursor = backend.findActiveStart >= 0 ? backend.findActiveStart : -1
        win.findBarOpen = false
        backend.clearFind()
        Qt.callLater(() => backend.requestFocus(targetBlock, targetCursor))
    }

    component PopupFrame: Rectangle {
        color: theme.background
        border.color: theme.light ? Qt.rgba(0, 0, 0, 0.24) : Qt.rgba(1, 1, 1, 0.16)
        border.width: 1
        radius: theme.radius
        antialiasing: true

        Rectangle {
            anchors.fill: parent
            anchors.margins: -12
            anchors.topMargin: -9
            anchors.bottomMargin: -15
            radius: parent.radius + 10
            antialiasing: true
            color: theme.light ? Qt.rgba(0, 0, 0, 0.045) : Qt.rgba(0, 0, 0, 0.14)
            z: -3
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: -6
            anchors.topMargin: -4
            anchors.bottomMargin: -8
            radius: parent.radius + 5
            antialiasing: true
            color: theme.light ? Qt.rgba(0, 0, 0, 0.08) : Qt.rgba(0, 0, 0, 0.24)
            z: -2
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: -2
            anchors.topMargin: -1
            anchors.bottomMargin: -3
            radius: parent.radius + 2
            antialiasing: true
            color: theme.light ? Qt.rgba(0, 0, 0, 0.13) : Qt.rgba(0, 0, 0, 0.38)
            z: -1
        }
    }

    component AppDialog: Dialog {
        anchors.centerIn: Overlay.overlay
        modal: true
        dim: false
        Material.roundedScale: theme.radius
        background: PopupFrame {}
        Component.onCompleted: {
            if (header && header.background)
                header.background.visible = false
            if (footer && footer.background)
                footer.background.visible = false
        }
    }

    function goToPreviewPage(pageIdx, instant) {
        const count = Math.max(1, backend.previewPageCount)
        const target = Math.max(0, Math.min(count - 1, pageIdx))
        win.previewPage = target
        previewList.scrollToPage(target, instant === true)
    }

    onModeChanged: {
        if (mode === 1) {
            editorScroller.stop()
            Qt.callLater(() => {
                previewList.scrollToPage(win.previewPage, true)
                previewList.forceActiveFocus()
            })
        } else {
            previewScroller.stop()
            Qt.callLater(() => backend.requestFocus(backend.activeBlock, -1))
        }
    }

    function guardUnsaved(actionName) {
        if (!backend.dirty) {
            runAction(actionName)
            return
        }
        pendingAction = actionName
        unsavedDialog.open()
    }

    function runAction(actionName) {
        if (actionName === "new") {
            blockList.captureViewState()
            backend.flushEditorViewState()
            win.closeFindBar()
            win.mode = 0
            backend.newDocument()
        } else if (actionName === "open") {
            blockList.captureViewState()
            backend.flushEditorViewState()
            backend.openWithDialog()
        } else if (actionName === "quit") {
            blockList.captureViewState()
            backend.flushEditorViewState()
            Qt.quit()
        }
    }

    function elementLabel(typeInt) {
        switch (typeInt) {
        case 0: return qsTr("Scene")
        case 1: return qsTr("Action")
        case 2: return qsTr("Character")
        case 3: return qsTr("Parenthetical")
        case 4: return qsTr("Dialogue")
        case 5: return qsTr("Transition")
        default: return qsTr("Action")
        }
    }

    function nextHintText(typeInt) {
        switch (typeInt) {
        case 0: return qsTr("Enter: Action  ·  Tab: Transition")
        case 1: return qsTr("Enter: Action  ·  Tab: Character")
        case 2: return qsTr("Enter: Dialogue  ·  Tab: Parenthetical")
        case 3: return qsTr("Enter: Dialogue  ·  Tab: Dialogue")
        case 4: return qsTr("Enter: Action  ·  Tab: Character")
        case 5: return qsTr("Enter: Scene  ·  Tab: Scene")
        default: return ""
        }
    }

    // Clamp preview page when document shrinks, and scroll editor to active Find match.
    Connections {
        target: backend
        function onPreviewChanged() {
            if (win.previewPage >= backend.previewPageCount)
                win.goToPreviewPage(Math.max(0, backend.previewPageCount - 1), true)
        }
        function onFindChanged() {
            if (win.findBarOpen && backend.findActiveBlock >= 0 && win.mode === 0)
                blockList.positionViewAtIndex(backend.findActiveBlock, ListView.Center)
        }
    }

    onClosing: (close) => {
        blockList.captureViewState()
        backend.flushEditorViewState()
        if (backend.dirty && pendingAction !== "forceQuit") {
            close.accepted = false
            pendingAction = "quit"
            unsavedDialog.open()
        }
    }

    // Keyboard shortcuts (Ctrl-based because users type inside the editor).
    // StandardKey.HelpContents already includes F1 on Linux, so don't register F1 twice.
    Shortcut { sequences: [StandardKey.HelpContents, "Ctrl+?"]; onActivated: helpPopup.opened ? helpPopup.close() : helpPopup.open() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.guardUnsaved("quit") }
    Shortcut { sequence: "Ctrl+N"; onActivated: win.guardUnsaved("new") }
    Shortcut { sequence: "Ctrl+O"; onActivated: win.guardUnsaved("open") }
    Shortcut { sequence: "Ctrl+S"; onActivated: backend.saveWithDialog() }
    Shortcut { sequence: "Ctrl+Shift+S"; onActivated: backend.saveAsWithDialog() }
    Shortcut { sequence: "Ctrl+E"; onActivated: backend.exportPdfWithDialog() }
    Shortcut { sequence: "Ctrl+Shift+E"; onActivated: backend.exportHwpxWithDialog() }
    Shortcut { sequences: ["Ctrl+P", "Ctrl+Shift+P"]; onActivated: win.mode = (win.mode === 0 ? 1 : 0) }
    Shortcut { sequence: "Ctrl+Shift+F"; onActivated: backend.toggleFormat() }
    Shortcut { sequence: "Ctrl+B"; onActivated: backend.showNavigator = !backend.showNavigator }
    Shortcut { sequence: "Ctrl+M"; onActivated: backend.showCorkboard = !backend.showCorkboard }
    Shortcut { sequence: "Ctrl+I"; onActivated: synopsisDialog.opened ? synopsisDialog.close() : synopsisDialog.open() }
    Shortcut { sequence: "Ctrl+T"; onActivated: titleDialog.open() }
    Shortcut { sequence: "Ctrl+F"; enabled: !win.modalOpen; onActivated: win.openFindBar(false) }
    Shortcut { sequence: "Ctrl+H"; enabled: !win.modalOpen; onActivated: win.openFindBar(true) }
    Shortcut { sequence: "F3"; enabled: win.findBarOpen && !win.modalOpen; onActivated: backend.findNext() }
    Shortcut { sequence: "Shift+F3"; enabled: win.findBarOpen && !win.modalOpen; onActivated: backend.findPrevious() }
    Shortcut { sequence: "Escape"; enabled: win.findBarOpen && !win.modalOpen; onActivated: win.closeFindBar() }
    Shortcut { sequences: ["Ctrl++", "Ctrl+="]; onActivated: backend.increaseFontSize() }
    Shortcut { sequence: "Ctrl+-"; onActivated: backend.decreaseFontSize() }
    Shortcut { sequence: "Ctrl+0"; onActivated: backend.resetFontSize() }
    Shortcut { sequences: [StandardKey.Undo]; enabled: !win.modalOpen && !win.findHasFocus; onActivated: { backend.allSelected = false; backend.undo() } }
    Shortcut { sequences: [StandardKey.Redo]; enabled: !win.modalOpen && !win.findHasFocus; onActivated: { backend.allSelected = false; backend.redo() } }
    Shortcut { sequences: [StandardKey.SelectAll, "Meta+A"]; enabled: !win.modalOpen && !corkboardPane.hasNoteFocus && !win.findHasFocus; onActivated: backend.allSelected = true }
    Shortcut { sequences: [StandardKey.Copy, "Meta+C"]; enabled: !win.modalOpen && !corkboardPane.hasNoteFocus && !win.findHasFocus && backend.allSelected; onActivated: backend.copyAllBody() }
    Shortcut { sequences: [StandardKey.Cut, "Meta+X"]; enabled: !win.modalOpen && !corkboardPane.hasNoteFocus && !win.findHasFocus && backend.allSelected && win.mode === 0; onActivated: backend.cutAllBody() }
    Shortcut { sequence: "Escape"; enabled: !win.modalOpen && !win.findBarOpen && !corkboardPane.hasNoteFocus && backend.allSelected; onActivated: backend.allSelected = false }
    Shortcut { sequence: "Ctrl+1"; enabled: !win.modalOpen; onActivated: backend.setBlockType(backend.activeBlock, 0) }
    Shortcut { sequence: "Ctrl+2"; enabled: !win.modalOpen; onActivated: backend.setBlockType(backend.activeBlock, 1) }
    Shortcut { sequence: "Ctrl+3"; enabled: !win.modalOpen; onActivated: backend.setBlockType(backend.activeBlock, 2) }
    Shortcut { sequence: "Ctrl+4"; enabled: !win.modalOpen; onActivated: backend.setBlockType(backend.activeBlock, 3) }
    Shortcut { sequence: "Ctrl+5"; enabled: !win.modalOpen; onActivated: backend.setBlockType(backend.activeBlock, 4) }
    Shortcut { sequence: "Ctrl+6"; enabled: !win.modalOpen; onActivated: backend.setBlockType(backend.activeBlock, 5) }
    Shortcut {
        sequence: "Left"
        enabled: win.mode === 1 && !win.modalOpen
        onActivated: win.goToPreviewPage(win.previewPage + (win.rightToLeft ? 1 : -1), false)
    }
    Shortcut {
        sequence: "Right"
        enabled: win.mode === 1 && !win.modalOpen
        onActivated: win.goToPreviewPage(win.previewPage + (win.rightToLeft ? -1 : 1), false)
    }
    Shortcut {
        sequences: ["Up", "PageUp"]
        enabled: win.mode === 1 && !win.modalOpen
        onActivated: win.goToPreviewPage(win.previewPage - 1, false)
    }
    Shortcut {
        sequences: ["Down", "PageDown"]
        enabled: win.mode === 1 && !win.modalOpen
        onActivated: win.goToPreviewPage(win.previewPage + 1, false)
    }
    Shortcut {
        sequence: "Home"
        enabled: win.mode === 1 && !win.modalOpen
        onActivated: win.goToPreviewPage(0, false)
    }
    Shortcut {
        sequence: "End"
        enabled: win.mode === 1 && !win.modalOpen
        onActivated: win.goToPreviewPage(backend.previewPageCount - 1, false)
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Top toolbar
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 48
                color: win.chromeColor

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 8

                    ToolButton {
                        objectName: "toggleNavButton"
                        implicitWidth: 32
                        implicitHeight: 32
                        padding: 0
                        focusPolicy: Qt.NoFocus
                        text: "☰"
                        onClicked: backend.showNavigator = !backend.showNavigator
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Toggle scene navigator (Ctrl+B)")
                    }

                    // Document title & dirty marker
                    RowLayout {
                        spacing: 6

                        Rectangle {
                            Layout.preferredWidth: 7
                            Layout.preferredHeight: 7
                            radius: 4
                            color: theme.accent
                            visible: backend.dirty
                        }
                        Label {
                            Layout.maximumWidth: 190
                            text: backend.fileName
                            font.pixelSize: 13
                            font.bold: true
                            elide: Text.ElideMiddle
                            horizontalAlignment: Text.AlignLeft
                        }
                    }

                    // Theme switch: Light / Dark / System
                    Rectangle {
                        id: themeModeBtn
                        objectName: "themeModeBtn"
                        Layout.preferredHeight: 28
                        Layout.preferredWidth: themeModeBtnRow.implicitWidth + 16
                        radius: Math.min(4, theme.radius)
                        color: themeModePopup.opened
                            ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.12)
                            : (themeModeMouse.containsMouse
                                ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                : theme.background)
                        border.color: win.dividerColor

                        RowLayout {
                            id: themeModeBtnRow
                            anchors.centerIn: parent
                            spacing: 5

                            // Minimal monochrome indicator: ring (Light), filled (Dark), split (System)
                            Rectangle {
                                Layout.preferredWidth: 10
                                Layout.preferredHeight: 10
                                radius: 5
                                color: theme.themeMode === 2 ? theme.foreground : "transparent"
                                border.color: theme.foreground
                                border.width: 1.4

                                Rectangle {
                                    visible: theme.themeMode === 0
                                    anchors.top: parent.top
                                    anchors.bottom: parent.bottom
                                    anchors.left: parent.left
                                    width: parent.width / 2
                                    topLeftRadius: parent.radius
                                    bottomLeftRadius: parent.radius
                                    color: theme.foreground
                                }
                            }

                            Label {
                                objectName: "themeModeLabel"
                                text: theme.themeMode === 1 ? qsTr("Light")
                                    : (theme.themeMode === 2 ? qsTr("Dark") : qsTr("System"))
                                font.pixelSize: 11
                                color: theme.foreground
                            }

                            Label {
                                text: "▾"
                                font.pixelSize: 10
                                color: win.mutedColor
                            }
                        }

                        MouseArea {
                            id: themeModeMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: themeModePopup.opened ? themeModePopup.close() : themeModePopup.open()
                        }

                        ToolTip.visible: themeModeMouse.containsMouse && !themeModePopup.opened
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Theme")

                        Popup {
                            id: themeModePopup
                            objectName: "themeModePopup"
                            y: parent.height + 6
                            x: win.rightToLeft ? Math.min(0, parent.width - implicitWidth) : 0
                            padding: 6
                            focus: true
                            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                            background: PopupFrame {}

                            ColumnLayout {
                                spacing: 2
                                LayoutMirroring.enabled: win.rightToLeft
                                LayoutMirroring.childrenInherit: true

                                Repeater {
                                    model: [
                                        { mode: 1, name: "themeLightBtn", label: qsTr("Light") },
                                        { mode: 2, name: "themeDarkBtn", label: qsTr("Dark") },
                                        { mode: 0, name: "themeSystemBtn", label: qsTr("System") }
                                    ]

                                    delegate: Rectangle {
                                        required property var modelData
                                        objectName: modelData.name
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 104
                                        Layout.preferredHeight: 30
                                        radius: Math.min(4, theme.radius)
                                        color: theme.themeMode === modelData.mode
                                            ? theme.accent
                                            : (optionMouse.containsMouse
                                                ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                                : "transparent")

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 10
                                            spacing: 8

                                            Rectangle {
                                                Layout.preferredWidth: 10
                                                Layout.preferredHeight: 10
                                                radius: 5
                                                color: modelData.mode === 2
                                                    ? (theme.themeMode === modelData.mode ? theme.accentForeground : theme.foreground)
                                                    : "transparent"
                                                border.color: theme.themeMode === modelData.mode ? theme.accentForeground : theme.foreground
                                                border.width: 1.4

                                                Rectangle {
                                                    visible: modelData.mode === 0
                                                    anchors.top: parent.top
                                                    anchors.bottom: parent.bottom
                                                    anchors.left: parent.left
                                                    width: parent.width / 2
                                                    topLeftRadius: parent.radius
                                                    bottomLeftRadius: parent.radius
                                                    color: theme.themeMode === modelData.mode ? theme.accentForeground : theme.foreground
                                                }
                                            }

                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.label
                                                font.pixelSize: 12
                                                font.bold: theme.themeMode === modelData.mode
                                                color: theme.themeMode === modelData.mode ? theme.accentForeground : theme.foreground
                                                horizontalAlignment: Text.AlignLeft
                                            }
                                        }

                                        MouseArea {
                                            id: optionMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                theme.themeMode = modelData.mode
                                                themeModePopup.close()
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    // Format switch: Hollywood / Korean
                    Rectangle {
                        Layout.preferredHeight: 30
                        Layout.preferredWidth: formatRow.implicitWidth + 6
                        radius: Math.min(4, theme.radius)
                        color: theme.background
                        border.color: win.dividerColor

                        RowLayout {
                            id: formatRow
                            anchors.fill: parent
                            anchors.margins: 3
                            spacing: 2

                            Rectangle {
                                objectName: "hollywoodFormatBtn"
                                Layout.fillHeight: true
                                Layout.preferredWidth: hollywoodLabel.implicitWidth + 22
                                radius: Math.min(3, theme.radius)
                                color: backend.format === 0 ? theme.accent : (hollywoodMouse.containsMouse ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08) : "transparent")

                                Label {
                                    id: hollywoodLabel
                                    anchors.centerIn: parent
                                    text: qsTr("Hollywood")
                                    font.pixelSize: 11
                                    font.bold: backend.format === 0
                                    color: backend.format === 0 ? theme.accentForeground : theme.foreground
                                }
                                MouseArea {
                                    id: hollywoodMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: backend.format = 0
                                }
                            }
                            Rectangle {
                                objectName: "koreanFormatBtn"
                                Layout.fillHeight: true
                                Layout.preferredWidth: koreanLabel.implicitWidth + 22
                                radius: Math.min(3, theme.radius)
                                color: backend.format === 1 ? theme.accent : (koreanMouse.containsMouse ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08) : "transparent")

                                Label {
                                    id: koreanLabel
                                    anchors.centerIn: parent
                                    text: qsTr("Korean")
                                    font.pixelSize: 11
                                    font.bold: backend.format === 1
                                    color: backend.format === 1 ? theme.accentForeground : theme.foreground
                                }
                                MouseArea {
                                    id: koreanMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: backend.format = 1
                                }
                            }
                        }
                    }

                    // View mode switch: Write / Preview
                    Rectangle {
                        Layout.preferredHeight: 30
                        Layout.preferredWidth: modeRow.implicitWidth + 6
                        radius: Math.min(4, theme.radius)
                        color: theme.background
                        border.color: win.dividerColor

                        RowLayout {
                            id: modeRow
                            anchors.fill: parent
                            anchors.margins: 3
                            spacing: 2

                            Rectangle {
                                objectName: "editModeBtn"
                                Layout.fillHeight: true
                                Layout.preferredWidth: editLabel.implicitWidth + 22
                                radius: Math.min(3, theme.radius)
                                color: win.mode === 0 ? theme.accent : (editMouse.containsMouse ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08) : "transparent")

                                Label {
                                    id: editLabel
                                    anchors.centerIn: parent
                                    text: qsTr("Write")
                                    font.pixelSize: 11
                                    font.bold: win.mode === 0
                                    color: win.mode === 0 ? theme.accentForeground : theme.foreground
                                }
                                MouseArea {
                                    id: editMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    onClicked: win.mode = 0
                                }
                            }
                            Rectangle {
                                objectName: "previewModeBtn"
                                Layout.fillHeight: true
                                Layout.preferredWidth: previewLabel.implicitWidth + 22
                                radius: Math.min(3, theme.radius)
                                color: win.mode === 1 ? theme.accent : (previewMouse.containsMouse ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08) : "transparent")

                                Label {
                                    id: previewLabel
                                    anchors.centerIn: parent
                                    text: qsTr("Preview")
                                    font.pixelSize: 11
                                    font.bold: win.mode === 1
                                    color: win.mode === 1 ? theme.accentForeground : theme.foreground
                                }
                                MouseArea {
                                    id: previewMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    onClicked: win.mode = 1
                                }
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    // Primary file & utility buttons
                    ToolButton {
                        id: corkboardBtn
                        objectName: "corkboardBtn"
                        leftPadding: 8
                        rightPadding: 8
                        focusPolicy: Qt.NoFocus
                        text: qsTr("Notes")
                        font.pixelSize: 12
                        font.bold: backend.showCorkboard
                        highlighted: backend.showCorkboard
                        Material.roundedScale: theme.radius
                        onClicked: backend.showCorkboard = !backend.showCorkboard
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Toggle corkboard notes (Ctrl+M)")
                        background: Rectangle {
                            radius: Math.min(4, theme.radius)
                            color: backend.showCorkboard
                                   ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.18)
                                   : (corkboardBtn.hovered
                                      ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                      : "transparent")
                            border.color: backend.showCorkboard ? theme.accent : "transparent"
                        }
                        contentItem: Label {
                            text: corkboardBtn.text
                            font: corkboardBtn.font
                            color: backend.showCorkboard ? theme.accent : theme.foreground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    ToolButton {
                        objectName: "synopsisBtn"
                        leftPadding: 8
                        rightPadding: 8
                        focusPolicy: Qt.NoFocus
                        text: qsTr("Synopsis")
                        font.pixelSize: 12
                        onClicked: synopsisDialog.open()
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Open synopsis & character profiles (Ctrl+I)")
                    }
                    ToolButton {
                        leftPadding: 8
                        rightPadding: 8
                        focusPolicy: Qt.NoFocus
                        text: qsTr("Title")
                        font.pixelSize: 12
                        onClicked: titleDialog.open()
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Edit title page (Ctrl+T)")
                    }
                    ToolButton {
                        id: pageNumberBtn
                        objectName: "pageNumberBtn"
                        focusPolicy: Qt.NoFocus
                        text: qsTr("Page No.")
                        font.pixelSize: 12
                        onClicked: pageNumberPopup.opened ? pageNumberPopup.close() : pageNumberPopup.open()
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Page number settings")

                        Popup {
                            id: pageNumberPopup
                            objectName: "pageNumberPopup"
                            y: parent.height + 6
                            x: win.rightToLeft ? 0 : Math.min(0, parent.width - implicitWidth)
                            padding: 14
                            focus: true
                            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                            background: PopupFrame {}

                            ColumnLayout {
                                spacing: 10
                                LayoutMirroring.enabled: win.rightToLeft
                                LayoutMirroring.childrenInherit: true

                                Label {
                                    text: qsTr("Page numbers")
                                    font.pixelSize: 13
                                    font.bold: true
                                }

                                RowLayout {
                                    spacing: 10

                                    Label {
                                        text: qsTr("Position")
                                        font.pixelSize: 12
                                        color: win.mutedColor
                                    }

                                    Rectangle {
                                        Layout.preferredHeight: 28
                                        Layout.preferredWidth: posRow.implicitWidth + 6
                                        radius: Math.min(4, theme.radius)
                                        color: win.chromeColor
                                        border.color: win.dividerColor

                                        RowLayout {
                                            id: posRow
                                            anchors.fill: parent
                                            anchors.margins: 3
                                            spacing: 2

                                            Rectangle {
                                                objectName: "pageNumTopBtn"
                                                Layout.fillHeight: true
                                                Layout.preferredWidth: topPosLabel.implicitWidth + 18
                                                radius: Math.min(3, theme.radius)
                                                color: backend.pageNumberPosition === 0
                                                       ? theme.accent
                                                       : (topPosMouse.containsMouse ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08) : "transparent")

                                                Label {
                                                    id: topPosLabel
                                                    anchors.centerIn: parent
                                                    text: qsTr("Top")
                                                    font.pixelSize: 11
                                                    font.bold: backend.pageNumberPosition === 0
                                                    color: backend.pageNumberPosition === 0 ? theme.accentForeground : theme.foreground
                                                }
                                                MouseArea {
                                                    id: topPosMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: backend.pageNumberPosition = 0
                                                }
                                            }

                                            Rectangle {
                                                objectName: "pageNumBottomBtn"
                                                Layout.fillHeight: true
                                                Layout.preferredWidth: bottomPosLabel.implicitWidth + 18
                                                radius: Math.min(3, theme.radius)
                                                color: backend.pageNumberPosition === 1
                                                       ? theme.accent
                                                       : (bottomPosMouse.containsMouse ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08) : "transparent")

                                                Label {
                                                    id: bottomPosLabel
                                                    anchors.centerIn: parent
                                                    text: qsTr("Bottom")
                                                    font.pixelSize: 11
                                                    font.bold: backend.pageNumberPosition === 1
                                                    color: backend.pageNumberPosition === 1 ? theme.accentForeground : theme.foreground
                                                }
                                                MouseArea {
                                                    id: bottomPosMouse
                                                    anchors.fill: parent
                                                    hoverEnabled: true
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: backend.pageNumberPosition = 1
                                                }
                                            }
                                        }
                                    }
                                }

                                CheckBox {
                                    objectName: "pageNumFirstCheck"
                                    text: qsTr("Number from first page")
                                    font.pixelSize: 12
                                    padding: 0
                                    checked: backend.pageNumberFromFirst
                                    onToggled: backend.pageNumberFromFirst = checked
                                }
                            }
                        }
                    }
                    ToolButton {
                        objectName: "newBtn"
                        leftPadding: 8
                        rightPadding: 8
                        focusPolicy: Qt.NoFocus
                        text: qsTr("New")
                        font.pixelSize: 12
                        onClicked: win.guardUnsaved("new")
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("New screenplay (Ctrl+N)")
                    }
                    ToolButton {
                        leftPadding: 8
                        rightPadding: 8
                        focusPolicy: Qt.NoFocus
                        text: qsTr("Open")
                        font.pixelSize: 12
                        onClicked: win.guardUnsaved("open")
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Open screenplay (Ctrl+O)")
                    }
                    ToolButton {
                        objectName: "saveBtn"
                        leftPadding: 8
                        rightPadding: 8
                        focusPolicy: Qt.NoFocus
                        text: qsTr("Save")
                        font.pixelSize: 12
                        onClicked: backend.saveWithDialog()
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Save Fountain file (Ctrl+S)")
                    }
                    ToolButton {
                        objectName: "saveAsBtn"
                        leftPadding: 8
                        rightPadding: 8
                        focusPolicy: Qt.NoFocus
                        text: qsTr("Save As")
                        font.pixelSize: 12
                        onClicked: backend.saveAsWithDialog()
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Save as a new file (Ctrl+Shift+S)")
                    }
                    Button {
                        id: pdfBtn
                        objectName: "exportPdfBtn"
                        implicitHeight: 30
                        leftPadding: 14
                        rightPadding: 14
                        topPadding: 0
                        bottomPadding: 0
                        highlighted: true
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        text: qsTr("PDF")
                        onClicked: backend.exportPdfWithDialog()
                        background: Rectangle {
                            implicitHeight: 30
                            radius: Math.min(4, theme.radius)
                            color: pdfBtn.pressed ? Qt.darker(theme.accent, 1.12)
                                 : (pdfBtn.hovered ? Qt.lighter(theme.accent, 1.08) : theme.accent)
                        }
                        contentItem: Label {
                            text: pdfBtn.text
                            font.pixelSize: 12
                            font.bold: true
                            color: theme.accentForeground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    Button {
                        id: hwpxBtn
                        objectName: "exportHwpxBtn"
                        implicitHeight: 30
                        leftPadding: 11
                        rightPadding: 11
                        topPadding: 0
                        bottomPadding: 0
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        text: qsTr("HWPX")
                        onClicked: backend.exportHwpxWithDialog()
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Export Hangul document (Ctrl+Shift+E)")
                        background: Rectangle {
                            implicitHeight: 30
                            radius: Math.min(4, theme.radius)
                            color: hwpxBtn.pressed
                                   ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.14)
                                   : (hwpxBtn.hovered
                                      ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                      : theme.background)
                            border.color: win.dividerColor
                        }
                        contentItem: Label {
                            text: hwpxBtn.text
                            font.pixelSize: 12
                            font.bold: true
                            color: theme.foreground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    ToolButton {
                        implicitWidth: 30
                        implicitHeight: 30
                        padding: 0
                        focusPolicy: Qt.NoFocus
                        text: "?"
                        font.bold: true
                        onClicked: helpPopup.opened ? helpPopup.close() : helpPopup.open()
                        ToolTip.visible: hovered
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Keyboard shortcuts (F1)")
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: win.dividerColor
                }
            }

            // Main two-pane workspace
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                SceneNavigator {
                    Layout.preferredWidth: 244
                    Layout.fillHeight: true
                    visible: backend.showNavigator
                    rightToLeft: win.rightToLeft
                }

                SplitView {
                    id: mainSplit
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    orientation: Qt.Horizontal

                    handle: Rectangle {
                        implicitWidth: 5
                        color: SplitHandle.pressed
                               ? theme.accent
                               : (SplitHandle.hovered
                                  ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.4)
                                  : "transparent")
                        SplitHandle.onPressedChanged: {
                            if (!SplitHandle.pressed && backend.showCorkboard && corkboardPane.width >= 260)
                                backend.corkboardWidth = Math.round(corkboardPane.width)
                        }
                    }

                    StackLayout {
                        id: editorStack
                        objectName: "editorStack"
                        SplitView.fillWidth: true
                        SplitView.minimumWidth: 260
                        Layout.fillHeight: true
                        currentIndex: win.mode

                    // Page 0: Screenplay Editor
                    Item {
                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 0

                            // Element-type strip (Final Draft style)
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 36
                                color: theme.background

                                RowLayout {
                                    anchors.centerIn: parent
                                    spacing: 4

                                    Repeater {
                                        model: [
                                            { id: 0, label: qsTr("Scene"), key: "1" },
                                            { id: 1, label: qsTr("Action"), key: "2" },
                                            { id: 2, label: qsTr("Character"), key: "3" },
                                            { id: 3, label: qsTr("Parenthetical"), key: "4" },
                                            { id: 4, label: qsTr("Dialogue"), key: "5" },
                                            { id: 5, label: qsTr("Transition"), key: "6" }
                                        ]
                                        delegate: Rectangle {
                                            required property var modelData
                                            readonly property bool selected: backend.activeBlockType === modelData.id
                                            implicitHeight: 24
                                            implicitWidth: chipRow.implicitWidth + 14
                                            radius: Math.min(4, theme.radius)
                                            color: selected
                                                   ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.22)
                                                   : (chipMouse.containsMouse ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.06) : "transparent")
                                            border.color: selected ? theme.accent : "transparent"

                                            RowLayout {
                                                id: chipRow
                                                anchors.centerIn: parent
                                                spacing: 4

                                                Label {
                                                    text: modelData.label
                                                    font.pixelSize: 11
                                                    font.bold: selected
                                                    color: selected ? theme.foreground : win.mutedColor
                                                }
                                                Label {
                                                    text: modelData.key
                                                    font.pixelSize: 9
                                                    color: win.mutedColor
                                                    opacity: 0.7
                                                }
                                            }

                                            MouseArea {
                                                id: chipMouse
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                onClicked: {
                                                    backend.setBlockType(backend.activeBlock, modelData.id)
                                                    backend.requestFocus(backend.activeBlock, -1)
                                                }
                                            }
                                        }
                                    }
                                }

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.bottom: parent.bottom
                                    height: 1
                                    color: win.dividerColor
                                    opacity: 0.5
                                }
                            }

                            // Docked Find & Replace bar (Ctrl+F / Ctrl+H)
                            Rectangle {
                                id: findBar
                                objectName: "findBar"
                                Layout.fillWidth: true
                                Layout.preferredHeight: findBarCol.implicitHeight + 12
                                Layout.minimumHeight: findBarCol.implicitHeight + 12
                                z: 10
                                clip: true
                                visible: win.findBarOpen
                                color: win.chromeColor

                                ColumnLayout {
                                    id: findBarCol
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: 12
                                    anchors.rightMargin: 12
                                    spacing: 6

                                    // Row 1: Find input + match counter + case toggle + prev/next + close
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6

                                        ToolButton {
                                            objectName: "toggleReplaceBtn"
                                            implicitWidth: 24
                                            implicitHeight: 26
                                            padding: 0
                                            focusPolicy: Qt.NoFocus
                                            text: win.replaceRowVisible ? "▾" : "▸"
                                            font.pixelSize: 12
                                            onClicked: win.replaceRowVisible = !win.replaceRowVisible
                                            ToolTip.visible: hovered
                                            ToolTip.delay: 400
                                            ToolTip.text: qsTr("Toggle replace")
                                        }

                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.maximumWidth: 280
                                            Layout.preferredHeight: 28
                                            radius: Math.min(4, theme.radius)
                                            color: win.paperColor
                                            border.color: findInput.activeFocus ? theme.accent : win.dividerColor

                                            TextInput {
                                                id: findInput
                                                objectName: "findInput"
                                                anchors.fill: parent
                                                anchors.leftMargin: 8
                                                anchors.rightMargin: 8
                                                verticalAlignment: TextInput.AlignVCenter
                                                font.pixelSize: 12
                                                color: theme.foreground
                                                selectionColor: theme.accent
                                                selectedTextColor: theme.accentForeground
                                                selectByMouse: true
                                                clip: true
                                                onTextChanged: backend.findQuery = text
                                                Keys.onReturnPressed: (event) => {
                                                    if (event.modifiers & Qt.ShiftModifier)
                                                        backend.findPrevious()
                                                    else
                                                        backend.findNext()
                                                }
                                                Keys.onEscapePressed: win.closeFindBar()

                                                Label {
                                                    anchors.fill: parent
                                                    verticalAlignment: Text.AlignVCenter
                                                    visible: findInput.text.length === 0 && !findInput.inputMethodComposing
                                                    text: qsTr("Find...")
                                                    font: findInput.font
                                                    color: win.mutedColor
                                                    elide: Text.ElideRight
                                                }
                                            }
                                        }

                                        Label {
                                            objectName: "findCountLabel"
                                            Layout.preferredWidth: 54
                                            horizontalAlignment: Text.AlignHCenter
                                            font.pixelSize: 11
                                            color: backend.findQuery.length > 0 && backend.findMatchCount === 0
                                                   ? (theme.colors.red || "#e53935")
                                                   : win.mutedColor
                                            text: backend.findQuery.length === 0
                                                  ? ""
                                                  : (backend.findMatchCount > 0
                                                     ? (backend.findCurrentIndex + 1) + " / " + backend.findMatchCount
                                                     : "0 / 0")
                                        }

                                        ToolButton {
                                            id: caseBtn
                                            objectName: "findCaseBtn"
                                            implicitWidth: 28
                                            implicitHeight: 26
                                            padding: 0
                                            focusPolicy: Qt.NoFocus
                                            text: "Aa"
                                            font.pixelSize: 11
                                            font.bold: backend.findCaseSensitive
                                            onClicked: backend.findCaseSensitive = !backend.findCaseSensitive
                                            background: Rectangle {
                                                radius: Math.min(3, theme.radius)
                                                color: backend.findCaseSensitive
                                                       ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.22)
                                                       : (caseBtn.hovered
                                                          ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                                          : "transparent")
                                                border.color: backend.findCaseSensitive ? theme.accent : "transparent"
                                            }
                                            ToolTip.visible: hovered
                                            ToolTip.delay: 400
                                            ToolTip.text: qsTr("Match case")
                                        }

                                        ToolButton {
                                            objectName: "findPrevBtn"
                                            implicitWidth: 26
                                            implicitHeight: 26
                                            padding: 0
                                            focusPolicy: Qt.NoFocus
                                            enabled: backend.findMatchCount > 0
                                            text: "↑"
                                            font.pixelSize: 13
                                            onClicked: backend.findPrevious()
                                            ToolTip.visible: hovered
                                            ToolTip.delay: 400
                                            ToolTip.text: qsTr("Previous match (Shift+Enter)")
                                        }

                                        ToolButton {
                                            objectName: "findNextBtn"
                                            implicitWidth: 26
                                            implicitHeight: 26
                                            padding: 0
                                            focusPolicy: Qt.NoFocus
                                            enabled: backend.findMatchCount > 0
                                            text: "↓"
                                            font.pixelSize: 13
                                            onClicked: backend.findNext()
                                            ToolTip.visible: hovered
                                            ToolTip.delay: 400
                                            ToolTip.text: qsTr("Next match (Enter)")
                                        }

                                        Item { Layout.fillWidth: true }

                                        ToolButton {
                                            objectName: "closeFindBtn"
                                            implicitWidth: 26
                                            implicitHeight: 26
                                            padding: 0
                                            focusPolicy: Qt.NoFocus
                                            text: "×"
                                            font.pixelSize: 15
                                            onClicked: win.closeFindBar()
                                            ToolTip.visible: hovered
                                            ToolTip.delay: 400
                                            ToolTip.text: qsTr("Close (Esc)")
                                        }
                                    }

                                    // Row 2: Replace input + Replace / Replace All
                                    RowLayout {
                                        Layout.fillWidth: true
                                        visible: win.replaceRowVisible
                                        spacing: 6

                                        Item { Layout.preferredWidth: 24 }

                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.maximumWidth: 280
                                            Layout.preferredHeight: 28
                                            radius: Math.min(4, theme.radius)
                                            color: win.paperColor
                                            border.color: replaceInput.activeFocus ? theme.accent : win.dividerColor

                                            TextInput {
                                                id: replaceInput
                                                objectName: "replaceInput"
                                                anchors.fill: parent
                                                anchors.leftMargin: 8
                                                anchors.rightMargin: 8
                                                verticalAlignment: TextInput.AlignVCenter
                                                font.pixelSize: 12
                                                color: theme.foreground
                                                selectionColor: theme.accent
                                                selectedTextColor: theme.accentForeground
                                                selectByMouse: true
                                                clip: true
                                                Keys.onReturnPressed: backend.replaceCurrent(replaceInput.text)
                                                Keys.onEscapePressed: win.closeFindBar()

                                                Label {
                                                    anchors.fill: parent
                                                    verticalAlignment: Text.AlignVCenter
                                                    visible: replaceInput.text.length === 0 && !replaceInput.inputMethodComposing
                                                    text: qsTr("Replace with...")
                                                    font: replaceInput.font
                                                    color: win.mutedColor
                                                    elide: Text.ElideRight
                                                }
                                            }
                                        }

                                        ToolButton {
                                            objectName: "replaceOneBtn"
                                            implicitHeight: 26
                                            leftPadding: 10
                                            rightPadding: 10
                                            focusPolicy: Qt.NoFocus
                                            enabled: backend.findMatchCount > 0
                                            text: qsTr("Replace")
                                            font.pixelSize: 11
                                            onClicked: backend.replaceCurrent(replaceInput.text)
                                        }

                                        ToolButton {
                                            objectName: "replaceAllBtn"
                                            implicitHeight: 26
                                            leftPadding: 10
                                            rightPadding: 10
                                            focusPolicy: Qt.NoFocus
                                            enabled: backend.findMatchCount > 0
                                            text: qsTr("Replace all")
                                            font.pixelSize: 11
                                            onClicked: backend.replaceAll(replaceInput.text)
                                        }

                                        Item { Layout.fillWidth: true }
                                    }
                                }

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.bottom: parent.bottom
                                    height: 1
                                    color: win.dividerColor
                                }
                            }

                            // Centered paper writing sheet (exact point-ratio match to Preview & PDF)
                            Item {
                                id: sheetViewport
                                Layout.fillWidth: true
                                Layout.fillHeight: true

                                readonly property real unitScale: 2.0
                                readonly property real pageWidthPt: backend.pageMetrics.pageWidthPt
                                readonly property real leftMarginPt: backend.pageMetrics.leftPt
                                readonly property real rightMarginPt: backend.pageMetrics.rightPt
                                readonly property real topMarginPt: backend.pageMetrics.topPt
                                readonly property real bottomMarginPt: backend.pageMetrics.bottomPt
                                readonly property real logicalPageWidth: pageWidthPt * unitScale
                                // Cap at true 96-DPI paper size (4/3 px/pt ÷ unitScale).
                                readonly property real sheetScale: Math.max(0.35, Math.min((4.0 / 3.0) / unitScale, (width - 36) / logicalPageWidth))

                                Rectangle {
                                    id: sheet
                                    anchors.top: parent.top
                                    anchors.topMargin: 18
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    width: sheetViewport.logicalPageWidth
                                    height: Math.max(200, (sheetViewport.height - 18) / sheetViewport.sheetScale)
                                    transformOrigin: Item.Top
                                    scale: sheetViewport.sheetScale
                                    // Keep physical screenplay page geometry LTR even in RTL UI locales.
                                    LayoutMirroring.enabled: false
                                    LayoutMirroring.childrenInherit: true
                                    color: win.paperColor
                                    border.color: win.dividerColor
                                    border.width: Math.max(1, 1 / sheetViewport.sheetScale)
                                    radius: Math.min(4, theme.radius) / sheetViewport.sheetScale

                                    // Clicking empty space on the paper focuses the last block.
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.IBeamCursor
                                        onClicked: backend.requestFocus(backend.blockModel.rowCount() - 1, -1)
                                    }

                                    ListView {
                                        id: blockList
                                        objectName: "blockList"
                                        anchors.fill: parent
                                        anchors.topMargin: Math.min(48, sheetViewport.topMarginPt) * sheetViewport.unitScale
                                        anchors.bottomMargin: 0
                                        clip: true
                                        model: backend.blockModel
                                        spacing: 0
                                        boundsBehavior: Flickable.StopAtBounds

                                        property bool userScrolling: false
                                        property bool restoringView: false
                                        property bool pendingViewRestore: false
                                        property int lastAppliedRestoreId: 0
                                        property int handledFocusId: -1
                                        property int lastTrackedCursorBlock: 0
                                        property int lastTrackedCursorPos: 0

                                        function captureViewState() {
                                            if (restoringView || height <= 0 || count <= 0)
                                                return
                                            let topIdx = indexAt(width * 0.5, contentY + 8)
                                            if (topIdx < 0)
                                                topIdx = indexAt(width * 0.5, contentY + 48)
                                            if (topIdx < 0)
                                                topIdx = Math.max(0, Math.min(count - 1, backend.activeBlock))
                                            const topItem = itemAtIndex(topIdx)
                                            const topOff = topItem ? (topItem.y - contentY) : 0.0
                                            const curBlock = Math.max(0, Math.min(count - 1, lastTrackedCursorBlock))
                                            backend.updateEditorViewState(curBlock, lastTrackedCursorPos, topIdx, topOff)
                                        }

                                        function applySavedViewState() {
                                            if (count <= 0 || backend.viewRestoreId <= lastAppliedRestoreId)
                                                return
                                            if (height <= 0) {
                                                pendingViewRestore = true
                                                return
                                            }
                                            pendingViewRestore = false
                                            lastAppliedRestoreId = backend.viewRestoreId
                                            const topBlock = Math.max(0, Math.min(count - 1, backend.savedTopBlock))
                                            const topOff = backend.savedTopOffset
                                            const curBlock = Math.max(0, Math.min(count - 1, backend.savedCursorBlock))
                                            const curPos = backend.savedCursorPos
                                            lastTrackedCursorBlock = curBlock
                                            lastTrackedCursorPos = curPos

                                            restoringView = true
                                            userScrolling = true
                                            editorScroller.stop()
                                            scrollAnim.stop()
                                            positionViewAtIndex(topBlock, ListView.Beginning)
                                            Qt.callLater(() => {
                                                const topItem = itemAtIndex(topBlock)
                                                if (topItem) {
                                                    const minY = originY
                                                    const maxY = Math.max(originY, originY + contentHeight - height)
                                                    contentY = Math.max(minY, Math.min(maxY, topItem.y - topOff))
                                                }
                                                if (!win.findBarOpen && !win.modalOpen) {
                                                    const curItem = itemAtIndex(curBlock)
                                                    if (curItem && typeof curItem.focusEditor === "function") {
                                                        const inView = (curItem.y + curItem.height >= contentY) && (curItem.y <= contentY + height)
                                                        if (inView)
                                                            curItem.focusEditor(curPos, true)
                                                    }
                                                }
                                                blockList.restoringView = false
                                                blockList.userScrolling = false
                                            })
                                        }

                                        onHeightChanged: {
                                            if (pendingViewRestore && height > 0)
                                                Qt.callLater(() => applySavedViewState())
                                        }

                                        onContentYChanged: {
                                            if (!restoringView && height > 0)
                                                captureViewState()
                                        }

                                        ScrollBar.vertical: ScrollBar {
                                            policy: ScrollBar.AsNeeded
                                        }

                                        SmoothScroller {
                                            id: editorScroller
                                            objectName: "editorScroller"
                                            target: blockList
                                            hitArea: sheetViewport
                                            enabled: win.mode === 0 && !win.modalOpen
                                            contentScale: sheetViewport.sheetScale
                                            onUserScrolled: {
                                                blockList.userScrolling = true
                                                scrollAnim.stop()
                                            }
                                        }

                                        Translate {
                                            id: editorOverscrollTx
                                            y: editorScroller.overscroll / sheetViewport.sheetScale
                                        }
                                        Component.onCompleted: {
                                            contentItem.transform = [editorOverscrollTx]
                                            if (backend.savedTopBlock > 0 || backend.savedCursorBlock > 0
                                                || backend.savedCursorPos > 0 || Math.abs(backend.savedTopOffset) > 0.5) {
                                                Qt.callLater(() => blockList.applySavedViewState())
                                            }
                                        }

                                        // Generous space below the last line (Final Draft style) so
                                        // a newly started page can always scroll right to the top.
                                        footer: Item {
                                            width: blockList.width
                                            height: Math.round(blockList.height * 0.80)
                                        }

                                        NumberAnimation {
                                            id: scrollAnim
                                            target: blockList
                                            property: "contentY"
                                            duration: 120
                                            easing.type: Easing.OutCubic
                                        }

                                        onMovementStarted: {
                                            userScrolling = true
                                            scrollAnim.stop()
                                        }

                                        onContentHeightChanged: {
                                            if (win.mode !== 0 || restoringView || userScrolling || editorScroller.active || moving)
                                                return
                                            const activeRow = blockList.itemAtIndex(backend.activeBlock)
                                            if (activeRow && typeof activeRow.scrollCursorIntoView === "function")
                                                activeRow.scrollCursorIntoView(false)
                                        }

                                        Connections {
                                            target: backend
                                            function onViewStateRestoreRequested() {
                                                if (win.mode === 0)
                                                    Qt.callLater(() => blockList.applySavedViewState())
                                            }
                                            function onFocusRequested() {
                                                if (win.mode !== 0 || blockList.restoringView)
                                                    return
                                                blockList.userScrolling = false
                                                const reqId = backend.focusRequestId
                                                const targetIdx = backend.focusRequestBlock
                                                blockList.positionViewAtIndex(targetIdx, ListView.Contain)
                                                Qt.callLater(() => {
                                                    const rowItem = blockList.itemAtIndex(targetIdx)
                                                    if (rowItem && typeof rowItem.focusEditor === "function") {
                                                        blockList.handledFocusId = reqId
                                                        rowItem.focusEditor(backend.focusRequestCursor)
                                                    }
                                                })
                                            }
                                        }

                                        function ensureCursorVisible(editorItem, localY, localHeight, preferPageTop, rowItem) {
                                            if (!editorItem || !editorItem.visible || height <= 0)
                                                return
                                            userScrolling = false
                                            const pt = editorItem.mapToItem(blockList, 0, localY)
                                            const topPad = 24 * sheetViewport.unitScale
                                            const bottomPad = Math.min(height * 0.35, 160 * sheetViewport.unitScale)
                                            const maxScrollY = Math.max(originY, originY + contentHeight - height)
                                            let targetY = contentY
                                            let forceInstant = false

                                            if (preferPageTop && rowItem && rowItem.showPageBreak) {
                                                // Final Draft style: bring the newly started page and its
                                                // active typing line up near the top of the viewport.
                                                const rowPt = rowItem.mapToItem(blockList, 0, 0)
                                                targetY = contentY + rowPt.y - 6 * sheetViewport.unitScale
                                            } else if (pt.y + localHeight > height - bottomPad) {
                                                targetY = contentY + (pt.y + localHeight - (height - bottomPad))
                                                forceInstant = (pt.y + localHeight > height - 24 * sheetViewport.unitScale)
                                            } else if (pt.y < topPad) {
                                                targetY = contentY + (pt.y - topPad)
                                                forceInstant = (pt.y < 0)
                                            } else {
                                                return
                                            }

                                            targetY = Math.max(originY, Math.min(maxScrollY, targetY))
                                            if (Math.abs(targetY - contentY) < 1)
                                                return
                                            editorScroller.stop()
                                            scrollAnim.stop()
                                            if (forceInstant) {
                                                contentY = targetY
                                            } else {
                                                scrollAnim.from = contentY
                                                scrollAnim.to = targetY
                                                scrollAnim.start()
                                            }
                                        }

                                        delegate: BlockRow {
                                            koreanMode: backend.format === 1
                                            unitScale: sheetViewport.unitScale
                                            sheetScale: sheetViewport.sheetScale
                                            pageLeftMarginPt: sheetViewport.leftMarginPt
                                            pageRightMarginPt: sheetViewport.rightMarginPt
                                            paperForeground: theme.foreground
                                            mutedColor: win.mutedColor
                                            subtleBorder: win.dividerColor
                                            popupBg: theme.background
                                            gapBg: theme.background
                                            autoFocusPending: !blockList.userScrolling
                                                              && !editorScroller.active
                                                              && backend.focusRequestId > blockList.handledFocusId
                                            onAutoFocusClaimed: (reqId) => {
                                                blockList.handledFocusId = reqId
                                            }
                                            onCursorMoved: (blockIdx, cursorPos) => {
                                                blockList.lastTrackedCursorBlock = blockIdx
                                                blockList.lastTrackedCursorPos = cursorPos
                                                blockList.captureViewState()
                                            }
                                            onEnsureVisible: (editorItem, localY, localHeight, preferPageTop, rowItem) => {
                                                blockList.ensureCursorVisible(editorItem, localY, localHeight, preferPageTop, rowItem)
                                            }
                                            onMoveFocusUp: (fromIdx) => {
                                                backend.requestFocus(fromIdx - 1, -1)
                                            }
                                            onMoveFocusDown: (fromIdx) => {
                                                if (fromIdx + 1 < backend.blockModel.rowCount())
                                                    backend.requestFocus(fromIdx + 1, 0)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Page 1: Exact vector Print Preview (shared C++ painter with PDF export)
                    Item {
                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 0

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 40
                                color: theme.background

                                RowLayout {
                                    anchors.centerIn: parent
                                    spacing: 12

                                    ToolButton {
                                        implicitWidth: 30
                                        implicitHeight: 28
                                        padding: 0
                                        focusPolicy: Qt.NoFocus
                                        enabled: win.previewPage > 0
                                        text: "‹"
                                        font.pixelSize: 16
                                        onClicked: win.goToPreviewPage(win.previewPage - 1, false)
                                    }

                                    Label {
                                        objectName: "previewPageLabel"
                                        text: translator.language.length > 0
                                              ? qsTr("Page %1 of %2")
                                                .arg(Number(win.previewPage + 1).toLocaleString(Qt.locale(), 'f', 0))
                                                .arg(Number(Math.max(1, backend.previewPageCount)).toLocaleString(Qt.locale(), 'f', 0))
                                              : ""
                                        font.pixelSize: 12
                                        font.bold: true
                                    }

                                    ToolButton {
                                        implicitWidth: 30
                                        implicitHeight: 28
                                        padding: 0
                                        focusPolicy: Qt.NoFocus
                                        enabled: win.previewPage + 1 < backend.previewPageCount
                                        text: "›"
                                        font.pixelSize: 16
                                        onClicked: win.goToPreviewPage(win.previewPage + 1, false)
                                    }

                                    Label {
                                        text: backend.format === 1 ? qsTr("Korean · A4") : qsTr("Hollywood · A4")
                                        font.pixelSize: 11
                                        color: win.mutedColor
                                    }

                                    Rectangle {
                                        Layout.preferredWidth: 1
                                        Layout.preferredHeight: 16
                                        color: win.dividerColor
                                    }

                                    RowLayout {
                                        spacing: 2

                                        ToolButton {
                                            objectName: "previewFontDecBtn"
                                            implicitWidth: 26
                                            implicitHeight: 26
                                            padding: 0
                                            focusPolicy: Qt.NoFocus
                                            enabled: backend.fontSize > 7
                                            text: "−"
                                            font.pixelSize: 14
                                            onClicked: backend.decreaseFontSize()
                                            ToolTip.visible: hovered
                                            ToolTip.delay: 400
                                            ToolTip.text: qsTr("Decrease font size (Ctrl+-)")
                                        }
                                        Label {
                                            objectName: "previewFontSizeLabel"
                                            text: backend.fontSize + "pt"
                                            font.pixelSize: 11
                                            font.bold: true
                                            Layout.preferredWidth: 34
                                            horizontalAlignment: Text.AlignHCenter
                                        }
                                        ToolButton {
                                            objectName: "previewFontIncBtn"
                                            implicitWidth: 26
                                            implicitHeight: 26
                                            padding: 0
                                            focusPolicy: Qt.NoFocus
                                            enabled: backend.fontSize < 18
                                            text: "+"
                                            font.pixelSize: 14
                                            onClicked: backend.increaseFontSize()
                                            ToolTip.visible: hovered
                                            ToolTip.delay: 400
                                            ToolTip.text: qsTr("Increase font size (Ctrl++)")
                                        }
                                    }
                                }

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.bottom: parent.bottom
                                    height: 1
                                    color: win.dividerColor
                                    opacity: 0.5
                                }
                            }

                            ListView {
                                id: previewList
                                objectName: "previewList"
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                focus: win.mode === 1
                                model: Math.max(1, backend.previewPageCount)
                                spacing: 8
                                topMargin: 12
                                bottomMargin: 20
                                boundsBehavior: Flickable.StopAtBounds
                                cacheBuffer: Math.max(800, pageSlotHeight * 2)

                                readonly property real pageAspect: {
                                    const w = backend.pageMetrics.pageWidthPt || 595.28
                                    const h = backend.pageMetrics.pageHeightPt || 841.89
                                    return w / h
                                }
                                readonly property real maxPageW: Math.max(240, width - 32)
                                readonly property real maxPageH: Math.max(320, height - 24)
                                readonly property real pageSlotHeight: Math.round(Math.min(maxPageH, maxPageW / pageAspect))
                                readonly property real pageSlotWidth: Math.round(pageSlotHeight * pageAspect)
                                property bool programmaticJump: false

                                ScrollBar.vertical: ScrollBar {
                                    policy: ScrollBar.AsNeeded
                                }

                                SmoothScroller {
                                    id: previewScroller
                                    objectName: "previewScroller"
                                    target: previewList
                                    enabled: win.mode === 1 && !win.modalOpen
                                    contentScale: 1.0
                                    onUserScrolled: {
                                        previewScrollAnim.stop()
                                        previewList.programmaticJump = false
                                    }
                                }

                                Translate {
                                    id: previewOverscrollTx
                                    y: previewScroller.overscroll
                                }
                                Component.onCompleted: contentItem.transform = [previewOverscrollTx]

                                NumberAnimation {
                                    id: previewScrollAnim
                                    target: previewList
                                    property: "contentY"
                                    duration: 180
                                    easing.type: Easing.OutCubic
                                    onStopped: previewList.programmaticJump = false
                                }

                                onMovementStarted: {
                                    previewScrollAnim.stop()
                                    programmaticJump = false
                                }

                                function pageTargetY(pageIdx) {
                                    const stride = Math.max(1, pageSlotHeight + spacing)
                                    const minY = originY
                                    const maxY = Math.max(originY, originY + contentHeight - height)
                                    const desired = originY + pageIdx * stride
                                    return Math.max(minY, Math.min(maxY, desired))
                                }

                                function scrollToPage(pageIdx, instant) {
                                    if (height <= 0)
                                        return
                                    previewScroller.stop()
                                    previewScrollAnim.stop()
                                    const targetY = pageTargetY(pageIdx)
                                    if (instant || Math.abs(targetY - contentY) < 1) {
                                        programmaticJump = true
                                        contentY = targetY
                                        programmaticJump = false
                                        return
                                    }
                                    programmaticJump = true
                                    previewScrollAnim.from = contentY
                                    previewScrollAnim.to = targetY
                                    previewScrollAnim.start()
                                }

                                onContentYChanged: {
                                    if (win.mode !== 1 || height <= 0 || programmaticJump || previewScrollAnim.running)
                                        return
                                    const stride = Math.max(1, pageSlotHeight + spacing)
                                    const centerOffset = (contentY - originY) + height * 0.45
                                    const idx = Math.max(0, Math.min(Math.max(0, backend.previewPageCount - 1),
                                                                     Math.floor(centerOffset / stride)))
                                    if (idx !== win.previewPage)
                                        win.previewPage = idx
                                }

                                delegate: Item {
                                    required property int index
                                    width: previewList.width
                                    height: previewList.pageSlotHeight

                                    ScreenplayPagePreview {
                                        objectName: index === win.previewPage ? "pagePreview" : ("pagePreview_" + index)
                                        width: previewList.pageSlotWidth
                                        height: previewList.pageSlotHeight
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        documentBackend: backend
                                        pageIndex: index
                                    }
                                }
                            }
                        }
                    }
                }

                    CorkboardPane {
                        id: corkboardPane
                        SplitView.preferredWidth: backend.corkboardWidth > 0
                                                  ? Math.max(260, Math.min(Math.max(260, mainSplit.width - 265), backend.corkboardWidth))
                                                  : Math.max(260, Math.round((mainSplit.width - 5) / 2))
                        SplitView.minimumWidth: 260
                        visible: backend.showCorkboard
                        rightToLeft: win.rightToLeft
                        onCloseRequested: backend.showCorkboard = false
                    }
                }
            }

            // Bottom status bar
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 28
                color: win.chromeColor

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 1
                    color: win.dividerColor
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 12

                    Label {
                        text: win.elementLabel(backend.activeBlockType)
                        font.pixelSize: 11
                        font.bold: true
                        color: theme.accent
                    }

                    Label {
                        text: win.nextHintText(backend.activeBlockType)
                        font.pixelSize: 11
                        color: win.mutedColor
                    }

                    Item { Layout.fillWidth: true }

                    Label {
                        visible: backend.statusMessage.length > 0
                        text: backend.statusMessage
                        font.pixelSize: 11
                        font.bold: backend.statusIsError
                        color: backend.statusIsError ? (theme.colors.red || "#f7768e") : theme.foreground
                        elide: Text.ElideRight
                        Layout.maximumWidth: 320
                    }

                    // Auto-save toggle indicator (left of Spellcheck)
                    Rectangle {
                        id: autoSaveBtn
                        objectName: "autoSaveBtn"
                        Layout.preferredHeight: 20
                        Layout.preferredWidth: autoSaveRow.implicitWidth + 12
                        radius: Math.min(3, theme.radius)
                        color: autoSaveMouse.containsMouse
                               ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                               : "transparent"

                        RowLayout {
                            id: autoSaveRow
                            anchors.centerIn: parent
                            spacing: 5

                            Rectangle {
                                Layout.preferredWidth: 6
                                Layout.preferredHeight: 6
                                radius: 3
                                color: backend.autoSaveEnabled ? (theme.colors.green || "#22a06b") : "transparent"
                                border.color: backend.autoSaveEnabled ? "transparent" : win.mutedColor
                                border.width: backend.autoSaveEnabled ? 0 : 1
                            }

                            Label {
                                text: qsTr("Auto-save")
                                font.pixelSize: 11
                                color: backend.autoSaveEnabled ? theme.foreground : win.mutedColor
                            }
                        }

                        MouseArea {
                            id: autoSaveMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.autoSaveEnabled = !backend.autoSaveEnabled
                        }

                        ToolTip.visible: autoSaveMouse.containsMouse
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Auto-save changes to saved file")
                    }

                    // Spellcheck toggle & auto-fix button (to the left of the font size control)
                    Rectangle {
                        id: spellCheckBtn
                        objectName: "spellCheckBtn"
                        Layout.preferredHeight: 20
                        Layout.preferredWidth: spellBtnRow.implicitWidth + 12
                        radius: Math.min(3, theme.radius)
                        color: spellCheckPopup.opened
                               ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.12)
                               : (spellBtnMouse.containsMouse
                                  ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                  : "transparent")
                        border.color: spellCheckPopup.opened ? win.dividerColor : "transparent"

                        RowLayout {
                            id: spellBtnRow
                            anchors.centerIn: parent
                            spacing: 5

                            Rectangle {
                                Layout.preferredWidth: 6
                                Layout.preferredHeight: 6
                                radius: 3
                                color: !backend.spellCheckEnabled
                                       ? "transparent"
                                       : (backend.spellingErrorCount > 0
                                          ? (theme.colors.red || "#e53935")
                                          : theme.accent)
                                border.color: !backend.spellCheckEnabled ? win.mutedColor : "transparent"
                                border.width: !backend.spellCheckEnabled ? 1 : 0
                            }

                            Label {
                                text: backend.spellCheckEnabled && backend.spellingErrorCount > 0
                                      ? qsTr("Spell") + " · " + Number(backend.spellingErrorCount).toLocaleString(Qt.locale(), 'f', 0)
                                      : qsTr("Spell")
                                font.pixelSize: 11
                                color: backend.spellCheckEnabled ? theme.foreground : win.mutedColor
                            }
                        }

                        MouseArea {
                            id: spellBtnMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: spellCheckPopup.opened ? spellCheckPopup.close() : spellCheckPopup.open()
                        }

                        ToolTip.visible: spellBtnMouse.containsMouse && !spellCheckPopup.opened
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Spell check")

                        Popup {
                            id: spellCheckPopup
                            objectName: "spellCheckPopup"
                            y: -implicitHeight - 8
                            x: win.rightToLeft ? 0 : Math.min(0, parent.width - implicitWidth)
                            padding: 14
                            focus: true
                            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                            background: PopupFrame {}

                            ColumnLayout {
                                spacing: 10
                                LayoutMirroring.enabled: win.rightToLeft
                                LayoutMirroring.childrenInherit: true

                                Label {
                                    text: qsTr("Spell check")
                                    font.pixelSize: 13
                                    font.bold: true
                                }

                                CheckBox {
                                    id: spellCheckToggle
                                    objectName: "spellCheckToggle"
                                    text: qsTr("Underline spelling errors")
                                    checked: backend.spellCheckEnabled
                                    font.pixelSize: 12
                                    padding: 0
                                    onToggled: backend.spellCheckEnabled = checked
                                }

                                Label {
                                    font.pixelSize: 11
                                    color: !backend.spellCheckAvailable
                                           ? (theme.colors.red || "#e53935")
                                           : (backend.spellingErrorCount > 0 ? theme.foreground : win.mutedColor)
                                    text: !backend.spellCheckAvailable
                                          ? qsTr("No spellcheck dictionaries found")
                                          : (backend.spellingErrorCount > 0
                                             ? qsTr("%Ln spelling errors", "", backend.spellingErrorCount)
                                             : qsTr("No spelling errors"))
                                }

                                Button {
                                    id: autoFixSpellBtn
                                    objectName: "autoFixSpellBtn"
                                    Layout.fillWidth: true
                                    highlighted: true
                                    Material.roundedScale: theme.radius
                                    enabled: backend.spellCheckEnabled && backend.spellCheckAvailable && backend.spellingErrorCount > 0
                                    text: qsTr("Auto-fix all")
                                    contentItem: Text {
                                        text: autoFixSpellBtn.text
                                        font.pixelSize: 12
                                        font.bold: true
                                        color: autoFixSpellBtn.enabled ? theme.accentForeground : win.mutedColor
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                    onClicked: {
                                        backend.autoFixAllSpelling()
                                        spellCheckPopup.close()
                                    }
                                }

                                Label {
                                    font.pixelSize: 10
                                    color: win.mutedColor
                                    text: qsTr("Right-click underlined words for suggestions")
                                }
                            }
                        }
                    }

                    RowLayout {
                        spacing: 0

                        ToolButton {
                            implicitWidth: 22
                            implicitHeight: 22
                            padding: 0
                            focusPolicy: Qt.NoFocus
                            enabled: backend.fontSize > 7
                            text: "−"
                            font.pixelSize: 12
                            onClicked: backend.decreaseFontSize()
                            ToolTip.visible: hovered
                            ToolTip.delay: 400
                            ToolTip.text: qsTr("Decrease font size (Ctrl+-)")
                        }
                        Label {
                            text: backend.fontSize + "pt"
                            font.pixelSize: 11
                            color: win.mutedColor
                            Layout.preferredWidth: 32
                            horizontalAlignment: Text.AlignHCenter
                        }
                        ToolButton {
                            implicitWidth: 22
                            implicitHeight: 22
                            padding: 0
                            focusPolicy: Qt.NoFocus
                            enabled: backend.fontSize < 18
                            text: "+"
                            font.pixelSize: 12
                            onClicked: backend.increaseFontSize()
                            ToolTip.visible: hovered
                            ToolTip.delay: 400
                            ToolTip.text: qsTr("Increase font size (Ctrl++)")
                        }
                    }

                    Label {
                        text: qsTr("%Ln pages", "", backend.pageCount) + "  ·  " + qsTr("%Ln min", "", backend.estimatedMinutes)
                        font.pixelSize: 11
                        color: win.mutedColor
                    }
                }
            }
        }
    }

    // Shortcuts overlay (F1 / Ctrl+?)
    Popup {
        id: helpPopup
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        dim: false
        focus: true
        padding: 24
        background: PopupFrame {}

        ColumnLayout {
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Keyboard shortcuts")
                font.pixelSize: 16
                font.bold: true
            }

            Repeater {
                model: [
                    { keys: "Enter", action: qsTr("New block (auto next element)") },
                    { keys: "Tab / Shift+Tab", action: qsTr("Cycle element type") },
                    { keys: "Ctrl+1 … Ctrl+6", action: qsTr("Scene, Action, Character, Paren., Dialogue, Transition") },
                    { keys: "Ctrl+Shift+F", action: qsTr("Switch Hollywood / Korean format") },
                    { keys: "Ctrl+P", action: qsTr("Toggle print preview") },
                    { keys: "← / → / ↑ / ↓", action: qsTr("Turn pages in print preview") },
                    { keys: "Ctrl++ / - / 0", action: qsTr("Increase / decrease / reset font size") },
                    { keys: "Ctrl+B", action: qsTr("Toggle scene navigator") },
                    { keys: "Ctrl+M", action: qsTr("Toggle corkboard notes") },
                    { keys: "Ctrl+I", action: qsTr("Open synopsis & character profiles") },
                    { keys: "Ctrl+T", action: qsTr("Edit title page") },
                    { keys: "Ctrl+N / O / S", action: qsTr("New / Open / Save Fountain file") },
                    { keys: "Ctrl+Shift+S", action: qsTr("Save as a new file") },
                    { keys: "Ctrl+F", action: qsTr("Find") },
                    { keys: "Ctrl+H", action: qsTr("Find and replace") },
                    { keys: "Ctrl+E", action: qsTr("Export PDF") },
                    { keys: "Ctrl+Shift+E", action: qsTr("Export HWPX") },
                    { keys: "Ctrl+A", action: qsTr("Select entire screenplay") },
                    { keys: "Ctrl+Z / Shift+Z", action: qsTr("Undo / Redo") },
                    { keys: "F1 / Ctrl+?", action: qsTr("Show or hide shortcuts") },
                    { keys: "Ctrl+Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 20

                    Label {
                        Layout.preferredWidth: 140
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                        font.pixelSize: 12
                        horizontalAlignment: Text.AlignLeft
                    }
                    Label {
                        text: modelData.action
                        font.pixelSize: 12
                        horizontalAlignment: Text.AlignLeft
                    }
                }
            }
        }
    }

    // Synopsis & Character Profiles dialog
    AppDialog {
        id: synopsisDialog
        objectName: "synopsisDialog"
        width: Math.min(740, win.width - 64)
        height: Math.min(580, win.height - 80)
        title: qsTr("Synopsis")
        standardButtons: Dialog.Save | Dialog.Cancel
        property int activeTab: 0 // 0 = Plot, 1 = Characters
        property int focusNewCardIndex: -1

        ListModel {
            id: charProfileModel
        }

        onOpened: {
            synopsisArea.text = backend.synopsis
            charProfileModel.clear()
            const list = backend.characterProfiles
            for (let i = 0; i < list.length; ++i) {
                const entry = list[i]
                charProfileModel.append({
                    name: entry.name || "",
                    role: entry.role || "",
                    bio: entry.bio || ""
                })
            }
            Qt.callLater(() => {
                if (activeTab === 0)
                    synopsisArea.forceActiveFocus()
            })
        }
        onAccepted: {
            const out = []
            for (let i = 0; i < charProfileModel.count; ++i) {
                const item = charProfileModel.get(i)
                out.push({ name: item.name, role: item.role, bio: item.bio })
            }
            backend.setSynopsisAndCharacters(synopsisArea.text, out)
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            // Tab switcher: Plot / Character profiles + card actions
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Rectangle {
                    Layout.preferredHeight: 30
                    Layout.preferredWidth: synopsisTabRow.implicitWidth + 6
                    radius: Math.min(4, theme.radius)
                    color: win.chromeColor
                    border.color: win.dividerColor

                    RowLayout {
                        id: synopsisTabRow
                        anchors.fill: parent
                        anchors.margins: 3
                        spacing: 2

                        Rectangle {
                            objectName: "synopsisPlotTab"
                            Layout.fillHeight: true
                            Layout.preferredWidth: plotTabLabel.implicitWidth + 22
                            radius: Math.min(3, theme.radius)
                            color: synopsisDialog.activeTab === 0
                                   ? theme.accent
                                   : (plotTabMouse.containsMouse
                                      ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                      : "transparent")

                            Label {
                                id: plotTabLabel
                                anchors.centerIn: parent
                                text: qsTr("Plot")
                                font.pixelSize: 12
                                font.bold: synopsisDialog.activeTab === 0
                                color: synopsisDialog.activeTab === 0 ? theme.accentForeground : theme.foreground
                            }
                            MouseArea {
                                id: plotTabMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    synopsisDialog.activeTab = 0
                                    synopsisArea.forceActiveFocus()
                                }
                            }
                        }

                        Rectangle {
                            objectName: "synopsisCharactersTab"
                            Layout.fillHeight: true
                            Layout.preferredWidth: charsTabLabel.implicitWidth + 22
                            radius: Math.min(3, theme.radius)
                            color: synopsisDialog.activeTab === 1
                                   ? theme.accent
                                   : (charsTabMouse.containsMouse
                                      ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                      : "transparent")

                            Label {
                                id: charsTabLabel
                                anchors.centerIn: parent
                                text: qsTr("Character profiles")
                                font.pixelSize: 12
                                font.bold: synopsisDialog.activeTab === 1
                                color: synopsisDialog.activeTab === 1 ? theme.accentForeground : theme.foreground
                            }
                            MouseArea {
                                id: charsTabMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: synopsisDialog.activeTab = 1
                            }
                        }
                    }
                }

                Item { Layout.fillWidth: true }

                ToolButton {
                    objectName: "importCastBtn"
                    visible: synopsisDialog.activeTab === 1
                    focusPolicy: Qt.NoFocus
                    text: qsTr("Import cast")
                    font.pixelSize: 11
                    onClicked: {
                        const cast = backend.scriptCharacters()
                        for (let i = 0; i < cast.length; ++i) {
                            const cname = cast[i]
                            let exists = false
                            for (let j = 0; j < charProfileModel.count; ++j) {
                                if (charProfileModel.get(j).name.trim().toLowerCase() === cname.toLowerCase()) {
                                    exists = true
                                    break
                                }
                            }
                            if (!exists)
                                charProfileModel.append({ name: cname, role: "", bio: "" })
                        }
                    }
                }

                Button {
                    id: addCharCardBtn
                    objectName: "addCharacterCardBtn"
                    visible: synopsisDialog.activeTab === 1
                    implicitHeight: 28
                    leftPadding: 10
                    rightPadding: 10
                    topPadding: 0
                    bottomPadding: 0
                    highlighted: true
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    text: "+ " + qsTr("Add character")
                    onClicked: {
                        synopsisDialog.focusNewCardIndex = charProfileModel.count
                        charProfileModel.append({ name: "", role: "", bio: "" })
                        Qt.callLater(() => charProfileList.positionViewAtEnd())
                    }
                    background: Rectangle {
                        implicitHeight: 28
                        radius: Math.min(4, theme.radius)
                        color: addCharCardBtn.pressed ? Qt.darker(theme.accent, 1.12)
                             : (addCharCardBtn.hovered ? Qt.lighter(theme.accent, 1.08) : theme.accent)
                    }
                    contentItem: Label {
                        text: addCharCardBtn.text
                        font.pixelSize: 11
                        font.bold: true
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }

            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: synopsisDialog.activeTab

                // Tab 0: Plot / Synopsis
                Rectangle {
                    color: win.paperColor
                    border.color: win.dividerColor
                    radius: Math.min(4, theme.radius)

                    ScrollView {
                        anchors.fill: parent
                        anchors.margins: 2
                        clip: true

                        TextArea {
                            id: synopsisArea
                            objectName: "synopsisArea"
                            wrapMode: TextArea.Wrap
                            font.pixelSize: 13
                            color: theme.foreground
                            selectionColor: theme.accent
                            selectedTextColor: theme.accentForeground
                            placeholderText: qsTr("Write the logline and story synopsis...")
                            background: null
                        }
                    }
                }

                // Tab 1: Independent Draggable Character Profile Cards
                Item {
                    Label {
                        anchors.centerIn: parent
                        visible: charProfileModel.count === 0
                        text: qsTr("Add a character card or import cast from the script")
                        font.pixelSize: 12
                        color: win.mutedColor
                    }

                    ListView {
                        id: charProfileList
                        objectName: "charProfileList"
                        anchors.fill: parent
                        clip: true
                        spacing: 10
                        boundsBehavior: Flickable.StopAtBounds
                        interactive: draggingItem === null
                        model: charProfileModel

                        property Item draggingItem: null

                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                        delegate: Item {
                            id: charDelegate
                            objectName: "charCard_" + index
                            required property int index
                            required property string name
                            required property string role
                            required property string bio

                            property bool syncingFields: false
                            property real dragGrabOffsetY: 0
                            property real dragVisualTop: 0
                            property real lastPointerY: 0
                            readonly property bool isDragging: charProfileList.draggingItem === charDelegate
                            width: Math.max(200, charProfileList.width - 14)
                            height: cardBox.height
                            z: isDragging ? 50 : 1

                            function beginDrag(sourceItem, localY) {
                                charProfileList.draggingItem = charDelegate
                                dragGrabOffsetY = sourceItem.mapToItem(cardBox, 0, localY).y
                                dragVisualTop = charDelegate.y
                                lastPointerY = sourceItem.mapToItem(charProfileList.contentItem, 0, localY).y
                            }

                            function updateDrag(sourceItem, localY) {
                                if (!charDelegate.isDragging)
                                    return
                                const pointerY = sourceItem.mapToItem(charProfileList.contentItem, 0, localY).y
                                const deltaY = pointerY - lastPointerY
                                lastPointerY = pointerY

                                const maxTop = Math.max(0, charProfileList.contentHeight - cardBox.height)
                                dragVisualTop = Math.max(0, Math.min(maxTop, pointerY - dragGrabOffsetY))

                                // Gently scroll the list while dragging near the top or bottom edge.
                                const pointerInView = sourceItem.mapToItem(charProfileList, 0, localY).y
                                const maxContentY = Math.max(0, charProfileList.contentHeight - charProfileList.height)
                                if (pointerInView > charProfileList.height - 32 && charProfileList.contentY < maxContentY)
                                    charProfileList.contentY = Math.min(maxContentY, charProfileList.contentY + 12)
                                else if (pointerInView < 32 && charProfileList.contentY > 0)
                                    charProfileList.contentY = Math.max(0, charProfileList.contentY - 12)

                                // Swap downward once the dragged card's bottom crosses the next card's midpoint.
                                if (deltaY >= 0 && charDelegate.index < charProfileModel.count - 1) {
                                    const nextItem = charProfileList.itemAtIndex(charDelegate.index + 1)
                                    if (nextItem && nextItem.y > charDelegate.y
                                            && dragVisualTop + cardBox.height > nextItem.y + nextItem.height * 0.5) {
                                        charProfileModel.move(charDelegate.index, charDelegate.index + 1, 1)
                                        charProfileList.forceLayout()
                                        return
                                    }
                                }

                                // Swap upward once the dragged card's top crosses the previous card's midpoint.
                                if (deltaY <= 0 && charDelegate.index > 0) {
                                    const prevItem = charProfileList.itemAtIndex(charDelegate.index - 1)
                                    if (prevItem && prevItem.y < charDelegate.y
                                            && dragVisualTop < prevItem.y + prevItem.height * 0.5) {
                                        charProfileModel.move(charDelegate.index, charDelegate.index - 1, 1)
                                        charProfileList.forceLayout()
                                    }
                                }
                            }

                            function endDrag() {
                                if (charDelegate.isDragging)
                                    charProfileList.draggingItem = null
                            }

                            onNameChanged: {
                                if (!charNameInput.activeFocus && !charNameInput.inputMethodComposing && charNameInput.text !== name) {
                                    syncingFields = true
                                    charNameInput.text = name
                                    syncingFields = false
                                }
                            }
                            onRoleChanged: {
                                if (!charRoleInput.activeFocus && !charRoleInput.inputMethodComposing && charRoleInput.text !== role) {
                                    syncingFields = true
                                    charRoleInput.text = role
                                    syncingFields = false
                                }
                            }
                            onBioChanged: {
                                if (!charBioInput.activeFocus && !charBioInput.inputMethodComposing && charBioInput.text !== bio) {
                                    syncingFields = true
                                    charBioInput.text = bio
                                    syncingFields = false
                                }
                            }

                            Component.onCompleted: {
                                syncingFields = true
                                charNameInput.text = name
                                charRoleInput.text = role
                                charBioInput.text = bio
                                syncingFields = false
                                if (synopsisDialog.focusNewCardIndex === index) {
                                    synopsisDialog.focusNewCardIndex = -1
                                    Qt.callLater(() => charNameInput.forceActiveFocus())
                                }
                            }

                            Rectangle {
                                id: cardBox
                                x: 0
                                y: charDelegate.isDragging ? (charDelegate.dragVisualTop - charDelegate.y) : 0
                                width: parent.width
                                height: 37 + bioContainer.height
                                radius: Math.min(5, Math.max(2, theme.radius))
                                color: win.paperColor
                                border.color: charDelegate.isDragging ? theme.accent : win.dividerColor
                                border.width: charDelegate.isDragging ? 2 : 1
                                clip: true

                                // Card header: drag handle + Name + Age/Role + Up/Down + Delete
                                Rectangle {
                                    id: cardHeader
                                    x: 0
                                    y: 0
                                    width: parent.width
                                    height: 36
                                    topLeftRadius: cardBox.radius
                                    topRightRadius: cardBox.radius
                                    color: win.chromeColor

                                    MouseArea {
                                        id: headerDragMouse
                                        anchors.fill: parent
                                        preventStealing: true
                                        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                        onPressed: (mouse) => charDelegate.beginDrag(headerDragMouse, mouse.y)
                                        onPositionChanged: (mouse) => {
                                            if (pressed)
                                                charDelegate.updateDrag(headerDragMouse, mouse.y)
                                        }
                                        onReleased: charDelegate.endDrag()
                                        onCanceled: charDelegate.endDrag()
                                    }

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 6
                                        anchors.rightMargin: 6
                                        spacing: 6

                                        // Drag handle (vertical reorder)
                                        Rectangle {
                                            id: dragGrip
                                            objectName: "charDragGrip_" + charDelegate.index
                                            Layout.preferredWidth: 28
                                            Layout.preferredHeight: 26
                                            radius: Math.min(3, theme.radius)
                                            color: gripMouse.containsMouse || charDelegate.isDragging
                                                   ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.12)
                                                   : "transparent"

                                            Label {
                                                anchors.centerIn: parent
                                                text: "⋮⋮"
                                                font.pixelSize: 13
                                                font.bold: true
                                                color: charDelegate.isDragging ? theme.accent : win.mutedColor
                                            }

                                            MouseArea {
                                                id: gripMouse
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                preventStealing: true
                                                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                                onPressed: (mouse) => charDelegate.beginDrag(gripMouse, mouse.y)
                                                onPositionChanged: (mouse) => {
                                                    if (pressed)
                                                        charDelegate.updateDrag(gripMouse, mouse.y)
                                                }
                                                onReleased: charDelegate.endDrag()
                                                onCanceled: charDelegate.endDrag()
                                            }

                                            ToolTip.visible: gripMouse.containsMouse && !gripMouse.pressed
                                            ToolTip.delay: 400
                                            ToolTip.text: qsTr("Drag to reorder")
                                        }

                                        TextInput {
                                            id: charNameInput
                                            objectName: "charName_" + charDelegate.index
                                            Layout.preferredWidth: 135
                                            Layout.minimumWidth: 80
                                            Layout.maximumWidth: 160
                                            Layout.fillHeight: true
                                            verticalAlignment: TextInput.AlignVCenter
                                            font.pixelSize: 13
                                            font.bold: true
                                            color: theme.foreground
                                            selectionColor: theme.accent
                                            selectedTextColor: theme.accentForeground
                                            selectByMouse: true
                                            clip: true
                                            onTextChanged: {
                                                if (!charDelegate.syncingFields && text !== charDelegate.name)
                                                    charProfileModel.setProperty(charDelegate.index, "name", text)
                                            }
                                            Keys.onReturnPressed: charRoleInput.forceActiveFocus()

                                            Label {
                                                anchors.fill: parent
                                                verticalAlignment: Text.AlignVCenter
                                                visible: charNameInput.text.length === 0 && !charNameInput.inputMethodComposing
                                                text: qsTr("Character name")
                                                font: charNameInput.font
                                                color: win.mutedColor
                                                elide: Text.ElideRight
                                            }
                                        }

                                        Rectangle {
                                            Layout.preferredWidth: 1
                                            Layout.preferredHeight: 16
                                            color: win.dividerColor
                                        }

                                        TextInput {
                                            id: charRoleInput
                                            objectName: "charRole_" + charDelegate.index
                                            Layout.fillWidth: true
                                            Layout.preferredWidth: 0
                                            Layout.minimumWidth: 40
                                            Layout.fillHeight: true
                                            verticalAlignment: TextInput.AlignVCenter
                                            font.pixelSize: 12
                                            color: theme.foreground
                                            selectionColor: theme.accent
                                            selectedTextColor: theme.accentForeground
                                            selectByMouse: true
                                            clip: true
                                            onTextChanged: {
                                                if (!charDelegate.syncingFields && text !== charDelegate.role)
                                                    charProfileModel.setProperty(charDelegate.index, "role", text)
                                            }
                                            Keys.onReturnPressed: charBioInput.forceActiveFocus()

                                            Label {
                                                anchors.fill: parent
                                                verticalAlignment: Text.AlignVCenter
                                                visible: charRoleInput.text.length === 0 && !charRoleInput.inputMethodComposing
                                                text: qsTr("Age / role")
                                                font: charRoleInput.font
                                                color: win.mutedColor
                                                elide: Text.ElideRight
                                            }
                                        }

                                        ToolButton {
                                            implicitWidth: 22
                                            implicitHeight: 24
                                            padding: 0
                                            focusPolicy: Qt.NoFocus
                                            enabled: charDelegate.index > 0
                                            text: "↑"
                                            font.pixelSize: 12
                                            onClicked: charProfileModel.move(charDelegate.index, charDelegate.index - 1, 1)
                                        }

                                        ToolButton {
                                            implicitWidth: 22
                                            implicitHeight: 24
                                            padding: 0
                                            focusPolicy: Qt.NoFocus
                                            enabled: charDelegate.index < charProfileModel.count - 1
                                            text: "↓"
                                            font.pixelSize: 12
                                            onClicked: charProfileModel.move(charDelegate.index, charDelegate.index + 1, 1)
                                        }

                                        ToolButton {
                                            objectName: "deleteCharCardBtn_" + charDelegate.index
                                            implicitWidth: 24
                                            implicitHeight: 24
                                            padding: 0
                                            focusPolicy: Qt.NoFocus
                                            text: "×"
                                            font.pixelSize: 14
                                            onClicked: charProfileModel.remove(charDelegate.index, 1)
                                            ToolTip.visible: hovered
                                            ToolTip.delay: 400
                                            ToolTip.text: qsTr("Delete character")
                                        }
                                    }
                                }

                                Rectangle {
                                    x: 0
                                    y: 36
                                    width: parent.width
                                    height: 1
                                    color: win.dividerColor
                                }

                                // Character profile details: strictly clipped and auto-expanding with wrapped content
                                Item {
                                    id: bioContainer
                                    x: 0
                                    y: 37
                                    width: parent.width
                                    height: Math.max(76, Math.ceil(charBioInput.contentHeight) + 24)
                                    clip: true

                                    TextEdit {
                                        id: charBioInput
                                        objectName: "charBio_" + charDelegate.index
                                        x: 10
                                        y: 10
                                        width: Math.max(40, parent.width - 20)
                                        height: Math.max(56, Math.ceil(contentHeight) + 4)
                                        wrapMode: TextEdit.Wrap
                                        selectByMouse: true
                                        font.pixelSize: 12
                                        color: theme.foreground
                                        selectionColor: theme.accent
                                        selectedTextColor: theme.accentForeground
                                        onTextChanged: {
                                            if (!charDelegate.syncingFields && text !== charDelegate.bio)
                                                charProfileModel.setProperty(charDelegate.index, "bio", text)
                                        }
                                        onCursorRectangleChanged: {
                                            if (!activeFocus)
                                                return
                                            const topInList = mapToItem(charProfileList.contentItem, 0, cursorRectangle.y).y
                                            const bottomInList = topInList + cursorRectangle.height
                                            const viewTop = charProfileList.contentY
                                            const viewBottom = viewTop + charProfileList.height
                                            if (bottomInList + 16 > viewBottom) {
                                                charProfileList.contentY = Math.min(
                                                    Math.max(0, charProfileList.contentHeight - charProfileList.height),
                                                    bottomInList + 16 - charProfileList.height
                                                )
                                            } else if (topInList - 12 < viewTop) {
                                                charProfileList.contentY = Math.max(0, topInList - 12)
                                            }
                                        }

                                        Label {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            visible: charBioInput.text.length === 0 && !charBioInput.inputMethodComposing
                                            text: qsTr("Describe each character's age, personality, goal, and relationships...")
                                            font: charBioInput.font
                                            color: win.mutedColor
                                            wrapMode: Text.Wrap
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Title Page metadata dialog
    AppDialog {
        id: titleDialog
        objectName: "titleDialog"
        width: 440
        title: qsTr("Title Page")
        standardButtons: Dialog.Ok | Dialog.Cancel

        onOpened: {
            titleField.text = backend.scriptTitle
            creditField.text = backend.scriptCredit
            authorField.text = backend.scriptAuthor
            dateField.text = backend.scriptDraftDate
            contactField.text = backend.scriptContact
            titleField.forceActiveFocus()
        }
        onAccepted: backend.setTitlePage(titleField.text, creditField.text, authorField.text,
                                         dateField.text, contactField.text)

        ColumnLayout {
            anchors.fill: parent
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            TextField {
                id: titleField
                Layout.fillWidth: true
                placeholderText: qsTr("Title")
            }
            TextField {
                id: creditField
                Layout.fillWidth: true
                placeholderText: qsTr("Credit (e.g. Written by)")
            }
            TextField {
                id: authorField
                Layout.fillWidth: true
                placeholderText: qsTr("Author")
            }
            TextField {
                id: dateField
                Layout.fillWidth: true
                placeholderText: qsTr("Draft date")
            }
            TextField {
                id: contactField
                Layout.fillWidth: true
                placeholderText: qsTr("Contact")
            }
        }
    }

    // Unsaved changes guard (dismissing cancels safely without losing work).
    AppDialog {
        id: unsavedDialog
        objectName: "unsavedDialog"
        width: 420
        title: qsTr("Unsaved changes")
        standardButtons: Dialog.Save | Dialog.Discard | Dialog.Cancel

        onAccepted: {
            backend.saveWithDialog()
            if (!backend.dirty && win.pendingAction !== "") {
                const act = win.pendingAction
                win.pendingAction = ""
                if (act === "quit")
                    win.pendingAction = "forceQuit"
                win.runAction(act)
            }
        }
        onDiscarded: {
            const act = win.pendingAction
            win.pendingAction = act === "quit" ? "forceQuit" : ""
            win.runAction(act)
        }
        onRejected: win.pendingAction = ""

        ColumnLayout {
            anchors.fill: parent
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("This screenplay has unsaved changes. Save before continuing?")
                horizontalAlignment: Text.AlignLeft
            }
        }
    }
}
