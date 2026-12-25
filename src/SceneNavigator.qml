import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: root
    objectName: "sceneNavigator"

    property bool rightToLeft: false
    property color surfaceColor: theme.light ? Qt.darker(theme.background, 1.03) : Qt.lighter(theme.background, 1.18)
    property color dividerColor: theme.colors.selection || (theme.light ? "#dadada" : "#2f2f35")
    property color mutedColor: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, theme.light ? 0.62 : 0.60)

    function formatNum(value) {
        return Number(value).toLocaleString(Qt.locale(), 'f', 0)
    }

    color: surfaceColor

    // Vertical hairline on the trailing edge separating navigator from editor.
    Rectangle {
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        width: 1
        color: root.dividerColor
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.rightMargin: 1
        spacing: 0

        // Header
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 10
            Layout.topMargin: 12
            Layout.bottomMargin: 8
            spacing: 6

            Label {
                Layout.fillWidth: true
                text: qsTr("Scenes")
                font.pixelSize: 12
                font.bold: true
                color: root.mutedColor
                elide: Text.ElideRight
            }

            Label {
                text: translator.language.length > 0 ? root.formatNum(backend.sceneCount) : ""
                font.pixelSize: 11
                font.bold: true
                color: root.mutedColor
            }

            ToolButton {
                objectName: "addSceneButton"
                implicitWidth: 26
                implicitHeight: 26
                padding: 0
                focusPolicy: Qt.NoFocus
                text: "+"
                font.pixelSize: 15
                onClicked: backend.addBlockAfter(backend.blockModel.rowCount() - 1, 0)
                ToolTip.visible: hovered
                ToolTip.delay: 400
                ToolTip.text: qsTr("Add new scene")
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: root.dividerColor
            opacity: 0.65
        }

        // Scene list
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ListView {
                id: sceneList
                objectName: "sceneList"
                anchors.fill: parent
                anchors.margins: 6
                clip: true
                spacing: 2
                model: backend.scenes

                delegate: Rectangle {
                    id: sceneItem
                    required property int index
                    required property var modelData

                    readonly property bool isCurrent: backend.activeSceneIndex === index
                    width: ListView.view.width
                    height: 52
                    radius: Math.min(4, theme.radius)
                    color: isCurrent
                           ? (theme.colors.selection || Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.2))
                           : (rowMouse.containsMouse ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05) : "transparent")

                    // Subtle accent indicator bar for the active scene.
                    Rectangle {
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.topMargin: 8
                        anchors.bottomMargin: 8
                        width: 3
                        radius: Math.min(2, theme.radius)
                        color: theme.accent
                        visible: sceneItem.isCurrent
                    }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 6
                        spacing: 8

                        Rectangle {
                            Layout.preferredWidth: 24
                            Layout.preferredHeight: 20
                            radius: Math.min(4, theme.radius)
                            color: sceneItem.isCurrent ? theme.accent : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.1)

                            Label {
                                anchors.centerIn: parent
                                text: translator.language.length > 0 ? root.formatNum(sceneItem.modelData.sceneNumber) : ""
                                font.pixelSize: 11
                                font.bold: true
                                color: sceneItem.isCurrent ? theme.accentForeground : theme.foreground
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Label {
                                Layout.fillWidth: true
                                text: sceneItem.modelData.heading
                                font.pixelSize: 12
                                font.bold: sceneItem.isCurrent
                                color: theme.foreground
                                elide: Text.ElideRight
                                horizontalAlignment: Text.AlignLeft
                            }

                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Page %1").arg(Number(sceneItem.modelData.page).toLocaleString(Qt.locale(), 'f', 0))
                                font.pixelSize: 10
                                color: root.mutedColor
                                horizontalAlignment: Text.AlignLeft
                            }
                        }

                        // Compact reorder controls on hover
                        ColumnLayout {
                            visible: rowMouse.containsMouse && sceneList.count > 1
                            spacing: 0

                            ToolButton {
                                implicitWidth: 18
                                implicitHeight: 18
                                padding: 0
                                focusPolicy: Qt.NoFocus
                                enabled: sceneItem.index > 0
                                text: "↑"
                                font.pixelSize: 10
                                onClicked: backend.moveScene(sceneItem.index, -1)
                            }
                            ToolButton {
                                implicitWidth: 18
                                implicitHeight: 18
                                padding: 0
                                focusPolicy: Qt.NoFocus
                                enabled: sceneItem.index < sceneList.count - 1
                                text: "↓"
                                font.pixelSize: 10
                                onClicked: backend.moveScene(sceneItem.index, 1)
                            }
                        }
                    }

                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        z: -1
                        onClicked: backend.jumpToScene(sceneItem.index)
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                visible: sceneList.count === 0
                width: parent.width - 28
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("No scenes yet")
                color: root.mutedColor
                font.pixelSize: 12
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: root.dividerColor
            opacity: 0.65
        }

        // Script statistics footer
        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: 12
            spacing: 6

            Label {
                Layout.fillWidth: true
                text: qsTr("Statistics")
                font.pixelSize: 11
                font.bold: true
                color: root.mutedColor
                horizontalAlignment: Text.AlignLeft
            }

            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 12
                rowSpacing: 4

                Label {
                    text: qsTr("Pages")
                    font.pixelSize: 11
                    color: root.mutedColor
                    horizontalAlignment: Text.AlignLeft
                }
                Label {
                    Layout.fillWidth: true
                    text: translator.language.length > 0 ? root.formatNum(backend.pageCount) : ""
                    font.pixelSize: 11
                    font.bold: true
                    horizontalAlignment: Text.AlignRight
                }

                Label {
                    text: qsTr("Dialogue lines")
                    font.pixelSize: 11
                    color: root.mutedColor
                    horizontalAlignment: Text.AlignLeft
                }
                Label {
                    Layout.fillWidth: true
                    text: translator.language.length > 0 ? root.formatNum(backend.dialogueCount) : ""
                    font.pixelSize: 11
                    font.bold: true
                    horizontalAlignment: Text.AlignRight
                }

                Label {
                    text: qsTr("Characters")
                    font.pixelSize: 11
                    color: root.mutedColor
                    horizontalAlignment: Text.AlignLeft
                }
                Label {
                    Layout.fillWidth: true
                    text: translator.language.length > 0 ? root.formatNum(backend.characterCount) : ""
                    font.pixelSize: 11
                    font.bold: true
                    horizontalAlignment: Text.AlignRight
                }

                Label {
                    text: qsTr("Est. runtime")
                    font.pixelSize: 11
                    color: root.mutedColor
                    horizontalAlignment: Text.AlignLeft
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("%Ln min", "", backend.estimatedMinutes)
                    font.pixelSize: 11
                    font.bold: true
                    color: theme.accent
                    horizontalAlignment: Text.AlignRight
                }
            }
        }
    }
}
