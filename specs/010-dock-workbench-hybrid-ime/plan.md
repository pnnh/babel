# Implementation Plan: Dock 主窗口同屏工作台与混合整句输入统一校准

**Branch**: `010-dock-workbench-hybrid-ime`（基于 `main`，特性文档以 `specs/010-dock-workbench-hybrid-ime/` 隔离）

**Date**: 2026-11-14

**Spec**: [spec.md](./spec.md)

## Summary

本计划交付三项协同演进：① 将应用重构为统一常驻单进程架构，同时运行 `UnixDomainSocketServer` 与 Qt/QML GUI（`--daemon` 启动默认隐藏主窗口，保留 `Control+Option+Space` 全局浮窗，点击 macOS Dock 图标通过 `ApplicationActivate` 唤醒主窗口）；② 提供左右同屏分栏的主窗口工作台（左侧为可连续回车测试、历史展示与同步剪贴板的混合输入测试台，右侧常驻 `SettingsPanel`）；③ 将测试台、浮窗与 macOS IMKit 系统输入法统一校准回 [docs/IME.md](../../docs/IME.md) + [specs/007](../007-candidate-manual-correction/spec.md) 的整句混合输入与方案 A（整句混合缓冲 Marked Text + 双层原生候选面板 + `POLL_PREVIEW` 异步预览），撤销 `009` 逐字强制选词偏离。

## Technical Context

- **Language/Version**: C++23 (`babel_core` + `Babel` Qt6 Quick) / Swift 6 (`BabelInputMethod` IMKit + AppKit)
- **Primary Dependencies**: Qt 6 (Core, Qml, Quick, Gui, Widgets), `llama.cpp`, `sqlite3`, `spdlog`, macOS `InputMethodKit` / `Cocoa` / `GoogleTest`（零新增第三方库依赖）
- **Testing**: `GoogleTest` + `CTest`（覆盖快流分词/英文前缀树、`SessionController` 工作台与候选选择、IPC 整句状态机与真实词库延迟基准） + `build_and_install_imk.sh` Swift 编译签名校验

## Constitution Check

- **原则 I（显式需求是唯一授权范围）**：全部 14 条 FR 严格对应用户已确认的 4 项设计决策以及既有的 `docs/IME.md` / `specs/007` 契约，未引入磁盘持久化历史或个性化词频记忆等超纲特性。
- **原则 II（未决策不得默认）**：用户已在本轮清晰选定 4 项产品方案（方案 A / 选项 A），所有公共契约增量见 [hybrid-ime-workbench-contract.md](./contracts/hybrid-ime-workbench-contract.md)。
- **原则 III（推荐不是批准）**：所有行为以用户书面确认选项为准。
- **原则 IV（内部细节低摩擦）**：`120ms` 轮询间隔、`960×640` 窗口初始大小、`m_imeHistoryStack` 内部数据结构属内部实现细节。
- **原则 V（最小必要修改与实施边界）**：仅修改 `fastpath/`、`ipc/`、`session/`、`main.cpp`、`content/*.qml`、`macos/BabelInputMethod/` 及对应单元测试。
- **原则 VI（预授权质量基线）**：为所有新增公开方法补齐参数边界检查与单元测试。

## Project Structure

### Documentation (`specs/010-dock-workbench-hybrid-ime/`)

```text
specs/010-dock-workbench-hybrid-ime/
├── spec.md
├── plan.md
├── research.md
├── data-model.md
├── quickstart.md
├── tasks.md
├── checklists/
│   └── requirements.md
└── contracts/
    └── hybrid-ime-workbench-contract.md
```

### Source Code Touchpoints

```text
babel/main.cpp                                  # 统一单进程 + ApplicationActivate 事件监听
babel/src/fastpath/PinyinLattice.h              # 新增 EnglishPrefixTrie, tokenStart/tokenEnd, currentTokenIndex
babel/src/fastpath/PinyinTrie.{h,cpp}           # 双溢出上限常数与 maxOverreach 默认参数
babel/src/fastpath/EnglishWordList.{h,cpp}      # 前缀树重构 + 词频权重
babel/src/fastpath/FastCorrector.{h,cpp}        # 007 三态分词/合并置顶/Top-K=9/连打词组集成
babel/src/ipc/IpcMessage.{h,cpp}                # PollPreview 类型与 previewText/previewState/learningTip
babel/src/ipc/UnixDomainSocketServer.{h,cpp}    # POLL_PREVIEW 处理器与日志
babel/src/session/SessionController.{h,cpp}     # 统一整句混输状态机、007 selectCandidate、工作台与主窗口属性
babel/content/Main.qml                          # 左右同屏分栏主窗口 + FloatingWindow 共存
babel/content/FloatingWindow.qml                # 恢复 480x480 007 整句+竖排候选交互
babel/content/SettingsPanel.qml                 # 新增 embeddedMode 适配右侧常驻设置
macos/BabelInputMethod/IpcClient.swift          # 解析整句预览字段 + pollPreview()
macos/BabelInputMethod/CandidatePanel.swift     # 上下双层原生毛玻璃面板
macos/BabelInputMethod/BabelInputController.swift # 120ms 慢流异步刷新定时器
tests/fastpath/EnglishWordListTest.cpp          # 新增前缀树与权重测试
tests/fastpath/FastCorrectorTest.cpp            # 更新合并置顶断言并新增 007 测试
tests/fastpath/PinyinTrieTest.cpp               # 双溢出上限参数测试
tests/fastpath/PinyinLatticeTest.cpp            # 标点偏移与锚定字段测试
tests/session/SessionControllerTest.cpp         # 工作台确认、主窗口显隐、007 候选替换测试
tests/ipc/IpcProtocolTest.cpp                   # 方案 A 整句混合缓冲 IPC 测试与 26 字母延迟验证
```

## 阶段报告（宪章 v2.0.0）

1. **本阶段新增 Assumption**：依据代码实查确认 Qt `QApplication` 事件过滤器接收 Dock 点击触发的 `QEvent::ApplicationActivate`，无需额外 Cocoa Obj-C 委托包装。
2. **本阶段设置的默认值**：主窗口 `960×640`，Swift 端慢流轮询 `120ms`。
3. **超出显式需求的事项**：无。
4. **实际触碰的文件及必要性**：同上方 Project Structure 列表。
5. **用户委派及 Agent 实际选择**：无。

