#include "babel/src/slowpath/OpenAiCompatibleBackend.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>

namespace babel::slowpath {

namespace {

std::string trimAscii(const std::string &s) {
  std::size_t start = 0;
  while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
    ++start;
  }
  std::size_t end = s.size();
  while (end > start &&
         (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
    --end;
  }
  return s.substr(start, end - start);
}

bool endsWithAscii(const std::string &str, const std::string &suffix) {
  return str.size() >= suffix.size() && str.compare(str.size() - suffix.size(), suffix.size(), suffix) == 0;
}

}  // namespace

OpenAiCompatibleBackend::OpenAiCompatibleBackend(RemoteSlowPathConfig config) : m_config(std::move(config)) {}

RemoteSlowPathConfig OpenAiCompatibleBackend::config() const {
  std::lock_guard<std::mutex> lock(m_configMutex);
  return m_config;
}

void OpenAiCompatibleBackend::updateConfig(RemoteSlowPathConfig config) {
  std::lock_guard<std::mutex> lock(m_configMutex);
  m_config = std::move(config);
}

bool OpenAiCompatibleBackend::isAvailable() const noexcept {
  std::lock_guard<std::mutex> lock(m_configMutex);
  return !trimAscii(m_config.baseUrl).empty() && !trimAscii(m_config.modelName).empty();
}

QString OpenAiCompatibleBackend::lastErrorText() const {
  std::lock_guard<std::mutex> lock(m_errorMutex);
  return m_lastErrorText;
}

std::string OpenAiCompatibleBackend::normalizeChatCompletionsUrl(const std::string &baseUrl) {
  std::string url = trimAscii(baseUrl);
  while (!url.empty() && url.back() == '/') {
    url.pop_back();
  }
  if (url.empty()) {
    return {};
  }
  if (endsWithAscii(url, "/chat/completions")) {
    return url;
  }
  if (endsWithAscii(url, "/v1")) {
    return url + "/chat/completions";
  }
  return url + "/v1/chat/completions";
}

QString OpenAiCompatibleBackend::stripThinkingMarkup(const QString &raw) {
  QString out = raw;
  while (true) {
    const qsizetype openIdx = out.indexOf(QStringLiteral("<think>"), 0, Qt::CaseInsensitive);
    if (openIdx < 0) {
      break;
    }
    const qsizetype closeIdx = out.indexOf(QStringLiteral("</think>"), openIdx + 7, Qt::CaseInsensitive);
    if (closeIdx >= 0) {
      out.remove(openIdx, (closeIdx + 8) - openIdx);
    } else {
      // 未闭合思考段（如被 max_tokens 截断）直接剥离至末尾
      out.truncate(openIdx);
      break;
    }
  }
  // 处理预填开标签后模型仅输出孤立闭合标签 `</think>` 的情况
  const qsizetype orphanCloseIdx = out.lastIndexOf(QStringLiteral("</think>"), -1, Qt::CaseInsensitive);
  if (orphanCloseIdx >= 0) {
    out = out.mid(orphanCloseIdx + 8);
  }
  return detail::stripSpecialControlTokens(out).trimmed();
}

QString OpenAiCompatibleBackend::postChatCompletion(const std::string &systemPrompt, const QString &userPrompt,
                                                      int maxTokens, const std::atomic<bool> *cancelFlag,
                                                      const char *logTag) const {
  const RemoteSlowPathConfig cfg = config();
  const std::string endpoint = normalizeChatCompletionsUrl(cfg.baseUrl);
  const std::string model = trimAscii(cfg.modelName);
  if (endpoint.empty() || model.empty()) {
    return {};
  }
  if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
    return {};
  }

  struct CompletionResult {
    int httpStatus = 0;
    QByteArray rawBody;
    QString sseContent;
    bool sawSseData = false;
    int promptTokens = -1;
    int cachedTokens = -1;
    int completionTokens = -1;
    qsizetype reasoningChars = 0;
    QString netError;
    bool cancelled = false;
  };

  const auto parseUsage = [](const QJsonObject &usageObj, CompletionResult &res) {
    if (usageObj.isEmpty()) {
      return;
    }
    if (usageObj.contains(QStringLiteral("prompt_tokens"))) {
      res.promptTokens = usageObj.value(QStringLiteral("prompt_tokens")).toInt(-1);
    }
    const QJsonObject promptDetails = usageObj.value(QStringLiteral("prompt_tokens_details")).toObject();
    if (promptDetails.contains(QStringLiteral("cached_tokens"))) {
      res.cachedTokens = promptDetails.value(QStringLiteral("cached_tokens")).toInt(-1);
    }
    if (usageObj.contains(QStringLiteral("completion_tokens"))) {
      res.completionTokens = usageObj.value(QStringLiteral("completion_tokens")).toInt(-1);
    }
  };

