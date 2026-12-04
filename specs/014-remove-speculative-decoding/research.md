# 技术调研与架构决策：`014-remove-speculative-decoding`

**Branch**: `014-remove-speculative-decoding` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/014-remove-speculative-decoding/spec.md)

本文件记录 `/speckit-plan` Phase 0 对投机解码与 `ForbiddenTokenMask` 全部源码及测试调用链的审计结论与架构简化决策。

---

## 1. `LlmEngine` 收敛为纯单模型原生 `llama_sampler_chain` 采样链

- **Decision**:
  - 将 `LlmEngine` 构造函数收窄为 `explicit LlmEngine(std::filesystem::path modelPath)`（移除 `draftModelPath` 参数）。
  - 从 `LlmEngine.h/.cpp` 删除全部草稿模型成员与逻辑：`m_draftModelPath`、`m_draftModelAvailable`、`m_draftModel`、`m_draftCtx`、`makeSingleTokenBatch()`，以及约 300 行投机解码双模型推测/批量验证/KV cache 回滚循环分支。
  - 按用户显式追加授权，一并删除 `ForbiddenTokenMask` 类及其缓存成员 `m_forbiddenTokenMask` / `m_draftForbiddenTokenMask`。
  - `LlmEngine::generate()` 单模型自回归采样改回使用原生轻量级 `llama_sampler_chain`（仅挂载 `llama_sampler_init_temp(0.3f)` 与 `llama_sampler_init_dist(0)`，每步直接调用 `llama_sampler_sample(smpl, m_ctx, -1)`）。
- **Rationale**:
  - `004` 最新基准复测确认投机解码在中配（7B+0.5B）慢 `1.24–1.46×`、高配（14B+1.5B）短句略慢且额外多占约 `5.5 GB` RSS 内存；结合 `013` 改由手动选词消歧、发送给慢流的始终是短小干净文本，投机解码已失去收益场景。
  - `013` 已彻底移除向慢流注入 `⟦...⟧` 歧义标注的路径，原用于防止 `⟦`/`⟧`/`|` 泄漏的 `ForbiddenTokenMask` 亦失去存在前提。回归原生 `llama_sampler_chain` 可免去模型加载时的全词表（~151,936 token）UTF-8 解码扫描及每 token 全词表数组构造拷贝，显著简化 `LlmEngine.cpp`（从 ~797 行精简至 ~220 行以内）。
- **Alternatives considered**:
  - 保留 `draftModelPath = {}` 空默认参数或保留手工 `std::vector<llama_token_data>` 循环：徒留死参数与冗余内存分配，已否决。

---

## 2. `ModelCatalog` 剥离草稿模型配对与推荐，完整保留主模型档位体系

- **Decision**:
  - 从 `ModelCatalog.h/.cpp` 删除 `ModelDescriptor::DraftCandidate`、`RecommendedDraftModelProfile`、`classifyDraftCandidateByFileName()`、`recommendedDraftProfiles()`、`pairedDraftCandidate()`。
  - 完整保留 `ModelDescriptor::TierHint`、`ModelDescriptor::Availability`、`RecommendedModelProfile`、`ActiveModelRuntimeState`、`scan()`、`recommendedProfiles()`、`classifyTierByFileName()`、`tierDebounceWindow()`。
- **Rationale**:
  - `classifyTierByFileName()` 与 `tierDebounceWindow()` 继续负责主模型低/中/高配动态防抖时长（200ms / 500ms / 800ms）及中/高配学习提示开关判定；`scan()` 本身枚举目录下全部 `.gguf` 文件，磁盘若残留此前下载的 0.5B/1.5B 模型文件时天然保持静默兼容，不会将其误挂为辅助草稿模型。
- **Alternatives considered**:
  - 在 `scan()` 中硬编码隐藏 0.5B/1.5B 模型：已否决，用户自行下载的模型文件可能被当作独立普通本地模型点选验证，保持透明枚举且不自动删除用户磁盘文件。

---

## 3. `SessionController` 移除投机解码开关、提示与草稿查表逻辑

