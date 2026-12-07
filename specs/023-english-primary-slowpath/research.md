# Research: 英文主输出、中文次核对与慢流协作式取消

**Feature**: `023-english-primary-slowpath` | **Date**: 2026-12-07

## 1. 慢流主次反转与提示词重构分析

### 1.1 现状问题定位（[LlmEngine.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/LlmEngine.cpp#L85-L103)）

- 原 `kSystemPrompt` 要求“只输出改写后的标准简体中文句子……不要添加任何解释或前后缀”，而 `kLearningTipInstructionSuffix` 紧接着要求输出 `<<<EN_TIP>>>` + 英文表达建议，前后约束冲突；
- 同时原英文段仅要求“一句与原始草稿语义相关的地道英文表达建议”，未约束逐成分完整对应主语/谓语，导致面对含小错误的完整英文句（如 `"I want to develop an system level Input Method Project."`）时，7B 模型退化输出局部短语 `"An input method project at the system level."`。

### 1.2 重构设计

1. **双套独立提示词**：不再采用“主约束 + 后缀冲突拼接”的方式，在 `LlmEngine::generate` 中彻底拆分为：
   - `kEnglishOnlySystemPrompt`（`includeLearningTip == false`）：将中文、拼音/国罗/小鹤混杂草稿或有语法/拼写瑕疵的英文草稿，转换为**唯一一条完整、自然、语法正确的地道英文整句**，逐成分保留主语、谓语、宾语、时态、否定与修饰语义，直接修正冠词/拼写/大小写/连字符/搭配，禁止解释或前后缀。
   - `kEnglishWithZhGlossSystemPrompt`（`includeLearningTip == true`）：完成上述英文整句后，紧接着原样输出分隔符 `<<<ZH_GLOSS>>>`，再附上一句简短、自然的简体中文核对句（方便确认英文输出是否忠实原意），且附带覆盖 3 类高频场景（中英混杂、纯中文/拼音意图、带语法错的英文原句）的 few-shot 示例。
2. **分隔符与全档位放开**：
   - 将 `LlmEngine::kLearningTipSeparator` 更新为 `"<<<ZH_GLOSS>>>"`；
   - 在 [SessionController.cpp](file:///Users/Larry/Projects/pnnh/babel/babel/src/session/SessionController.cpp#L1101-L1106) 中移除 `TierHint::Medium || TierHint::High` 限制，改为 `const bool wantLearningTip = m_learningTipEnabled;`（Low 3B / Medium 7B / High 14B 全档位生效）。
   - 经全文排查，除 `LlmEngine.h/.cpp`、`SessionController.cpp` 与 `tests/slowpath/LlmEngineGenerateTest.cpp` 外，无任何其他模块硬编码 `<<<EN_TIP>>>`。

---

## 2. 默认 `Enter` 提交英文与 `Alt/Option+Enter` 提交中文

1. **客户端按键放行（[BabelInputController.swift](file:///Users/Larry/Projects/pnnh/babel/macos/BabelInputMethod/BabelInputController.swift#L100-L112)）**：
   - 022 已为预编辑态的 `Option+←/→` 开设白名单。本特性仅在同一白名单条件上补充 `(keyCode == 36 || keyCode == 76)`（US ANSI Return / Keypad Enter），即仅当 `hasMarkedText && !ctrl && !cmd && option` 时将 `Option+Enter` 送入后端；空闲态或含 Command/Control 仍维持重置并透传宿主应用。
   - **顺带前瞻记录**：二期（024）新增 `Option+/` 展开教学区时，只需在该白名单再加 `keyCode == 44`（物理 `/` 键，规避 macOS Option+/ 产生 `÷` 字符导致的识别歧义）。
2. **后端与工作台双路径提交**：
   - `SessionController` 抽取统一辅助（或扩展 `confirmWorkbench(bool commitSecondaryChinese = false)` 与 `resolveImeCommitText(bool commitSecondaryChinese)`）：
     - `commitSecondaryChinese == false`（默认 `Enter`）：`Ready && !m_outputPreview.content.isEmpty()` 时提交英文主句，否则回退快流规整文本（IMKit 下若仍为空则回退 `m_imeComposingText`）。
     - `commitSecondaryChinese == true`（`Alt/Option+Enter`）：`Ready && m_learningTipVisible && !m_learningTipText.isEmpty()` 时提交中文核对句，否则安全回退快流规整文本（或原输入文本），绝不提交空串。
   - [Main.qml](file:///Users/Larry/Projects/pnnh/babel/babel/content/Main.qml#L149-L156) 在 `Keys.onPressed` 捕获 `Qt.Key_Return || Qt.Key_Enter`，判断 `(event.modifiers & Qt.AltModifier) !== 0` 并传入 `SessionController.confirmWorkbench(...)`。

---

## 3. 慢流协作式取消与过期防护机制

- **引擎层（`LlmEngine`）**：
  - 增加 `mutable std::mutex m_generateMutex;` 保护单 `llama_context *m_ctx` 不会被交错重入访问；
  - `generate(..., const std::atomic<bool> *cancelFlag = nullptr)` 在 `llama_decode` 前及 token 循环每轮开始处检查 `cancelFlag && cancelFlag->load(std::memory_order_acquire)`，若置位立即跳过剩余解码、释放 `llama_sampler` 并返回空 `QString`。
- **调度层（`DebounceScheduler`）**：
  - 新增 `void reset();` 方法：清空 `m_pendingInput`、`m_timerArmed = false`，若 `!m_generationInFlight` 则迁回 `Idle`（若仍有在飞后台线程，则暂设 `m_state = Idle` 待 `markGenerationComplete()` 归位 `m_generationInFlight = false` 而不回退为旧句 `Stale`），彻底避免用户提交或 `Esc` 清空后旧定时器滞后触发。
- **会话层（`SessionController`）**：
  - 维护 `std::uint64_t m_slowPathGenerationSeq = 0;` 与 `std::shared_ptr<std::atomic<bool>> m_activeSlowPathCancel;`；
  - 新输入进入 `refreshNormalizedAndSlowPath()`、重置会话（`resetImeSession()` / `resetSessionData()`）或热切换模型时调用 `cancelInFlightSlowPath()`（置位旧原子取消令牌并递增版本号）；
  - 后台回调回到主线程后，仅当 `seq == self->m_slowPathGenerationSeq && !cancelFlag->load()` 时才写入预览结果；无论是否过期均按配对通知 `m_debounceScheduler->markGenerationComplete()` 解除 `m_generationInFlight`，并仅在确实仍属当前活跃输入态时更新 `m_outputPreview.generationState`。
