# Implementation Plan: 慢流两档精简、OpenAI 兼容远端后端与紧凑歧义参考表自动消歧

**Branch**: `027-compact-gloss-and-openai-slowpath` | **Date**: 2026-12-18 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath/spec.md)

**Input**: Feature specification from [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath/spec.md)

**语言（宪章《语言与文档规范》）**：本 plan 及同特性文档全部使用简体中文；类名、路径、API 等技术标识符保留英文。

---

## Summary

本特性围绕整句免选词消歧准确率与远端强模型接入，分三部分增量演进：
1. **整句「原句 + 紧凑歧义参考表」**：保持 `空格 = 分词、保留原文` 不变，在 `PinyinLattice` 新增 `toSlowPathPromptInput()`，仅对未手动锁定且命中中文编码的纯字母词元生成行式 `歧义词参考：`（无 JSON 符号与静态概率；功能词撞码首项标注 `token(en)`；自适应 Top 12 / 5 / 3 截断；复用 `HybridContextReranker` 排序），并更新慢流提示词声明非穷举语义。
2. **远端 OpenAI 兼容慢流后端**：抽离 `SlowPathBackend` 接口，保留 `LlmEngine` 本地离线实现，新增基于 `Qt6::Network` 的 `OpenAiCompatibleBackend` 支持 `/v1/chat/completions`（适配 Ollama / `llama-server` / `vLLM`）、默认关闭思考过程 + 400 兼容重试 + `<think>` 剥离兜底、工作线程协作式 `abort()` 取消及错误安全降级；设置页增加切换与配置持久化。
3. **本地慢流两档精简**：将 `ModelCatalog` / `ModelPaths` 从 3B/7B/14B 三档收缩为 `Low(7B, 500ms)` 与 `High(14B, 800ms)` 两档，移除 3B 档位及低档教学降级文案；`1.5B` 轻量候选重排保持独立不变。

---

## Technical Context

- **Language/Version**: C++23 / Qt 6 Core, QML, Network + macOS Swift 6（仅做编译兼容核验，不改动 IMKit 前端代码）
- **Primary Dependencies**: Qt6 (`Core`, `Qml`, `Quick`, `Network`), `llama.cpp`, `spdlog`, `sqlite3`, GoogleTest（**零新增外部依赖**）
- **Storage**: `QSettings`（新增 `[slowPath]` 组保存 `provider` 与远端配置）+ 环境变量覆盖（`BABEL_REMOTE_BASE_URL` / `BABEL_REMOTE_MODEL` / `BABEL_REMOTE_API_KEY`）
- **Testing**: GoogleTest / CTest（含 `QTcpServer` 本地 Mock OpenAI HTTP 集成测试）
- **Target Platform**: macOS（主开发平台）/ Windows / Linux 通用 C++ 核心
- **Performance Goals**: 紧凑参考表构造 `<0.5ms`；远端在飞请求取消响应 `<50ms`；本地 `7B/14B` 防抖保持 `500ms / 800ms`，远端默认防抖 `300ms`
- **Constraints**: 不改变空格分词语义、不阻塞输入法主线程/候选框、不升级本地 `1.5B` 重排模型

---

## Constitution Check

对照 `.specify/memory/constitution.md`（原则 I–VI 与判定程序 (a)–(e)）：

- **显式需求与范围（原则 I & V）**：所有改动严格对应已确认的 US1–US3；不改动空格键语义、不触碰 `CandidatePanel.swift`、不将重排升级至 3B、不引入第三方网络库。
- **未决策与判定程序门禁（原则 II & III）**：
  - 用户已通过 4 项回答明确外部行为：(1) 本地两档（7B/14B）与远端 OpenAI 兼容配置解耦（独立防抖 300ms）；(2) 默认关闭思考过程并剥离残留标签；(3) 高频英文功能词撞码仍入表且英文首位；(4) 保持空格分词、直接开 Feature 实现。
  - **纯内部细节单行记录（原则 IV）**：
    - `SlowPathBackend` 抽象虚基类拆分为独立头文件 `SlowPathBackend.h`，`LlmEngine` 与 `OpenAiCompatibleBackend` 分别继承实现。
    - `OpenAiCompatibleBackend` 内部使用 `QTcpServer`/Qt 事件循环实现 25ms 取消轮询与 `QNetworkReply::abort()`。
    - 响应 `<think>...</think>` 剥离逻辑封装为纯字符串辅助函数 `stripThinkingMarkup()`，同时覆盖未闭合前导 `<think>` 与 `reasoning_content` 忽略。
    - `PinyinLattice::AmbiguousTokenGloss` 去重采用 `std::unordered_set<std::string>`，按候选原始顺序收集。
  - **判定程序结论**：无未决的外部行为/契约/依赖/性能量级项，全部门禁通过。

