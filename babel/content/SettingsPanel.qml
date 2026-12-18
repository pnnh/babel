import QtQuick

// 设置页面（FR-010/FR-011/FR-012/FR-013/FR-014）：展示约定本地模型目录下扫描到
// 的全部模型文件、三档推荐信息，支持点选热切换模型；复用同一 FloatingWindow 内
// 视图切换方案（research.md §11），非独立 Window。
// 数据绑定来源：babel/src/session/SessionController
// （contracts/qml-cpp-session-interface.md 二/三/四）。
Rectangle {
    id: settingsPanel
    property bool embeddedMode: false

    color: "#2b2b2b"
    radius: 8

    Flickable {
        anchors.fill: parent
        anchors.margins: 12
        clip: true
        contentWidth: width
        contentHeight: settingsColumn.implicitHeight
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: settingsColumn
            width: parent.width
            spacing: 8

            Row {
                width: parent.width
                Text {
                    text: "模型设置"
                    color: "white"
                    font.pixelSize: 18
                    font.bold: true
                }
                Item {
                    width: Math.max(8, parent.width - (settingsPanel.embeddedMode ? 80 : 140))
                    height: 1
                }
                Rectangle {
                    visible: !settingsPanel.embeddedMode
                    width: 56
                    height: 28
                    radius: 4
                    color: "#444444"
                    Text {
                        anchors.centerIn: parent
                        text: "返回"
                        color: "white"
                        font.pixelSize: 13
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: SessionController.closeSettings()
                    }
                }
            }

        Text {
            width: parent.width
            visible: SessionController.modelSwitching
            text: "模型加载中，请稍候…"
            color: "#ffcc66"
            font.pixelSize: 14
        }

        Text {
            width: parent.width
            visible: !SessionController.modelSwitching && SessionController.fallbackNoticeText.length > 0
            text: SessionController.fallbackNoticeText
            color: "#ffcc66"
            font.pixelSize: 13
            wrapMode: Text.WordWrap
        }

        Text {
            width: parent.width
            text: "当前模型：" + (SessionController.currentModelName.length > 0
                                   ? SessionController.currentModelName : "（不可用）")
            color: "#8ab4f8"
            font.pixelSize: 13
        }

        // 027-compact-gloss-and-openai-slowpath：慢流推理提供方切换与 OpenAI 兼容远端配置
        Rectangle {
            width: parent.width
            height: 1
            color: "#3d3d3d"
        }

        Text {
            width: parent.width
            text: "慢流推理后端"
            color: "#aaaaaa"
            font.pixelSize: 13
        }

        Row {
            spacing: 8
            Rectangle {
                width: 144
                height: 28
                radius: 4
                color: SessionController.slowPathProvider === "Local" ? "#2d6cdf" : "#3a3a3a"
                Text {
                    anchors.centerIn: parent
                    text: "本地离线 (llama.cpp)"
                    color: "white"
                    font.pixelSize: 12
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: SessionController.slowPathProvider = "Local"
                }
            }
            Rectangle {
                width: 170
                height: 28
                radius: 4
                color: SessionController.slowPathProvider === "Remote" ? "#2d6cdf" : "#3a3a3a"
                Text {
                    anchors.centerIn: parent
                    text: "远端服务 (OpenAI 兼容)"
                    color: "white"
                    font.pixelSize: 12
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: SessionController.slowPathProvider = "Remote"
                }
            }
        }

        Column {
            id: remoteConfigBox
            visible: SessionController.slowPathProvider === "Remote"
            width: parent.width
            spacing: 6

            property bool disableThinkingDraft: SessionController.remoteDisableThinking

            Connections {
                target: SessionController
                function onRemoteSlowPathConfigChanged() {
                    remoteBaseUrlInput.text = SessionController.remoteBaseUrl
                    remoteModelInput.text = SessionController.remoteModelName
                    remoteApiKeyInput.text = SessionController.remoteApiKey
                    remoteDebounceInput.text = String(SessionController.remoteDebounceMs)
                    remoteConfigBox.disableThinkingDraft = SessionController.remoteDisableThinking
                }
            }

            Row {
                width: parent.width
                spacing: 6
                Text {
                    width: 82
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Base URL:"
                    color: "#cccccc"
                    font.pixelSize: 12
                }
                Rectangle {
                    width: parent.width - 88
                    height: 26
                    radius: 4
                    color: "#1e1e1e"
                    border.color: "#444444"
                    border.width: 1
                    TextInput {
                        id: remoteBaseUrlInput
                        anchors.fill: parent
                        anchors.margins: 5
                        color: "white"
                        font.pixelSize: 12
                        clip: true
                        selectByMouse: true
                        text: SessionController.remoteBaseUrl
                    }
                }
            }

            Row {
                width: parent.width
                spacing: 6
                Text {
                    width: 82
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Model Name:"
                    color: "#cccccc"
                    font.pixelSize: 12
                }
                Rectangle {
                    width: parent.width - 88
                    height: 26
                    radius: 4
                    color: "#1e1e1e"
                    border.color: "#444444"
                    border.width: 1
                    TextInput {
                        id: remoteModelInput
                        anchors.fill: parent
                        anchors.margins: 5
                        color: "white"
                        font.pixelSize: 12
                        clip: true
                        selectByMouse: true
                        text: SessionController.remoteModelName
                    }
                }
            }

            Row {
                width: parent.width
                spacing: 6
                Text {
                    width: 82
                    anchors.verticalCenter: parent.verticalCenter
                    text: "API Key:"
                    color: "#cccccc"
                    font.pixelSize: 12
                }
                Rectangle {
                    width: parent.width - 88
                    height: 26
                    radius: 4
                    color: "#1e1e1e"
                    border.color: "#444444"
                    border.width: 1
                    TextInput {
                        id: remoteApiKeyInput
                        anchors.fill: parent
                        anchors.margins: 5
                        color: "white"
                        font.pixelSize: 12
                        echoMode: TextInput.Password
                        clip: true
                        selectByMouse: true
                        text: SessionController.remoteApiKey
                    }
                }
            }

            Row {
                width: parent.width
                spacing: 8
                Text {
                    width: 82
                    anchors.verticalCenter: parent.verticalCenter
                    text: "防抖 (ms):"
                    color: "#cccccc"
                    font.pixelSize: 12
                }
                Rectangle {
                    width: 72
                    height: 26
                    radius: 4
                    color: "#1e1e1e"
                    border.color: "#444444"
                    border.width: 1
                    TextInput {
                        id: remoteDebounceInput
                        anchors.fill: parent
                        anchors.margins: 5
                        color: "white"
                        font.pixelSize: 12
                        clip: true
                        text: String(SessionController.remoteDebounceMs)
                    }
                }
                Rectangle {
                    width: 36
                    height: 20
                    radius: 10
                    anchors.verticalCenter: parent.verticalCenter
                    color: remoteConfigBox.disableThinkingDraft ? "#4caf50" : "#555555"
                    Rectangle {
                        width: 16
                        height: 16
                        radius: 8
                        color: "#ffffff"
                        anchors.verticalCenter: parent.verticalCenter
                        x: remoteConfigBox.disableThinkingDraft ? parent.width - width - 2 : 2
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: remoteConfigBox.disableThinkingDraft = !remoteConfigBox.disableThinkingDraft
                    }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "关闭思考"
                    color: "#cccccc"
                    font.pixelSize: 12
                }
                Rectangle {
                    width: 84
                    height: 26
                    radius: 4
                    color: "#2d6cdf"
                    anchors.verticalCenter: parent.verticalCenter
                    Text {
                        anchors.centerIn: parent
                        text: "应用并保存"
                        color: "white"
                        font.pixelSize: 12
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            var parsedMs = parseInt(remoteDebounceInput.text)
                            if (isNaN(parsedMs)) {
                                parsedMs = 600
                            }
                            SessionController.applyRemoteSlowPathConfig(
                                remoteBaseUrlInput.text,
                                remoteModelInput.text,
                                remoteApiKeyInput.text,
                                parsedMs,
                                remoteConfigBox.disableThinkingDraft
                            )
                        }
                    }
                }
            }

            Text {
                width: parent.width
                visible: SessionController.remoteLastError.length > 0
                text: "远端状态异常：" + SessionController.remoteLastError
                color: "#ff8866"
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
        }

        Text {
            text: "推荐档位（供参考，不限制实际可选范围）"
            color: "#aaaaaa"
            font.pixelSize: 13
        }

        Repeater {
            model: SessionController.recommendedProfiles
            delegate: Text {
                width: settingsPanel.width - 24
                wrapMode: Text.WordWrap
                color: "#aaaaaa"
                font.pixelSize: 12
                text: "· " + modelData.tier + "档：" + modelData.modelName + "（" + modelData.quantization
                      + "，" + modelData.approxSizeDescription + "）目标硬件：" + modelData.targetHardwareDescription
            }
        }


        // 005-learning-tip-generation（T011，data-model.md 五，FR-008）：学习
        // 提示气泡开关，默认开启；纯 Rectangle（圆角滑块轨道+圆形滑块）+ MouseArea
        // 实现，不引入 QtQuick.Controls 依赖。
        Row {
            spacing: 8
            Rectangle {
                id: learningTipToggle
                width: 36
                height: 20
                radius: 10
                anchors.verticalCenter: parent.verticalCenter
                color: SessionController.learningTipEnabled ? "#4caf50" : "#555555"

                Rectangle {
                    width: 16
                    height: 16
                    radius: 8
                    color: "#ffffff"
                    anchors.verticalCenter: parent.verticalCenter
                    x: SessionController.learningTipEnabled ? parent.width - width - 2 : 2
                }

                MouseArea {
                    anchors.fill: parent
                    onClicked: SessionController.learningTipEnabled = !SessionController.learningTipEnabled
                }
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "中文核对提示（全档位默认开启）"
                color: "#aaaaaa"
                font.pixelSize: 12
            }
        }

        // 015-context-statistical-reranking（T009）：个人选词记忆计数展示与一键清空
        Row {
            spacing: 8
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: "个人选词记忆（已学习 " + SessionController.userLexiconEntryCount + " 条）"
                color: "#aaaaaa"
                font.pixelSize: 12
            }
            Rectangle {
                width: 68
                height: 24
                radius: 4
                color: "#444444"
                anchors.verticalCenter: parent.verticalCenter
                Text {
                    anchors.centerIn: parent
                    text: "清空记忆"
                    color: "white"
                    font.pixelSize: 12
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: SessionController.clearUserLexiconMemory()
                }
            }
        }

        // 018-multi-scheme-compact-dict（T013）：中文输入方案独立开关与无歧义编码自动转写开关
        Rectangle {
            width: parent.width
            height: 1
            color: "#3d3d3d"
        }

        Text {
            width: parent.width
            text: "中文输入方案（全拼默认开，可组合开启低重码方案）"
            color: "#aaaaaa"
            font.pixelSize: 13
        }

        Column {
            width: parent.width
            spacing: 6

            Row {
                spacing: 8
                Rectangle {
                    width: 36
                    height: 20
                    radius: 10
                    anchors.verticalCenter: parent.verticalCenter
                    color: SessionController.pinyinSchemeEnabled ? "#4caf50" : "#555555"
                    Rectangle {
                        width: 16
                        height: 16
                        radius: 8
                        color: "#ffffff"
                        anchors.verticalCenter: parent.verticalCenter
                        x: SessionController.pinyinSchemeEnabled ? parent.width - width - 2 : 2
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: SessionController.pinyinSchemeEnabled = !SessionController.pinyinSchemeEnabled
                    }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "全拼（白霜 Top 10万词库，至少保留一项开启）"
                    color: "#cccccc"
                    font.pixelSize: 12
                }
            }

            Row {
                spacing: 8
                Rectangle {
                    width: 36
                    height: 20
                    radius: 10
                    anchors.verticalCenter: parent.verticalCenter
                    color: SessionController.xiaoheSchemeEnabled ? "#4caf50" : "#555555"
                    Rectangle {
                        width: 16
                        height: 16
                        radius: 8
                        color: "#ffffff"
                        anchors.verticalCenter: parent.verticalCenter
                        x: SessionController.xiaoheSchemeEnabled ? parent.width - width - 2 : 2
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: SessionController.xiaoheSchemeEnabled = !SessionController.xiaoheSchemeEnabled
                    }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "小鹤音形（8105单字 + Top 3万四码词）"
                    color: "#cccccc"
                    font.pixelSize: 12
                }
            }

            Row {
                spacing: 8
                Rectangle {
                    width: 36
                    height: 20
                    radius: 10
                    anchors.verticalCenter: parent.verticalCenter
                    color: SessionController.gwoyeuSchemeEnabled ? "#4caf50" : "#555555"
                    Rectangle {
                        width: 16
                        height: 16
                        radius: 8
                        color: "#ffffff"
                        anchors.verticalCenter: parent.verticalCenter
                        x: SessionController.gwoyeuSchemeEnabled ? parent.width - width - 2 : 2
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: SessionController.gwoyeuSchemeEnabled = !SessionController.gwoyeuSchemeEnabled
                    }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "国语罗马字 + 形码辅助（8105单字 + Top 10万词）"
                    color: "#cccccc"
                    font.pixelSize: 12
                }
            }
        }

        // 016-neural-context-reranker（T010）：轻量本地语义上下文重排开关与模型可用性状态展示
        Row {
            width: parent.width
            spacing: 8
            Rectangle {
                id: neuralRerankerToggle
                width: 36
                height: 20
                radius: 10
                anchors.verticalCenter: parent.verticalCenter
                color: SessionController.neuralRerankerEnabled ? "#4caf50" : "#555555"

                Rectangle {
                    width: 16
                    height: 16
                    radius: 8
                    color: "#ffffff"
                    anchors.verticalCenter: parent.verticalCenter
                    x: SessionController.neuralRerankerEnabled ? parent.width - width - 2 : 2
                }

                MouseArea {
                    anchors.fill: parent
                    onClicked: SessionController.neuralRerankerEnabled = !SessionController.neuralRerankerEnabled
                }
            }
            Text {
                width: parent.width - neuralRerankerToggle.width - parent.spacing
                anchors.verticalCenter: parent.verticalCenter
                wrapMode: Text.Wrap
                text: "轻量语义重排（"
                      + (SessionController.neuralRerankerAvailable
                             ? ("已就绪：" + SessionController.neuralRerankerModelName)
                             : "未检测到轻量模型，当前使用统计重排")
                      + "）"
                color: "#aaaaaa"
                font.pixelSize: 12
            }
        }


        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: "本地模型目录文件（点选切换，耗时操作，热切换期间慢流暂不可用）"
            color: "#aaaaaa"
            font.pixelSize: 13
        }

        Column {
            width: parent.width
            spacing: 4

            Repeater {
                model: SessionController.availableModels
                delegate: Rectangle {
                    width: settingsPanel.width - 24
                    height: 36
                    radius: 4
                    color: modelData.fileName === SessionController.currentModelName
                           ? "#3a3a3a" : "#1e1e1e"
                    opacity: modelData.availability === "KnownUnloadable" ? 0.55 : 1.0

                    Row {
                        anchors.fill: parent
                        anchors.margins: 6
                        spacing: 6
                        Text {
                            text: modelData.fileName
                            color: "white"
                            font.pixelSize: 13
                        }
                        Text {
                            visible: modelData.availability === "KnownUnloadable"
                            text: "⚠ 不可用"
                            color: "#ff8866"
                            font.pixelSize: 12
                        }
                        Text {
                            visible: modelData.tierHint !== "Unknown"
                            text: "[" + modelData.tierHint + "]"
                            color: "#8ab4f8"
                            font.pixelSize: 12
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        enabled: !SessionController.modelSwitching
                        onClicked: SessionController.switchModel(modelData.filePath)
                    }
                }
            }

            Text {
                visible: SessionController.availableModels.length === 0
                text: "（约定本地模型目录下未发现任何 .gguf 文件）"
                color: "#888888"
                font.pixelSize: 12
            }
        }

        // 018-multi-scheme-compact-dict（T013，GPLv3 / LGPL-3.0 / Unicode 合规履约）：
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            text: "拼音词库源自 gaboolic/rime-frost（1.0.6 Top 10万裁剪，GPLv3，衍生自 iDvel/rime-ice）；小鹤鹤形码源自 boomker/rime-fast-xhup（LGPL-3.0）；国罗部首源自 Unihan（Unicode License），详见随包 LICENSE-rime-frost.txt / NOTICE-rime-frost.txt"
            color: "#666666"
            font.pixelSize: 11
        }
        }
    }
}
