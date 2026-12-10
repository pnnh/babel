#include "babel/src/fastpath/DictionarySchema.h"
#include "babel/src/fastpath/EnglishWordList.h"
#include "babel/src/fastpath/FastCorrector.h"
#include "babel/src/fastpath/RimeDictLoader.h"
#include "babel/src/ipc/IpcMessage.h"
#include "babel/src/ipc/UnixDomainSocketServer.h"
#include "babel/src/session/SessionController.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <chrono>
#include <filesystem>
#include <gtest/gtest.h>
#include <memory>
#include <sqlite3.h>
#include <unistd.h>
#include <vector>

using babel::fastpath::DictionaryEntry;
using babel::fastpath::EnglishWordList;
using babel::fastpath::FastCorrector;
using babel::ipc::IpcMessage;
using babel::ipc::KeyDownResponsePayload;
using babel::ipc::MessageType;
using babel::ipc::UnixDomainSocketServer;
using babel::ipc::tryExtractFrame;

namespace {

/// 确保测试进程存在 QCoreApplication 实例，驱动 QLocalServer / QLocalSocket 异步事件循环。
void ensureCoreApplication() {
  if (!QCoreApplication::instance()) {
    static int argc = 1;
    static char argv0[] = "IpcProtocolTest";
    static char *argv[] = {argv0, nullptr};
    static QCoreApplication app(argc, argv);
  }
}

std::vector<DictionaryEntry> makeImeTestDictionary() {
  std::vector<DictionaryEntry> entries = babel::fastpath::builtinSeedDictionary();
  entries.push_back({0, "今天", "jintian", "jt", 120.0});
  entries.push_back({0, "我", "wo", "w", 200.0});
  entries.push_back({0, "握", "wo", "w", 80.0});
  entries.push_back({0, "卧", "wo", "w", 60.0});
  entries.push_back({0, "你", "ni", "n", 150.0});
  entries.push_back({0, "你好", "nihao", "nh", 180.0});
  // 为 "hao" 构造 12 个候选以触发多页翻页（每页 5 项）
  const std::vector<std::string> haoChars = {
      "好", "号", "豪", "毫", "耗", "浩", "昊", "皓", "郝", "壕", "嚎", "镐",
  };
  double weight = 200.0;
  for (const auto &ch : haoChars) {
    entries.push_back({0, ch, "hao", "h", weight});
    weight -= 5.0;
  }
  return entries;
}

}  // namespace

TEST(IpcProtocolTest, SerializeAndDeserializeRoundTrip) {
  IpcMessage msg;
  msg.seq = 42;
  msg.type = MessageType::Hello;
  msg.rawPayloadJson = R"({"client":"swift_imk"})";

  const std::vector<uint8_t> frame = msg.serialize();
  ASSERT_GE(frame.size(), 4u);

  std::vector<uint8_t> buffer = frame;
  const auto extracted = tryExtractFrame(buffer);
  ASSERT_TRUE(extracted.has_value());
  EXPECT_EQ(extracted->seq, 42u);
  EXPECT_EQ(extracted->type, MessageType::Hello);
  EXPECT_TRUE(buffer.empty());
}

TEST(IpcProtocolTest, PartialBufferReturnsNulloptUntilComplete) {
  IpcMessage msg;
  msg.seq = 100;
  msg.type = MessageType::KeyDown;
  msg.rawPayloadJson = R"({"keyCode":49})";

  const std::vector<uint8_t> frame = msg.serialize();
  ASSERT_GT(frame.size(), 6u);

  std::vector<uint8_t> partialBuffer(frame.begin(), frame.begin() + 5);
  EXPECT_FALSE(tryExtractFrame(partialBuffer).has_value());
  EXPECT_EQ(partialBuffer.size(), 5u);

  partialBuffer.insert(partialBuffer.end(), frame.begin() + 5, frame.end());
  const auto extracted = tryExtractFrame(partialBuffer);
  ASSERT_TRUE(extracted.has_value());
  EXPECT_EQ(extracted->seq, 100u);
  EXPECT_EQ(extracted->type, MessageType::KeyDown);
  EXPECT_TRUE(partialBuffer.empty());
}

