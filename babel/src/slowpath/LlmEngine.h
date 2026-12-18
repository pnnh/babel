#pragma once

#include <QString>
#include <atomic>
#include <filesystem>
#include <mutex>

#include "babel/src/slowpath/SlowPathBackend.h"

struct llama_model;
struct llama_context;

namespace babel::slowpath {

/// 慢流本地 LLM 单模型推理引擎（023 主输出地道英文整句，次要输出简短中文核对句）。
/// 模型文件缺失/损坏/无法加载时 `modelAvailable()` 返回 false。
class LlmEngine : public SlowPathBackend {
 public:
  explicit LlmEngine(std::filesystem::path modelPath);
  ~LlmEngine() override;

  LlmEngine(const LlmEngine &) = delete;
  LlmEngine &operator=(const LlmEngine &) = delete;

  bool modelAvailable() const noexcept { return m_modelAvailable; }
  bool isAvailable() const noexcept override { return modelAvailable(); }

  /// 地道英文主输出与简短简体中文核对句之间的纯 ASCII 分隔符。
  static constexpr const char *kLearningTipSeparator = kSlowPathLearningTipSeparator;

  /// 基于规整化文本同步生成完整地道英文整句（可选附加中文核对句与协作式取消令牌）。
  /// 调用方负责在非 UI 线程调用；`modelAvailable() == false` 或已取消时返回空字符串。
  QString generate(const QString &normalizedInput, bool includeLearningTip = false,
                   const std::atomic<bool> *cancelFlag = nullptr) const override;

  /// 按需生成精炼简体中文教学解析（纠错原因、拼音/混输词汇映射、地道表达建议）。
  /// 复用单模型与 `m_generateMutex`，支持协作式取消；未加载或取消时返回空字符串。
  QString generateTeachingTip(const QString &rawDraft, const QString &englishOutput, const QString &chineseGloss,
                              const std::atomic<bool> *cancelFlag = nullptr) const override;

 private:
  void tryLoadModel();
  void releaseModel();

  std::filesystem::path m_modelPath;
  bool m_modelAvailable = false;
  llama_model *m_model = nullptr;
  llama_context *m_ctx = nullptr;
  mutable std::mutex m_generateMutex;
};

}  // namespace babel::slowpath
