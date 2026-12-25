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

    property bool koreanMode: false
    property real sheetWidth: 720
    property color paperForeground: theme.foreground
    property color mutedColor: theme.colors.muted || (theme.light ? "#666666" : "#8f8f99")
    property color subtleBorder: theme.colors.selection || (theme.light ? "#dcdcdc" : "#323238")
    property color popupBg: theme.background
    property bool isActive: backend.activeBlock === index
    property int suggestionIndex: 0
    property bool suggestionPicked: false
    property bool suggestionsDismissed: false
    property bool syncingText: false

    readonly property bool showSuggestions: isActive && !suggestionsDismissed
                                            && (blockType === 0 || blockType === 2)
                                            && backend.suggestions.length > 0
                                            && editor.activeFocus

    readonly property int leftIndent: {
        if (koreanMode) {
            if (blockType === 4) return 116
            if (blockType === 3) return 116
            return 0
        }
        switch (blockType) {
        case 2: return Math.round(sheetWidth * 0.30)
        case 3: return Math.round(sheetWidth * 0.22)
        case 4: return Math.round(sheetWidth * 0.14)
        default: return 0
        }
    }

    readonly property int rightIndent: {
        if (koreanMode)
            return 0
        switch (blockType) {
        case 2: return Math.round(sheetWidth * 0.10)
        case 3: return Math.round(sheetWidth * 0.24)
        case 4: return Math.round(sheetWidth * 0.16)
        default: return 0
        }
    }

    readonly property int topSpace: {
        if (index === 0) return 0
        switch (blockType) {
        case 0: return 22
        case 1: return 10
        case 2: return 14
        case 3: return 0
        case 4: return 0
        case 5: return 16
        default: return 8
        }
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

    width: ListView.view ? ListView.view.width : 720
    implicitHeight: contentCol.implicitHeight + topSpace + 4
    z: showSuggestions ? 20 : (isActive ? 5 : 1)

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
        function onFocusRequested() {
            if (backend.focusRequestBlock === row.index) {
                editor.forceActiveFocus()
                const pos = backend.focusRequestCursor
                if (pos < 0 || pos > editor.text.length)
                    editor.cursorPosition = editor.text.length
                else
                    editor.cursorPosition = pos
                if (row.ListView.view)
                    row.ListView.view.positionViewAtIndex(row.index, ListView.Contain)
            }
        }
        function onSuggestionsChanged() {
            row.suggestionIndex = 0
            row.suggestionPicked = false
            row.suggestionsDismissed = false
        }
    }

    Column {
        id: contentCol
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.topMargin: row.topSpace

        Rectangle {
            id: blockFrame
            width: parent.width
            implicitHeight: Math.max(editor.implicitHeight + 10, row.blockType === 0 ? 36 : 28)
            radius: Math.min(3, theme.radius)
            color: row.blockType === 0
                   ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.10 : 0.08)
                   : (row.isActive ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04) : "transparent")

            // Clicking anywhere on the row focuses the editor.
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.IBeamCursor
                onPressed: (mouse) => {
                    editor.forceActiveFocus()
                    mouse.accepted = false
                }
            }

            // Left highlight rule on scene headings or focused row.
            Rectangle {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: row.blockType === 0 ? 3 : 2
                radius: Math.min(2, theme.radius)
                color: theme.accent
                visible: row.isActive || row.blockType === 0
                opacity: row.isActive ? 1.0 : 0.45
            }

            // Scene number badge on scene headings.
            Rectangle {
                id: sceneBadge
                visible: row.blockType === 0 && row.sceneNumber > 0
                anchors.left: parent.left
                anchors.leftMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(24, sceneNumLabel.implicitWidth + 10)
                height: 20
                radius: Math.min(3, theme.radius)
                color: theme.accent

                Label {
                    id: sceneNumLabel
                    anchors.centerIn: parent
                    text: Number(row.sceneNumber).toLocaleString(Qt.locale(), 'f', 0)
                    font.pixelSize: 11
                    font.bold: true
                    color: theme.accentForeground
                }
            }

            // Subtle element tag on the active non-scene block when space allows.
            Label {
                visible: row.isActive && row.blockType !== 0 && row.koreanMode && row.blockType !== 1
                anchors.left: parent.left
                anchors.leftMargin: 10
                anchors.top: parent.top
                anchors.topMargin: 6
                text: row.typeBadge
                font.pixelSize: 10
                color: row.mutedColor
                opacity: 0.8
            }

            TextEdit {
                id: editor
                objectName: "editor_" + row.index
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.topMargin: 4
                anchors.leftMargin: (row.blockType === 0 && sceneBadge.visible ? sceneBadge.width + 18 : 12) + row.leftIndent
                anchors.rightMargin: 12 + row.rightIndent

                wrapMode: TextEdit.Wrap
                selectByMouse: true
                color: row.blockType === 3 ? row.mutedColor : row.paperForeground
                selectionColor: theme.accent
                selectedTextColor: theme.accentForeground
                horizontalAlignment: row.blockType === 5 ? TextEdit.AlignRight : TextEdit.AlignLeft
                font.family: row.koreanMode ? "Noto Sans CJK KR" : "Liberation Mono"
                font.pixelSize: row.blockType === 0 ? backend.editorFontSize + 1 : backend.editorFontSize
                font.bold: row.blockType === 0 || row.blockType === 2 || (row.koreanMode && row.blockType === 5)
                font.italic: row.blockType === 3
                font.capitalization: (!row.koreanMode && (row.blockType === 0 || row.blockType === 2 || row.blockType === 5))
                                     ? Font.AllUppercase : Font.MixedCase

                Component.onCompleted: {
                    row.syncingText = true
                    text = row.text
                    row.syncingText = false
                    if (row.isActive && backend.focusRequestBlock === row.index) {
                        Qt.callLater(() => {
                            editor.forceActiveFocus()
                            const pos = backend.focusRequestCursor
                            editor.cursorPosition = (pos < 0 || pos > editor.text.length) ? editor.text.length : pos
                        })
                    }
                }

                onActiveFocusChanged: {
                    if (activeFocus)
                        backend.activeBlock = row.index
                }

                onTextChanged: {
                    if (!row.syncingText)
                        backend.updateBlockText(row.index, text)
                }

                Keys.onPressed: (event) => {
                    // Never hijack keys while a Korean/CJK IME is composing a syllable.
                    if (editor.inputMethodComposing)
                        return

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
                        if (event.key === Qt.Key_Tab
                            || (row.suggestionPicked && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter))) {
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
            }

            // Hairline rule under scene heading in Korean format.
            Rectangle {
                visible: row.blockType === 0 && row.koreanMode
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: row.subtleBorder
            }
        }
    }

    // Inline autocomplete popup for Character & Scene Heading blocks.
    Rectangle {
        visible: row.showSuggestions
        anchors.top: contentCol.bottom
        anchors.topMargin: 2
        anchors.left: parent.left
        anchors.leftMargin: (row.blockType === 0 ? 46 : 12) + row.leftIndent
        width: Math.min(300, parent.width - anchors.leftMargin - 12)
        height: suggestionCol.implicitHeight + 8
        radius: Math.min(4, theme.radius)
        color: row.popupBg
        border.color: row.subtleBorder
        z: 100

        Column {
            id: suggestionCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 4
            spacing: 2

            Repeater {
                model: backend.suggestions
                delegate: Rectangle {
                    required property int index
                    required property string modelData

                    width: suggestionCol.width
                    height: 28
                    radius: Math.min(3, theme.radius)
                    color: row.suggestionPicked && index === row.suggestionIndex ? theme.accent : "transparent"

                    Label {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        verticalAlignment: Text.AlignVCenter
                        text: modelData
                        font.pixelSize: 12
                        font.bold: row.suggestionPicked && index === row.suggestionIndex
                        color: row.suggestionPicked && index === row.suggestionIndex ? theme.accentForeground : theme.foreground
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignLeft
                    }

                    MouseArea {
                        anchors.fill: parent
                        onClicked: backend.applySuggestion(row.index, modelData)
                    }
                }
            }
        }
    }
}