  const auto processSseLine = [&](const QByteArray &rawLine, CompletionResult &res) {
    const QByteArray line = rawLine.trimmed();
    if (!line.startsWith("data:")) {
      return;
    }
    const QByteArray payload = line.mid(5).trimmed();
    if (payload.isEmpty() || payload == "[DONE]") {
      if (payload == "[DONE]") {
        res.sawSseData = true;
      }
      return;
    }
    res.sawSseData = true;
    const QJsonDocument chunkDoc = QJsonDocument::fromJson(payload);
    if (!chunkDoc.isObject()) {
      return;
    }
    const QJsonObject chunkObj = chunkDoc.object();
    parseUsage(chunkObj.value(QStringLiteral("usage")).toObject(), res);
    const QJsonArray choices = chunkObj.value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty() || !choices.first().isObject()) {
      return;
    }
    const QJsonObject deltaObj = choices.first().toObject().value(QStringLiteral("delta")).toObject();
    if (!deltaObj.isEmpty()) {
      const QString deltaContent = deltaObj.value(QStringLiteral("content")).toString();
      if (!deltaContent.isEmpty()) {
        res.sseContent += deltaContent;
      }
      const QString deltaReasoning = deltaObj.contains(QStringLiteral("reasoning"))
                                         ? deltaObj.value(QStringLiteral("reasoning")).toString()
                                         : deltaObj.value(QStringLiteral("reasoning_content")).toString();
      res.reasoningChars += deltaReasoning.size();
    }
  };

  const auto executeOnce = [&](bool includeReasoningEffort, bool includeOptionalFields,
                               CompletionResult &res) -> bool {
    res = CompletionResult{};

    QJsonObject sysMsg;
    sysMsg[QStringLiteral("role")] = QStringLiteral("system");
    sysMsg[QStringLiteral("content")] = QString::fromStdString(systemPrompt);

    QJsonObject usrMsg;
    usrMsg[QStringLiteral("role")] = QStringLiteral("user");
    usrMsg[QStringLiteral("content")] = userPrompt;

    QJsonArray messages;
    messages.append(sysMsg);
    messages.append(usrMsg);

    QJsonObject body;
    body[QStringLiteral("model")] = QString::fromStdString(model);
    body[QStringLiteral("messages")] = messages;
    body[QStringLiteral("temperature")] = 0.1;
    body[QStringLiteral("max_tokens")] = maxTokens;
    body[QStringLiteral("stream")] = true;
    if (includeOptionalFields) {
      QJsonObject streamOpts;
      streamOpts[QStringLiteral("include_usage")] = true;
      body[QStringLiteral("stream_options")] = streamOpts;
    }
    if (includeReasoningEffort) {
      body[QStringLiteral("reasoning_effort")] = QStringLiteral("none");
    }

    QNetworkRequest request{QUrl(QString::fromStdString(endpoint))};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const std::string apiKey = trimAscii(cfg.apiKey);
    if (!apiKey.empty()) {
      request.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(apiKey));
    }

    QNetworkAccessManager nam;
    QNetworkReply *reply = nam.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    QEventLoop loop;
    bool timedOut = false;
    QByteArray sseLineBuffer;

    const auto drainAvailable = [&]() {
      const QByteArray chunk = reply->readAll();
      if (chunk.isEmpty()) {
        return;
      }
      res.rawBody.append(chunk);
      sseLineBuffer.append(chunk);
      while (true) {
        const qsizetype nlIdx = sseLineBuffer.indexOf('\n');
        if (nlIdx < 0) {
          break;
        }
        const QByteArray line = sseLineBuffer.left(nlIdx);
        sseLineBuffer.remove(0, nlIdx + 1);
        processSseLine(line, res);
      }
    };

    QObject::connect(reply, &QNetworkReply::readyRead, &loop, drainAvailable);
    QObject::connect(reply, &QNetworkReply::finished, &loop, [&]() {
      drainAvailable();
      if (!sseLineBuffer.isEmpty()) {
        processSseLine(sseLineBuffer, res);
        sseLineBuffer.clear();
      }
      loop.quit();
    });

    QTimer pollTimer;
    pollTimer.setInterval(25);
    const int effectiveTimeoutMs = std::max(1000, cfg.timeoutMs);
    const auto start = std::chrono::steady_clock::now();
    QObject::connect(&pollTimer, &QTimer::timeout, &loop, [&]() {
      if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
        res.cancelled = true;
        reply->abort();
        loop.quit();
        return;
      }
      const auto elapsedMs =
          std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
      if (elapsedMs >= effectiveTimeoutMs) {
        timedOut = true;
        reply->abort();
        loop.quit();
      }
    });
    pollTimer.start();

    if (!reply->isFinished()) {
      loop.exec();
    }
    pollTimer.stop();
    drainAvailable();
    if (!sseLineBuffer.isEmpty()) {
      processSseLine(sseLineBuffer, res);
      sseLineBuffer.clear();
    }

    res.httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto netErr = reply->error();
    const QString netErrStr = reply->errorString();
    reply->deleteLater();

    if (res.cancelled || (cancelFlag && cancelFlag->load(std::memory_order_acquire))) {
      res.cancelled = true;
      return false;
    }
    if (timedOut) {
      res.netError = QStringLiteral("远端请求超时（>%1ms）").arg(effectiveTimeoutMs);
      return false;
    }
    if (netErr != QNetworkReply::NoError && res.httpStatus == 0) {
      res.netError = netErrStr;
      return false;
    }
    return true;
  };

  CompletionResult res;
  const auto reqStart = std::chrono::steady_clock::now();

  bool ok = executeOnce(cfg.disableThinking, true, res);
  if (res.cancelled) {
    spdlog::info("[{}] Remote request cancelled", logTag);
    return {};
  }

  // 若严格 OpenAI 兼容服务拒绝扩展字段 reasoning_effort / stream_options（HTTP 400），剔除后重试一次
  if (ok && res.httpStatus == 400) {
    spdlog::warn("[{}] Remote HTTP 400 with optional fields, retrying without reasoning_effort/stream_options", logTag);
    ok = executeOnce(false, false, res);
    if (res.cancelled) {
      spdlog::info("[{}] Remote retry cancelled", logTag);
      return {};
    }
  }

  if (!ok || res.httpStatus < 200 || res.httpStatus >= 300) {
    const QString errMsg = !res.netError.isEmpty()
                               ? res.netError
                               : QStringLiteral("远端服务返回 HTTP %1").arg(res.httpStatus);
    {
      std::lock_guard<std::mutex> errLock(m_errorMutex);
      m_lastErrorText = errMsg;
    }
    spdlog::warn("[{}] Remote request failed: {}", logTag, errMsg.toStdString());
    return {};
  }

  QString rawContent;
  if (res.sawSseData) {
    rawContent = res.sseContent;
  } else {
    const QJsonDocument doc = QJsonDocument::fromJson(res.rawBody);
    if (!doc.isObject()) {
      std::lock_guard<std::mutex> errLock(m_errorMutex);
      m_lastErrorText = QStringLiteral("远端响应 JSON 非法");
      return {};
    }
    const QJsonObject rootObj = doc.object();
    parseUsage(rootObj.value(QStringLiteral("usage")).toObject(), res);
    const QJsonArray choices = rootObj.value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty() || !choices.first().isObject()) {
      std::lock_guard<std::mutex> errLock(m_errorMutex);
      m_lastErrorText = QStringLiteral("远端响应缺少 choices");
      return {};
    }
    const QJsonObject messageObj = choices.first().toObject().value(QStringLiteral("message")).toObject();
    rawContent = messageObj.value(QStringLiteral("content")).toString();
    const QString msgReasoning = messageObj.contains(QStringLiteral("reasoning"))
                                     ? messageObj.value(QStringLiteral("reasoning")).toString()
                                     : messageObj.value(QStringLiteral("reasoning_content")).toString();
    res.reasoningChars += msgReasoning.size();
  }
  const QString cleaned = cfg.disableThinking ? stripThinkingMarkup(rawContent) : rawContent.trimmed();

  {
    std::lock_guard<std::mutex> errLock(m_errorMutex);
    m_lastErrorText.clear();
  }
  const auto elapsedMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - reqStart).count();
  spdlog::info("[{}] Remote request done ({}ms, model='{}', prompt={}, cached={}, completion={}, reasoningChars={}): "
               "output='{}'",
               logTag, elapsedMs, model, res.promptTokens, res.cachedTokens, res.completionTokens, res.reasoningChars,
               cleaned.toStdString());
  return cleaned;
}

