#include "babel/src/logging/DaemonLogger.h"

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <vector>

namespace babel::logging {
namespace {

/// 判定给定目录是否位于 macOS `.app` Bundle 内部（避免污染签名区域触发 CodeSign 失败）。
bool isInsideMacOsAppBundle(const std::filesystem::path &dir) {
  for (const auto &part : dir) {
    const std::string seg = part.string();
    if (seg.size() <= 4) {
      continue;
    }
    const std::string suffix = seg.substr(seg.size() - 4);
    if (std::equal(suffix.begin(), suffix.end(), ".app",
                   [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; })) {
      return true;
    }
  }
  return false;
}

}  // namespace

void DaemonLogger::initialize(const std::string &logFilePath) {
  std::string targetPath = logFilePath;
  const bool explicitPath = !targetPath.empty();
  if (!explicitPath) {
    const char *home = std::getenv("HOME");
#if defined(_WIN32)
    if (!home) {
      home = std::getenv("USERPROFILE");
    }
#endif
    if (home) {
      targetPath = (std::filesystem::path(home) / ".local" / "state" / "babel" / "daemon.log").string();
    } else {
      targetPath = "/tmp/babel-daemon.log";
    }
  }

  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::path(targetPath).parent_path(), ec);

  try {
    auto consoleSink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    // 10 MB 单文件，保留 3 份历史轮转
    auto fileSink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(targetPath, 10 * 1024 * 1024, 3);

    std::vector<spdlog::sink_ptr> sinks{consoleSink, fileSink};
    std::string latestLogPath;
    std::string latestInitError;
    if (!explicitPath) {
      std::error_code cwdEc;
      const auto cwd = std::filesystem::current_path(cwdEc);
      if (!cwdEc && !cwd.empty() && !isInsideMacOsAppBundle(cwd)) {
        const auto candidateLatest = cwd / "latest.log";
        try {
          // 工作目录下 latest.log：5 MB 单文件，保留 3 份历史轮转
          auto latestSink =
              std::make_shared<spdlog::sinks::rotating_file_sink_mt>(candidateLatest.string(), 5 * 1024 * 1024, 3);
          sinks.push_back(latestSink);
          latestLogPath = candidateLatest.string();
        } catch (const spdlog::spdlog_ex &latestEx) {
          latestInitError = latestEx.what();
        }
      }
    }

    auto logger = std::make_shared<spdlog::logger>("babel_daemon", sinks.begin(), sinks.end());
    logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] [%t] [%n] %v");
    logger->set_level(spdlog::level::debug);
    // 确保 debug 级别诊断日志（如 Lattice 候选列表、慢流 Prompt/输出）实时落盘，避免缓冲区截断
    logger->flush_on(spdlog::level::debug);

    spdlog::set_default_logger(logger);
    if (!latestLogPath.empty()) {
      spdlog::info("DaemonLogger: Initialized logging to {} and {}", targetPath, latestLogPath);
    } else {
      spdlog::info("DaemonLogger: Initialized logging to {}", targetPath);
      if (!latestInitError.empty()) {
        spdlog::warn("DaemonLogger: 工作目录 latest.log 初始化失败，已仅保留主日志文件: {}", latestInitError);
      }
    }
  } catch (const spdlog::spdlog_ex &ex) {
    // 降级使用控制台日志
    spdlog::error("DaemonLogger: Log init failed: {}", ex.what());
  }
}

void DaemonLogger::flush() {
  spdlog::default_logger()->flush();
}

}  // namespace babel::logging

