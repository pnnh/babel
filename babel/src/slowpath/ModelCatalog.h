#pragma once

#include <QString>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace babel::slowpath {

/// 本地模型目录条目（data-model.md §6），`ModelCatalog::scan()` 产出的列表元素，
/// 供设置页面展示（FR-011）。
struct ModelDescriptor {
  enum class TierHint { Low, Medium, High, Unknown };
  /// GGUF 文件头魔数校验结果；`KnownUnloadable` 仍可被选中以触发自动回退链路。
  enum class Availability { Unverified, Verified, KnownUnloadable };

  std::filesystem::path filePath;
  QString fileName;
  int64_t sizeBytes = 0;
  TierHint tierHint = TierHint::Unknown;
  Availability availability = Availability::Unverified;
};

/// 固定三档推荐模型说明性数据，非扫描结果、不持久化。
struct RecommendedModelProfile {
  enum class Tier { Low, Medium, High };

  Tier tier = Tier::Low;
  QString modelName;
  QString quantization;
  QString approxSizeDescription;
  QString targetHardwareDescription;
};

/// 当前模型运行时状态，承载热切换与级联回退所需状态；全部字段仅存在于进程内存，不持久化到磁盘。
struct ActiveModelRuntimeState {
  std::filesystem::path currentModelPath;
  bool isSwitching = false;
  std::vector<std::filesystem::path> fallbackHistory;  ///< 本次运行期间已知成功加载过的模型路径栈
  QString lastFallbackNotice;  ///< 为空字符串时 QML 不展示该提示
};

/// 本地模型目录扫描与档位识别工具：按 `ModelPaths::supportedSlowPathModelFileNames()` 白名单
/// 枚举 `ModelPaths::conventionalModelDirectory()` 下可用的慢流 Qwen2.5 模型（过滤无关模型与专职小模型）。
class ModelCatalog {
 public:
  static std::vector<ModelDescriptor> scan();
  static std::vector<RecommendedModelProfile> recommendedProfiles();

  /// 档位标签启发式分类："3b"/"3-b" -> Low，"7b"/"7-b" -> Medium，"14b"/"32b" -> High，其余 -> Unknown。
  static ModelDescriptor::TierHint classifyTierByFileName(const QString &fileName);

  /// 模型档位 -> 防抖窗口时长查表：Low/Unknown -> 200ms，Medium -> 500ms，High -> 800ms。
  static std::chrono::milliseconds tierDebounceWindow(ModelDescriptor::TierHint tier);
};

}  // namespace babel::slowpath
