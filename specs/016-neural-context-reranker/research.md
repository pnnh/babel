# 技术调研与架构决策：`016-neural-context-reranker`

**Branch**: `016-neural-context-reranker` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/spec.md)

---

## 1. 单次 Prefill Next-Token Logits + Top-K 词片概率快照（`NeuralPredictionSnapshot`）

- **Decision**: 在后台工作线程针对前驱上下文执行**单次** `llama_decode()`（prompt prefill，不自回归生成整句），读取末位 token logits（`llama_get_logits_ith(ctx, -1)`），经 `logSumExp` 归一化为词表概率分布后按 Top-`1024`（`std::nth_element`）抽取并解码为标准化词片概率映射 `std::unordered_map<std::string, double> pieceProbs`（UTF-8 裁剪空白 + ASCII 小写），打包为只读快照 `NeuralPredictionSnapshot`。对多汉字候选词组，先精确查 `surfaceForm` 概率；未整词成片命中的，回退为首字概率 × `0.5`（`scoreForSurface`）。
- **Rationale**:
  1. 复用仓库既有 `llama.cpp` API（已通过 `babel/src/slowpath/LlmEngine.cpp` 与 `llama.h` 确认：`llama_model_load_from_file`、`llama_init_from_model`、`llama_memory_clear`、`llama_tokenize`、`llama_decode`、`llama_get_logits_ith(ctx, -1)`、`llama_vocab_n_tokens`、`llama_token_to_piece`），零新增第三方依赖；
  2. 将耗时从全句多步生成（秒级）压缩为单次前向推理（十毫秒级），且彻底与主线程隔离；
  3. 仅存储 Top-1024 非零归一化词片，单条快照内存约数十 KB，32 条 LRU 缓存常驻内存 `< 1MB`，UI 线程查询复杂度 `O(1)`（`< 0.05ms`）；
  4. 将预测抽象为 `INeuralContextPredictor` 后，所有单元测试均可纯 C++ 确定性 Mock 替换，无需强依赖真实 GGUF 权重文件。
- **Alternatives Considered**:
  - *逐候选逐词打分（每个候选各拼接一次 prompt 做 perplexity 计算）*：90 个候选意味着数十次模型前向调用，即便小模型也无法在词边界窗口内完成；被淘汰。
  - *缓存全量词表 15 万维 float logits 数组*：32 条缓存即需 ~20MB 内存，且每次 UI 查表还需现做 `tokenize`/`softmax` 或依赖 `llama_vocab` 锁；不符合零依赖安全查表与轻量目标，被淘汰。

---

## 2. 词边界异步预计算、单工作线程最新槽位合并与严格零跳变架构（`NeuralContextCache`）

- **Decision**: 构建专用的单工作线程管理组件 `NeuralContextCache`（条件变量驱动 + 析构时精确 `join()` 回收，杜绝 `detach()` 带来的生命周期悬垂风险），配合最新待办槽位覆盖（coalescing）与单调递增 `generation` 版本号：
  - **预热触发点**：
    1. `SessionController::selectCandidate()` 在成功写入 `manualOverride` 并落盘学习后立即构造下一词位视角上下文触发异步预热；
    2. `SessionController::submitKeystrokes()` 在尾随空格/分隔边界处（`currentTokenIndex < 0` 且光标前存在有效非标点词元）立即触发预热；
    3. `SessionController::submitKeystrokes()` 在锚定词元处于拼写中且其前驱上下文尚未命中缓存也不在计算中时补充触发一次预热；
  - **过期丢弃与背压控制**：连续快速击键直接覆盖唯一 `m_pendingJob`，永不堆积队列；工作线程返回前核对 `jobGen == m_latestGeneration`，若在计算期间前文快照发生变化则静默丢弃旧结果；
  - **严格零跳变保证**：工作线程仅写入内部缓存互斥容器，**严禁**向 UI 或 IMKit 发射 `currentCandidatesChanged()` 或 `imeCompositionChanged()`；每次 `submitKeystrokes()` 仅同步执行 `lookup(contextKey)`，命中则生效，未命中立即以 `015` 统计重排渲染。
- **Rationale**: 在保证打字极速跟手的同时彻底消除用户在准备按 `1–9` 选词瞬间列表突然跳变导致的误选风险（满足 `FR-003`、`FR-004`、`SC-002`）。
- **Alternatives Considered**:
  - *每次击键原地等待异步推理结束再回调刷新界面*：直接违背零跳变红线，用户按下数字键时可能正好遇上异步回调重排而选错词；被明确否决。
  - *多线程池并发执行多个上下文预测*：共享同一 `llama_context` 会触发竞争加锁甚至崩溃，多份上下文实例又成倍增加显存/内存开销；单工作线程 + 最新槽位合并天然安全且节省资源。

---

## 3. 独立轻量模型路径约定与生命周期隔离（`ModelPaths`）

