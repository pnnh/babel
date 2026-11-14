# Contract: 混合整句输入状态机、工作台与双层 IPC 协议

**Spec**: [spec.md](../spec.md) ｜ **Data Model**: [data-model.md](../data-model.md)

## 一、Dock 主窗口显隐与工作台确认契约（FR-001~FR-004）

- 应用始终以单进程运行并同时启动 `UnixDomainSocketServer` 与 QML 引擎，设置 `quitOnLastWindowClosed = false`。
- `--daemon` 启动时 `mainWindowVisible` 初始为 `false`；非 `--daemon` 启动时初始为 `true`。
- 收到 `QEvent::ApplicationActivate` 且当前 `sessionState() == Hidden` 时调用 `requestShowMainWindow()`，置 `mainWindowVisible = true` 并发出 `mainWindowActivateRequested()` 前置窗口。
- `confirmWorkbench()` MUST 写入剪贴板、追加非空结果至 `workbenchHistory` 与 `workbenchCommittedText`、调用 `resetSessionData()` 清空输入草稿，MUST NOT 关闭主窗口、MUST NOT 调用 `m_pasteInjector`。

## 二、快流 `007` 分词与候选选择契约（FR-006~FR-010）

- `FastCorrector::buildLattice(rawInput, cursorPosition)` 按空白、FR-005 分隔标点（排除 `-`/`_`/`＿`）、词字符三态切分。
- 命中英文词表的词格位 MUST 保留英文候选置顶（编号 1）并与拼音/前缀候选合并（Top-K=9）。
- `SessionController::selectCandidate(number)` 根据 `currentTokenIndex` 与 `tokenStart`/`tokenEnd` 计算无状态替换串及光标位置（后非分隔符则自动补空格），经 `candidateReplacementReady(newText, newCursorPosition)` 回传 QML 刷新。

## 三、系统输入法方案 A 整句混合缓冲与 `POLL_PREVIEW` 契约（FR-012~FR-013）

- **KEY_DOWN**：
  - 非组合态仅 `a-z`/`A-Z`（无 Command/Control/Option）激活组合态；其余透传 `action="NONE", consumed=false`。
  - 组合态下 `Space` 追加 `' '` 到 `m_imeComposingText` 并更新 `markedText` 与整句预览，MUST NOT 单字提交；数字键 `1–9` 在末词有有效候选时原地替换并压栈以供 `Backspace` 撤销；`Enter` 优先提交 `outputPreviewText`（Ready 且非空）或回退提交 `normalizedCandidate` 并复位会话；`Esc` 与系统快捷键清空缓冲区并退出组合态。
- **POLL_PREVIEW**：无状态返回当前组合态最新 `previewText`/`previewState`/`learningTip`/`candidates`/`pageIndex`/`totalPages`（非组合态返回 `action="NONE", consumed=false`）。
- Swift `CandidatePanel` 在上层显示 `previewText` 与 AI 状态/`learningTip`，下层在 `candidates` 非空时显示 1–9 候选词与页码。