TEST(IpcProtocolTest, KeyDownResponsePayloadSerializesCandidatesPaginationAndCandidateHint) {
  KeyDownResponsePayload payload;
  payload.consumed = true;
  payload.action = "UPDATE_PREEDIT";
  payload.markedText = "hao";
  payload.candidates = {"hao 好", "hao 号", "hao 豪"};
  payload.candidateHint = "词表暂无匹配项，可继续输入或按空格拆分";
  payload.pageIndex = 1;
  payload.totalPages = 4;

  const IpcMessage resp = IpcMessage::makeKeyDownResponse(200, payload);
  std::vector<uint8_t> buffer = resp.serialize();
  const auto extracted = tryExtractFrame(buffer);
  ASSERT_TRUE(extracted.has_value());

  const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(extracted->rawPayloadJson));
  ASSERT_TRUE(doc.isObject());
  const QJsonObject obj = doc.object();
  EXPECT_EQ(obj.value(QStringLiteral("pageIndex")).toInt(-1), 1);
  EXPECT_EQ(obj.value(QStringLiteral("totalPages")).toInt(-1), 4);
  EXPECT_EQ(obj.value(QStringLiteral("candidateHint")).toString(),
            QStringLiteral("词表暂无匹配项，可继续输入或按空格拆分"));
  const QJsonArray cands = obj.value(QStringLiteral("candidates")).toArray();
  ASSERT_EQ(cands.size(), 3);
  EXPECT_EQ(cands.at(0).toString().toStdString(), "hao 好");
  EXPECT_EQ(cands.at(1).toString().toStdString(), "hao 号");
  EXPECT_EQ(cands.at(2).toString().toStdString(), "hao 豪");
}

TEST(IpcProtocolTest, UnixDomainSocketServerKeyDownStateMachineCoversUnifiedSelectionAndPaging) {
  auto corrector = std::make_shared<FastCorrector>(
      makeImeTestDictionary(), EnglishWordList::fromWords({"today", "hello"}));
  UnixDomainSocketServer server(corrector);
  server.syncMode("default", "Sentence");

  // 非组合态下空格/反引号/数字/回车/Esc/退格全部透传（013 移除反引号引导入口）
  EXPECT_FALSE(server.handleKeyDown(49, " ").consumed);
  EXPECT_FALSE(server.handleKeyDown(50, "`").consumed);
  EXPECT_FALSE(server.handleKeyDown(18, "1").consumed);
  EXPECT_FALSE(server.handleKeyDown(36, "\r").consumed);
  EXPECT_FALSE(server.handleKeyDown(53, "").consumed);
  EXPECT_FALSE(server.handleKeyDown(51, "").consumed);

  // 直接输入 "hao" 进入统一组合态：策略 A 保留原文预览 "hao"，候选展示 "<全拼> <汉字>" 并支持翻页
  server.handleKeyDown(4, "h");
  server.handleKeyDown(0, "a");
  const auto r3 = server.handleKeyDown(31, "o");
  EXPECT_TRUE(r3.consumed);
  EXPECT_EQ(r3.action, "UPDATE_PREEDIT");
  EXPECT_EQ(r3.markedText, "hao");
  EXPECT_EQ(r3.previewText, "hao");
  EXPECT_TRUE(r3.candidateHint.empty());
  EXPECT_EQ(r3.pageIndex, 0);
  EXPECT_GE(r3.totalPages, 3);
  ASSERT_EQ(r3.candidates.size(), 5u);
  EXPECT_EQ(r3.candidates[0], "hao 好");
  EXPECT_EQ(r3.candidates[1], "hao 号");

  // 超过单页 5 项上限的按键 '6' 不得误选词，按普通字符录入后退格恢复 "hao"
  const auto ignoreSixth = server.handleKeyDown(22, "6");
  EXPECT_TRUE(ignoreSixth.consumed);
  EXPECT_EQ(ignoreSixth.markedText, "hao6");
  EXPECT_NE(ignoreSixth.previewText, "浩");
  const auto restoreHao = server.handleKeyDown(51, "");
  EXPECT_EQ(restoreHao.markedText, "hao");
  EXPECT_EQ(restoreHao.candidates.size(), 5u);

  // 翻页 '=' 到下一页，再 '-' 返回首页
  const auto nextPage = server.handleKeyDown(24, "=");
  EXPECT_TRUE(nextPage.consumed);
  EXPECT_EQ(nextPage.pageIndex, 1);
  EXPECT_FALSE(nextPage.candidates.empty());

  const auto prevPage = server.handleKeyDown(27, "-");
  EXPECT_TRUE(prevPage.consumed);
  EXPECT_EQ(prevPage.pageIndex, 0);
  EXPECT_EQ(prevPage.candidates[0], "hao 好");

  // 主动按 '2' 选词后仅写入纯汉字 "号"，markedText 保持 "hao" 且候选栏立即收起
  const auto selectSecond = server.handleKeyDown(19, "2");
  EXPECT_TRUE(selectSecond.consumed);
  EXPECT_EQ(selectSecond.action, "UPDATE_PREEDIT");
  EXPECT_EQ(selectSecond.markedText, "hao");
  EXPECT_EQ(selectSecond.previewText, "号");
  EXPECT_TRUE(selectSecond.candidates.empty());

  // 退格删去 'o' 自动清除纠偏，策略 A 恢复原文 "ha" 并刷新有效候选
  const auto afterBs = server.handleKeyDown(51, "");
  EXPECT_TRUE(afterBs.consumed);
  EXPECT_EQ(afterBs.markedText, "ha");
  EXPECT_EQ(afterBs.previewText, "ha");
  EXPECT_FALSE(afterBs.candidates.empty());

  // 补齐 'o' 选 '2' 后按回车提交纯文本 "号"
  server.handleKeyDown(31, "o");
  server.handleKeyDown(19, "2");
  const auto commitSecond = server.handleKeyDown(36, "\r");
  EXPECT_TRUE(commitSecond.consumed);
  EXPECT_EQ(commitSecond.action, "COMMIT_TEXT");
  EXPECT_EQ(commitSecond.commitText, "号");

  // 整句混输："wo today zhege"，其中 "wo" 选 "我"、"today" 不选保留英文、"zhege" 选 "这个"
  server.handleKeyDown(13, "w");
  server.handleKeyDown(31, "o");
  server.handleKeyDown(18, "1");
  const auto afterSpace1 = server.handleKeyDown(49, " ");
  EXPECT_TRUE(afterSpace1.consumed);
  EXPECT_EQ(afterSpace1.markedText, "wo ");
  EXPECT_EQ(afterSpace1.previewText, "我");

  for (const char ch : std::string("today ")) {
    server.handleKeyDown(0, std::string(1, ch));
  }
  for (const char ch : std::string("zhege")) {
    server.handleKeyDown(0, std::string(1, ch));
  }
  const auto selectZhege = server.handleKeyDown(18, "1");
  EXPECT_EQ(selectZhege.previewText, "我today这个");

  const auto mixedCommit = server.handleKeyDown(36, "\r");
  EXPECT_TRUE(mixedCommit.consumed);
  EXPECT_EQ(mixedCommit.action, "COMMIT_TEXT");
  EXPECT_EQ(mixedCommit.commitText, "我today这个");
}

