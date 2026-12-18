#include "babel/src/slowpath/OpenAiCompatibleBackend.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <atomic>
#include <chrono>
#include <functional>
#include <gtest/gtest.h>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using babel::slowpath::OpenAiCompatibleBackend;
using babel::slowpath::RemoteSlowPathConfig;

namespace {

void ensureCoreApplication() {
  if (!QCoreApplication::instance()) {
    static int argc = 1;
    static char argv0[] = "OpenAiCompatibleBackendTest";
    static char *argv[] = {argv0, nullptr};
    static QCoreApplication app(argc, argv);
  }
}

class MockOpenAiServer {
 public:
  using HandlerFn =
      std::function<std::pair<int, std::string>(const QJsonObject &body, int callIndex, QTcpSocket *socket)>;

  explicit MockOpenAiServer(HandlerFn handler) : m_handler(std::move(handler)) {
    m_thread = std::thread([this]() {
      QTcpServer server;
      if (!server.listen(QHostAddress::LocalHost, 0)) {
        m_ready.store(true);
        return;
      }
      m_port.store(server.serverPort());
      m_ready.store(true);

      while (!m_stopping.load()) {
        if (!server.waitForNewConnection(20)) {
          continue;
        }
        while (server.hasPendingConnections()) {
          QTcpSocket *sock = server.nextPendingConnection();
          QByteArray buf;
          int contentLen = -1;
          qsizetype headerEnd = -1;
          while (!m_stopping.load() && sock->state() == QAbstractSocket::ConnectedState) {
            if (sock->bytesAvailable() > 0 || sock->waitForReadyRead(50)) {
              buf.append(sock->readAll());
              if (headerEnd < 0) {
                headerEnd = buf.indexOf("\r\n\r\n");
                if (headerEnd >= 0) {
                  contentLen = 0;
                  const QByteArray headers = buf.left(headerEnd);
                  for (const QByteArray &line : headers.split('\n')) {
                    const QByteArray trimmed = line.trimmed();
                    if (trimmed.toLower().startsWith("content-length:")) {
                      contentLen = trimmed.mid(15).trimmed().toInt();
                    }
                  }
                }
              }
              if (headerEnd >= 0 && buf.size() >= headerEnd + 4 + contentLen) {
                break;
              }
            }
          }

          if (headerEnd >= 0 && buf.size() >= headerEnd + 4 + contentLen) {
            const QByteArray jsonBytes = buf.mid(headerEnd + 4, contentLen);
            const QJsonObject reqObj = QJsonDocument::fromJson(jsonBytes).object();
            const int idx = ++m_callCount;
            {
              std::lock_guard<std::mutex> lock(m_reqMutex);
              m_recordedBodies.push_back(reqObj);
            }
            const auto [statusCode, respJson] = m_handler(reqObj, idx, sock);
            if (statusCode > 0 && sock->state() == QAbstractSocket::ConnectedState) {
              const QByteArray payload = QByteArray::fromStdString(respJson);
              const bool isSse = payload.startsWith("data:");
              const QByteArray contentType = isSse ? QByteArray("text/event-stream") : QByteArray("application/json");
              QByteArray httpResp =
                  QStringLiteral("HTTP/1.1 %1 OK\r\nContent-Type: %2\r\nContent-Length: %3\r\n"
                                 "Connection: close\r\n\r\n")
                      .arg(statusCode)
                      .arg(QString::fromLatin1(contentType))
                      .arg(payload.size())
                      .toUtf8();
              httpResp.append(payload);
              sock->write(httpResp);
              sock->flush();
              sock->waitForBytesWritten(200);
              sock->disconnectFromHost();
            }
          }
          delete sock;
        }
      }
      server.close();
    });

    while (!m_ready.load()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  }

  ~MockOpenAiServer() {
    m_stopping.store(true);
    if (m_thread.joinable()) {
      m_thread.join();
    }
  }

  quint16 port() const { return m_port.load(); }
  int callCount() const { return m_callCount.load(); }
  std::vector<QJsonObject> recordedBodies() const {
    std::lock_guard<std::mutex> lock(m_reqMutex);
    return m_recordedBodies;
  }

 private:
  HandlerFn m_handler;
  std::thread m_thread;
  std::atomic<bool> m_ready{false};
  std::atomic<bool> m_stopping{false};
  std::atomic<quint16> m_port{0};
  std::atomic<int> m_callCount{0};
  mutable std::mutex m_reqMutex;
  std::vector<QJsonObject> m_recordedBodies;
};

}  // namespace

TEST(OpenAiCompatibleBackendTest, NormalizesUrlsAndStripsThinkingMarkup) {
  EXPECT_EQ(OpenAiCompatibleBackend::normalizeChatCompletionsUrl("http://dgx-spark.local:11434"),
            "http://dgx-spark.local:11434/v1/chat/completions");
  EXPECT_EQ(OpenAiCompatibleBackend::normalizeChatCompletionsUrl("http://dgx-spark.local:11434/v1/"),
            "http://dgx-spark.local:11434/v1/chat/completions");
  EXPECT_EQ(OpenAiCompatibleBackend::normalizeChatCompletionsUrl("http://127.0.0.1:8080/v1/chat/completions"),
            "http://127.0.0.1:8080/v1/chat/completions");

  EXPECT_EQ(OpenAiCompatibleBackend::stripThinkingMarkup(QStringLiteral("<think>internal</think>\nI am ready."))
                .toStdString(),
            "I am ready.");
  EXPECT_EQ(OpenAiCompatibleBackend::stripThinkingMarkup(QStringLiteral("Hello world.<think>truncated"))
                .toStdString(),
            "Hello world.");
  EXPECT_EQ(OpenAiCompatibleBackend::stripThinkingMarkup(QStringLiteral("  </think>You see, it works."))
                .toStdString(),
            "You see, it works.");
  EXPECT_EQ(OpenAiCompatibleBackend::stripThinkingMarkup(QStringLiteral("preface</think>\nFinal."))
                .toStdString(),
            "Final.");
}

TEST(OpenAiCompatibleBackendTest, GeneratesEnglishAndTeachingTipWhileStrippingThinkAndRetrying400) {
  ensureCoreApplication();

  MockOpenAiServer server([](const QJsonObject &body, int /*callIndex*/, QTcpSocket *) {
    if (body.contains(QStringLiteral("reasoning_effort"))) {
      // 模拟严格服务端拒绝未知字段 reasoning_effort，触发一次自动剔除重试
      return std::make_pair(400, std::string(R"({"error":"unknown field reasoning_effort"})"));
    }
    const QJsonObject okResp{
        {QStringLiteral("choices"),
         QJsonArray{QJsonObject{
             {QStringLiteral("message"),
              QJsonObject{{QStringLiteral("content"),
                           QStringLiteral("<think>let me analyze</think>\nI want to buy a new computer."
                                          "<<<ZH_GLOSS>>>我想买一台新电脑。")}}}}}},
    };
    return std::make_pair(200, QJsonDocument(okResp).toJson(QJsonDocument::Compact).toStdString());
  });
  ASSERT_NE(server.port(), 0);

  RemoteSlowPathConfig cfg;
  cfg.baseUrl = "http://127.0.0.1:" + std::to_string(server.port());
  cfg.modelName = "qwen3:30b-a3b";
  cfg.disableThinking = true;

  OpenAiCompatibleBackend backend(cfg);
  ASSERT_TRUE(backend.isAvailable());

  const QString out = backend.generate(QStringLiteral("I want to mai a xin computer"), true);
  EXPECT_EQ(out.toStdString(), "I want to buy a new computer.<<<ZH_GLOSS>>>我想买一台新电脑。");
  EXPECT_TRUE(backend.lastErrorText().isEmpty());
  EXPECT_EQ(server.callCount(), 2);

  const QString tip = backend.generateTeachingTip(QStringLiteral("I want to mai"),
                                                  QStringLiteral("I want to buy"),
                                                  QStringLiteral("我想买"));
  EXPECT_FALSE(tip.isEmpty());
}

TEST(OpenAiCompatibleBackendTest, SupportsCooperativeCancellationAndErrorFallback) {
  ensureCoreApplication();

  MockOpenAiServer slowServer([](const QJsonObject &, int, QTcpSocket *) {
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    return std::make_pair(
        200, std::string(R"({"choices":[{"message":{"content":"Delayed output."}}]})"));
  });
  ASSERT_NE(slowServer.port(), 0);

  RemoteSlowPathConfig cfg;
  cfg.baseUrl = "http://127.0.0.1:" + std::to_string(slowServer.port()) + "/v1";
  cfg.modelName = "qwen2.5-14b-instruct";
  OpenAiCompatibleBackend backend(cfg);

  std::atomic<bool> cancelFlag{false};
  std::thread canceler([&cancelFlag]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    cancelFlag.store(true, std::memory_order_release);
  });

