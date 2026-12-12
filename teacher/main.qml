import QtQuick 2.15
import QtQuick.Window 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

Window {
    id: root
    width: 1180
    height: 780
    minimumWidth: 920
    minimumHeight: 620
    visible: true
    title: "Ijr++ Teacher"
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
    property int lesson: 0

    function openLesson(i) {
        lesson = i
        bodyEdit.text = ijr.LessonBody(i)
        editor.text = ijr.LessonStarter(i)
        output.text = ""
        recs.text = ""
    }

    Component.onCompleted: openLesson(0)

    component ActionButton: Button {
        id: b
        property bool primary: false
        padding: 12
        background: Rectangle {
            radius: 9
            color: b.primary ? (b.down ? "#6a4ce0" : (b.hovered ? "#8a6dff" : root.accent))
                             : (b.down ? "#1b2130" : (b.hovered ? "#202737" : "#171d29"))
            border.width: b.primary ? 0 : 1
            border.color: "#2a3042"
            Behavior on color { ColorAnimation { duration: 120 } }
        }
        contentItem: Text {
            text: b.text
            color: b.primary ? "white" : root.txt
            font.pixelSize: 14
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

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // ---- sidebar ----
        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 272
            color: "#12141d"

            Rectangle {
                width: 4
                height: parent.height
                anchors.right: parent.right
                gradient: Gradient {
                    GradientStop { position: 0; color: root.accent }
                    GradientStop { position: 1; color: root.accent2 }
                }
            }

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 22
                spacing: 8

                RowLayout {
                    spacing: 10
                    Rectangle {
                        width: 44; height: 44; radius: 13
                        gradient: Gradient {
                            GradientStop { position: 0; color: root.accent }
                            GradientStop { position: 1; color: "#4aa8ff" }
                        }
                        Text { anchors.centerIn: parent; text: "Ijr"; color: "white"; font.bold: true; font.pixelSize: 16 }
                    }
                    Column {
                        Text { text: "Ijr++ Teacher"; color: root.txt; font.pixelSize: 18; font.weight: Font.Bold }
                        Text { text: "learn the language"; color: root.muted; font.pixelSize: 12 }
                    }
                }

                Item { Layout.preferredHeight: 10 }

                ListView {
                    id: lessonList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    model: ijr.LessonCount()
                    spacing: 2
                    clip: true
                    delegate: Rectangle {
                        width: ListView.view.width
                        height: 40
                        radius: 8
                        color: index === root.lesson ? "#211f38" : (ma.containsMouse ? "#191e2b" : "transparent")
                        Behavior on color { ColorAnimation { duration: 100 } }
                        Rectangle {
                            visible: index === root.lesson
                            width: 3; height: 20; radius: 2
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            color: root.accent
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.left: parent.left
                            anchors.leftMargin: 14
                            text: (index + 1) + ". " + ijr.LessonTitle(index)
                            color: index === root.lesson ? root.txt : root.muted
                            font.pixelSize: 14
                            font.weight: index === root.lesson ? Font.DemiBold : Font.Normal
                        }
                        MouseArea { id: ma; anchors.fill: parent; hoverEnabled: true; onClicked: root.openLesson(index) }
                    }
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: root.line }
                RowLayout {
                    spacing: 6
                    Rectangle { width: 8; height: 8; radius: 4; color: root.accent2 }
                    Text { text: "SIMD target: " + ijr.SdkInfo(); color: root.muted; font.pixelSize: 11 }
                }
                Text { text: "LANG.md has the full reference"; color: root.muted; font.pixelSize: 11 }
            }
        }

        // ---- main area ----
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 26
            spacing: 14

            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    spacing: 2
                    Text { text: ijr.LessonTitle(root.lesson); color: root.txt; font.pixelSize: 28; font.weight: Font.Bold }
                    Rectangle { width: 54; height: 3; radius: 2; color: root.accent }
                }
                Item { Layout.fillWidth: true }
                ActionButton { text: "Reset"; onClicked: root.openLesson(root.lesson) }
                ActionButton { text: "Check"; onClicked: { output.text = ijr.CheckCode(editor.text); recs.text = ijr.Recommend(editor.text) } }
                ActionButton { text: "▶ Run"; primary: true; onClicked: { output.text = ijr.RunCode(editor.text); recs.text = ijr.Recommend(editor.text) } }
            }

            // lesson text
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 96
                radius: 10
                color: root.panel
                border.width: 1
                border.color: root.line
                Flickable {
                    anchors.fill: parent
                    anchors.margins: 12
                    clip: true
                    contentWidth: width
                    contentHeight: bodyEdit.paintedHeight
                    flickableDirection: Flickable.VerticalFlick
                    TextEdit {
                        id: bodyEdit
                        width: parent.width
                        readOnly: true
                        color: root.muted
                        font.pixelSize: 13
                        wrapMode: TextEdit.Wrap
                        textFormat: TextEdit.PlainText
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 14

                // ---- editor ----
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    radius: 10
                    color: root.panel2
                    border.width: 1
                    border.color: root.line
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 8
                        RowLayout {
                            spacing: 8
                            Rectangle { width: 8; height: 8; radius: 4; color: root.accent }
                            Text { text: "Code"; color: root.muted; font.pixelSize: 12; font.weight: Font.DemiBold }
                            Item { Layout.fillWidth: true }
                            Text { text: "ijr"; color: root.accent; font.pixelSize: 11; font.weight: Font.Bold }
                        }
                        Flickable {
                            id: editorFlick
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            contentWidth: Math.max(width, editor.paintedWidth)
                            contentHeight: Math.max(height, editor.paintedHeight)
                            flickableDirection: Flickable.AutoFlickIfNeeded
                            TextEdit {
                                id: editor
                                width: editorFlick.width
                                color: "#dbe2f0"
                                font.family: "monospace"
                                font.pixelSize: 14
                                wrapMode: TextEdit.NoWrap
                                selectByMouse: true
                                selectionColor: root.accent
                            }
                        }
                    }
                }

                // ---- output + suggestions ----
                ColumnLayout {
                    Layout.preferredWidth: 380
                    Layout.fillHeight: true
                    spacing: 14

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: 10
                        color: root.panel2
                        border.width: 1
                        border.color: root.line
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 8
                            RowLayout {
                                spacing: 8
                                Rectangle { width: 8; height: 8; radius: 4; color: root.accent2 }
                                Text { text: "Output"; color: root.muted; font.pixelSize: 12; font.weight: Font.DemiBold }
                            }
                            Flickable {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                contentWidth: width
                                contentHeight: output.paintedHeight
                                flickableDirection: Flickable.VerticalFlick
                                TextEdit {
                                    id: output
                                    width: parent.width
                                    readOnly: true
                                    color: "#cfe9da"
                                    font.family: "monospace"
                                    font.pixelSize: 12
                                    wrapMode: TextEdit.Wrap
                                }
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 180
                        radius: 10
                        color: root.panel2
                        border.width: 1
                        border.color: root.line
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 8
                            RowLayout {
                                spacing: 8
                                Rectangle { width: 8; height: 8; radius: 4; color: root.amber }
                                Text { text: "Suggestions"; color: root.muted; font.pixelSize: 12; font.weight: Font.DemiBold }
                            }
                            Flickable {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                contentWidth: width
                                contentHeight: recs.paintedHeight
                                flickableDirection: Flickable.VerticalFlick
                                TextEdit {
                                    id: recs
                                    width: parent.width
                                    readOnly: true
                                    color: root.amber
                                    font.pixelSize: 12
                                    wrapMode: TextEdit.Wrap
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