QString OpenAiCompatibleBackend::generate(const QString &promptInput, bool includeLearningTip,
                                          const std::atomic<bool> *cancelFlag) const {
  if (!isAvailable() || promptInput.trimmed().isEmpty()) {
    return {};
  }
  constexpr int kMaxOutputTokens = 256;
  constexpr int kMaxOutputTokensWithGloss = 360;
  return postChatCompletion(buildRemoteSlowPathSystemPrompt(includeLearningTip, hasAmbiguityGlossBlock(promptInput)),
                            promptInput, includeLearningTip ? kMaxOutputTokensWithGloss : kMaxOutputTokens, cancelFlag,
                            "RemoteSlowPath");
}

QString OpenAiCompatibleBackend::generateTeachingTip(const QString &rawDraft, const QString &englishOutput,
                                                     const QString &chineseGloss,
                                                     const std::atomic<bool> *cancelFlag) const {
  if (!isAvailable() || englishOutput.trimmed().isEmpty()) {
    return {};
  }
  constexpr int kMaxTeachingTokens = 160;
  return postChatCompletion(buildTeachingTipSystemPrompt(),
                            buildTeachingTipUserPrompt(rawDraft, englishOutput, chineseGloss), kMaxTeachingTokens,
                            cancelFlag, "RemoteTeachingTip");
}

}  // namespace babel::slowpath