TEST(IpcProtocolTest, UnixDomainSocketServerZeroHitHintTwoStageEscapeAndNumericEntryWork) {
  auto corrector = std::make_shared<FastCorrector>(
      makeImeTestDictionary(), EnglishWordList::fromWords({"today", "todays"}));
  UnixDomainSocketServer server(corrector);
  server.syncMode("default", "Sentence");

  // 1. 输入真全库零命中串 "xyzqwert"：策略 A 保留原串且响应包含中性提示 candidateHint
  KeyDownResponsePayload latest;
  for (const char ch : std::string("xyzqwert")) {
    latest = server.handleKeyDown(0, std::string(1, ch));
  }
  EXPECT_TRUE(latest.consumed);
  EXPECT_EQ(latest.markedText, "xyzqwert");
  EXPECT_EQ(latest.previewText, "xyzqwert");
  EXPECT_TRUE(latest.candidates.empty());
  EXPECT_EQ(latest.candidateHint, "词表暂无匹配项，可继续输入或按空格拆分");

  // 零命中状态下按数字 '1' 不误触发选词上屏，作为普通字符进入组合文本（非纯字母后提示隐藏）
  const auto digitWhenZeroHit = server.handleKeyDown(18, "1");
  EXPECT_TRUE(digitWhenZeroHit.consumed);
  EXPECT_EQ(digitWhenZeroHit.markedText, "xyzqwert1");
  EXPECT_TRUE(digitWhenZeroHit.candidateHint.empty());

  // 退格回 "xyzqwert" 重新显示提示；首次 Esc 收起中性提示，再次 Esc 清空会话
  server.handleKeyDown(51, "");
  EXPECT_EQ(server.pollPreview().candidateHint, "词表暂无匹配项，可继续输入或按空格拆分");
  const auto esc1 = server.handleKeyDown(53, "");
  EXPECT_TRUE(esc1.consumed);
  EXPECT_EQ(esc1.action, "UPDATE_PREEDIT");
  EXPECT_EQ(esc1.markedText, "xyzqwert");
  EXPECT_TRUE(esc1.candidateHint.empty());

  const auto esc2 = server.handleKeyDown(53, "");
  EXPECT_TRUE(esc2.consumed);
  EXPECT_TRUE(esc2.markedText.empty());
  EXPECT_FALSE(server.handleKeyDown(49, " ").consumed);
}