- **Decision**: 在 `babel/src/slowpath/ModelPaths.{h,cpp}` 镜像既有 `conventionalModelFilePath()` / `resolveModelFilePath()`（`babel/src/slowpath/ModelPaths.cpp:59-85`）新增：
  - `conventionalRerankerModelFilePath()`：`ModelPaths::conventionalModelDirectory() / "qwen2.5-0.5b-instruct-q4_k_m.gguf"`（沿用 `ModelPaths` 既有单元测试隔离目录保护）；
  - `resolveRerankerModelFilePath()`：优先读取环境变量 `BABEL_RERANKER_MODEL_PATH`（支持 `~` 展开），否则返回 `conventionalRerankerModelFilePath()`；
  - 由 `LlamaNeuralContextPredictor` 独立持有与慢流 `LlmEngine` 完全隔离的 `llama_model` 与 `llama_context`（`n_ctx = 512`，macOS 默认 `n_gpu_layers = 999`；在 `BABEL_HAVE_LLAMA_CPP == 0` 时安全编译降级为 `isAvailable() == false`）。
- **Rationale**:
  1. 严格沿用仓库既有 `ModelPaths` 模式（符合宪章原则 II "沿用既有模式并注明来源文件位置"）；
  2. 彻底解除与慢流主整句生成模型（如 `3B`/`7B` 模型）之间的 KV Cache、锁及内存/加载生命周期耦合——即便慢流主模型尚未配置、热切换失败或正在长句生成，轻量上下文重排器仍独立正常工作或静默降级（符合 `FR-002`、`FR-010`）。
- **Alternatives Considered**:
  - *复用慢流 `LlmEngine` 的同一个 `llama_context` 分时清理 KV Cache 共享推理*：每次预热都会清空慢流整句推理上下文或互相抢锁导致整句翻译卡顿；被淘汰。

---

## 4. 路线 1 + 路线 2 融合打分与个人习惯优先证明（`HybridContextReranker`）

- **Decision**: 实现 `HybridContextReranker : public babel::fastpath::IContextReranker`，复用 `UserLexiconStore` 查询接口与 `StatisticalContextReranker` 的阈值常数（零侵入修改 `015` 源码）：
  - 统计分：`statScore = 10.0 * log1p(b) + 4.0 * log1p(s) + 3.0 * log1p(u)`（与 `015` 完全一致）；
  - 神经语义分：仅当 `enabled && snapshot != nullptr` 时查 `p = snapshot->scoreForSurface(surfaceForm)`，若 `p >= 0.005`（`kNeuralMinSignalProb`）则 `neuralScore = std::min(7.5, 6.0 * std::log1p(p / 0.02))`，否则 `neuralScore = 0.0`；
  - 总分：`totalScore = statScore + neuralScore`；
  - **跨类浮升与优先层级（选项 B）**：
    - 触发跨类浮升条件：`b >= 0.8 || s >= 1.0 || u >= 1.8 || p >= 0.03`（`kNeuralPromoteProbThreshold`）；
    - 浮升优先级排序键：
      1. **优先级 tier**：存在用户二元习惯（`b >= 0.8`）记为 `2` > 存在静态二元先验或强神经语义信号（`s >= 1.0 || p >= 0.03`）记为 `1` > 仅个人强一元习惯（`u >= 1.8`）记为 `0`；
      2. 同优先级内部按 `totalScore` 降序；
      3. 同分按原始 `013` 下标升序；
    - 首页浮升数量上限仍严格锁定为 `kMaxPromotedCandidates = 3`。
- **Rationale**（个人习惯绝对优先证明，`SC-003`）:
  - 单次用户选定二元搭配即产生 `b = 1.0, u = 1.0`，其 `statScore = 10 * ln(2) + 3 * ln(2) ≈ 9.01 > 7.5 = kMaxNeuralScore`（单次个人选词即可稳定超越最高神经语义先验上限，且在浮升优先级 tier 上 `2 > 1` 严格占优），既充分释放冷启动语境纠偏威力，又保障“用户亲自教过的搭配永远压过模型先验”。
  - 当所有候选 `u == 0 && b == 0 && s == 0 && p < 0.005`（含模型缺失/开关关闭/缓存未命中）时，直接早退 100% 保持 `013` 方案 B。

---

## 5. 跨语种上下文键与提示词规范化

- **Decision**: 在 `NeuralContextCache::formatPromptAndKey(const ContextWindow &ctx)` 中选取 `ctx.precedingTokens` 末尾至多 `16` 个有效非标点/非数字词元（均已在 `SessionController` 经 `UserLexiconStore::normalizeToken()` 过滤标点与数字）：
  - `contextKey`：用 ASCII 单元分隔符 `'\x1F'` 连接形成无歧义缓存键；
  - `promptText`：汉字词元直接相连，相邻 ASCII 拉丁字母词元之间插入空格 `' '`，且若末尾词元以 ASCII 字母/数字结尾则附加尾随 `' '`，构成自然连续的中英混排前缀供轻量化语言模型续写 `next_token_logits` 评估。
- **Rationale**: 解决中英文混输分词后空格敏感导致的 tokenizer 子词边界偏差（中文词语紧邻汉字切分更符合中文语料，英文单词后补空格使下一 token 分布落在英文完整新词或汉字起字上），同时通过固定上下文窗口上限 `16` 保证单次 prefill 稳定高效。