---

## Project Structure

### Documentation (this feature)

```text
specs/027-compact-gloss-and-openai-slowpath/
├── spec.md                                           # 特性需求规格
├── plan.md                                           # 本实施计划
├── research.md                                       # 5 项技术调研与决策
├── data-model.md                                     # 数据实体、配置项与档位模型
├── quickstart.md                                     # 构建、测试与实测指南
├── checklists/
│   └── requirements.md                               # 规格质量检查单
└── contracts/
    └── slowpath-backend-and-prompt-contract.md       # 后端、HTTP、Prompt 与 QML 契约
```

### Source Code & Tests (预计变更清单)

- **快流词格与紧凑歧义表**：
  - `babel/src/fastpath/PinyinLattice.h` / `babel/src/fastpath/PinyinLattice.cpp`：新增 `AmbiguousTokenGloss`、`SlowPathPromptInput` 与 `toSlowPathPromptInput()`。
- **慢流后端抽象与两档精简**：
  - `babel/src/slowpath/SlowPathBackend.h`（新增）：`SlowPathProvider` 与 `SlowPathBackend` 接口。
  - `babel/src/slowpath/OpenAiCompatibleBackend.h` / `babel/src/slowpath/OpenAiCompatibleBackend.cpp`（新增）：`RemoteSlowPathConfig` 与基于 `Qt6::Network` 的 `/v1/chat/completions` 客户端。
  - `babel/src/slowpath/LlmEngine.h` / `babel/src/slowpath/LlmEngine.cpp`：继承 `SlowPathBackend`，升级 `kEnglishOnlySystemPrompt` / `kEnglishWithZhGlossSystemPrompt`（抽取共享 Prompt 构建函数供本地与远端后端共用，避免重复）。
  - `babel/src/slowpath/ModelPaths.h` / `babel/src/slowpath/ModelPaths.cpp`：移除 3B 白名单与回退，默认回退为 7B。
  - `babel/src/slowpath/ModelCatalog.h` / `babel/src/slowpath/ModelCatalog.cpp`：收缩为 `Low(7B, 500ms)` 与 `High(14B, 800ms)` 两档。
  - `babel/src/CMakeLists.txt`：确保 `babel_core` 显式链接 `Qt6::Network`（供 `OpenAiCompatibleBackend` 使用）。
- **会话控制与设置界面**：
  - `babel/src/session/SessionController.h` / `babel/src/session/SessionController.cpp`：支持 `SlowPathBackend` 切换（Local / Remote）、配置持久化、远端防抖调优、`toSlowPathPromptInput()` 送入慢流、移除 3B 专属 `isLowTierTeachingModel()` 逻辑。
  - `babel/content/SettingsPanel.qml`：新增慢流推理提供方切换（本地 / 远端）与远端配置表单（Base URL / Model / API Key / 防抖 / 思考开关 / 错误状态）。
- **单元测试（`tests/`）**：
  - `tests/fastpath/PinyinLatticeTest.cpp`：验证 `toSlowPathPromptInput()` 剔除规则、`token(en)` 首位规则、`12/5/3` 自适应配额与格式紧凑性。
  - `tests/slowpath/ModelCatalogTest.cpp` / `tests/slowpath/ModelPathsTest.cpp`：更新为两档（7B/14B）校验。
  - `tests/slowpath/OpenAiCompatibleBackendTest.cpp`（新增）：基于 `QTcpServer` 构造本地 Mock OpenAI 服务，覆盖正常生成、`<think>` 剥离、400 回退重试、协作式取消与错误降级。
  - `tests/session/SessionControllerTest.cpp`：验证整句慢流使用 `toSlowPathPromptInput()`、远端提供方无本地 GGUF 时 `modelAvailable == true` 及配置切换。
