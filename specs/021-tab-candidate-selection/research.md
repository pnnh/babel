# Research: Tab 候选首项确认与移除分隔符隐式直出

**Feature**: `021-tab-candidate-selection` | **Date**: 2026-12-07

## 1. 客观源码现状核查

### 1.1 `autoResolveUnambiguous` 与 `autoResolvedSurface` 全部引用链

经全文检索，分隔符隐式直出逻辑仅存在于以下内部链路，**未进入 IPC 协议、macOS Swift 客户端或慢流模型推理契约**：

- [babel/src/fastpath/FastCorrector.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.h#L18-L66)：
  - `FastCorrectorOptions::autoResolveUnambiguous`（默认 `false`）
  - 私有辅助方法 `buildLatticeCell(..., bool allowAutoResolve = false)` 的第 4 个布尔参数
- [babel/src/fastpath/FastCorrector.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp#L322-L328)：
  - `if (allowAutoResolve && m_options.autoResolveUnambiguous && ...)` 写入 `cell.autoResolvedSurface`
  - [L500-L503](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/FastCorrector.cpp#L500-L503) 计算 `allowAutoResolve` 并传入 `buildLatticeCell`
- [babel/src/fastpath/PinyinLattice.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/fastpath/PinyinLattice.h#L45-L58)：
  - `PinyinLatticeCell::autoResolvedSurface` 字段
  - `effectiveSurface()` 中的 `if (!autoResolvedSurface.isEmpty()) return autoResolvedSurface;`
- [babel/src/session/SessionController.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.h#L89-L90)：
  - `Q_PROPERTY(bool autoResolveUnambiguousEnabled ...)`、`autoResolveUnambiguousEnabled()`、`setAutoResolveUnambiguousEnabled()`
  - 私有成员 `m_autoResolveUnambiguousEnabled`、`m_autoResolveUserTouched`（L311-L312）
- [babel/src/session/SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp#L178)：
  - 构造 `FastCorrectorOptions`、QSettings 读写（L309-L311, L338-L339）、`applyInputSchemeOptionsToCorrector()`（L394）、开启小鹤/国罗时的联动开启（L428-L430, L446-L448）及 `setAutoResolveUnambiguousEnabled`（L455-L465）
- [babel/content/SettingsPanel.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/SettingsPanel.qml#L271-L300)：
  - “无歧义编码自动转写”开关 `Row` 组件
- **结论**：移除该机制无需修改 IPC JSON 协议或 `macos/BabelInputMethod/` 任何 Swift 代码。

---

### 1.2 macOS IMKit 与后端对 `Tab` 键的传递与修饰键定义

1. **Swift 客户端透传**：
   - [BabelInputController.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/BabelInputController.swift#L100-L119) 中：
     - Command / Control / Option 修饰键会在客户端直接清空预编辑并透传（`return false`）；
     - 其余按键（含无修饰 `Tab` 及 `Shift+Tab`）取 `keyCode = Int(event.keyCode)`（macOS US ANSI 下 `Tab` 为 `48`）与 `modifiers = Int(event.modifierFlags.rawValue)`，将控制字符（如 `\t` = `0x09`）清洗为空串后通过 `KEY_DOWN` 发往后端 `SessionController::handleImeKeyDown`。
2. **后端空白组字态透传**：
   - [SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp#L1324-L1332)：当 `m_imeComposingText.empty()` 时，仅 `[a-zA-Z]` 会进入组字态；`Tab`（`characters == ""`）命中第 1331 行，直接返回 `KeyDownResponsePayload{false, "NONE", ...}`，天然透传给宿主应用。
3. **Shift 修饰键掩码**：
   - macOS AppKit `NSEvent.ModifierFlags` 中 `shift` 对应 `1 << 17`（即 `0x20000`），与 `SessionController.cpp` L1313-L1315 已使用的 `kControlMask = 1 << 18`、`kOptionMask = 1 << 19`、`kCommandMask = 1 << 20` 属于同一套 `modifierFlags.rawValue` 位定义。
   - 在 `handleImeKeyDown` 处理 `keyCode == 48` 时，需检查 `(modifiers & kShiftMask) == 0`：
     - **空闲态**（`m_imeComposingText.empty()`）：无论是否有 Shift，均不进入组字态，返回 `consumed = false`。
     - **预编辑态 + `Shift+Tab`**：不触发 `selectCandidate(1)`（遵循用户确认的边界规则 3）。
     - **预编辑态 + 无 Shift 的 `Tab`**：若 `activeCandidateCell() != nullptr`，调用 `selectCandidate(1)`；无论候选栏是否可见，均消费该按键返回 `buildImePreeditResponse()`（不插入制表符、不打断预编辑）。

---

### 1.3 QML 主工作台 `Tab` 拦截机制

- [babel/content/Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml#L144-L181)：主编辑区 `TextArea`（或输入框）已通过 `Keys.onPressed` 处理 `Enter`、`Escape`、`1–9`、`Minus`、`Equal`。
- 目前未处理 `Qt.Key_Tab`：在 Qt Quick 中，未显式设置 `event.accepted = true` 时，`Tab` 会触发控件焦点向后切换（`Shift+Tab` 触发向前切换）。
- 将 `event.key === Qt.Key_Tab` 放在 `SessionController.currentCandidates.length > 0 && event.modifiers === Qt.NoModifier` 分支中，设置 `event.accepted = true` 并调用 `SessionController.selectCandidate(1)`：
  - 候选栏有候选且无修饰键（包含不含 Shift）时：选中第 1 候选且焦点不离开输入框；
  - 候选栏为空或按 `Shift+Tab` 时：不拦截选词，完全符合需求。

---

### 1.4 受影响测试与用户文档盘点

- [tests/fastpath/FastCorrectorTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/FastCorrectorTest.cpp)：
  - L280-L322（原零歧义自动直出用例）：需改为验证移除自动直出后空格/标点一律保留原字母；
  - L418-L448、L497-L541：移除 `opts.autoResolveUnambiguous` 赋值与 `autoResolvedSurface` 断言，其中原断言直出结果的测试应改为验证保留原词、同时通过 `candidates` 首位顺序或候选内容验证唯一定位/形码消歧依然精确生效。
- [tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/fastpath/FastCorrectorRealDictionaryPerformanceTest.cpp)：
  - L230-L266、L327、L360、L369：移除 `autoResolveUnambiguous` 与 `autoResolvedSurface` 断言，将 `realAuxSamples` 验证从 `toDisplayText() == 汉字` 改为验证 `toDisplayText() == 原输入（去掉末尾空格）` 且 `candidates[0].surfaceForm == 预期汉字`（继续覆盖 020 真实词库 `< 2ms` 词尾形码过滤性能与双开/英文优先排序）。
- [tests/session/SessionControllerTest.cpp](file:///Users/Larry/Projects/pnnh/babel/tests/session/SessionControllerTest.cpp)：
  - L875-L960（方案设置持久化测试 + `WorkbenchAutoResolveUpdatesDebugPreviewAndBackspacesCleanly`）：移除 `autoResolveUnambiguousEnabled` 断言，验证空格后 `debugPreviewText` / `rawInputSlotText` 保持原词、不再隐式直出；新增针对 `handleImeKeyDown(48, "", ...)` 的完整单元测试（全拼/英文/国罗/小鹤按 `Tab` 选第 1 候选、翻页后 `Tab`、空态 `Tab` 透传、Esc 收起候选后 `Tab` 无操作、无候选 `Tab` 无操作、`Shift+Tab` 不选词）。
- [README.md](file:///Users/Larry/Projects/pnnh/babel/README.md)：
  - L53 与 L163 对“无歧义编码自动转写”与空格/标点行为的描述需同步更新为“`Tab` 确认第 1 候选、空格与标点纯分词不直出”。
