# Data Model: 英文主输出、中文次核对与慢流协作式取消

**Feature**: `023-english-primary-slowpath` | **Date**: 2026-12-07

## 1. 慢流输出契约变化 (`babel::slowpath::LlmEngine`)

| 符号 / 语义 | 变更前 | 变更后 |
|---|---|---|
| `kLearningTipSeparator` | `"<<<EN_TIP>>>"` | `"<<<ZH_GLOSS>>>"` |
| `generate()` 主段 | 标准简体中文改写句 | **完整、自然且已纠错的地道英文整句** |
| `generate(..., true)` 副段 | 英文表达建议（仅 7B/14B） | **简短简体中文核对句**（全模型档位均可开启） |
| `generate()` 新增参数 | 2 个参数 | 增加可选第 3 参 `const std::atomic<bool> *cancelFlag = nullptr` |
| 并发/取消保护 | 无互斥与取消令牌 | `mutable std::mutex m_generateMutex` + token 级 `cancelFlag` 协作式提前退出 |

## 2. 防抖调度与会话状态扩展

### 2.1 `DebounceScheduler::reset()`（[DebounceScheduler.h](file:///Users/Larry/Projects/pnnh/babel/babel/src/slowpath/DebounceScheduler.h)）

- 清空 `m_pendingInput`、`m_timerArmed = false`，将 `m_state` 置回 `GenerationState::Idle`；
- 若此时 `m_generationInFlight == true`，保持 `m_generationInFlight = true` 直到后台线程回调 `markGenerationComplete()` 归位，避免并发进入 `llama_decode`。

### 2.2 `SessionController` 新增/调整字段与方法

| 字段 / 接口 | 类型 / 签名 | 说明 |
|---|---|---|
| `m_slowPathGenerationSeq` | `std::uint64_t` | 慢流生成世代号，每次输入变更/重置/提交时递增 |
| `m_activeSlowPathCancel` | `std::shared_ptr<std::atomic<bool>>` | 当前在飞推理的协作式取消标志 |
| `confirmWorkbench` | `Q_INVOKABLE void confirmWorkbench(bool commitSecondaryChinese = false)` | `false` 默认提交英文主句，`true` 提交中文核对句（未就绪时均回退快流） |
| `wantLearningTip` 计算 | `m_learningTipEnabled` | 移除 `Medium`/`High` 档位限制，Low（3B）同样支持中文核对提示 |

## 3. 提交快捷键映射矩阵

| 按键 | 所属模式 | 慢流 `Ready` 且对应段非空 | 慢流未就绪或对应段为空 / 模型不可用 |
|---|---|---|---|
| `Enter` | IMKit 组字态 / 工作台 | 提交英文主句（`m_outputPreview.content`） | 回退提交快流规整文本（`m_normalizedCandidate.content` / 原文） |
| `Alt+Enter`（macOS `Option+Enter`） | IMKit 组字态 / 工作台 | 提交中文核对句（`m_learningTipText`） | 回退提交快流规整文本（`m_normalizedCandidate.content` / 原文） |
| `Alt+Enter`（macOS `Option+Enter`） | IMKit 空闲态 | 透传宿主应用（`consumed = false`） | 透传宿主应用（`consumed = false`） |
