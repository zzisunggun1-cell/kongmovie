import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

Item {
    id: row
    objectName: "blockRow_" + index

    required property int index
    required property int blockType
    required property string typeKey
    required property string text
    required property int sceneNumber
    required property int pageNumber
    required property bool startsPage

    property bool koreanMode: false
    property real unitScale: 2.0
    property real sheetScale: 0.667
    property real pageLeftMarginPt: 108.0
    property real pageRightMarginPt: 72.0
    readonly property real uiScale: unitScale * 0.75
    readonly property var box: backend.blockBoxes[blockType] || ({
        leftPt: 0, widthPt: 432, fontPt: 12, lineHeight: 1.25, spaceBeforePt: 12,
        bold: false, italic: false, uppercase: false, alignRight: false
    })
    property color paperForeground: theme.foreground
    property color mutedColor: theme.colors.muted || (theme.light ? "#666666" : "#8f8f99")
    property color subtleBorder: theme.colors.selection || (theme.light ? "#dcdcdc" : "#323238")
    property color popupBg: theme.background
    property color gapBg: theme.background
    property bool isActive: backend.activeBlock === index
    property bool autoFocusPending: false
    property int suggestionIndex: 0
    property bool suggestionPicked: false
    property bool suggestionsDismissed: false
    property bool syncingText: false
    property bool editorReady: false
    property bool suppressAutoScroll: false
    property var spellMenuInfo: ({ misspelled: false, word: "", start: 0, length: 0, suggestions: [] })

    readonly property bool showPageBreak: startsPage && pageNumber >= 2
    readonly property real pageBreakHeight: showPageBreak ? (52 * unitScale) : 0
    onShowPageBreakChanged: {
        if (showPageBreak)
            row.scrollCursorIntoView(true)
    }

    readonly property bool showSuggestions: isActive && !suggestionsDismissed
                                            && (blockType === 0 || blockType === 2 || blockType === 5)
                                            && backend.suggestions.length > 0
                                            && editor.activeFocus
    readonly property real suggestionPopupWidth: Math.min((box.alignRight ? 220 : 300) * uiScale,
                                                          box.widthPt * unitScale)

    readonly property real topSpace: {
        if (index === 0 || showPageBreak) return 0
        if (blockType === 3 || blockType === 4) {
            if (!koreanMode) return 0
        }
        return box.spaceBeforePt * unitScale
    }

    readonly property string placeholder: {
        if (koreanMode) {
            switch (blockType) {
            case 0: return qsTr("S#1. Location (Day)")
            case 1: return qsTr("Describe the action...")
            case 2: return qsTr("Character name")
            case 3: return qsTr("(emotion or action)")
            case 4: return qsTr("Dialogue...")
            case 5: return qsTr("CUT TO:")
            }
        }
        switch (blockType) {
        case 0: return qsTr("INT. LOCATION - DAY")
        case 1: return qsTr("Describe the action...")
        case 2: return qsTr("CHARACTER")
        case 3: return qsTr("(beat)")
        case 4: return qsTr("Dialogue...")
        case 5: return qsTr("CUT TO:")
        }
        return ""
    }

    readonly property string typeBadge: {
        switch (blockType) {
        case 0: return qsTr("Scene")
        case 1: return qsTr("Action")
        case 2: return qsTr("Character")
        case 3: return qsTr("Paren.")
        case 4: return qsTr("Dialogue")
        case 5: return qsTr("Transition")
        default: return ""
        }
    }

    signal moveFocusUp(int fromIndex)
    signal moveFocusDown(int fromIndex)
    signal ensureVisible(Item editorItem, real localY, real localHeight, bool preferPageTop, Item rowItem)
    signal autoFocusClaimed(int focusRequestId)
    signal cursorMoved(int blockIndex, int cursorPos)

    function focusEditor(cursorPos, skipScroll) {
        if (skipScroll === true)
            row.suppressAutoScroll = true
        editor.forceActiveFocus()
        if (cursorPos < 0 || cursorPos > editor.text.length)
            editor.cursorPosition = editor.text.length
        else
            editor.cursorPosition = cursorPos
        if (skipScroll === true) {
            Qt.callLater(() => { row.suppressAutoScroll = false })
        } else {
            row.scrollCursorIntoView(row.showPageBreak)
        }
    }

    function scrollCursorIntoView(preferPageTop) {
        if (!editor.activeFocus || row.suppressAutoScroll)
            return
        Qt.callLater(() => {
            if (!editor.activeFocus)
                return
            const cr = editor.cursorRectangle
            const wantsPageTop = preferPageTop || (row.showPageBreak && cr.y < editor.font.pixelSize * 1.5)
            row.ensureVisible(editor, cr.y, Math.max(cr.height, editor.font.pixelSize), wantsPageTop, row)
        })
    }

    width: ListView.view ? ListView.view.width : (595.28 * unitScale)
    implicitHeight: pageBreakHeight + contentCol.implicitHeight + topSpace
    z: showSuggestions ? 20 : (isActive ? 5 : 1)

    onBlockTypeChanged: {
        if (editorReady)
            backend.prepareEditorDocument(editor.textDocument, row.blockType, row.index)
    }

    onIndexChanged: {
        if (editorReady)
            backend.prepareEditorDocument(editor.textDocument, row.blockType, row.index)
    }

    onTextChanged: {
        if (editor.text !== text && !editor.inputMethodComposing) {
            syncingText = true
            const pos = Math.min(editor.cursorPosition, text.length)
            editor.text = text
            editor.cursorPosition = pos
            syncingText = false
        }
    }

    onIsActiveChanged: {
        if (!isActive)
            suggestionsDismissed = false
        suggestionIndex = 0
        suggestionPicked = false
    }

    Connections {
        target: backend
        function onSuggestionsChanged() {
            row.suggestionIndex = 0
            row.suggestionPicked = false
            row.suggestionsDismissed = false
        }
    }

    // Visual page break separating consecutive screenplay pages in the editor.
    Item {
        id: pageBreakBand
        objectName: "pageBreak_" + row.index
        visible: row.showPageBreak
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: row.pageBreakHeight

        // Recessed gap matching the surrounding canvas so pages read as distinct sheets.
        Rectangle {
            id: gapStrip
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.topMargin: 10 * row.unitScale
            height: 18 * row.uiScale
            color: row.gapBg

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: Math.max(1, 1 * row.uiScale)
                color: row.subtleBorder
            }
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: Math.max(1, 1 * row.uiScale)
                color: row.subtleBorder
            }

            Label {
                anchors.centerIn: parent
                text: qsTr("Page %1").arg(Number(row.pageNumber).toLocaleString(Qt.locale(), 'f', 0))
                font.pixelSize: Math.round(10 * row.uiScale)
                font.bold: true
                color: row.mutedColor
            }
        }

        // Top-right page number indicator in the editor when top placement is selected.
        Label {
            visible: backend.pageNumberPosition === 0
            anchors.top: gapStrip.bottom
            anchors.topMargin: 8 * row.unitScale
            anchors.right: parent.right
            anchors.rightMargin: row.pageRightMarginPt * row.unitScale
            text: Number(row.pageNumber).toLocaleString(Qt.locale(), 'f', 0) + "."
            font.family: backend.fontFamily
            font.pixelSize: Math.max(10, Math.round(backend.fontSize * row.unitScale))
            font.hintingPreference: Font.PreferNoHinting
            color: row.mutedColor
        }
    }

    Column {
        id: contentCol
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.topMargin: row.pageBreakHeight + row.topSpace

        Rectangle {
            id: blockFrame
            width: parent.width
            implicitHeight: Math.max(editor.implicitHeight + 6 * row.uiScale,
                                     (row.blockType === 0 ? 30 : 22) * row.uiScale)
            radius: Math.min(3, theme.radius) * row.uiScale
            color: backend.allSelected
                   ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.22 : 0.28)
                   : (row.blockType === 0
                      ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.10 : 0.08)
                      : (row.isActive ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04) : "transparent"))

            // Clicking anywhere on the row focuses the editor.
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.IBeamCursor
                onPressed: (mouse) => {
                    if (backend.allSelected)
                        backend.allSelected = false
                    editor.forceActiveFocus()
                    mouse.accepted = false
                }
            }

            // Left highlight rule on scene headings or focused row.
            Rectangle {
                x: Math.max(6 * row.uiScale, row.pageLeftMarginPt * row.unitScale - 14 * row.uiScale)
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: (row.blockType === 0 ? 3 : 2) * row.uiScale
                radius: Math.min(2, theme.radius) * row.uiScale
                color: theme.accent
                visible: row.isActive || row.blockType === 0
                opacity: row.isActive ? 1.0 : 0.45
            }

            // Scene number badge placed in the left paper margin so it never
            // alters the heading's text width relative to Preview/PDF.
            Rectangle {
                id: sceneBadge
                visible: row.blockType === 0 && row.sceneNumber > 0
                anchors.right: editor.left
                anchors.rightMargin: 22 * row.uiScale
                anchors.verticalCenter: editor.verticalCenter
                width: Math.max(24 * row.uiScale, sceneNumLabel.implicitWidth + 10 * row.uiScale)
                height: 20 * row.uiScale
                radius: Math.min(3, theme.radius) * row.uiScale
                color: theme.accent

                Label {
                    id: sceneNumLabel
                    anchors.centerIn: parent
                    text: Number(row.sceneNumber).toLocaleString(Qt.locale(), 'f', 0)
                    font.pixelSize: Math.round(11 * row.uiScale)
                    font.bold: true
                    color: theme.accentForeground
                }
            }

            // Subtle element tag on indented active blocks (Parenthetical / Dialogue) in Korean mode.
            // Never draw over left-aligned Character / Transition text where box.leftPt === 0.
            Label {
                visible: row.isActive && row.koreanMode && row.box.leftPt > 0
                anchors.left: parent.left
                anchors.leftMargin: row.pageLeftMarginPt * row.unitScale
                anchors.top: parent.top
                anchors.topMargin: 5 * row.uiScale
                width: 92 * row.unitScale
                text: row.typeBadge
                font.pixelSize: Math.round(10 * row.uiScale)
                color: row.mutedColor
                opacity: 0.8
                elide: Text.ElideRight
            }

            TextEdit {
                id: editor
                objectName: "editor_" + row.index
                x: (row.pageLeftMarginPt + row.box.leftPt) * row.unitScale
                y: 3 * row.uiScale
                width: row.box.widthPt * row.unitScale

                wrapMode: TextEdit.Wrap
                selectByMouse: true
                color: row.blockType === 3 ? row.mutedColor : row.paperForeground
                selectionColor: theme.accent
                selectedTextColor: theme.accentForeground
                horizontalAlignment: row.box.alignRight ? TextEdit.AlignRight : TextEdit.AlignLeft
                font.family: backend.fontFamily
                font.pixelSize: Math.max(10, Math.round(row.box.fontPt * row.unitScale))
                font.bold: row.box.bold
                font.italic: row.box.italic
                font.hintingPreference: Font.PreferNoHinting
                font.capitalization: row.box.uppercase ? Font.AllUppercase : Font.MixedCase

                // Explicit 2-physical-pixel cursor so scaling sheetScale (~0.667) never
                // drops the 1px default cursor to 0px at pos 0 on bold Scene/Character lines.
                cursorDelegate: Rectangle {
                    width: Math.max(2, Math.round(2.0 / Math.max(0.25, row.sheetScale)))
                    color: theme.accent
                    visible: editor.activeFocus && editor.cursorVisible
                    opacity: 1.0

                    Connections {
                        target: editor
                        function onCursorRectangleChanged() {
                            blinkAnim.restart()
                        }
                        function onActiveFocusChanged() {
                            if (editor.activeFocus)
                                blinkAnim.restart()
                        }
                    }

                    SequentialAnimation on opacity {
                        id: blinkAnim
                        running: editor.activeFocus && editor.cursorVisible
                        loops: Animation.Infinite
                        PropertyAction { value: 1.0 }
                        PauseAnimation { duration: 530 }
                        PropertyAction { value: 0.0 }
                        PauseAnimation { duration: 530 }
                    }
                }

                Component.onCompleted: {
                    row.syncingText = true
                    text = row.text
                    backend.prepareEditorDocument(textDocument, row.blockType, row.index)
                    row.syncingText = false
                    row.editorReady = true
                    if (row.isActive && row.autoFocusPending && backend.focusRequestBlock === row.index) {
                        const reqId = backend.focusRequestId
                        row.autoFocusClaimed(reqId)
                        Qt.callLater(() => {
                            editor.forceActiveFocus()
                            const pos = backend.focusRequestCursor
                            editor.cursorPosition = (pos < 0 || pos > editor.text.length) ? editor.text.length : pos
                        })
                    }
                }

                onActiveFocusChanged: {
                    if (activeFocus) {
                        backend.activeBlock = row.index
                        if (!row.suppressAutoScroll)
                            row.scrollCursorIntoView()
                        row.cursorMoved(row.index, editor.cursorPosition)
                    }
                }

                onCursorPositionChanged: {
                    if (activeFocus && !row.syncingText && row.editorReady)
                        row.cursorMoved(row.index, editor.cursorPosition)
                }

                onCursorRectangleChanged: {
                    if (activeFocus && !row.suppressAutoScroll)
                        row.scrollCursorIntoView()
                }

                onImplicitHeightChanged: {
                    if (activeFocus && !row.suppressAutoScroll)
                        row.scrollCursorIntoView()
                }

                onTextChanged: {
                    if (!row.syncingText && row.editorReady && text !== row.text) {
                        if (backend.allSelected)
                            backend.allSelected = false
                        backend.updateBlockText(row.index, text)
                    }
                }

                Keys.onPressed: (event) => {
                    // Never hijack keys while a Korean/CJK IME is composing a syllable.
                    if (editor.inputMethodComposing)
                        return

                    // Select entire screenplay body (Ctrl+A / Super+A on Omarchy).
                    if (event.key === Qt.Key_A
                        && (event.modifiers === Qt.ControlModifier || event.modifiers === Qt.MetaModifier)) {
                        editor.deselect()
                        backend.allSelected = true
                        event.accepted = true
                        return
                    }

                    if (backend.allSelected) {
                        if (event.key === Qt.Key_C
                            && (event.modifiers === Qt.ControlModifier || event.modifiers === Qt.MetaModifier)) {
                            backend.copyAllBody()
                            event.accepted = true
                            return
                        }
                        if (event.key === Qt.Key_X
                            && (event.modifiers === Qt.ControlModifier || event.modifiers === Qt.MetaModifier)) {
                            backend.cutAllBody()
                            event.accepted = true
                            return
                        }
                        if (event.key === Qt.Key_Backspace || event.key === Qt.Key_Delete) {
                            backend.clearAllBody()
                            event.accepted = true
                            return
                        }
                        if (event.key === Qt.Key_Escape) {
                            backend.allSelected = false
                            event.accepted = true
                            return
                        }
                        if (event.key !== Qt.Key_Control && event.key !== Qt.Key_Meta
                            && event.key !== Qt.Key_Shift && event.key !== Qt.Key_Alt) {
                            backend.allSelected = false
                        }
                    }

                    // Autocomplete navigation takes priority when popup is visible.
                    if (row.showSuggestions) {
                        if (event.key === Qt.Key_Down) {
                            row.suggestionIndex = row.suggestionPicked
                                                  ? (row.suggestionIndex + 1) % backend.suggestions.length
                                                  : 0
                            row.suggestionPicked = true
                            event.accepted = true
                            return
                        }
                        if (event.key === Qt.Key_Up) {
                            row.suggestionIndex = row.suggestionPicked
                                                  ? (row.suggestionIndex - 1 + backend.suggestions.length)
                                                    % backend.suggestions.length
                                                  : backend.suggestions.length - 1
                            row.suggestionPicked = true
                            event.accepted = true
                            return
                        }
                        if (row.suggestionPicked
                            && (event.key === Qt.Key_Tab || event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                            backend.applySuggestion(row.index, backend.suggestions[row.suggestionIndex])
                            row.suggestionPicked = false
                            event.accepted = true
                            return
                        }
                        if (event.key === Qt.Key_Escape) {
                            row.suggestionsDismissed = true
                            row.suggestionPicked = false
                            event.accepted = true
                            return
                        }
                    }

                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                        && (event.modifiers === Qt.NoModifier || event.modifiers === Qt.KeypadModifier)) {
                        backend.handleEnter(row.index, editor.cursorPosition, editor.text)
                        event.accepted = true
                        return
                    }

                    if (event.key === Qt.Key_Tab) {
                        backend.handleTab(row.index, false)
                        event.accepted = true
                        return
                    }
                    if (event.key === Qt.Key_Backtab) {
                        backend.handleTab(row.index, true)
                        event.accepted = true
                        return
                    }

                    if (event.key === Qt.Key_Backspace && editor.cursorPosition === 0 && editor.selectionStart === editor.selectionEnd) {
                        if (row.index > 0) {
                            backend.handleBackspaceAtStart(row.index, editor.text)
                            event.accepted = true
                            return
                        }
                    }

                    if (event.key === Qt.Key_Up && event.modifiers === Qt.NoModifier) {
                        const rectUp = editor.positionToRectangle(editor.cursorPosition)
                        if (rectUp.y <= 2 && row.index > 0) {
                            row.moveFocusUp(row.index)
                            event.accepted = true
                            return
                        }
                    }
                    if (event.key === Qt.Key_Down && event.modifiers === Qt.NoModifier) {
                        const rectDown = editor.positionToRectangle(editor.cursorPosition)
                        if (rectDown.y + rectDown.height >= editor.height - 2) {
                            row.moveFocusDown(row.index)
                            event.accepted = true
                            return
                        }
                    }
                }

                // Ghost placeholder inside empty block.
                Label {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    visible: editor.text.length === 0 && !editor.inputMethodComposing
                    text: row.placeholder
                    font: editor.font
                    color: row.mutedColor
                    opacity: 0.55
                    horizontalAlignment: editor.horizontalAlignment
                    elide: Text.ElideRight
                }

                // Right-click a red-underlined word to pick a correction or add to dictionary.
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.RightButton
                    onClicked: (mouse) => {
                        const pos = editor.positionAt(mouse.x, mouse.y)
                        const info = backend.spellInfoAt(row.index, pos)
                        if (info && info.misspelled) {
                            row.spellMenuInfo = info
                            spellContextMenu.x = Math.min(Math.max(0, mouse.x),
                                                          Math.max(0, editor.width - 180 * row.uiScale))
                            spellContextMenu.y = mouse.y + 8 * row.uiScale
                            spellContextMenu.open()
                        }
                    }
                }

                Popup {
                    id: spellContextMenu
                    objectName: "spellContextMenu_" + row.index
                    padding: 6
                    focus: true
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                    background: Rectangle {
                        color: row.popupBg
                        border.color: theme.light ? Qt.rgba(0, 0, 0, 0.22) : Qt.rgba(1, 1, 1, 0.14)
                        border.width: 1
                        radius: Math.min(4, theme.radius)

                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: -8
                            anchors.topMargin: -6
                            anchors.bottomMargin: -10
                            radius: parent.radius + 7
                            color: theme.light ? Qt.rgba(0, 0, 0, 0.05) : Qt.rgba(0, 0, 0, 0.16)
                            z: -2
                        }
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: -3
                            anchors.topMargin: -2
                            anchors.bottomMargin: -4
                            radius: parent.radius + 3
                            color: theme.light ? Qt.rgba(0, 0, 0, 0.12) : Qt.rgba(0, 0, 0, 0.34)
                            z: -1
                        }
                    }

                    Column {
                        spacing: 2
                        width: 190
                        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
                        LayoutMirroring.childrenInherit: true

                        Repeater {
                            model: row.spellMenuInfo.suggestions || []
                            delegate: Rectangle {
                                required property int index
                                required property string modelData
                                objectName: "spellSuggestion_" + index
                                width: parent.width
                                height: 28
                                radius: Math.min(3, theme.radius)
                                color: suggMouse.containsMouse
                                       ? theme.accent
                                       : "transparent"

                                Label {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    verticalAlignment: Text.AlignVCenter
                                    text: modelData
                                    font.pixelSize: 12
                                    font.bold: true
                                    color: suggMouse.containsMouse ? theme.accentForeground : theme.foreground
                                    elide: Text.ElideRight
                                    horizontalAlignment: Text.AlignLeft
                                }

                                MouseArea {
                                    id: suggMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        backend.replaceSpellWord(row.index, row.spellMenuInfo.start,
                                                                 row.spellMenuInfo.length, modelData)
                                        spellContextMenu.close()
                                    }
                                }
                            }
                        }

                        Label {
                            visible: !(row.spellMenuInfo.suggestions && row.spellMenuInfo.suggestions.length > 0)
                            width: parent.width
                            leftPadding: 10
                            rightPadding: 10
                            topPadding: 4
                            bottomPadding: 4
                            text: qsTr("No suggestions")
                            font.pixelSize: 11
                            color: row.mutedColor
                            horizontalAlignment: Text.AlignLeft
                        }

                        Rectangle {
                            width: parent.width
                            height: 1
                            color: row.subtleBorder
                        }

                        Rectangle {
                            objectName: "spellAddDictBtn"
                            width: parent.width
                            height: 28
                            radius: Math.min(3, theme.radius)
                            color: addDictMouse.containsMouse
                                   ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                   : "transparent"

                            Label {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                verticalAlignment: Text.AlignVCenter
                                text: qsTr("Add to dictionary")
                                font.pixelSize: 12
                                color: theme.foreground
                                horizontalAlignment: Text.AlignLeft
                            }

                            MouseArea {
                                id: addDictMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    backend.addWordToDictionary(row.spellMenuInfo.word)
                                    spellContextMenu.close()
                                }
                            }
                        }

                        Rectangle {
                            objectName: "spellIgnoreBtn"
                            width: parent.width
                            height: 28
                            radius: Math.min(3, theme.radius)
                            color: ignoreMouse.containsMouse
                                   ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                                   : "transparent"

                            Label {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                verticalAlignment: Text.AlignVCenter
                                text: qsTr("Ignore")
                                font.pixelSize: 12
                                color: row.mutedColor
                                horizontalAlignment: Text.AlignLeft
                            }

                            MouseArea {
                                id: ignoreMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    backend.ignoreSpellWord(row.spellMenuInfo.word)
                                    spellContextMenu.close()
                                }
                            }
                        }
                    }
                }
            }

            // Hairline rule under scene heading in Korean format.
            Rectangle {
                visible: row.blockType === 0 && row.koreanMode
                x: row.pageLeftMarginPt * row.unitScale
                width: row.box.widthPt * row.unitScale
                anchors.bottom: parent.bottom
                height: Math.max(1, 0.75 * row.unitScale)
                color: row.subtleBorder
            }
        }
    }

    // Inline autocomplete popup for Character, Scene Heading & Transition blocks.
    Rectangle {
        objectName: "suggestionPopup_" + row.index
        visible: row.showSuggestions
        anchors.top: contentCol.bottom
        anchors.topMargin: 2 * row.uiScale
        x: row.box.alignRight
           ? (row.pageLeftMarginPt + row.box.leftPt + row.box.widthPt) * row.unitScale - row.suggestionPopupWidth
           : (row.pageLeftMarginPt + row.box.leftPt) * row.unitScale
        width: row.suggestionPopupWidth
        height: suggestionCol.implicitHeight + 8 * row.uiScale
        radius: Math.min(4, theme.radius) * row.uiScale
        color: row.popupBg
        border.color: row.subtleBorder
        border.width: Math.max(1, 1 * row.uiScale)
        z: 100

        Column {
            id: suggestionCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 4 * row.uiScale
            spacing: 2 * row.uiScale

            Repeater {
                model: backend.suggestions
                delegate: Rectangle {
                    required property int index
                    required property string modelData
                    objectName: "suggestionItem_" + index

                    width: suggestionCol.width
                    height: 26 * row.uiScale
                    radius: Math.min(3, theme.radius) * row.uiScale
                    color: row.suggestionPicked && index === row.suggestionIndex
                           ? theme.accent
                           : (suggestionMouse.containsMouse
                              ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                              : "transparent")

                    Label {
                        anchors.fill: parent
                        anchors.leftMargin: 8 * row.uiScale
                        anchors.rightMargin: 8 * row.uiScale
                        verticalAlignment: Text.AlignVCenter
                        text: modelData
                        font.pixelSize: Math.round(12 * row.uiScale)
                        font.bold: row.suggestionPicked && index === row.suggestionIndex
                        color: row.suggestionPicked && index === row.suggestionIndex ? theme.accentForeground : theme.foreground
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignLeft
                    }

                    MouseArea {
                        id: suggestionMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.applySuggestion(row.index, modelData)
                    }
                }
            }
        }
    }
}
