import QtQuick 2.15
import QtQuick.Window 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

Window {
    id: root
    width: 1160
    height: 760
    minimumWidth: 900
    minimumHeight: 600
    visible: true
    title: "Ijr++ Teacher"
    color: bg

    property color bg: "#0e1016"
    property color panel: "#151a24"
    property color panel2: "#0b0e14"
    property color accent: "#7c5cff"
    property color txt: "#e9ecf5"
    property color muted: "#8b91a4"
    property color line: "#232838"
    property int lesson: 0

    function openLesson(i) {
        lesson = i
        body.text = ijr.LessonBody(i)
        editor.text = ijr.LessonStarter(i)
        output.text = ""
        recs.text = ""
    }

    Component.onCompleted: {
        openLesson(0)
        console.log("compiler:", ijr.CompilerInfo())
    }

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
            GradientStop { position: 0; color: "#121522" }
            GradientStop { position: 1; color: "#0b0d13" }
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // ---- sidebar ----
        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 270
            color: "#12141d"

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 22
                spacing: 8

                RowLayout {
                    spacing: 10
                    Rectangle {
                        width: 42; height: 42; radius: 12; color: root.accent
                        Text { anchors.centerIn: parent; text: "Ijr"; color: "white"; font.bold: true; font.pixelSize: 16 }
                    }
                    Column {
                        Text { text: "Ijr++ Teacher"; color: root.txt; font.pixelSize: 18; font.weight: Font.Bold }
                        Text { text: "learn the language"; color: root.muted; font.pixelSize: 12 }
                    }
                }

                Item { Layout.preferredHeight: 10 }

                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    model: ijr.LessonCount()
                    spacing: 2
                    clip: true
                    delegate: Rectangle {
                        width: ListView.view.width
                        height: 38
                        radius: 8
                        color: index === root.lesson ? "#1f2435" : (ma.containsMouse ? "#191e2b" : "transparent")
                        Behavior on color { ColorAnimation { duration: 100 } }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.left: parent.left
                            anchors.leftMargin: 12
                            text: (index + 1) + ". " + ijr.LessonTitle(index)
                            color: index === root.lesson ? root.txt : root.muted
                            font.pixelSize: 14
                            font.weight: index === root.lesson ? Font.DemiBold : Font.Normal
                        }
                        MouseArea { id: ma; anchors.fill: parent; hoverEnabled: true; onClicked: root.openLesson(index) }
                    }
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: root.line }
                Text { text: "SIMD target: " + ijr.SdkInfo(); color: root.muted; font.pixelSize: 11 }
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
                Text { text: ijr.LessonTitle(root.lesson); color: root.txt; font.pixelSize: 28; font.weight: Font.Bold }
                Item { Layout.fillWidth: true }
                ActionButton { text: "Reset"; onClicked: root.openLesson(root.lesson) }
                ActionButton { text: "Check"; onClicked: { output.text = ijr.CheckCode(editor.text); recs.text = ijr.Recommend(editor.text) } }
                ActionButton { text: "▶ Run"; primary: true; onClicked: { output.text = ijr.RunCode(editor.text); recs.text = ijr.Recommend(editor.text) } }
            }

            TextArea {
                id: body
                readOnly: true
                Layout.fillWidth: true
                Layout.preferredHeight: 96
                color: root.muted
                font.pixelSize: 13
                wrapMode: TextArea.Wrap
                padding: 12
                background: Rectangle { color: root.panel; radius: 10; border.width: 1; border.color: root.line }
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
                        Text { text: "Code"; color: root.muted; font.pixelSize: 12; font.weight: Font.DemiBold }
                        ScrollView {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            TextArea {
                                id: editor
                                color: "#dbe2f0"
                                font.family: "monospace"
                                font.pixelSize: 14
                                wrapMode: TextArea.NoWrap
                                selectByMouse: true
                                background: null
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
                            Text { text: "Output"; color: root.muted; font.pixelSize: 12; font.weight: Font.DemiBold }
                            ScrollView {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                TextArea {
                                    id: output
                                    readOnly: true
                                    color: "#cfe9da"
                                    font.family: "monospace"
                                    font.pixelSize: 12
                                    wrapMode: TextArea.Wrap
                                    background: null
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
                            Text { text: "Suggestions"; color: root.muted; font.pixelSize: 12; font.weight: Font.DemiBold }
                            ScrollView {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                TextArea {
                                    id: recs
                                    readOnly: true
                                    color: "#f2d9a6"
                                    font.pixelSize: 12
                                    wrapMode: TextArea.Wrap
                                    background: null
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
