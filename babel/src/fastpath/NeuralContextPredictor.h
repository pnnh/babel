#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

struct llama_model;
struct llama_context;

namespace babel::fastpath {

/// 前序语境的下一词片概率分布只读快照（016 路线 2）。
struct NeuralPredictionSnapshot {
  static constexpr double kCjkFirstCharDecay = 0.5;

  std::string contextKey;
  /// 已规整化（UTF-8 裁剪空白 + ASCII 小写）的 Top-K 下一词片概率，范围 (0.0, 1.0]。
  std::unordered_map<std::string, double> pieceProbs;

  /// 查询候选目标词形 `surface` 在本语境下的语义概率：
  /// 1) 优先精确匹配规整化后的词片概率；
  /// 2) 若多汉字中文词组未整词成片，回退为首字概率 × `0.5`。
  double scoreForSurface(const std::string &surface) const;
};

/// 轻量本地语言模型上下文预测抽象接口（供真模型实现与单元测试确定性 Mock 共用）。
class INeuralContextPredictor {
 public:
  virtual ~INeuralContextPredictor() = default;

  virtual bool isAvailable() const noexcept = 0;
  virtual std::string modelName() const = 0;

  /// 依据连续前文 `promptText` 计算下一词元概率快照；不可用或失败时返回 `std::nullopt`。
  virtual std::optional<NeuralPredictionSnapshot> predictNextTokenProbs(
      const std::string &promptText) = 0;
};

/// 基于独立 `llama.cpp` 实例的单次 prefill `next_token_logits` 语义预测器（016-neural-context-reranker）：
/// - 与慢流 `babel::slowpath::LlmEngine` 完全隔离模型与上下文实例；
/// - 仅执行单次 prompt prefill，抽取末位 logits 经 logSumExp 归一后的 Top-1024 词片概率；
/// - 文件缺失、魔数非法、损坏或 `BABEL_HAVE_LLAMA_CPP==0` 时静默降级 `isAvailable()==false`。
class LlamaNeuralContextPredictor final : public INeuralContextPredictor {
 public:
  static constexpr std::size_t kTopKTokens = 1024;
  static constexpr std::uint32_t kContextSize = 512;

  explicit LlamaNeuralContextPredictor(std::filesystem::path modelPath);
  ~LlamaNeuralContextPredictor() override;

  LlamaNeuralContextPredictor(const LlamaNeuralContextPredictor &) = delete;
  LlamaNeuralContextPredictor &operator=(const LlamaNeuralContextPredictor &) = delete;

  bool isAvailable() const noexcept override { return m_available; }
  std::string modelName() const override;
  std::optional<NeuralPredictionSnapshot> predictNextTokenProbs(
      const std::string &promptText) override;

 private:
  void tryLoadModel();
  void releaseModel();

  std::filesystem::path m_modelPath;
  bool m_available = false;
  mutable std::mutex m_mutex;
  llama_model *m_model = nullptr;
  llama_context *m_ctx = nullptr;
};

}  // namespace babel::fastpath