TEST(IpcProtocolTest, UnixDomainSocketServerEnterEscapeResetAndModifierPassthrough) {
  auto corrector = std::make_shared<FastCorrector>(makeImeTestDictionary());
  UnixDomainSocketServer server(corrector);

  // 1. 输入英文 "hello" 不选词按 Enter 原文上屏
  for (const char ch : std::string("hello")) {
    server.handleKeyDown(0, std::string(1, ch));
  }
  const auto enterResp = server.handleKeyDown(36, "\r");
  EXPECT_TRUE(enterResp.consumed);
  EXPECT_EQ(enterResp.action, "COMMIT_TEXT");
  EXPECT_EQ(enterResp.commitText, "hello");

  // 2. "wo" 激活候选后两段式 Escape 清空取消，之后空格透传
  server.handleKeyDown(13, "w");
  server.handleKeyDown(31, "o");
  const auto esc1Resp = server.handleKeyDown(53, "");
  EXPECT_TRUE(esc1Resp.consumed);
  EXPECT_EQ(esc1Resp.markedText, "wo");
  EXPECT_TRUE(esc1Resp.candidates.empty());
  const auto esc2Resp = server.handleKeyDown(53, "");
  EXPECT_TRUE(esc2Resp.consumed);
  EXPECT_EQ(esc2Resp.action, "UPDATE_PREEDIT");
  EXPECT_TRUE(esc2Resp.markedText.empty());
  EXPECT_FALSE(server.handleKeyDown(49, " ").consumed);

  // 3. 按下 Command 组合键自动清理并透传
  server.handleKeyDown(13, "w");
  server.handleKeyDown(31, "o");
  const auto cmdResp = server.handleKeyDown(8, "c", 1 << 20);
  EXPECT_FALSE(cmdResp.consumed);
  EXPECT_EQ(cmdResp.action, "NONE");
  EXPECT_FALSE(server.handleKeyDown(49, " ").consumed);

  // 4. 退格逐字删空后自动退出组合态
  server.handleKeyDown(13, "w");
  const auto bsEmptyResp = server.handleKeyDown(51, "");
  EXPECT_TRUE(bsEmptyResp.consumed);
  EXPECT_EQ(bsEmptyResp.action, "UPDATE_PREEDIT");
  EXPECT_TRUE(bsEmptyResp.markedText.empty());
  EXPECT_FALSE(server.handleKeyDown(49, " ").consumed);
}

TEST(IpcProtocolTest, ControlCharactersInKeyDownDoNotPolluteComposition) {
  auto corrector = std::make_shared<FastCorrector>(makeImeTestDictionary());
  UnixDomainSocketServer server(corrector);

  const auto idleBs = server.handleKeyDown(51, "\x08");
  EXPECT_FALSE(idleBs.consumed);
  EXPECT_EQ(idleBs.action, "NONE");

  const auto letterO = server.handleKeyDown(31, "o");
  EXPECT_TRUE(letterO.consumed);
  EXPECT_EQ(letterO.markedText, "o");

  const auto composingBs = server.handleKeyDown(51, "\x08");
  EXPECT_TRUE(composingBs.consumed);
  EXPECT_EQ(composingBs.action, "UPDATE_PREEDIT");
  EXPECT_TRUE(composingBs.markedText.empty());

  EXPECT_FALSE(server.handleKeyDown(51, "\x08").consumed);
}

TEST(IpcProtocolTest, PollPreviewExportsLiveStateAndResetsWhenIdle) {
  auto corrector = std::make_shared<FastCorrector>(makeImeTestDictionary());
  UnixDomainSocketServer server(corrector);
  server.syncMode("default", "Sentence");

  const auto idle = server.pollPreview();
  EXPECT_FALSE(idle.consumed);
  EXPECT_EQ(idle.action, "NONE");

  server.handleKeyDown(4, "h");
  server.handleKeyDown(0, "a");
  server.handleKeyDown(31, "o");

  const auto active = server.pollPreview();
  EXPECT_TRUE(active.consumed);
  EXPECT_EQ(active.action, "UPDATE_PREEDIT");
  EXPECT_EQ(active.markedText, "hao");
  EXPECT_EQ(active.previewText, "hao");
  EXPECT_EQ(active.previewState, "Idle");
  ASSERT_EQ(active.candidates.size(), 5u);
  EXPECT_EQ(active.candidates[0], "hao 好");

  const auto msg = IpcMessage::makeKeyDownResponse(7, active, MessageType::PollPreview);
  const auto frame = msg.serialize();
  std::vector<uint8_t> buf = frame;
  const auto decoded = tryExtractFrame(buf);
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded->type, MessageType::PollPreview);
  const auto payloadObj = QJsonDocument::fromJson(QByteArray::fromStdString(decoded->rawPayloadJson)).object();
  EXPECT_EQ(payloadObj.value(QStringLiteral("previewText")).toString().toStdString(), "hao");
  EXPECT_TRUE(payloadObj.contains(QStringLiteral("candidateHint")));
}

