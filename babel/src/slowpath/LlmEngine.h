#pragma once

#include <QString>
#include <filesystem>

struct llama_model;
struct llama_context;

namespace babel::slowpath {

/// 慢流本地 LLM 单模型推理引擎（014 收敛为纯粹单目标模型加载与原生采样链路）。
/// 模型文件缺失/损坏/无法加载时 `modelAvailable()` 返回 false。
class LlmEngine {
 public:
  explicit LlmEngine(std::filesystem::path modelPath);
  ~LlmEngine();

  LlmEngine(const LlmEngine &) = delete;
  LlmEngine &operator=(const LlmEngine &) = delete;

  bool modelAvailable() const noexcept { return m_modelAvailable; }

  /// 标准中文译写结果与学习提示双段输出之间的纯 ASCII 分隔符。
  static constexpr const char *kLearningTipSeparator = "<<<EN_TIP>>>";

  /// 基于规整化文本同步生成标准中文译写结果（可选附加学习提示）。
  /// 调用方负责在非 UI 线程调用；`modelAvailable() == false` 时返回空字符串。
  QString generate(const QString &normalizedInput, bool includeLearningTip = false) const;

 private:
  void tryLoadModel();
  void releaseModel();

  std::filesystem::path m_modelPath;
  bool m_modelAvailable = false;
  llama_model *m_model = nullptr;
  llama_context *m_ctx = nullptr;
};

}  // namespace babel::slowpath
