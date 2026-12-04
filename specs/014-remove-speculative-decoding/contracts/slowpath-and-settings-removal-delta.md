# 慢流与设置界面契约删减清单：`014-remove-speculative-decoding`

**Branch**: `014-remove-speculative-decoding` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/spec.md)

---

## 一、C++ 内部契约变更

### 1.1 `LlmEngine`（`babel/src/slowpath/LlmEngine.{h,cpp}`）

- **移除构造参数**：仅保留单参数构造 `explicit LlmEngine(std::filesystem::path modelPath);`。
- **移除机制**：不再支持内部双模型推测生成、KV cache 回滚校验以及 `ForbiddenTokenMask`（`⟦`/`⟧`/`|` 静态禁用位图与语法梗阻拦截）。
- **保持不变接口**：
  - `bool modelAvailable() const noexcept`
  - `static constexpr const char *kLearningTipSeparator = "<<<EN_TIP>>>"`
  - `QString generate(const QString &normalizedInput, bool includeLearningTip = false) const`

### 1.2 `ModelCatalog`（`babel/src/slowpath/ModelCatalog.{h,cpp}`）

- **移除接口**：`ModelDescriptor::DraftCandidate`、`RecommendedDraftModelProfile`、`classifyDraftCandidateByFileName()`、`recommendedDraftProfiles()`、`pairedDraftCandidate()`。
- **保持不变接口**：`scan()`、`recommendedProfiles()`、`classifyTierByFileName()`、`tierDebounceWindow()`。

---

## 二、QML ↔ C++（`SessionController` ↔ `SettingsPanel.qml`）契约删减

### 2.1 `SessionController` 移除属性、方法与信号

| 类型 | 移除符号 |
|------|----------|
| `Q_PROPERTY` | `recommendedDraftProfiles`、`speculativeDecodingNoticeText`、`speculativeDecodingEnabled` |
| C++ 方法 / 槽 | `recommendedDraftProfiles()`、`recommendedDraftProfilesVariant()`、`speculativeDecodingNoticeText()`、`speculativeDecodingEnabled()`、`setSpeculativeDecodingEnabled(bool)`、`pairedDraftModelPathForTier()`、`updateSpeculativeDecodingNoticeText()` |
| 信号 | `speculativeDecodingNoticeTextChanged()`、`speculativeDecodingEnabledChanged()` |

### 2.2 `SettingsPanel.qml` 移除 UI 区块

1. 删除 `"草稿模型（投机解码加速，可选）"` 标题及其下 `Repeater { model: SessionController.recommendedDraftProfiles ... }` 与自动识别提示 `Text`；
2. 删除 `"投机解码加速（实验性，默认关闭）"` 滑块开关 `Row`；
3. 删除 `SessionController.speculativeDecodingNoticeText` 提示展示 `Text`；
4. 保持学习提示气泡开关 `learningTipToggle`、三档主模型推荐 `recommendedProfiles`、本地目录模型列表 `availableModels` 及 GPLv3 声明完整不变。

---

## 三、不受影响模块

- **快流（`babel/src/fastpath/`）**：零改动。
- **IPC 协议与 macOS IMKit 前端（`babel/src/ipc/`、`macos/`）**：零改动。
- **主窗口工作台输入区（`babel/content/Main.qml`）**：零改动。
