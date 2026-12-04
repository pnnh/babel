# 神经语义上下文重排与零跳变缓存契约：`016-neural-context-reranker`

**Branch**: `016-neural-context-reranker` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/spec.md)

---

## 一、`INeuralContextPredictor` 与 `NeuralContextCache` 异步预热/零跳变契约

### 1.1 异步触发与同步只读查询约定

1. 后台工作线程仅响应显式 `prefetchAsync(contextKey, promptText)` 请求（词边界尾随空格、选词确认 `selectCandidate()` 后、或锚定词元携带有效且未命中缓存的前文时触发）。
2. `SessionController::submitKeystrokes()` 内候选重排 MUST 仅调用 `NeuralContextCache::lookup(contextKey)`：
   - 缓存命中且开关开启：立即将 `NeuralPredictionSnapshot` 传递给 `HybridContextReranker` 同步评分；
   - 缓存未命中、模型不可用或开关关闭：立即传入空快照执行纯统计重排（无历史时即 `013` 静态顺序），**严禁**阻塞等待模型推理。
3. 后台工作线程写入缓存完成时，MUST NOT 主动发送 `currentCandidatesChanged()`、`imeCompositionChanged()` 或任何 UI 重排刷新通知，确保已展现给用户的候选栏在按数字键 `1–9` 之前绝不发生异步位置跳变（`SC-002`）。
4. 当存在更新上下文触发并递增 `generation` 后，正在执行的旧上下文预测结果 MUST 被校验丢弃，禁止写入或覆盖最新语境状态。

---

## 二、`HybridContextReranker` 融合打分与选项 B 跨类浮升契约

1. **严格复用 `IContextReranker` 签名**：不改动 `FastCorrector` 分词/检索引擎、`UserLexiconStore` 持久化结构或 `StatisticalContextReranker` 类接口；仅通过切换/注入 `HybridContextReranker` 叠加路线 2。
2. **个人习惯优先级高于通用神经先验（`SC-003`）**：
   - 用户明确学习过的二元搭配（`b >= 0.8`）具备最高浮升层级（`priorityTier = 2`），且单次点击产生的 `statScore ≈ 9.01 > kMaxNeuralScore (7.5)`；
   - 静态二元先验（`s >= 1.0`）与强神经语义（`p >= 0.03`）处于次高浮升层级（`priorityTier = 1`），二者按 `totalScore` 竞争并支持冷启动（无用户学习历史）语义跨类浮升；
   - 个人强一元习惯（`u >= 1.8`）处于基础浮升层级（`priorityTier = 0`）。
3. **跨类浮升上限与同源保序**：所有浮升候选总计至多提取 `3` 项置顶；其余未浮升候选严格维持 `013` 各自连续同源区段与首页 3:3:3 配额切片，仅在连续同源区段内部按 `totalScore` 稳定微调并重算 `normalizedWeight`。
4. **冷启动 / 不可用零扰动**：全 0 信号（或开关关闭且无个人统计）时逐元素保留原候选序列、文案、原始权重与 `normalizedWeight`。
5. **严禁幻觉与破坏性改写**：`rerank()` 不得新增任何词表外词条，不得更改 `surfaceForm`、`displayText` 或 `source`，不得破坏策略 A 原文保留语义。

---

## 三、QML ↔ C++（`SessionController` ↔ `SettingsPanel.qml`）接口增量

| 成员 | 类型 | 签名 / 语义 |
|------|------|-------------|
| `neuralRerankerEnabled` | **新增可读写 `Q_PROPERTY`** | `bool neuralRerankerEnabled() const` / `void setNeuralRerankerEnabled(bool)`（默认 `true`，变化时立即清除待用状态并在有活跃草稿时重算候选，发射 `neuralRerankerStateChanged()`） |
| `neuralRerankerAvailable` | **新增只读 `Q_PROPERTY`** | `bool neuralRerankerAvailable() const`（底层独立轻量模型是否加载就绪，`NOTIFY neuralRerankerStateChanged`） |
| `neuralRerankerModelName` | **新增只读 `Q_PROPERTY`** | `QString neuralRerankerModelName() const`（就绪时返回轻量模型文件名，不可用时为空串，`NOTIFY neuralRerankerStateChanged`） |
| `neuralRerankerStateChanged()` | **新增信号** | 在注入新预测器、开关切换或平台引导加载完成后发出 |

### `SettingsPanel.qml` 控件约定

- 在“个人选词记忆（已学习 N 条）”控制行之后追加一行“轻量语义重排”开关（沿用纯 `Rectangle` 滑轨 + `MouseArea` 模式，不新增 QtQuick.Controls 导入）以及可读模型状态文本（已就绪展示模型文件名，未配置时显示“未检测到轻量重排模型，自动回退统计排序”）。

---

## 四、零退化与隔离边界

- 慢流 `babel::slowpath::LlmEngine`、`ModelCatalog`、`FastCorrector`、`UserLexiconStore`、`StatisticalContextReranker`、`ipc/`、`macos/` 与 `Main.qml` 均**保持零改动**；
- 桌面主窗口调试工作台与 macOS IMKit 输入法通过共享同一 `SessionController` 实例自动同步开关状态与预计算语义缓存。