TEST(IpcProtocolTest, WorkbenchUsesUnifiedManualSelectionPipeline) {
  babel::session::SessionController controller;
  controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
  controller.setFastCorrector(
      std::make_unique<FastCorrector>(makeImeTestDictionary(), EnglishWordList::fromWords({"today", "todays"})));
  controller.setMainWindowVisible(true);

  controller.submitKeystrokes(QStringLiteral("hao"), 3);
  const auto cands = controller.currentCandidates();
  ASSERT_GE(cands.size(), 2);
  EXPECT_EQ(cands[0].toMap().value(QStringLiteral("text")).toString().toStdString(), "hao 好");
  EXPECT_EQ(cands[1].toMap().value(QStringLiteral("text")).toString().toStdString(), "hao 号");

  // 选第 2 项 "hao 号" 后写入纯汉字 "号" 且立即收起候选栏
  controller.selectCandidate(2);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "号");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "号");
  EXPECT_TRUE(controller.currentCandidates().isEmpty());

  // 续打 " today" 保持前置手动纠偏并保留英文 "today"
  controller.submitKeystrokes(QStringLiteral("hao today"), 9);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "号 today");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "号today");
}

TEST(IpcProtocolTest, All26LettersProduceUnifiedResponsesFastUnderRealScale) {
  const auto dictDir = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
                       "babel" / "content" / "dictionaries";
  std::error_code ec;
  if (!std::filesystem::exists(dictDir, ec) || ec) {
    GTEST_SKIP() << "本地未找到随包词库目录（" << dictDir.string() << "），跳过全字母真实词库验证。";
  }

  sqlite3 *db = nullptr;
  ASSERT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
  ASSERT_TRUE(babel::fastpath::ensureDictionarySchema(db));
  babel::fastpath::RimeDictLoader::loadDictionaryDirectory(db, dictDir);
  const auto entries = babel::fastpath::loadAllDictionaryEntries(db);
  sqlite3_close(db);
  if (entries.size() < 10000) {
    GTEST_SKIP() << "词库条目数过少（" << entries.size() << " 条），跳过真实词库全字母验证。";
  }

  auto corrector = std::make_shared<FastCorrector>(entries);
  UnixDomainSocketServer server(corrector);

  for (char ch = 'a'; ch <= 'z'; ++ch) {
    server.resetSession();
    const auto start = std::chrono::steady_clock::now();
    const auto resp = server.handleKeyDown(0, std::string(1, ch));
    const auto elapsedUs =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();

    EXPECT_TRUE(resp.consumed) << "letter=" << ch;
    EXPECT_EQ(resp.action, "UPDATE_PREEDIT") << "letter=" << ch;
    EXPECT_EQ(resp.markedText, std::string(1, ch)) << "letter=" << ch;
    EXPECT_LT(elapsedUs, 10000) << "letter=" << ch << " elapsedUs=" << elapsedUs;
  }
}

TEST(IpcProtocolTest, KeyDownResponsePayloadSerializesCursorPositionAndDefaultsToMinusOne) {
  KeyDownResponsePayload defaultPayload;
  EXPECT_EQ(defaultPayload.cursorPosition, -1);

  KeyDownResponsePayload cursorPayload;
  cursorPayload.consumed = true;
  cursorPayload.action = "UPDATE_PREEDIT";
  cursorPayload.markedText = "meiyou chifan";
  cursorPayload.cursorPosition = 6;

  const IpcMessage resp = IpcMessage::makeKeyDownResponse(301, cursorPayload, MessageType::PollPreview);
  std::vector<uint8_t> frame = resp.serialize();
  const auto extracted = tryExtractFrame(frame);
  ASSERT_TRUE(extracted.has_value());

  const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(extracted->rawPayloadJson));
  ASSERT_TRUE(doc.isObject());
  EXPECT_EQ(doc.object().value(QStringLiteral("cursorPosition")).toInt(-99), 6);

  const IpcMessage defMsg = IpcMessage::makeKeyDownResponse(302, defaultPayload);
  std::vector<uint8_t> defFrame = defMsg.serialize();
  const auto extractedDef = tryExtractFrame(defFrame);
  ASSERT_TRUE(extractedDef.has_value());
  const QJsonDocument defDoc = QJsonDocument::fromJson(QByteArray::fromStdString(extractedDef->rawPayloadJson));
  ASSERT_TRUE(defDoc.isObject());
  EXPECT_EQ(defDoc.object().value(QStringLiteral("cursorPosition")).toInt(-99), -1);
}

