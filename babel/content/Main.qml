import QtQuick
import QtQuick.Window

// 统一单进程 QML 根宿主（010-dock-workbench-hybrid-ime）：
// 使用 QtObject 独立托管两个顶级 Window，避免彼此形成 transientParent 绑定导致浮窗随主窗口位置或显隐受限。
QtObject {
    id: appRoot

    property Window floatingWindow: FloatingWindow {
        id: floatingWindow
    }

    property Window mainWindow: Window {
        id: mainWindow
        objectName: "workbenchMainWindow"
        title: "Babel 混合输入工作台"
        width: 960
        height: 640
        minimumWidth: 820
        minimumHeight: 540
        visible: SessionController.mainWindowVisible
        color: "#1e1f22"

        onClosing: (close) => {
            close.accepted = false
            SessionController.mainWindowVisible = false
        }

        Connections {
            target: SessionController
            function onMainWindowActivateRequested() {
                mainWindow.show()
                mainWindow.raise()
                mainWindow.requestActivate()
                workbenchInput.forceActiveFocus()
            }
            function onCandidateReplacementReady(newText, newCursorPosition) {
                if (!floatingWindow.visible) {
                    workbenchInput.updatingFromController = true
                    workbenchInput.text = newText
                    workbenchInput.cursorPosition = newCursorPosition
                    workbenchInput.updatingFromController = false
                    workbenchInput.forceActiveFocus()
                }
            }
        }

        Row {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 12

            // 左侧：内嵌混合输入测试台
            Rectangle {
                id: workbenchPane
                width: (parent.width - 12) * 0.56
                height: parent.height
                color: "#26282e"
                border.color: "#3c3f46"
                border.width: 1
                radius: 8

                Column {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 10

                    Row {
                        width: parent.width
                        spacing: 8
                        Text {
                            text: "混合输入测试台"
                            color: "#ffffff"
                            font.pixelSize: 18
                            font.bold: true
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "Enter 确认复制并继续 · 1–9 纠偏当前词 · ⌘⌥Space 全局浮窗"
                            color: "#8e94a0"
                            font.pixelSize: 11
                        }
                    }

                    // 原始混杂输入槽
                    Rectangle {
                        width: parent.width
                        height: 82
                        color: "#1a1b1e"
                        border.color: workbenchInput.activeFocus ? "#4a90e2" : "#3a3d45"
                        border.width: 1
                        radius: 6

                        Text {
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.margins: 10
                            visible: workbenchInput.text.length === 0
                            text: "试试输入：wo today bushi very e 或 hen happy，按 1–9 选词，回车确认…"
                            color: "#666b75"
                            font.pixelSize: 14
                        }

                        TextEdit {
                            id: workbenchInput
                            property bool updatingFromController: false

                            anchors.fill: parent
                            anchors.margins: 10
                            color: "#ffffff"
                            font.pixelSize: 15
                            wrapMode: TextEdit.Wrap
                            focus: true

                            onTextChanged: {
                                if (!updatingFromController) {
                                    SessionController.submitKeystrokes(text, cursorPosition)
                                }
                            }
                            onCursorPositionChanged: {
                                if (!updatingFromController && mainWindow.visible && !floatingWindow.visible) {
                                    SessionController.submitKeystrokes(text, cursorPosition)
                                }
                            }

                            Keys.onPressed: (event) => {
                                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                    event.accepted = true
                                    SessionController.confirmWorkbench()
                                    updatingFromController = true
                                    clear()
                                    updatingFromController = false
                                    forceActiveFocus()
                                } else if (event.key === Qt.Key_Escape) {
                                    event.accepted = true
                                    updatingFromController = true
                                    clear()
                                    updatingFromController = false
                                    SessionController.submitKeystrokes("", 0)
                                } else if (SessionController.currentCandidates.length > 0
                                           && event.modifiers === Qt.NoModifier
                                           && event.key >= Qt.Key_1 && event.key <= Qt.Key_9) {
                                    const num = event.key - Qt.Key_0
                                    if (num <= SessionController.currentCandidates.length) {
                                        event.accepted = true
                                        SessionController.selectCandidate(num)
                                    }
                                }
                            }
                        }
                    }

                    // 当前词 1–9 手动纠偏候选栏
                    Rectangle {
                        width: parent.width
                        visible: SessionController.currentCandidates.length > 0
                        color: "#1f232b"
                        border.color: "#4a90e2"
                        border.width: 1
                        radius: 6
                        implicitHeight: workbenchCandFlow.implicitHeight + 12

                        Flow {
                            id: workbenchCandFlow
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 6
                            spacing: 6

                            Repeater {
                                model: SessionController.currentCandidates
                                delegate: Rectangle {
                                    required property var modelData
                                    radius: 4
                                    color: modelData.number === 1 ? "#2d4f7c" : "#2d3038"
                                    implicitWidth: wbCandText.implicitWidth + 12
                                    implicitHeight: wbCandText.implicitHeight + 6

                                    Text {
                                        id: wbCandText
                                        anchors.centerIn: parent
                                        text: modelData.number + ". " + modelData.text
                                        color: modelData.number === 1 ? "#ffffff" : "#d8dde6"
                                        font.pixelSize: 13
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        onClicked: {
                                            SessionController.selectCandidate(modelData.number)
                                            workbenchInput.forceActiveFocus()
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // 快流规整化实时结果
                    Column {
                        width: parent.width
                        spacing: 4
                        Text {
                            text: "快流整句规整化预览"
                            color: "#9aa3b2"
                            font.pixelSize: 12
                        }
                        Rectangle {
                            width: parent.width
                            implicitHeight: Math.max(36, fastPreviewText.implicitHeight + 12)
                            color: "#1c1e22"
                            radius: 5
                            Text {
                                id: fastPreviewText
                                anchors.fill: parent
                                anchors.margins: 8
                                wrapMode: Text.WordWrap
                                color: "#8ab4f8"
                                font.pixelSize: 14
                                text: SessionController.rawInputSlotText.length > 0
                                      ? SessionController.rawInputSlotText : "（等待输入…）"
                            }
                        }
                    }

                    // 慢流标准中文预览 + 学习提示
                    Column {
                        width: parent.width
                        spacing: 4
                        Row {
                            width: parent.width
                            spacing: 8
                            Text {
                                text: "慢流 AI 标准中文译写"
                                color: "#9aa3b2"
                                font.pixelSize: 12
                            }
                            Text {
                                text: "[" + SessionController.outputPreviewState + "]"
                                color: SessionController.outputPreviewState === "Ready" ? "#7ee787" : "#ffcc66"
                                font.pixelSize: 11
                            }
                        }
                        Rectangle {
                            width: parent.width
                            height: 74
                            color: "#1c1e22"
                            radius: 5
                            Text {
                                anchors.fill: parent
                                anchors.margins: 8
                                wrapMode: Text.WordWrap
                                font.pixelSize: 15
                                color: SessionController.modelAvailable ? "#ffffff" : "#888888"
                                text: {
                                    if (!SessionController.modelAvailable) {
                                        return "标准中文生成功能不可用（回车将回退提交快流规整化结果）"
                                    }
                                    if (SessionController.outputPreviewState === "Debouncing"
                                            || SessionController.outputPreviewState === "Generating") {
                                        return SessionController.outputPreviewText.length > 0
                                                ? SessionController.outputPreviewText + "（生成中…）"
                                                : "生成中…"
                                    }
                                    return SessionController.outputPreviewText.length > 0
                                           ? SessionController.outputPreviewText : "（空闲）"
                                }
                            }
                        }
                        Text {
                            width: parent.width
                            visible: SessionController.learningTipVisible
                            color: "#b7c0ce"
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                            text: SessionController.learningTipText
                        }
                    }

                    // 操作栏
                    Row {
                        width: parent.width
                        spacing: 8
                        Rectangle {
                            width: 132
                            height: 30
                            radius: 5
                            color: "#2d5ea8"
                            Text {
                                anchors.centerIn: parent
                                text: "确认并复制 (Enter)"
                                color: "white"
                                font.pixelSize: 12
                                font.bold: true
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    SessionController.confirmWorkbench()
                                    workbenchInput.updatingFromController = true
                                    workbenchInput.clear()
                                    workbenchInput.updatingFromController = false
                                    workbenchInput.forceActiveFocus()
                                }
                            }
                        }
                        Rectangle {
                            width: 84
                            height: 30
                            radius: 5
                            color: "#3a3d45"
                            Text {
                                anchors.centerIn: parent
                                text: "清空历史"
                                color: "#dcdcdc"
                                font.pixelSize: 12
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: SessionController.clearWorkbenchHistory()
                            }
                        }
                    }

                    // 已确认输出与历史记录区
                    Column {
                        width: parent.width
                        height: Math.max(80, parent.height - y - 4)
                        spacing: 4

                        Text {
                            text: "已确认输出（已自动写入系统剪贴板）"
                            color: "#9aa3b2"
                            font.pixelSize: 12
                        }

                        Rectangle {
                            width: parent.width
                            height: 44
                            color: "#18221b"
                            border.color: "#2f6b3d"
                            border.width: 1
                            radius: 5
                            Text {
                                anchors.fill: parent
                                anchors.margins: 8
                                elide: Text.ElideRight
                                verticalAlignment: Text.AlignVCenter
                                color: "#a5f3b4"
                                font.pixelSize: 14
                                text: SessionController.workbenchCommittedText.length > 0
                                      ? SessionController.workbenchCommittedText : "（尚无已确认输出）"
                            }
                        }

                        ListView {
                            width: parent.width
                            height: Math.max(40, parent.height - 74)
                            clip: true
                            spacing: 4
                            model: SessionController.workbenchHistory
                            delegate: Rectangle {
                                required property int index
                                required property string modelData
                                width: ListView.view.width
                                implicitHeight: histText.implicitHeight + 8
                                color: "#1c1e22"
                                radius: 4
                                Text {
                                    id: histText
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.margins: 8
                                    wrapMode: Text.WordWrap
                                    color: "#c8cdd6"
                                    font.pixelSize: 12
                                    text: "#" + (SessionController.workbenchHistory.length - index) + "  " + modelData
                                }
                            }
                        }
                    }
                }
            }

            // 右侧：常驻设置面板
            SettingsPanel {
                width: (parent.width - 12) * 0.44
                height: parent.height
                embeddedMode: true
                radius: 8
            }
        }
    }
}