  const auto start = std::chrono::steady_clock::now();
  const QString cancelledOut = backend.generate(QStringLiteral("wo jintian"), false, &cancelFlag);
  const auto elapsedMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
  canceler.join();

  EXPECT_TRUE(cancelledOut.isEmpty());
  EXPECT_LT(elapsedMs, 500);

  // 错误降级测试（HTTP 500）
  MockOpenAiServer errServer([](const QJsonObject &, int, QTcpSocket *) {
    return std::make_pair(500, std::string(R"({"error":"internal"})"));
  });
  cfg.baseUrl = "http://127.0.0.1:" + std::to_string(errServer.port()) + "/v1";
  backend.updateConfig(cfg);
  const QString failedOut = backend.generate(QStringLiteral("hello"), false);
  EXPECT_TRUE(failedOut.isEmpty());
  EXPECT_FALSE(backend.lastErrorText().isEmpty());
}

TEST(OpenAiCompatibleBackendTest, StreamsSseChunksAndAggregatesUsage) {
  ensureCoreApplication();

  MockOpenAiServer sseServer([](const QJsonObject &body, int /*callIndex*/, QTcpSocket *) {
    EXPECT_TRUE(body.value(QStringLiteral("stream")).toBool(false));
    EXPECT_TRUE(body.value(QStringLiteral("stream_options")).toObject().value(QStringLiteral("include_usage")).toBool(false));
    EXPECT_EQ(body.value(QStringLiteral("reasoning_effort")).toString().toStdString(), "none");

    const std::string sseBody =
        "data: {\"choices\":[{\"delta\":{\"content\":\"  </think>\"}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"I want to buy \"}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"a new computer.<<<ZH_GLOSS>>>我想买一台新电脑。\"}}]}\n\n"
        "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":299,\"prompt_tokens_details\":{\"cached_tokens\":295},"
        "\"completion_tokens\":23}}\n\n"
        "data: [DONE]\n\n";
    return std::make_pair(200, sseBody);
  });
  ASSERT_NE(sseServer.port(), 0);

  RemoteSlowPathConfig cfg;
  cfg.baseUrl = "http://127.0.0.1:" + std::to_string(sseServer.port());
  cfg.modelName = "qwen4:35b-a3b";
  cfg.disableThinking = true;

  OpenAiCompatibleBackend backend(cfg);
  const QString out = backend.generate(QStringLiteral("I want to mai a xin computer"), true);
  EXPECT_EQ(out.toStdString(), "I want to buy a new computer.<<<ZH_GLOSS>>>我想买一台新电脑。");
  EXPECT_TRUE(backend.lastErrorText().isEmpty());
  EXPECT_EQ(sseServer.callCount(), 1);
}