TEST(IpcProtocolTest, RequestTeachingTipSerializesFieldsAndEnforcesReadyGuardOverIme) {
  // 1) KeyDownResponsePayload 序列化新增教学字段与 REQUEST_TEACHING_TIP 类型往返
  KeyDownResponsePayload teachingPayload;
  teachingPayload.consumed = true;
  teachingPayload.action = "UPDATE_PREEDIT";
  teachingPayload.markedText = "an system";
  teachingPayload.teachingTip = "1. 冠词：an 改为 a";
  teachingPayload.teachingState = "Ready";
  teachingPayload.teachingVisible = true;

  const IpcMessage encoded = IpcMessage::makeKeyDownResponse(401, teachingPayload, MessageType::RequestTeachingTip);
  std::vector<uint8_t> frame = encoded.serialize();
  const auto extracted = tryExtractFrame(frame);
  ASSERT_TRUE(extracted.has_value());
  EXPECT_EQ(extracted->type, MessageType::RequestTeachingTip);

  const QJsonObject obj = QJsonDocument::fromJson(QByteArray::fromStdString(extracted->rawPayloadJson)).object();
  EXPECT_EQ(obj.value(QStringLiteral("teachingTip")).toString(), QStringLiteral("1. 冠词：an 改为 a"));
  EXPECT_EQ(obj.value(QStringLiteral("teachingState")).toString(), QStringLiteral("Ready"));
  EXPECT_TRUE(obj.value(QStringLiteral("teachingVisible")).toBool(false));

  // 2) IMKit 会话未就绪时 Option+/ 无效（消费按键且不泄露 ÷，不中断预编辑）；闲置态透传
  babel::session::SessionController controller;
  controller.setFastCorrector(std::make_unique<FastCorrector>(makeImeTestDictionary()));
  UnixDomainSocketServer server(&controller);
  server.syncMode("default", "Sentence");

  // 闲置态 Option+/ -> 不消费，透传宿主
  const auto idleAltSlash = server.handleKeyDown(44, "÷", 1 << 19);
  EXPECT_FALSE(idleAltSlash.consumed);
  EXPECT_EQ(idleAltSlash.action, "NONE");

  // 预编辑但慢流未就绪 -> Option+/ 与 REQUEST_TEACHING_TIP 均不展开空教学面板
  server.handleKeyDown(4, "h");
  const auto notReadySlash = server.handleKeyDown(44, "÷", 1 << 19);
  EXPECT_TRUE(notReadySlash.consumed);
  EXPECT_EQ(notReadySlash.markedText, "h");
  EXPECT_FALSE(notReadySlash.teachingVisible);
  EXPECT_EQ(notReadySlash.teachingState, "Idle");

  const auto notReadyReq = server.requestTeachingTip();
  EXPECT_FALSE(notReadyReq.teachingVisible);

  // 3) 慢流 Ready 后，Option+/ 与 REQUEST_TEACHING_TIP 可正常展开与关闭教学栏
  controller.setTeachingTipGeneratorForTest(
      [](const QString &, const QString &, const QString &, const std::atomic<bool> *) {
        return QStringLiteral("1. 纠错原因：示例教学解析。");
      });
  controller.setReadyPreviewForTest(QStringLiteral("h"), QStringLiteral("Hello."), QStringLiteral("你好。"));
  const auto openedByReq = server.requestTeachingTip();
  EXPECT_TRUE(openedByReq.teachingVisible);

  // 再次按 Option+/ 收起右栏
  const auto closedByKey = server.handleKeyDown(44, "÷", 1 << 19);
  EXPECT_TRUE(closedByKey.consumed);
  EXPECT_FALSE(closedByKey.teachingVisible);
}

