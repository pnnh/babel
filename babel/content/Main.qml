import QtQuick
import QtQuick.Window

// 统一单进程 QML 根宿主（012-remove-floating-window）：仅托管主窗口工作台
QtObject {
    id: appRoot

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
                if (!SessionController.settingsVisible) {
                    workbenchInput.forceActiveFocus()
                }
            }
            function onSettingsVisibleChanged() {
                if (!SessionController.settingsVisible) {
                    workbenchInput.forceActiveFocus()
                }
            }
            function onWorkbenchInputClearRequested() {
                workbenchInput.updatingFromController = true
                workbenchInput.clear()
                workbenchInput.updatingFromController = false
                if (!SessionController.settingsVisible) {
                    workbenchInput.forceActiveFocus()
                }
            }
        }

        // 主视图与独立设置页在同窗口内互斥切换，保留输入框草稿与状态
        Item {
            id: workbenchRoot
            anchors.fill: parent
            anchors.margins: 12
            visible: !SessionController.settingsVisible

        Row {
            anchors.fill: parent
            spacing: (SessionController.workbenchInputMode === "Sentence" && SessionController.teachingTipVisible) ? 12 : 0

            // 左侧：混合输入测试台（教学提示未展开时占据全宽，展开时与右侧教学面板平分/按比例布局）
            Rectangle {
                id: workbenchPane
                width: (SessionController.workbenchInputMode === "Sentence" && SessionController.teachingTipVisible)
                           ? (parent.width - 12) * 0.58 : parent.width
                height: parent.height
                color: "#26282e"
                border.color: "#3c3f46"
                border.width: 1
                radius: 8

                Column {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 8

                    Row {
                        width: parent.width
                        spacing: 8
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "混合输入测试台"
                            color: "#ffffff"
                            font.pixelSize: 18
                            font.bold: true
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: {
                                if (SessionController.workbenchInputMode === "DirectEnglish") {
                                    return "纯英文直通 · Alt+\\ 切换模式"
                                }
                                if (SessionController.workbenchInputMode === "Word") {
                                    return "字词模式 · 1–5/Tab 选词即提交 · Alt+\\ 切换"
                                }
                                return "Enter 交英文 · Alt+Enter 交中文 · Alt+/ 教学 · Alt+\\ 切换"
                            }
                            color: "#8e94a0"
                            font.pixelSize: 11
                            elide: Text.ElideRight
                            width: Math.max(40, parent.width - 348)
                        }
                        Row {
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 4
                            Repeater {
                                model: [
                                    { key: "DirectEnglish", label: "纯英文", activeColor: "#4b5563" },
                                    { key: "Word", label: "字词", activeColor: "#1f6f43" },
                                    { key: "Sentence", label: "整句", activeColor: "#2563eb" }
                                ]
                                delegate: Rectangle {
                                    required property var modelData
                                    readonly property bool isCurrent: SessionController.workbenchInputMode === modelData.key
                                    width: 50
                                    height: 26
                                    radius: 6
                                    color: isCurrent ? modelData.activeColor : "#2f333c"
                                    border.color: isCurrent ? "#93c5fd" : "#454a56"
                                    border.width: 1
                                    Text {
                                        anchors.centerIn: parent
                                        text: modelData.label
                                        color: isCurrent ? "#ffffff" : "#b0b7c3"
                                        font.pixelSize: 11
                                        font.bold: isCurrent
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        onClicked: {
                                            SessionController.workbenchInputMode = modelData.key
                                            workbenchInput.forceActiveFocus()
                                        }
                                    }
                                }
                            }
                        }
                        Rectangle {
                            id: settingsGearButton
                            anchors.verticalCenter: parent.verticalCenter
                            width: 30
                            height: 28
                            radius: 6
                            color: gearMouse.containsMouse ? "#3b414d" : "#2f333c"
                            border.color: "#454a56"
                            border.width: 1
                            Text {
                                anchors.centerIn: parent
                                text: "⚙"
                                color: "#e5e7eb"
                                font.pixelSize: 15
                            }
                            MouseArea {
                                id: gearMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: SessionController.openSettings()
                            }
                        }
                    }

                    // 原始混杂输入槽（禁止中文与粘贴，仅允许英文字母、数字与半角符号）
                    Rectangle {
                        width: parent.width
                        height: 70
                        color: "#1a1b1e"
                        border.color: workbenchInput.activeFocus ? "#4a90e2" : "#3a3d45"
                        border.width: 1
                        radius: 6

                        Text {
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.margins: 10
                            visible: workbenchInput.text.length === 0
                            text: SessionController.workbenchInputMode === "DirectEnglish"
                                  ? "当前为【纯英文直通模式】：不弹候选、不做转写（按 Alt+\\ 切换回字词或整句）"
                                  : (SessionController.workbenchInputMode === "Word"
                                     ? "当前为【字词模式（默认）】：输入拼音或英文，按 1–5/Tab 选词即提交（按 Alt+\\ 切换整句）"
                                     : "试试输入：I today bu za xiang chi fan（1–5 选词，-/= 翻页，Enter 确认）")
                            color: "#666b75"
                            font.pixelSize: 13
                        }

                        TextEdit {
                            id: workbenchInput
                            property bool updatingFromController: false

                            function sanitizePrintableAscii(rawText) {
                                let out = ""
                                for (let i = 0; i < rawText.length; ++i) {
                                    const code = rawText.charCodeAt(i)
                                    if (code >= 0x20 && code <= 0x7E) {
                                        out += rawText.charAt(i)
                                    }
                                }
                                return out
                            }

                            anchors.fill: parent
                            anchors.margins: 10
                            color: "#ffffff"
                            font.pixelSize: 15
                            wrapMode: TextEdit.Wrap
                            focus: true
                            inputMethodHints: Qt.ImhLatinOnly

                            // 拦截右键弹出上下文粘贴菜单
                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.RightButton
                                onPressed: (mouse) => { mouse.accepted = true }
                                onClicked: (mouse) => { mouse.accepted = true }
                            }

                            onTextChanged: {
                                if (updatingFromController) {
                                    return
                                }
                                const sanitized = sanitizePrintableAscii(text)
                                if (sanitized !== text) {
                                    const prevCursor = cursorPosition
                                    const removedBeforeCursor = text.slice(0, prevCursor).length
                                        - sanitizePrintableAscii(text.slice(0, prevCursor)).length
                                    updatingFromController = true
                                    text = sanitized
                                    cursorPosition = Math.max(0, Math.min(sanitized.length,
                                                                          prevCursor - removedBeforeCursor))
                                    updatingFromController = false
                                }
                                SessionController.submitKeystrokes(text, cursorPosition)
                            }
                            onCursorPositionChanged: {
                                if (!updatingFromController && mainWindow.visible) {
                                    SessionController.submitKeystrokes(text, cursorPosition)
                                }
                            }

                            Keys.onPressed: (event) => {
                                if (event.matches(StandardKey.Paste)) {
                                    event.accepted = true
                                    return
                                }
                                const hasCtrlOrMeta = (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) !== 0
                                const isAltBackslash = ((event.modifiers & Qt.AltModifier) !== 0)
                                                       && !hasCtrlOrMeta
                                                       && ((event.modifiers & Qt.ShiftModifier) === 0)
                                                       && (event.key === Qt.Key_Backslash || event.text === "\\"
                                                           || event.text === "«" || event.text === "»")
                                if (isAltBackslash) {
                                    event.accepted = true
                                    SessionController.cycleWorkbenchInputMode()
                                    return
                                }
                                if (SessionController.workbenchInputMode === "DirectEnglish") {
                                    if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                        event.accepted = true
                                        SessionController.confirmWorkbench(false)
                                        updatingFromController = true
                                        clear()
                                        updatingFromController = false
                                        forceActiveFocus()
                                    }
                                    return
                                }
                                const isAltSlash = ((event.modifiers & Qt.AltModifier) !== 0)
                                                   && !hasCtrlOrMeta
                                                   && (event.key === Qt.Key_Slash || event.text === "/" || event.text === "÷")
                                if (isAltSlash) {
                                    event.accepted = true
                                    SessionController.toggleTeachingTip()
                                    return
                                }
                                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                    event.accepted = true
                                    const commitSecondaryChinese = (event.modifiers & Qt.AltModifier) !== 0
                                    SessionController.confirmWorkbench(commitSecondaryChinese)
                                    updatingFromController = true
                                    clear()
                                    updatingFromController = false
                                    forceActiveFocus()
                                } else if (event.key === Qt.Key_Escape) {
                                    event.accepted = true
                                    if (SessionController.dismissCandidates()) {
                                        return
                                    }
                                    updatingFromController = true
                                    clear()
                                    updatingFromController = false
                                    SessionController.submitKeystrokes("", 0)
                                } else if (SessionController.currentCandidates.length > 0
                                           && event.modifiers === Qt.NoModifier) {
                                    if (event.key >= Qt.Key_1 && event.key <= Qt.Key_5) {
                                        const num = event.key - Qt.Key_0
                                        if (num <= SessionController.currentCandidates.length) {
                                            event.accepted = true
                                            SessionController.selectCandidate(num)
                                        }
                                    } else if (event.key === Qt.Key_Tab) {
                                        event.accepted = true
                                        SessionController.selectCandidate(1)
                                    } else if (event.key === Qt.Key_Minus) {
                                        event.accepted = true
                                        SessionController.previousCandidatePage()
                                    } else if (event.key === Qt.Key_Equal) {
                                        event.accepted = true
                                        SessionController.nextCandidatePage()
                                    }
                                }
                            }
                        }
                    }

                    // 纯英文模式状态提示条
                    Rectangle {
                        width: parent.width
                        height: 36
                        visible: SessionController.workbenchInputMode === "DirectEnglish"
                        color: "#1f232b"
                        border.color: "#4b5563"
                        border.width: 1
                        radius: 6
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.left: parent.left
                            anchors.leftMargin: 10
                            text: "纯英文直通模式已启用：工作台不做候选提示与 AI 改写，按 Alt+\\ 或点击顶部按钮切换。"
                            color: "#9ca3af"
                            font.pixelSize: 12
                        }
                    }

                    // 常驻当前词 1–5 手动纠偏候选栏（纯英文模式下隐藏）
                    Rectangle {
                        width: parent.width
                        visible: SessionController.workbenchInputMode !== "DirectEnglish"
                        color: "#1f232b"
                        border.color: SessionController.currentCandidates.length > 0
                                      ? "#4a90e2"
                                      : (SessionController.candidateHintText.length > 0 ? "#5a6375" : "#343740")
                        border.width: 1
                        radius: 6
                        implicitHeight: Math.max(36, (SessionController.currentCandidates.length > 0
                                                      ? workbenchCandFlow.implicitHeight : emptyCandHint.implicitHeight) + 12)

                        Rectangle {
                            id: prevPageArrow
                            width: visible ? 22 : 0
                            anchors.left: parent.left
                            anchors.leftMargin: visible ? 6 : 0
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            anchors.topMargin: 6
                            anchors.bottomMargin: 6
                            visible: SessionController.hasPreviousCandidatePage
                            radius: 4
                            color: "#2b303b"
                            Text {
                                anchors.centerIn: parent
                                text: "◀"
                                color: "#8ab4f8"
                                font.pixelSize: 11
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    SessionController.previousCandidatePage()
                                    workbenchInput.forceActiveFocus()
                                }
                            }
                        }

                        Rectangle {
                            id: nextPageArrow
                            width: visible ? 22 : 0
                            anchors.right: parent.right
                            anchors.rightMargin: visible ? 6 : 0
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            anchors.topMargin: 6
                            anchors.bottomMargin: 6
                            visible: SessionController.hasNextCandidatePage
                            radius: 4
                            color: "#2b303b"
                            Text {
                                anchors.centerIn: parent
                                text: "▶"
                                color: "#8ab4f8"
                                font.pixelSize: 11
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    SessionController.nextCandidatePage()
                                    workbenchInput.forceActiveFocus()
                                }
                            }
                        }

                        Text {
                            id: emptyCandHint
                            anchors.left: prevPageArrow.right
                            anchors.right: nextPageArrow.left
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            visible: SessionController.currentCandidates.length === 0
                            color: SessionController.candidateHintText.length > 0 ? "#c5cdd9" : "#6b7280"
                            font.pixelSize: 12
                            elide: Text.ElideRight
                            text: SessionController.candidateHintText.length > 0
                                  ? SessionController.candidateHintText
                                  : "候选栏：输入字母实时提示英文与拼音候选（1–5 选词 · -/= 翻页 · Esc 收起）"
                        }

                        Flow {
                            id: workbenchCandFlow
                            anchors.left: prevPageArrow.right
                            anchors.right: nextPageArrow.left
                            anchors.top: parent.top
                            anchors.topMargin: 6
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            visible: SessionController.currentCandidates.length > 0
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

                    // 常驻调试预览栏：展示原始输入按词叠加手动纠偏后的混合句结果
                    Column {
                        width: parent.width
                        spacing: 4
                        Text {
                            text: "调试预览"
                            color: "#9aa3b2"
                            font.pixelSize: 12
                        }
                        Rectangle {
                            width: parent.width
                            implicitHeight: Math.max(34, debugPreviewTextItem.implicitHeight + 12)
                            color: "#1c1e22"
                            border.color: "#2e313a"
                            border.width: 1
                            radius: 5
                            Text {
                                id: debugPreviewTextItem
                                anchors.fill: parent
                                anchors.margins: 8
                                wrapMode: Text.WordWrap
                                color: SessionController.debugPreviewText.length > 0 ? "#f0c674" : "#6b7280"
                                font.pixelSize: 13
                                text: SessionController.debugPreviewText.length > 0
                                      ? SessionController.debugPreviewText : "（等待输入或手动纠偏…）"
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
                            implicitHeight: fastPreviewColumn.implicitHeight + 16
                            color: "#1c1e22"
                            radius: 5
                            Column {
                                id: fastPreviewColumn
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 8
                                spacing: 6

                                Text {
                                    id: fastPreviewText
                                    width: parent.width
                                    wrapMode: Text.WordWrap
                                    color: "#8ab4f8"
                                    font.pixelSize: 14
                                    text: SessionController.rawInputSlotText.length > 0
                                          ? SessionController.rawInputSlotText : "（等待输入…）"
                                }

                                Rectangle {
                                    width: parent.width
                                    height: 1
                                    color: "#2e313a"
                                    visible: SessionController.workbenchInputMode === "Sentence"
                                             && SessionController.slowPathGlossPreviewText.length > 0
                                }

                                Flickable {
                                    id: fastGlossFlickable
                                    width: parent.width
                                    height: Math.min(110, fastGlossText.implicitHeight)
                                    contentHeight: fastGlossText.implicitHeight
                                    clip: true
                                    visible: SessionController.workbenchInputMode === "Sentence"
                                             && SessionController.slowPathGlossPreviewText.length > 0
                                    Text {
                                        id: fastGlossText
                                        width: fastGlossFlickable.width
                                        wrapMode: Text.WordWrap
                                        color: "#9aa3b2"
                                        font.pixelSize: 12
                                        font.family: "Menlo, Monaco, monospace"
                                        text: SessionController.slowPathGlossPreviewText
                                    }
                                }
                            }
                        }
                    }

                    // 慢流标准英文主输出预览 + 中文核对提示 + 🎓 按需教学开关（仅整句模式显示）
                    Column {
                        width: parent.width
                        visible: SessionController.workbenchInputMode === "Sentence"
                        spacing: 4
                        Row {
                            width: parent.width
                            spacing: 8
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: "慢流 AI 标准英文译写"
                                color: "#9aa3b2"
                                font.pixelSize: 12
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: "[" + SessionController.outputPreviewState + "]"
                                color: SessionController.outputPreviewState === "Ready" ? "#7ee787" : "#ffcc66"
                                font.pixelSize: 11
                            }
                            Rectangle {
                                id: teachingCapButton
                                anchors.verticalCenter: parent.verticalCenter
                                visible: SessionController.canShowTeachingTip
                                width: 54
                                height: 22
                                radius: 5
                                color: SessionController.teachingTipVisible ? "#2d5ea8" : "#2f333c"
                                border.color: SessionController.teachingTipVisible ? "#5c9dff" : "#4a5160"
                                border.width: 1
                                Text {
                                    anchors.centerIn: parent
                                    text: "🎓 教学"
                                    color: "#ffffff"
                                    font.pixelSize: 11
                                    font.bold: SessionController.teachingTipVisible
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        SessionController.toggleTeachingTip()
                                        workbenchInput.forceActiveFocus()
                                    }
                                }
                            }
                        }
                        Rectangle {
                            width: parent.width
                            height: 62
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
                                        return "标准英文生成功能不可用（回车将回退提交快流规整化结果）"
                                    }
                                    if (SessionController.outputPreviewState === "Debouncing"
                                            || SessionController.outputPreviewState === "Generating"
                                            || SessionController.outputPreviewState === "Stale") {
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
                            text: SessionController.learningTipVisible ? ("中文核对：" + SessionController.learningTipText) : ""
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
                                    SessionController.confirmWorkbench(false)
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

            // 右侧：按需教学提示面板（默认隐藏，仅整句模式点击 🎓 或按 Alt+/ 后展开）
            Rectangle {
                id: teachingPane
                visible: SessionController.workbenchInputMode === "Sentence" && SessionController.teachingTipVisible
                width: visible ? (parent.width - 12) * 0.42 : 0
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
                            anchors.verticalCenter: parent.verticalCenter
                            text: "🎓 教学提示"
                            color: "#ffffff"
                            font.pixelSize: 16
                            font.bold: true
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "Alt+/ 开关"
                            color: "#8e94a0"
                            font.pixelSize: 11
                            width: Math.max(40, parent.width - 150)
                        }
                        Rectangle {
                            width: 48
                            height: 24
                            radius: 5
                            color: "#3a3d45"
                            Text {
                                anchors.centerIn: parent
                                text: "收起"
                                color: "#e5e7eb"
                                font.pixelSize: 11
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    SessionController.closeTeachingTip()
                                    workbenchInput.forceActiveFocus()
                                }
                            }
                        }
                    }

                    Rectangle {
                        width: parent.width
                        height: Math.max(120, parent.height - y - 4)
                        color: "#1c1e22"
                        border.color: "#2e313a"
                        border.width: 1
                        radius: 6

                        Flickable {
                            anchors.fill: parent
                            anchors.margins: 10
                            clip: true
                            contentWidth: width
                            contentHeight: teachingBodyText.implicitHeight
                            boundsBehavior: Flickable.StopAtBounds

                            Text {
                                id: teachingBodyText
                                width: parent.width
                                wrapMode: Text.WordWrap
                                font.pixelSize: 13
                                lineHeight: 1.4
                                color: SessionController.teachingTipState === "Error" ? "#f09090" : "#e5e7eb"
                                text: {
                                    if (SessionController.teachingTipState === "Generating") {
                                        return "正在生成教学提示…"
                                    }
                                    if (SessionController.teachingTipState === "Error") {
                                        return "暂无法生成教学提示，请检查模型后重试。"
                                    }
                                    return SessionController.teachingTipText.length > 0
                                           ? SessionController.teachingTipText
                                           : "点击 🎓 或按 Alt+/ 获取针对本句的语法与词汇解析。"
                                }
                            }
                        }
                    }
                }
            }
        }
        } // workbenchRoot

        // 独立内置模型设置视图（点击右上角 ⚙️ 进入，点击“返回”回到工作台）
        SettingsPanel {
            anchors.fill: parent
            anchors.margins: 12
            visible: SessionController.settingsVisible
            embeddedMode: false
            radius: 8
        }
    }
}