- **Decision**:
  - 从 `SessionController.h/.cpp` 移除 `recommendedDraftProfiles`、`speculativeDecodingNoticeText`、`speculativeDecodingEnabled` 三个 `Q_PROPERTY` 及其读写函数、`NOTIFY` 信号与私有成员变量 `m_speculativeDecodingNoticeText`、`m_speculativeDecodingEnabled`。
  - 移除 `lookupPairedDraftModelPath()`、`pairedDraftModelPathForTier()` 与 `updateSpeculativeDecodingNoticeText()`。
  - `bootstrapPlatformDefaults()` 与 `switchModel()` 直接使用单参数构造 `std::make_shared<babel::slowpath::LlmEngine>(path)`，不再在模型加载/切换后台线程中调用 `ModelCatalog::scan()` 查找配对草稿模型。
- **Rationale**:
  - 既消除无意义的文件系统枚举与多余热重载触发点，也令 `SessionController` 职责更加纯粹聚焦于主模型管理、防抖和学习提示控制。
- **Alternatives considered**:
  - 在 C++ 中保留空壳属性只返回空值：本仓库 C++ 与 QML 同步编译，保留废弃契约会引入死代码，已否决。

---

## 4. `SettingsPanel.qml` 界面精简

- **Decision**:
  - 从 `babel/content/SettingsPanel.qml` 移除“草稿模型（投机解码加速，可选）”标题、`recommendedDraftProfiles` `Repeater` 列表、自动搭配说明文本、“投机解码加速（实验性，默认关闭）”开关控件以及 `speculativeDecodingNoticeText` 提示文本区块。
  - 完整保留主模型推荐档位、学习提示开关、本地模型列表与 GPLv3 声明（同时按最小顺带原则清理原 `SettingsPanel.qml` 顶部过时注记中的 `FloatingWindow` / `recommendedDraftProfiles` 相关注释描述，或仅删除投机解码代码块及学习提示中对“上方投机解码开关”的引用注释）。
- **Rationale**:
  - 严格贯彻 `FR-001` 与 `SC-001`，消除设置界面误导性实验开关。
- **Alternatives considered**:
  - 仅设置 `visible: false` 隐藏元素：已否决，不满足 `SC-003` 零残留引用要求。

---

## 5. 测试套件精准清理与回归保护

- **Decision**:
  - `tests/slowpath/ModelCatalogTest.cpp`：删除 4 个草稿模型专属用例，保留 7 个主模型扫描/魔数/推荐/档位/防抖用例。
  - `tests/slowpath/LlmEngineGenerateTest.cpp`：删除 5 个草稿模型投机解码用例、`findRealDraftModelFile()` 以及 3 个仅验证 `ForbiddenTokenMask` 屏蔽 `⟦`/`⟧`/`|` 与语法梗阻的旧用例（`GenerateOnHighAmbiguityDensityInputNeverLeaksAnnotationSymbols`、`GenerateOnGrammarStallTerminatesEarlyWithoutCrashing`、`GenerateIncludeLearningTipTrueNeverLeaksLatticeAnnotationSymbols`）；更新 `GenerateAcceptsStructuredAnnotationTextWithoutSignatureChange` 改为验证普通纯混合短句输入调用（不再断言旧版 `⟦`/`⟧`/`|` 过滤）；保留并继续运行单模型基础生成、多轮重复调用防 KV 崩溃、合法混排、以及学习提示默认/开启生成用例。
  - `tests/session/SessionControllerTest.cpp`：删除 7 个投机解码/草稿相关用例（`RecommendedDraftProfilesExposesFixedTwoCandidates`、`SpeculativeDecodingNoticeText*`、`SwitchingTargetModelTierAutomaticallyRematchesDraftModel`、`SpeculativeDecodingDisabledByDefault`）及其临时目录/符号链接辅助函数；完整保留模型热切换、回退、防抖档位动态切换、学习提示以及 `013` 工作台全部测试。
- **Rationale**:
  - 移除针对已废弃机制的真实大模型对比/符号链接测试后，在不弱化任何核心回归覆盖度的前提下，能进一步精简维护体积并显著提升测试执行速度。
- **Alternatives considered**:
  - 将草稿测试用例注释禁用：违反项目规范与 `FR-007`，已否决。