TEST(IpcProtocolTest, SyncModeSerializationAndPerAppIsolation) {
  // 1) SYNC_MODE 消息往返序列化与 inputMode / modeChanged 字段校验
  KeyDownResponsePayload syncPayload;
  syncPayload.consumed = true;
  syncPayload.action = "COMMIT_TEXT";
  syncPayload.commitText = "Hello world.";
  syncPayload.inputMode = "DirectEnglish";
  syncPayload.modeChanged = true;

  const IpcMessage encoded = IpcMessage::makeKeyDownResponse(501, syncPayload, MessageType::SyncMode);
  std::vector<uint8_t> frame = encoded.serialize();
  const auto decoded = tryExtractFrame(frame);
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded->type, MessageType::SyncMode);

  const QJsonObject obj = QJsonDocument::fromJson(QByteArray::fromStdString(decoded->rawPayloadJson)).object();
  EXPECT_EQ(obj.value(QStringLiteral("inputMode")).toString(), QStringLiteral("DirectEnglish"));
  EXPECT_TRUE(obj.value(QStringLiteral("modeChanged")).toBool(false));
  EXPECT_EQ(obj.value(QStringLiteral("commitText")).toString(), QStringLiteral("Hello world."));

  // 2) HelloResponsePayload 默认包含 inputMode
  babel::ipc::HelloResponsePayload hello;
  hello.inputMode = "Word";
  std::vector<uint8_t> helloFrame = IpcMessage::makeHelloResponse(502, hello).serialize();
  const auto decodedHello = tryExtractFrame(helloFrame);
  ASSERT_TRUE(decodedHello.has_value());
  const QJsonObject helloObj =
      QJsonDocument::fromJson(QByteArray::fromStdString(decodedHello->rawPayloadJson)).object();
  EXPECT_EQ(helloObj.value(QStringLiteral("inputMode")).toString(), QStringLiteral("Word"));

  // 3) 服务端按 clientAppId 隔离：VS Code 切换不影响微信与默认客户端
  auto corrector = std::make_shared<FastCorrector>(makeImeTestDictionary());
  UnixDomainSocketServer server(corrector);

  EXPECT_EQ(server.syncMode("com.microsoft.VSCode").inputMode, "Word");
  EXPECT_EQ(server.syncMode("com.tencent.xinWeChat").inputMode, "Word");

  // VS Code 按 Option+\ 从 Word -> Sentence
  const auto vsToSentence = server.handleKeyDown(42, "«", 1 << 19, "com.microsoft.VSCode");
  EXPECT_TRUE(vsToSentence.consumed);
  EXPECT_TRUE(vsToSentence.modeChanged);
  EXPECT_EQ(vsToSentence.inputMode, "Sentence");
  EXPECT_EQ(server.syncMode("com.tencent.xinWeChat").inputMode, "Word");

  // VS Code 再按 Option+\ 从 Sentence -> DirectEnglish
  const auto vsToDirect = server.handleKeyDown(42, "«", 1 << 19, "com.microsoft.VSCode");
  EXPECT_EQ(vsToDirect.inputMode, "DirectEnglish");
  // DirectEnglish 下字母直接透传
  EXPECT_FALSE(server.handleKeyDown(4, "h", 0, "com.microsoft.VSCode").consumed);
  // 微信仍停留在 Word 模式正常接收输入
  EXPECT_TRUE(server.handleKeyDown(4, "h", 0, "com.tencent.xinWeChat").consumed);
}

