# 数据模型与运行时结构：`016-neural-context-reranker`

**Branch**: `016-neural-context-reranker` | **Date**: 2026-12-04 | **Spec**: [spec.md](file:///Users/Larry/Projects/pnnh/babel/specs/016-neural-context-reranker/spec.md)

---

## 1. 语义概率快照与模型预测抽象（`NeuralContextPredictor`）

### 1.1 `NeuralPredictionSnapshot`

| 字段 / 方法 | 类型 / 签名 | 说明 |
|-------------|-------------|------|
| `contextKey` | `std::string` | 与该预测对应的规整化前序上下文快照键 |
| `pieceProbs` | `std::unordered_map<std::string, double>` | Top-`1024` 归一化词片概率分布（UTF-8 裁剪空白 + ASCII 小写），取值范围 `(0.0, 1.0]` |
| `scoreForSurface(const std::string &surface)` | `double` | 查询候选词形 `surface` 的语义概率：按相同规整化后优先精确匹配 `pieceProbs`；若未整词命中且属于多字节 UTF-8 中文词组，按首汉字概率 × `0.5` 返回启发式得分 |

### 1.2 `INeuralContextPredictor` 与 `LlamaNeuralContextPredictor`

```cpp
class INeuralContextPredictor {
 public:
  virtual ~INeuralContextPredictor() = default;
  virtual bool isAvailable() const noexcept = 0;
  virtual std::string modelName() const = 0;
  virtual std::optional<NeuralPredictionSnapshot> predictNextTokenProbs(
      const std::string &promptText) = 0;
};
```

- `LlamaNeuralContextPredictor` 在独立 `llama_model *` 与 `llama_context *`（`n_ctx = 512`）上运行单次 `llama_decode` prefill 并读取末位 logits 抽取 Top-`1024`；
- 内部用 `std::mutex` 保护单个 `llama_context`；若模型文件缺失、损坏或 `BABEL_HAVE_LLAMA_CPP == 0`，构造函数静默置 `m_available = false` 并记录 `spdlog::warn`，绝不抛异常或阻塞启动。

---

## 2. 词边界异步预计算与 LRU 缓存（`NeuralContextCache`）

| 常量 / 字段 / 方法 | 值 / 类型 | 说明 |
|--------------------|-----------|------|
| `kDefaultCacheCapacity` | `32` | LRU 语境快照缓存容量上限 |
| `m_workerThread` | `std::thread` | 独立单工作线程（析构时显式置 `m_stopping = true` 唤醒并 `join()`） |
| `m_pendingJob` | `std::optional<PendingJob>` | 单槽待执行任务（含 `contextKey`, `promptText`, `generation`）；快速连续输入直接覆盖 |
| `m_latestGeneration` | `std::uint64_t` | 单调递增值；工作线程返回前校验版本号一致才写入缓存，过期自动丢弃 |
| `m_enabled` | `std::atomic<bool>` | 用户设置开关（默认 `true`，可通过设置页实时开关） |
| `lookup(const std::string &contextKey)` | `std::shared_ptr<const NeuralPredictionSnapshot>` | 纯内存 O(1) 加锁查找，HIT 返回只读快照，MISS 返回 `nullptr`（绝不阻塞等待） |
| `prefetchAsync(const std::string &contextKey, const std::string &promptText)` | `void` | 若未启用/不可用/已命中缓存或与当前在飞/待办相同则空操作；否则递增 generation 并唤醒工作线程 |
| `formatPromptAndKey(const ContextWindow &ctx)` | `std::pair<std::string, std::string>` | 从最后至多 `16` 个前置词元构造 `(contextKey, promptText)` |

---

## 3. 路线 1+2 融合重排器（`HybridContextReranker`）

| 常量 / 字段 | 默认值 | 说明 |
|-------------|--------|------|
| `kNeuralMinSignalProb` | `0.005` | 低于该概率的微弱神经噪音不参与打分（视为 `0.0`） |
| `kNeuralPromoteProbThreshold` | `0.03` | 神经概率独立触发选项 B 跨类浮升的最低置信门槛 |
| `kMaxNeuralScore` | `7.5` | 神经语义得分上限封顶，确保单次个人二元选词（`~9.01`）恒优先于通用先验 |
| `kNeuralCjkFirstCharDecay` | `0.5` | 多汉字词组未整词成片时回退首字概率的衰减系数 |
| `kMaxPromotedCandidates` | `3` | 路线 1 + 路线 2 联合跨类浮升首页上限总和 |

- **联合打分**：
  `statScore = 10.0 * log1p(b) + 4.0 * log1p(s) + 3.0 * log1p(u)`；
  `neuralScore = (p >= 0.005) ? min(7.5, 6.0 * log1p(p / 0.02)) : 0.0`；
  `totalScore = statScore + neuralScore`。
- **降级等价性**：若 `m_cache == nullptr`、`!m_cache->isEnabled()`、`!m_cache->isAvailable()`、或 `snapshot == nullptr`（未命中/句首空上下文），`p = 0`，`HybridContextReranker` 数学等价于 `StatisticalContextReranker`。

---

## 4. `ModelPaths`、`SessionController` 与 QML 状态增量

- **`babel/src/slowpath/ModelPaths`**：
  - `conventionalRerankerModelFilePath()`：`conventionalModelDirectory() / "qwen2.5-0.5b-instruct-q4_k_m.gguf"`
  - `resolveRerankerModelFilePath()`：`BABEL_RERANKER_MODEL_PATH`（优先）→ `conventionalRerankerModelFilePath()`
- **`babel/src/session/SessionController`**：
  - `Q_PROPERTY(bool neuralRerankerEnabled READ neuralRerankerEnabled WRITE setNeuralRerankerEnabled NOTIFY neuralRerankerStateChanged)`
  - `Q_PROPERTY(bool neuralRerankerAvailable READ neuralRerankerAvailable NOTIFY neuralRerankerStateChanged)`
  - `Q_PROPERTY(QString neuralRerankerModelName READ neuralRerankerModelName NOTIFY neuralRerankerStateChanged)`
  - 信号：`void neuralRerankerStateChanged()`
  - 私有成员：`std::shared_ptr<babel::fastpath::NeuralContextCache> m_neuralContextCache;`
  - 测试注入：`void setNeuralContextPredictor(std::shared_ptr<babel::fastpath::INeuralContextPredictor> predictor);`（重构/刷新缓存并组装 `HybridContextReranker`）与 `std::shared_ptr<babel::fastpath::NeuralContextCache> neuralContextCache() const;`。
