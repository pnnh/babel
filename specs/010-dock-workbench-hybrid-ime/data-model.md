# Data Model: Dock 主窗口同屏工作台与混合整句输入统一校准

**Spec**: [spec.md](./spec.md) ｜ **Research**: [research.md](./research.md)

## 一、快流数据模型增量（`babel/src/fastpath/`）

1. **`CandidateEntry::Source`**（`PinyinLattice.h`）：新增 `EnglishPrefixTrie`。
2. **`PinyinLatticeCell`**（`PinyinLattice.h`）：新增 `int tokenStart = 0;` 与 `int tokenEnd = 0;`（基于 `QString` UTF-16 字符下标）。
3. **`PinyinLattice`**（`PinyinLattice.h`）：新增 `int currentTokenIndex = -1;`。
4. **`PinyinTrie`**（`PinyinTrie.h`）：公开常量 `kMaxFullPinyinPrefixOverreach = 1` 与 `kMaxPrefixPredictionOverreach = 3`；`queryByFullPinyin` 新增默认参数 `std::size_t maxOverreach = kMaxFullPinyinPrefixOverreach`。
5. **`EnglishWordList`**（`EnglishWordList.h`）：内部重构为前缀树，按词频行序计算权重 `totalCount - index`，新增 `struct PrefixMatch { std::string word; double weight = 0.0; }`、`queryByPrefix()` 及 `wordWeight()`。
6. **`FastCorrector`**（`FastCorrector.h`）：`kTopKCandidates` 调整为 `9`；新增 `static bool isWordBoundaryDelimiter(QChar ch);`；`buildLattice(const QString &rawInput, int cursorPosition = -1)`。

## 二、IPC 协议模型增量（`babel/src/ipc/IpcMessage.h`）

- `MessageType` 新增 `PollPreview`（`"POLL_PREVIEW"`）。
- `KeyDownResponsePayload` 新增：
  - `std::string previewText`
  - `std::string previewState`
  - `std::string learningTip`

## 三、会话控制器增量（`babel/src/session/SessionController.h`）

- `Q_PROPERTY(QVariantList currentCandidates READ currentCandidates NOTIFY currentCandidatesChanged)`
- `Q_PROPERTY(bool mainWindowVisible READ mainWindowVisible WRITE setMainWindowVisible NOTIFY mainWindowVisibleChanged)`
- `Q_PROPERTY(QString workbenchCommittedText READ workbenchCommittedText NOTIFY workbenchCommittedTextChanged)`
- `Q_PROPERTY(QStringList workbenchHistory READ workbenchHistory NOTIFY workbenchCommittedTextChanged)`
- `Q_INVOKABLE void submitKeystrokes(const QString &text, int cursorPosition = -1);`
- `Q_INVOKABLE void selectCandidate(int number);`
- `Q_INVOKABLE void requestShowMainWindow();`
- `Q_INVOKABLE void confirmWorkbench();`
- `Q_INVOKABLE void clearWorkbenchHistory();`
- 信号：`candidateReplacementReady(newText, newCursorPosition)`、`currentCandidatesChanged()`、`mainWindowVisibleChanged()`、`mainWindowActivateRequested()`、`workbenchCommittedTextChanged()`。
- IMKit 整句组合状态维护 `m_imeComposingText`（整句混杂字符串）、`m_imeHistoryStack`（候选替换撤销快照）与 `pollImePreview()` 快照导出接口。