TEST(IpcProtocolTest, MultiClientSocketBuffersIsolatedAndDisconnectPreservesActivePreedit) {
  ensureCoreApplication();
  const auto tmpSock =
      std::filesystem::temp_directory_path() / ("babel-ipc-iso-" + std::to_string(::getpid()) + ".sock");
  std::error_code ec;
  std::filesystem::remove(tmpSock, ec);

  auto corrector = std::make_shared<FastCorrector>(makeImeTestDictionary());
  UnixDomainSocketServer server(corrector);
  ASSERT_TRUE(server.start(tmpSock.string()));

  const auto pumpEventsUntil = [](auto &&pred, int maxMs = 500) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(maxMs);
    while (!pred() && std::chrono::steady_clock::now() < deadline) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
  };

  const auto makeRequestFrame = [](uint64_t seq, const char *typeStr, const QJsonObject &payload) {
    QJsonObject env;
    env[QStringLiteral("seq")] = static_cast<qint64>(seq);
    env[QStringLiteral("type")] = QString::fromLatin1(typeStr);
    env[QStringLiteral("payload")] = payload;
    const QByteArray json = QJsonDocument(env).toJson(QJsonDocument::Compact);
    const uint32_t len = static_cast<uint32_t>(json.size());
    QByteArray frame;
    frame.reserve(4 + json.size());
    frame.append(static_cast<char>((len >> 24) & 0xFF));
    frame.append(static_cast<char>((len >> 16) & 0xFF));
    frame.append(static_cast<char>((len >> 8) & 0xFF));
    frame.append(static_cast<char>(len & 0xFF));
    frame.append(json);
    return frame;
  };

  QLocalSocket clientA;
  QLocalSocket clientB;
  clientA.connectToServer(QString::fromStdString(tmpSock.string()));
  clientB.connectToServer(QString::fromStdString(tmpSock.string()));
  ASSERT_TRUE(clientA.waitForConnected(1000));
  ASSERT_TRUE(clientB.waitForConnected(1000));
  QCoreApplication::processEvents();

  // 客户端 A 先写入半包（故意分两段），验证不会与客户端 B 字节缓冲混包
  QJsonObject payloadA;
  payloadA[QStringLiteral("keyCode")] = 13;
  payloadA[QStringLiteral("characters")] = QStringLiteral("w");
  payloadA[QStringLiteral("modifiers")] = 0;
  payloadA[QStringLiteral("clientAppId")] = QStringLiteral("app.A");
  const QByteArray frameA = makeRequestFrame(1, "KEY_DOWN", payloadA);
  const int splitPos = static_cast<int>(frameA.size()) / 2;
  clientA.write(frameA.left(splitPos));
  clientA.flush();
  QCoreApplication::processEvents();

  // 客户端 B 发送完整 HELLO 请求并独立收到完整响应
  QJsonObject helloPayload;
  helloPayload[QStringLiteral("clientAppId")] = QStringLiteral("app.B");
  clientB.write(makeRequestFrame(2, "HELLO", helloPayload));
  clientB.flush();
  pumpEventsUntil([&]() { return clientB.bytesAvailable() >= 4; });
  const QByteArray respBytesB = clientB.readAll();
  ASSERT_GT(respBytesB.size(), 4);
  std::vector<uint8_t> vecB(respBytesB.begin(), respBytesB.end());
  const auto msgB = tryExtractFrame(vecB);
  ASSERT_TRUE(msgB.has_value());
  EXPECT_EQ(msgB->seq, 2u);
  EXPECT_EQ(msgB->type, MessageType::Hello);

  // 客户端 A 补齐剩余半包，服务端应成功拼出完整 'w' 预编辑
  clientA.write(frameA.mid(splitPos));
  clientA.flush();
  pumpEventsUntil([&]() { return clientA.bytesAvailable() >= 4; });
  const QByteArray respBytesA = clientA.readAll();
  std::vector<uint8_t> vecA(respBytesA.begin(), respBytesA.end());
  const auto msgA = tryExtractFrame(vecA);
  ASSERT_TRUE(msgA.has_value());
  EXPECT_EQ(msgA->seq, 1u);
  const QJsonObject objA = QJsonDocument::fromJson(QByteArray::fromStdString(msgA->rawPayloadJson)).object();
  EXPECT_EQ(objA.value(QStringLiteral("markedText")).toString(), QStringLiteral("w"));

  // 客户端 B 断开连接（或即使连接被远端关闭）不得清空服务端活跃预编辑 'w'
  clientB.disconnectFromServer();
  pumpEventsUntil([&]() { return clientB.state() == QLocalSocket::UnconnectedState; });
  QCoreApplication::processEvents();
  EXPECT_EQ(server.pollPreview().markedText, "w");

  // 即使客户端 A 被动断开（如超时断连），预编辑仍应受保护，直到显式发送 RESET
  clientA.disconnectFromServer();
  pumpEventsUntil([&]() { return clientA.state() == QLocalSocket::UnconnectedState; });
  QCoreApplication::processEvents();
  EXPECT_EQ(server.pollPreview().markedText, "w");

  QLocalSocket clientC;
  clientC.connectToServer(QString::fromStdString(tmpSock.string()));
  ASSERT_TRUE(clientC.waitForConnected(1000));
  clientC.write(makeRequestFrame(3, "RESET", QJsonObject()));
  clientC.flush();
  pumpEventsUntil([&]() { return server.pollPreview().markedText.empty(); });
  EXPECT_TRUE(server.pollPreview().markedText.empty());

  clientC.disconnectFromServer();
  server.stop();
  std::filesystem::remove(tmpSock, ec);
}
