#pragma once

#include <QString>
#include <atomic>
#include <mutex>
#include <string>

#include "babel/src/slowpath/SlowPathBackend.h"

namespace babel::slowpath {

/// 远端 OpenAI 兼容慢流配置（支持 Ollama /v1、llama-server、vLLM）。
struct RemoteSlowPathConfig {
  std::string baseUrl;
  std::string modelName;
  std::string apiKey;
  int debounceMs = 600;
  bool disableThinking = true;
  int timeoutMs = 30000;
};

/// 基于 Qt6::Network 的 OpenAI 兼容 `/v1/chat/completions` 慢流推理客户端。
class OpenAiCompatibleBackend : public SlowPathBackend {
 public:
  explicit OpenAiCompatibleBackend(RemoteSlowPathConfig config = {});
  ~OpenAiCompatibleBackend() override = default;

  RemoteSlowPathConfig config() const;
  void updateConfig(RemoteSlowPathConfig config);

  bool isAvailable() const noexcept override;

  QString generate(const QString &promptInput, bool includeLearningTip = false,
                   const std::atomic<bool> *cancelFlag = nullptr) const override;

  QString generateTeachingTip(const QString &rawDraft, const QString &englishOutput, const QString &chineseGloss,
                              const std::atomic<bool> *cancelFlag = nullptr) const override;

  QString lastErrorText() const override;

  /// 将用户输入的 Base URL 规范化为完整的 `/v1/chat/completions` 端点地址。
  static std::string normalizeChatCompletionsUrl(const std::string &baseUrl);

  /// 剥离响应中残留的 `<think>...</think>`（含未闭合前导 `<think>`）思考过程。
  static QString stripThinkingMarkup(const QString &raw);

 private:
  QString postChatCompletion(const std::string &systemPrompt, const QString &userPrompt, int maxTokens,
                             const std::atomic<bool> *cancelFlag, const char *logTag) const;

  mutable std::mutex m_configMutex;
  RemoteSlowPathConfig m_config;
  mutable std::mutex m_errorMutex;
  mutable QString m_lastErrorText;
};

}  // namespace babel::slowpath
