---
description: "Task list for 009-macos-pinyin-candidate-panel"
---

# Tasks: macOS 原生基础拼音候选与光标跟随 Panel

**Input**: Design documents from `/specs/009-macos-pinyin-candidate-panel/`

**Prerequisites**: `plan.md`、`spec.md`、`research.md`、`data-model.md`、`contracts/`、`quickstart.md` 全部就绪。

---

## Phase 1: 规范建立与演进文档更新

- [X] T001 更新 `.specify/feature.json`、`CLAUDE.md` 与 `docs/plan/macos-ime-evolution-plan.md`（更新 Subsystem 为 `xyz.huable.inputmethod.babel`，标记 Phase 1 已完成、Phase 2 进行中）。
- [X] T002 编写 `specs/009-macos-pinyin-candidate-panel/` 全套简体中文 Speckit 规范文档（`spec.md`、`plan.md`、`research.md`、`data-model.md`、`contracts/ipc-candidate-protocol-contract.md`、`quickstart.md`、`checklists/requirements.md`、`tasks.md`）。

---

## Phase 2: C++ 后端 —— 拼音音节切分、多候选检索与词库装配

- [X] T003 在 `babel/src/fastpath/PinyinTrie.h` 与 `PinyinTrie.cpp` 新增 `queryExactFullPinyin()`（`maxOverreach = 0`），不改变既有 `queryByFullPinyin()` 与 `queryByAbbrev()` 行为。
- [X] T004 在 `babel/src/fastpath/FastCorrector.h` 与 `FastCorrector.cpp` 新增 `ImeCandidate`、`ImeSegmentationResult` 与 `queryImePinyin()`：实现 410+ 汉语拼音音节切分（含 `'` 分隔与防孤立启发式）及五层候选合成/去重逻辑。
- [X] T005 在 `babel/src/session/SessionController.h` 将 `m_fastCorrector` 升级为 `std::shared_ptr` 并暴露 `fastCorrector()` 访问器；修复 `babel/main.cpp` 在 `--daemon` 模式下向 `UnixDomainSocketServer` 注入真实词库 `FastCorrector`。

---

## Phase 3: C++ 后端 —— IPC 分页载荷与步进选词状态机

- [X] T006 扩展 `babel/src/ipc/IpcMessage.h` 与 `IpcMessage.cpp` 中的 `KeyDownResponsePayload`，支持 `candidates`、`pageIndex`、`totalPages` 字段的 JSON 序列化。
- [X] T007 重构 `babel/src/ipc/UnixDomainSocketServer.h` 与 `UnixDomainSocketServer.cpp`：暴露可单测的 `handleKeyDown()` 与 `resetSession()`，实现字母输入、空格首选、`1~9` 选词、`-`/`=` 翻页、步进部分选词、`Backspace` 可逆回退、`Enter` 原文上屏、`Escape` 清空及修饰键透传。

---

## Phase 4: Swift 前端 —— 原生 `NSPanel` 候选窗与 Marked Text 交互

- [X] T008 新建 `macos/BabelInputMethod/CandidatePanel.swift`（`@MainActor` 单例、非激活毛玻璃 `NSPanel`、`1~9` 横向候选渲染、首选高亮、翻页提示、多屏 `visibleFrame` 上下翻转与左右防溢出）。
- [X] T009 更新 `macos/BabelInputMethod/IpcClient.swift`：定义 `KeyDownResult` 解析 `candidates`、`pageIndex`、`totalPages`，并新增 `sendReset()` 单向通知。
- [X] T010 更新 `macos/BabelInputMethod/BabelInputController.swift`：实现修饰键透传重置、`UPDATE_PREEDIT` 时 UTF-16 `setMarkedText` 与 `attributes(forCharacterIndex:lineHeightRectangle:)` 光标跟随、上屏/取消/`deactivateServer` 时即时隐藏 `CandidatePanel`。

---

## Phase 5: 单元测试与构建验证

- [X] T011 在 `tests/ipc/IpcProtocolTest.cpp` 补充覆盖：候选分页往返序列化、`FastCorrector::queryImePinyin` 切分与多层次检索、`UnixDomainSocketServer::handleKeyDown` 完整状态机测试（单字/词组/长句步进/翻页/退格/Enter/Esc/修饰键）。
- [X] T012 运行 `./macos/build_and_install_imk.sh` 验证 Swift 6 严格并发编译与包签名。
- [X] T013 编译 `Babel`、`IpcProtocolTest`、`FastCorrectorTest`、`PinyinTrieTest` 并运行 `ctest`，确保全部通过。

