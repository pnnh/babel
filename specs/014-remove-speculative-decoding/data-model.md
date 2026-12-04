# 数据模型与状态变更：`014-remove-speculative-decoding`

**Branch**: `014-remove-speculative-decoding` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/spec.md)

本文档记录移除投机解码加速与 `ForbiddenTokenMask` 后，各慢流实体与会话状态模型的删减与保留不变式。

---

## 1. `babel::slowpath::LlmEngine`

| 成员 | 变更类型 | 说明 |
|------|----------|------|
| `LlmEngine(std::filesystem::path modelPath)` | **简化签名** | 移除可选参数 `std::filesystem::path draftModelPath = {}` |
| `m_draftModelPath`, `m_draftModelAvailable`, `m_draftModel`, `m_draftCtx` | **删除** | 移除全部草稿模型句柄与生命周期字段 |
| `m_forbiddenTokenMask`, `m_draftForbiddenTokenMask`, `ForbiddenTokenMask` | **删除** | 移除全词表禁用字符扫描类与成员位图 |
| `m_modelPath`, `m_modelAvailable`, `m_model`, `m_ctx`, `kLearningTipSeparator` | **保留** | 单一目标模型句柄、`generate(normalizedInput, includeLearningTip)` 与析构/KV 清理保持原样 |

### 采样与状态不变式

- `m_modelAvailable == true` 当且仅当 `m_model != nullptr && m_ctx != nullptr`。
- 单次 `generate()` 内部仅操作唯一的 `m_ctx`（先 `llama_memory_clear`，再 `llama_decode` prompt，最后 `llama_sampler_chain` 逐 token 采样直至 EOG 或 `effectiveMaxOutputTokens` 上限）。

---

## 2. `babel::slowpath::ModelDescriptor` & `ModelCatalog`

| 类型 / 方法 | 变更类型 | 说明 |
|-------------|----------|------|
| `ModelDescriptor::DraftCandidate` | **删除** | 移除 `None / Size0_5B / Size1_5B` 枚举 |
| `RecommendedDraftModelProfile` | **删除** | 移除草稿推荐档位结构体 |
| `classifyDraftCandidateByFileName()`, `recommendedDraftProfiles()`, `pairedDraftCandidate()` | **删除** | 移除草稿关键词识别、推荐清单及目标-草稿配对函数 |
| `TierHint`, `Availability`, `RecommendedModelProfile`, `ActiveModelRuntimeState` | **保留** | 低/中/高配分类、GGUF 魔数校验、三档推荐列表与热切换回退栈完全保留 |
| `scan()`, `recommendedProfiles()`, `classifyTierByFileName()`, `tierDebounceWindow()` | **保留** | 目录扫描、三档静态配置与 200ms/500ms/800ms 防抖窗口映射不变 |

---

## 3. `babel::session::SessionController`

| 成员 | 变更类型 | 说明 |
|------|----------|------|
| `recommendedDraftProfiles` / `recommendedDraftProfilesVariant()` | **删除** | 移除草稿模型推荐只读属性与转换方法 |
| `speculativeDecodingNoticeText` / `speculativeDecodingNoticeTextChanged()` | **删除** | 移除投机解码状态文案属性、信号与字段 |
| `speculativeDecodingEnabled` / `setSpeculativeDecodingEnabled()` / `speculativeDecodingEnabledChanged()` | **删除** | 移除投机解码开关属性、热重载触发器、信号与字段 |
| `pairedDraftModelPathForTier()`, `updateSpeculativeDecodingNoticeText()`, `lookupPairedDraftModelPath()` | **删除** | 移除草稿查表与提示计算辅助 |
| `bootstrapPlatformDefaults()`, `switchModel()`, `applyModelSwitchResult()` | **精简** | 直接构造单参数 `LlmEngine(path)`，其余防抖调整、级联回退历史与学习提示逻辑原样保留 |
