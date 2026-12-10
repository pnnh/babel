#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace babel::slowpath {

/// 本地 LLM 模型文件约定目录/路径工具（Feature 008 迁移至 ~/.local/models）：
/// 项目全量提示词与测试体系均面向 Qwen2.5 系列设计，此处集中硬编码支持的模型文件名常量，
/// 用户将其下载放置于 `~/.local/models/`，或通过环境变量自定义覆盖。
class ModelPaths {
 public:
  static constexpr const char *kLowSlowPathModelFileName = "qwen2.5-3b-instruct-q4_k_m.gguf";
  static constexpr const char *kMediumSlowPathModelFileName = "qwen2.5-7b-instruct-q4_k_m.gguf";
  static constexpr const char *kHighSlowPathModelFileName = "qwen2.5-14b-instruct-q4_k_m.gguf";
  static constexpr const char *kRerankerModelFileName = "qwen2.5-1.5b-instruct-q4_k_m.gguf";
  static constexpr const char *kLegacyRerankerModelFileName = "qwen2.5-0.5b-instruct-q4_k_m.gguf";

  /// 慢流整句生成允许切换的硬编码 Qwen2.5 模型白名单（Low → Medium → High）。
  static const std::vector<std::string> &supportedSlowPathModelFileNames();
  /// 约定本地模型目录：标准用户数据目录（~/.local/models）
  static std::filesystem::path conventionalModelDirectory();

  /// 约定默认慢流模型文件名/完整路径（~/.local/models/qwen2.5-7b-instruct-q4_k_m.gguf）
  static std::filesystem::path conventionalModelFilePath();

  /// 解析最终生效的慢流模型文件路径，按优先级：
  /// 1. 环境变量 BABEL_MODEL_PATH（若设定且非空）
  /// 2. 约定默认路径 conventionalModelFilePath()（7B 中配模型，若文件物理存在）
  /// 3. 回退约定路径 conventionalModelDirectory() / 3B 低配模型（若文件物理存在）
  /// 4. 历史 AppDataLocation 路径（7B 后 3B，若物理存在则兼容并输出警告提示）
  /// 5. 默认返回 conventionalModelFilePath()
  static std::filesystem::path resolveModelFilePath();

  /// 016/026-neural-context-reranker：独立轻量上下文重排模型约定文件路径
  /// （`conventionalModelDirectory()` 下的 `qwen2.5-1.5b-instruct-q4_k_m.gguf`）。
  static std::filesystem::path conventionalRerankerModelFilePath();

  /// 016/026-neural-context-reranker：解析最终生效的轻量重排模型路径：
  /// 1. 环境变量 BABEL_RERANKER_MODEL_PATH（支持 `~` 展开）
  /// 2. conventionalRerankerModelFilePath()（1.5B 优先，若存在）
  /// 3. conventionalModelDirectory() / kLegacyRerankerModelFileName（0.5B 兼容回退，若存在）
  /// 4. 默认返回 conventionalRerankerModelFilePath()
  static std::filesystem::path resolveRerankerModelFilePath();
};

}  // namespace babel::slowpath
