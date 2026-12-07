# 数据模型与接口契约: 桌面工作台设置页分离、系统输入法 T 字布局与按需教学提示面板

**Feature**: `024-ui-redesign-and-teaching-panel` | **Date**: 2026-12-07

---

## 1. 教学提示状态枚举 (`TeachingTipState`)

位置：`babel/src/session/OutputPreviewTypes.h`（与既有 `GenerationState` 并列）

```cpp
enum class TeachingTipState {
  Idle,        ///< 默认空闲态（慢流未就绪或尚未请求，面板收起）
  Generating,  ///< 后台异步推理中（展示“正在生成教学提示…”）
  Ready,       ///< 本轮教学提示生成完成且未失效
  Error        ///< 推理异常或模型不可用时不可展示的兜底态
};
```

状态转换规则：
1. **初始态 / 变更失效态**：`Idle`，`teachingTipVisible = false`，`teachingTipText = ""`。
2. **展开触发（仅当 `canShowTeachingTip == true`，即慢流 `Ready` 且英文输出非空）**：
   - 若当前草稿与英文输出命中 `m_teachingCacheKey` 且之前已完成过生成：`Idle`/`Ready` + `teachingTipVisible == false` → `teachingTipVisible = true`（直接显示缓存文本，无需重算）；
   - 否则：进入 `Generating`，`teachingTipVisible = true`，后台线程调用 `LlmEngine::generateTeachingTip(...)`。
3. **后台完成回调**：对比代际号 `genId == m_teachingGenerationId && !cancelFlag->load()` 且当前慢流仍为 `Ready`：
   - 若返回非空：转入 `Ready`，写入 `teachingTipText` 与 `m_teachingCacheKey`；
   - 若返回空字符串（且未被取消）：转入 `Error`（前端展示简短兜底说明“暂无法生成教学提示”）。
4. **关闭收起（再次按 `Alt+/` 或点击 🎓）**：
   - 保持已生成的缓存正文（若处于 `Generating` 则同时置位取消标志并回退 `Idle`），将 `teachingTipVisible = false`。
5. **会话作废（任何输入改动、移动/选词纠偏、提交或 `resetImeSession()`）**：
   - 立即置位 `cancelFlag`、递增 `m_teachingGenerationId`、清空缓存、状态置 `Idle`、`teachingTipVisible = false`。

---

## 2. `SessionController` 新增 QML 属性与槽契约

位置：`babel/src/session/SessionController.h`

### 2.1 只读属性（Q_PROPERTY）

| 属性名 | 类型 | 通知信号 | 说明 |
|---|---|---|---|
| `canShowTeachingTip` | `bool` | `outputPreviewStateChanged` / `outputPreviewTextChanged` | 当且仅当 `modelAvailable && outputPreview.generationState == Ready && !outputPreview.content.isEmpty()` 为 `true`（控制 🎓 显隐及 `Alt+/` 是否有效） |
| `teachingTipVisible` | `bool` | `teachingTipStateChanged` | 教学提示面板当前是否展开 |
| `teachingTipState` | `QString` | `teachingTipStateChanged` | `"Idle"` / `"Generating"` / `"Ready"` / `"Error"` |
| `teachingTipText` | `QString` | `teachingTipTextChanged` | 教学提示正文（2–3 条简化中文要点） |
| `isLowTierTeachingModel` | `bool` | `currentModelNameChanged` | 当前加载模型是否为 3B 低配档位（用于在教学区显示推荐升级 7B/14B 轻量提示） |

### 2.2 可调用槽函数（Q_INVOKABLE）

| 方法名 | 行为契约 |
|---|---|
| `void toggleTeachingTip()` | 若 `!canShowTeachingTip()` 直接返回 no-op；若 `teachingTipVisible == true` 则收起并取消进行中推理；若为 `false` 则展开并在未命中缓存时发起后台推理 |
| `void closeTeachingTip()` | 立即收起教学提示面板（若正在生成则取消该次后台任务） |

### 2.3 候选页大小常量调整

- `SessionController::kImeCandidatePageSize`：`9` → `5`（同时影响 [SessionController.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.h#L94) 与 [UnixDomainSocketServer.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/ipc/UnixDomainSocketServer.h#L26)）。

---

## 3. 平台无关键码抽象增量 (`ImeKeyEvent`)

位置：`babel/src/session/ImeKeyEvent.h` & `.cpp`

- 枚举 `ImeKey` 新增：`Slash`
- 三平台映射对照表：

| 平台 | 原始键码 / Keysym | 原始修饰位 | 映射结果 |
|---|---|---|---|
| macOS | `keyCode == 44` (`kVK_ANSI_Slash`) | `1 << 19` (`NSEventModifierFlagOption`) | `ImeKey::Slash` + `ImeModifier::Alt` |
| Windows | `virtualKey == 0xBF` (`VK_OEM_2`) | `0x01` (`MOD_ALT`) | `ImeKey::Slash` + `ImeModifier::Alt` |
| Linux | `keysym == 0x002F` (`XK_slash`) | `1 << 3` (`Mod1Mask`) | `ImeKey::Slash` + `ImeModifier::Alt` |

---

## 4. `LlmEngine` 教学推理接口契约

位置：`babel/src/slowpath/LlmEngine.h`

```cpp
QString generateTeachingTip(const QString &rawDraft,
                            const QString &englishOutput,
                            const QString &chineseGloss,
                            const std::atomic<bool> *cancelFlag = nullptr) const;
```

- 与 `generate(...)` 共用 `m_generateMutex` 互斥锁和 KV Cache 清理逻辑。
- 加锁前及每个 token 解码前检查 `cancelFlag && cancelFlag->load()`，命中即返回 `QString()`。
- 输出格式规范：使用简体中文分点（例如 `1. 纠错原因：...`、`2. 混输词汇：...`、`3. 表达建议：...`），过滤 markdown 代码围栏或思考前缀，总字数精简控制在约 150 tokens 以内。

---

## 5. IPC 协议扩展契约

位置：`babel/src/ipc/IpcMessage.h/.cpp`、`babel/src/ipc/UnixDomainSocketServer.cpp`、`macos/BabelInputMethod/IpcClient.swift`

### 5.1 新增消息类型

- `MessageType::RequestTeachingTip` ↔ 字符串 `"REQUEST_TEACHING_TIP"`
- 请求帧 payload：`{}`（由 Swift 在 🎓 被点击时调用 `ipcClient.requestTeachingTip()` 发送）
- 响应帧复用 `MessageType::RequestTeachingTip` + `KeyDownResponsePayload` 结构（使 `IpcClient.sendRequest(...)` 可直接解析并返回 `KeyDownResult`）。

### 5.2 `KeyDownResponsePayload` / `KeyDownResult` 新增字段

| 字段 | 类型 | 默认值 | 说明 |
|---|---|---|---|
| `teachingTip` | `string` | `""` | 教学提示正文内容（已就绪或加载占位前可为空） |
| `teachingState` | `string` | `"Idle"` | `"Idle"` / `"Generating"` / `"Ready"` / `"Error"` |
| `teachingVisible` | `bool` | `false` | 系统输入法浮窗右下教学提示栏是否应展开（即是否呈完整 T 字形态） |

### 5.3 向后兼容与轮询条件

- 所有已有字段保持不变；仅将 `candidates` 单页最大数量注释由 9 更新为 5。
- `BabelInputController` 的 `startOrUpdatePreviewPolling` 持续条件：
  `hasMarkedText && (previewState in ["Debouncing", "Generating", "Stale"] || teachingState == "Generating")`。
