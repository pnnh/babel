# 技术调研与架构决策: 027-compact-gloss-and-openai-slowpath

**特性目录**: [specs/027-compact-gloss-and-openai-slowpath](file:///Users/Larry/Projects/pnnh/babel/specs/027-compact-gloss-and-openai-slowpath)  
**日期**: 2026-12-18

---

## 决策 1：慢流后端统一抽象（`SlowPathBackend`）

- **Decision**: 在 `babel/src/slowpath/` 抽离抽象基类 `SlowPathBackend`（提供 `isAvailable()`、`generate(...)`、`generateTeachingTip(...)`），由现有 `LlmEngine`（`LocalLlamaBackend` 适配或直接继承）与新增 `OpenAiCompatibleBackend` 实现；`SessionController` 持有 `std::shared_ptr<SlowPathBackend>` 并按 `SlowPathProvider` 切换活跃后端。
- **Rationale**: 既保留既有 `LlmEngine` 的单测兼容性（`LlmEngineGenerateTest` / `LlmEngineUnavailableTest`），又让 `SessionController` 无需区分推理引擎底层是本机 `llama.cpp` 还是远端 HTTP API；按 `shared_ptr` 捕获进后台推理线程天然满足热切换与线程安全生命周期管理。
- **Alternatives considered**: 直接在 `LlmEngine` 内部混写 `llama.cpp` 与 HTTP 分支。否决原因：会导致 `LlmEngine` 职责膨胀且把网络逻辑耦合进本地 GGUF 生命周期。

---

## 决策 2：基于 `Qt6::Network` 的远端 HTTP 客户端与协作式取消

- **Decision**: 使用仓库已链接的 `Qt6::Network`（`QNetworkAccessManager` + `QNetworkRequest` + 工作线程局部 `QEventLoop` + `QTimer` 周期检查 `cancelFlag` 并触发 `QNetworkReply::abort()`）实现 `OpenAiCompatibleBackend`，零新增第三方网络依赖。
- **Rationale**: `babel/CMakeLists.txt` 第 14 行已链接 `Qt6::Network`，跨平台（macOS / Windows / Linux）均可用，且 `QNetworkReply::abort()` 可在几十毫秒内物理断开在飞 TCP/HTTP 请求，彻底避免后台算力浪费或过期结果回填。
- **Alternatives considered**: 引入 `libcurl`、`cpp-httplib` 或 `Boost.Beast`。否决原因：会修改 `vcpkg.json` 与构建配置（违反最小依赖原则），且增加跨平台 TLS/静态链接维护成本。

---

## 决策 3：跨服务关闭思考过程（Thinking / Reasoning）策略

- **Decision**: 采用「请求层兼容控制 + 响应层强制兜底剥离」双重机制：
  1. **请求层**：在 `/v1/chat/completions` JSON 请求体中默认附带主流推理参数控制字段（如 `"reasoning_effort": "none"`；若后续需要兼容 Ollama `/api/chat` 或特定模型关闭参数，在配置可扩展为可选兼容模式），**同时**支持在检测到严格后端返回 400（Unknown field）时自动回退为不含未知扩展字段的标准 OpenAI 请求重试一次；
  2. **响应层**：对返回的 `choices[0].message.content`（同时忽略 `reasoning` / `reasoning_content` 字段），在进入 `<<<ZH_GLOSS>>>` 切分前强制剥离所有 `<think>...</think>`（含未闭合前导 `<think>` 或多段标签）与前导空行。
- **Rationale**: Ollama `/v1`、`llama-server` 与 `vLLM` 对关闭思考的字段命名并不完全统一（部分版本支持 `reasoning_effort`，Ollama 原生支持 `think: false` 但在 `/v1` 透传行为随版本演进）；“请求尽量关闭 + 400 自动兼容重试 + 响应兜底剥离”能保证任何 OpenAI 兼容后端都不会报错或泄漏思考过程到输入框。
- **Alternatives considered**: 仅依赖 Prompt 提示词“不要思考”。否决原因：Qwen3 等默认开启思考模式的模型经常忽略提示词而输出 `<think>`。

---

## 决策 4：紧凑歧义参考表格式与自适应 Top-K 算法

- **Decision**: 在 `PinyinLattice` 中新增 `toSlowPathPromptInput()`，基于当前词格生成：
  - **干净草稿**：与既有 `toDisplayText()` 一致（已手动锁定词元直接输出锁定词面，未锁定词元保留原输入）；
  - **紧凑行式参考表**（仅在存在至少 1 个歧义词元时附带）：
    ```text
    歧义词参考：
    mai=买/卖/迈/麦/埋
    he=he(en)/和/河/喝/合
    ```
  - **入表判定**：仅针对 `!cell.hasManualOverride`、纯 ASCII 字母词元、且至少包含 1 个中文来源候选（`Exact/Prefix/Dp` 的 `Pinyin`/`Gwoyeu`/`Xiaohe`）的词格；纯英文无重码词、`isZeroHitAlphabetic` 零命中 OOV 词与非字母词跳过。
  - **自适应截断配额（同 `surfaceForm` 去重，沿用 `HybridContextReranker` 后顺序）**：
    - `ExactEnglish` 命中：`word(en)` 固定居首，不计入中文截断配额；
    - 存在 `ExactPinyinWord` / `ExactGwoyeuWord` / `ExactXiaoheWord` / `ExactXiaoheChar` / 国罗词尾部首后缀命中：中文候选最多取 **5** 项；
    - 仅单音节全拼（`ExactPinyinChar`）或纯国罗单字（`ExactGwoyeuChar`）且未命中词组/部首后缀：中文候选最多取 **12** 项；
    - 仅 `DpPinyinSegment` / `DpGwoyeuSegment` 动态切分命中：最多取 **3** 项。
- **Rationale**: 相比 JSON（`{"mai": ["买", "卖"]}`），行式 `token=c1/c2` 节省 40%–55% 的标点与引号 token，完全消除括注括号对主句句法连续性的割裂；同时对单音节全拼放宽至 12 项以覆盖常见同音字，而多字词/音形方案收敛至 5 项兼顾信噪比与延迟。
- **Alternatives considered**: 发送 JSON 数组或内联 `[词:概率]`。否决原因：JSON 符号开销大、在 7B/14B 上易诱发结构化幻觉，静态概率在无语境下存在强误导。

---

## 决策 5：本地慢流三档收缩为两档（`Low=7B / High=14B`）

- **Decision**: 精简 `ModelCatalog` 与 `ModelPaths`：
  - 移除 `kLowSlowPathModelFileName`（`3B`）与 `TierHint::Medium` / `RecommendedModelProfile::Tier::Medium`；
  - `Low` 档映射 `qwen2.5-7b-instruct-q4_k_m.gguf`（防抖 `500 ms`）；
  - `High` 档映射 `qwen2.5-14b-instruct-q4_k_m.gguf`（防抖 `800 ms`，同时支持 `32B` 文件名识别为 `High`）；
  - `resolveModelFilePath()` 默认优先查找 `7B`（若缺失不再回退到 `3B`）；`BABEL_MODEL_PATH` 环境变量覆盖逻辑不变；
  - 移除 `SessionController::isLowTierTeachingModel()` 中的 3B 弱智降级提示文案。
- **Rationale**: 结合用户决策，统一移除 3B 档位以降低维护复杂度并提高本地兜底的消歧与改写质量；`1.5B` 轻量候选重排保持独立不变。
- **Alternatives considered**: 保留 3B 作为隐式隐藏回退。否决原因：违背“简化后续实现”的明确要求，且 3B 模型对复杂混合草稿 + 歧义参考表的遵循度不足。