TEST(OpenAiCompatibleBackendTest, SanitizesExtraneousMetaCommentaryMarkdownAndRefusals) {
  // 模式 A：多行元评论 + 空行 + 正确英文整句
  const auto modeA = babel::slowpath::sanitizeSlowPathOutput(
      QStringLiteral("The user's input is already a complete, grammatically correct English sentence. "
                     "No corrections are needed.\n\n"
                     "Do you like xiaolongbao?<<<ZH_GLOSS>>>你喜欢小笼包吗？"),
      true, QStringLiteral("Do you like xiaolongbao?"));
  EXPECT_TRUE(modeA.sanitized);
  EXPECT_FALSE(modeA.rejectedAsMetaCommentary);
  EXPECT_EQ(modeA.englishOutput.toStdString(), "Do you like xiaolongbao?");
  EXPECT_TRUE(modeA.chineseGlossPresent);
  EXPECT_EQ(modeA.chineseGloss.toStdString(), "你喜欢小笼包吗？");

  // 模式 B：Markdown 标题 + 表格 + 分隔线分析段落
  const auto modeB = babel::slowpath::sanitizeSlowPathOutput(
      QStringLiteral("# Analysis of the Input\n\n| Token | Meaning |\n|---|---|\n| You | You |\n\n---\n\n"
                     "# Output\n\nHow come you like puppies more than cats?<<<ZH_GLOSS>>>你怎么喜欢小狗比猫多？"),
      true, QStringLiteral("You zenme like xiaogou bi cat"));
  EXPECT_TRUE(modeB.sanitized);
  EXPECT_FALSE(modeB.rejectedAsMetaCommentary);
  EXPECT_EQ(modeB.englishOutput.toStdString(), "How come you like puppies more than cats?");
  EXPECT_TRUE(modeB.chineseGlossPresent);
  EXPECT_EQ(modeB.chineseGloss.toStdString(), "你怎么喜欢小狗比猫多？");

  // 模式 C：输入过短拒答 -> 回退至原草稿且清空中文核对
  const auto modeC = babel::slowpath::sanitizeSlowPathOutput(
      QStringLiteral("The input \"Do\" is incomplete. Please provide a full sentence or phrase to correct."
                     "<<<ZH_GLOSS>>>输入\"Do\"不完整，请提供完整句子或短语以便纠正。"),
      true, QStringLiteral("Do"));
  EXPECT_TRUE(modeC.sanitized);
  EXPECT_TRUE(modeC.rejectedAsMetaCommentary);
  EXPECT_EQ(modeC.englishOutput.toStdString(), "Do");
  EXPECT_FALSE(modeC.chineseGlossPresent);
  EXPECT_TRUE(modeC.chineseGloss.isEmpty());

  // 模式 D：前缀标签 / Markdown 加粗 / 无分隔符多行分析
  const auto modeD1 = babel::slowpath::sanitizeSlowPathOutput(
      QStringLiteral("Output: **I want to buy a new computer.**<<<ZH_GLOSS>>>中文：我想买一台新电脑。"),
      true, QStringLiteral("I want to mai a xin computer"));
  EXPECT_TRUE(modeD1.sanitized);
  EXPECT_EQ(modeD1.englishOutput.toStdString(), "I want to buy a new computer.");
  EXPECT_EQ(modeD1.chineseGloss.toStdString(), "我想买一台新电脑。");

  const auto modeD2 = babel::slowpath::sanitizeSlowPathOutput(
      QStringLiteral("# Result\n-> She wanted to buy a book yesterday."),
      false, QStringLiteral("she want buy an book yesterday"));
  EXPECT_TRUE(modeD2.sanitized);
  EXPECT_EQ(modeD2.englishOutput.toStdString(), "She wanted to buy a book yesterday.");
  EXPECT_FALSE(modeD2.chineseGlossPresent);

  // 反例：正常句子与含 "provide a complete" 的合法用户句子不得误杀
  const auto clean1 = babel::slowpath::sanitizeSlowPathOutput(
      QStringLiteral("Do you like the puppy?<<<ZH_GLOSS>>>你喜欢那只小狗吗？"),
      true, QStringLiteral("ni xihuan puppy ma"));
  EXPECT_FALSE(clean1.sanitized);
  EXPECT_FALSE(clean1.rejectedAsMetaCommentary);
  EXPECT_EQ(clean1.englishOutput.toStdString(), "Do you like the puppy?");

  const auto clean2 = babel::slowpath::sanitizeSlowPathOutput(
      QStringLiteral("I want to provide a complete plan.<<<ZH_GLOSS>>>我想提供一个完整的计划。"),
      true, QStringLiteral("I want to provide a complete plan."));
  EXPECT_FALSE(clean2.sanitized);
  EXPECT_FALSE(clean2.rejectedAsMetaCommentary);
  EXPECT_EQ(clean2.englishOutput.toStdString(), "I want to provide a complete plan.");

  // 特殊控制 Token 泄漏（如 qwen4exp 输出 <|end|><|begin|>）剥离，且不得误伤 <<<ZH_GLOSS>>>
  const QString leakedRaw =
      QStringLiteral("<|end|><|begin|>Directly write the keywords in the unit file.<<<ZH_GLOSS>>>"
                     "直接在单元文件中写入关键词。");
  EXPECT_EQ(OpenAiCompatibleBackend::stripThinkingMarkup(leakedRaw).toStdString(),
            "Directly write the keywords in the unit file.<<<ZH_GLOSS>>>直接在单元文件中写入关键词。");
  const auto leakedSanitized =
      babel::slowpath::sanitizeSlowPathOutput(leakedRaw, true, QStringLiteral("zhijie write the Keywords"));
  EXPECT_TRUE(leakedSanitized.sanitized);
  EXPECT_FALSE(leakedSanitized.rejectedAsMetaCommentary);
  EXPECT_EQ(leakedSanitized.englishOutput.toStdString(), "Directly write the keywords in the unit file.");
  EXPECT_TRUE(leakedSanitized.chineseGlossPresent);
  EXPECT_EQ(leakedSanitized.chineseGloss.toStdString(), "直接在单元文件中写入关键词。");
}
