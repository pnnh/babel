#include "babel/src/fastpath/DictionarySchema.h"
#include "babel/src/fastpath/EnglishWordList.h"
#include "babel/src/fastpath/FastCorrector.h"
#include "babel/src/fastpath/RimeDictLoader.h"
#include "babel/src/ipc/IpcMessage.h"
#include "babel/src/ipc/UnixDomainSocketServer.h"
#include "babel/src/session/SessionController.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <chrono>
#include <filesystem>
#include <gtest/gtest.h>
#include <memory>
#include <sqlite3.h>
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

std::vector<DictionaryEntry> makeImeTestDictionary() {
  std::vector<DictionaryEntry> entries = babel::fastpath::builtinSeedDictionary();
  entries.push_back({0, "今天", "jintian", "jt", 120.0});
  entries.push_back({0, "我", "wo", "w", 200.0});
  entries.push_back({0, "握", "wo", "w", 80.0});
  entries.push_back({0, "卧", "wo", "w", 60.0});
  entries.push_back({0, "你", "ni", "n", 150.0});
  entries.push_back({0, "你好", "nihao", "nh", 180.0});
  entries.push_back({0, "西", "xi", "x", 110.0});
  entries.push_back({0, "安", "an", "a", 105.0});
  entries.push_back({0, "先", "xian", "x", 95.0});
  // 为 "hao" 构造 12 个以上候选以触发多页翻页（每页 9 项）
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

  // 只喂入前 5 个字节（部分数据）
  std::vector<uint8_t> partialBuffer(frame.begin(), frame.begin() + 5);
  EXPECT_FALSE(tryExtractFrame(partialBuffer).has_value());
  EXPECT_EQ(partialBuffer.size(), 5u);

  // 补齐剩余字节
  partialBuffer.insert(partialBuffer.end(), frame.begin() + 5, frame.end());
  const auto extracted = tryExtractFrame(partialBuffer);
  ASSERT_TRUE(extracted.has_value());
  EXPECT_EQ(extracted->seq, 100u);
  EXPECT_EQ(extracted->type, MessageType::KeyDown);
  EXPECT_TRUE(partialBuffer.empty());
}

TEST(IpcProtocolTest, MakeKeyDownResponseGeneratesValidJson) {
  babel::ipc::KeyDownResponsePayload payload;
  payload.consumed = true;
  payload.action = "UPDATE_PREEDIT";
  payload.markedText = "nihao";
  payload.commitText = "";

  const IpcMessage resp = IpcMessage::makeKeyDownResponse(123, payload);
  EXPECT_EQ(resp.seq, 123u);
  EXPECT_EQ(resp.type, MessageType::KeyDown);

  const auto frame = resp.serialize();
  std::vector<uint8_t> buffer = frame;
  const auto extracted = tryExtractFrame(buffer);
  ASSERT_TRUE(extracted.has_value());
  EXPECT_NE(extracted->rawPayloadJson.find("UPDATE_PREEDIT"), std::string::npos);
  EXPECT_NE(extracted->rawPayloadJson.find("nihao"), std::string::npos);
}

TEST(IpcProtocolTest, KeyDownResponsePayloadSerializesCandidatesAndPagination) {
  KeyDownResponsePayload payload;
  payload.consumed = true;
  payload.action = "UPDATE_PREEDIT";
  payload.markedText = "hao";
  payload.candidates = {"好", "号", "豪"};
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
  const QJsonArray cands = obj.value(QStringLiteral("candidates")).toArray();
  ASSERT_EQ(cands.size(), 3);
  EXPECT_EQ(cands.at(0).toString().toStdString(), "好");
  EXPECT_EQ(cands.at(1).toString().toStdString(), "号");
  EXPECT_EQ(cands.at(2).toString().toStdString(), "豪");
}

TEST(IpcProtocolTest, FastCorrectorQueryImePinyinSegmentsAndMergesCandidates) {
  // 即使高频英文词表包含 "hao" / "hen"，普通拼音查询也不应被英文短路
  const auto corrector = std::make_shared<FastCorrector>(
      makeImeTestDictionary(), EnglishWordList::fromWords({"hao", "hen", "wo", "zhege"}));

  const auto woRes = corrector->queryImePinyin("wo");
  EXPECT_EQ(woRes.formattedPreedit, "wo");
  ASSERT_FALSE(woRes.candidates.empty());
  EXPECT_EQ(woRes.candidates.front().surfaceForm, "我");

  const auto haoRes = corrector->queryImePinyin("hao");
  EXPECT_EQ(haoRes.formattedPreedit, "hao");
  ASSERT_GE(haoRes.candidates.size(), 12u);
  EXPECT_EQ(haoRes.candidates.front().surfaceForm, "好");

  const auto zhegeRes = corrector->queryImePinyin("zhege");
  EXPECT_EQ(zhegeRes.formattedPreedit, "zhe ge");
  ASSERT_FALSE(zhegeRes.candidates.empty());
  EXPECT_EQ(zhegeRes.candidates.front().surfaceForm, "这个");

  const auto longRes = corrector->queryImePinyin("wojintian");
  EXPECT_EQ(longRes.formattedPreedit, "wo jin tian");
  ASSERT_GE(longRes.syllables.size(), 3u);
  ASSERT_FALSE(longRes.candidates.empty());
  EXPECT_EQ(longRes.candidates.front().surfaceForm, "我今天");
  EXPECT_EQ(longRes.candidates.front().matchedLength, 9u);

  bool hasSingleWo = false;
  for (const auto &cand : longRes.candidates) {
    if (cand.surfaceForm == "我") {
      hasSingleWo = true;
      EXPECT_EQ(cand.matchedLength, 2u);
      break;
    }
  }
  EXPECT_TRUE(hasSingleWo);

  const auto apostropheRes = corrector->queryImePinyin("xi'an");
  EXPECT_EQ(apostropheRes.formattedPreedit, "xi an");
  ASSERT_EQ(apostropheRes.syllables.size(), 2u);
  EXPECT_EQ(apostropheRes.syllables[0], "xi");
  EXPECT_EQ(apostropheRes.syllables[1], "an");
  bool hasXiPrefix = false;
  for (const auto &cand : apostropheRes.candidates) {
    if (cand.surfaceForm == "西") {
      hasXiPrefix = true;
      EXPECT_EQ(cand.matchedLength, 3u);  // 消费 "xi'"（含分隔符）
      break;
    }
  }
  EXPECT_TRUE(hasXiPrefix);
}

TEST(IpcProtocolTest, UnixDomainSocketServerKeyDownStateMachineCoversSelectionAndPaging) {
  auto corrector = std::make_shared<FastCorrector>(
      makeImeTestDictionary(), EnglishWordList::fromWords({"today", "hello"}));
  UnixDomainSocketServer server(corrector);

  // 非组合态下空格/数字/回车/Esc/退格全部透传
  EXPECT_FALSE(server.handleKeyDown(49, " ").consumed);
  EXPECT_FALSE(server.handleKeyDown(18, "1").consumed);
  EXPECT_FALSE(server.handleKeyDown(36, "\r").consumed);
  EXPECT_FALSE(server.handleKeyDown(53, "").consumed);
  EXPECT_FALSE(server.handleKeyDown(51, "").consumed);

  // 输入 "hao" 进入组合态并触发多页候选 + 上层实时预览
  server.handleKeyDown(4, "h");
  server.handleKeyDown(0, "a");
  const auto r3 = server.handleKeyDown(31, "o");
  EXPECT_TRUE(r3.consumed);
  EXPECT_EQ(r3.action, "UPDATE_PREEDIT");
  EXPECT_EQ(r3.markedText, "hao");
  EXPECT_EQ(r3.previewText, "好");
  EXPECT_EQ(r3.pageIndex, 0);
  EXPECT_GE(r3.totalPages, 2);
  ASSERT_EQ(r3.candidates.size(), 9u);
  EXPECT_EQ(r3.candidates[0], "好");

  // 翻页 '=' 到下一页，再 '-' 返回首页
  const auto nextPage = server.handleKeyDown(24, "=");
  EXPECT_TRUE(nextPage.consumed);
  EXPECT_EQ(nextPage.pageIndex, 1);
  EXPECT_FALSE(nextPage.candidates.empty());

  const auto prevPage = server.handleKeyDown(27, "-");
  EXPECT_TRUE(prevPage.consumed);
  EXPECT_EQ(prevPage.pageIndex, 0);
  EXPECT_EQ(prevPage.candidates[0], "好");

  // 方案 A：数字键 '2' 原地替换末尾词并保持整句组合态，支持 Backspace 撤销回退
  const auto selectSecond = server.handleKeyDown(19, "2");
  EXPECT_TRUE(selectSecond.consumed);
  EXPECT_EQ(selectSecond.action, "UPDATE_PREEDIT");
  EXPECT_EQ(selectSecond.markedText, "号 ");
  EXPECT_EQ(selectSecond.previewText, "号");

  const auto rollback = server.handleKeyDown(51, "");
  EXPECT_TRUE(rollback.consumed);
  EXPECT_EQ(rollback.markedText, "hao");

  // 重新选 '2' 后按回车一次性提交整句结果
  server.handleKeyDown(19, "2");
  const auto commitSecond = server.handleKeyDown(36, "\r");
  EXPECT_TRUE(commitSecond.consumed);
  EXPECT_EQ(commitSecond.action, "COMMIT_TEXT");
  EXPECT_EQ(commitSecond.commitText, "号");

  // 整句混输："wo today zhege"（空格保留进 Marked Text 且不单字上屏）
  for (const char ch : std::string("wo")) {
    server.handleKeyDown(0, std::string(1, ch));
  }
  const auto afterSpace1 = server.handleKeyDown(49, " ");
  EXPECT_TRUE(afterSpace1.consumed);
  EXPECT_EQ(afterSpace1.action, "UPDATE_PREEDIT");
  EXPECT_EQ(afterSpace1.markedText, "wo ");
  EXPECT_EQ(afterSpace1.previewText, "我");
  EXPECT_TRUE(afterSpace1.candidates.empty());

  for (const char ch : std::string("today zhege")) {
    server.handleKeyDown(0, std::string(1, ch));
  }
  const auto mixedPreedit = server.pollPreview();
  EXPECT_EQ(mixedPreedit.action, "UPDATE_PREEDIT");
  EXPECT_EQ(mixedPreedit.markedText, "wo today zhege");
  EXPECT_EQ(mixedPreedit.previewText, "我today这个");

  const auto mixedCommit = server.handleKeyDown(36, "\r");
  EXPECT_TRUE(mixedCommit.consumed);
  EXPECT_EQ(mixedCommit.action, "COMMIT_TEXT");
  EXPECT_EQ(mixedCommit.commitText, "我today这个");
}

TEST(IpcProtocolTest, UnixDomainSocketServerStepwiseSelectionAndBackspaceRollback) {
  auto corrector = std::make_shared<FastCorrector>(makeImeTestDictionary());
  UnixDomainSocketServer server(corrector);

  KeyDownResponsePayload latest;
  for (const char ch : std::string("wojintian")) {
    latest = server.handleKeyDown(0, std::string(1, ch));
  }
  EXPECT_TRUE(latest.consumed);
  EXPECT_EQ(latest.action, "UPDATE_PREEDIT");
  EXPECT_EQ(latest.markedText, "wojintian");
  EXPECT_EQ(latest.previewText, "我今天");
  ASSERT_FALSE(latest.candidates.empty());
  EXPECT_EQ(latest.candidates[0], "我今天");

  // 查找前缀单字 "我" 的 1-based 序号
  int woDigit = -1;
  for (std::size_t i = 0; i < latest.candidates.size(); ++i) {
    if (latest.candidates[i] == "我") {
      woDigit = static_cast<int>(i) + 1;
      break;
    }
  }
  ASSERT_GE(woDigit, 1);
  ASSERT_LE(woDigit, 9);

  // 选择单字 "我" 进入步进组合态（Marked Text 更新为 "我 jintian"，下层刷新剩余拼音候选）
  const auto stepResp = server.handleKeyDown(18 + woDigit - 1, std::to_string(woDigit));
  EXPECT_TRUE(stepResp.consumed);
  EXPECT_EQ(stepResp.action, "UPDATE_PREEDIT");
  EXPECT_EQ(stepResp.markedText, "我 jintian");
  EXPECT_EQ(stepResp.previewText, "我今天");
  ASSERT_FALSE(stepResp.candidates.empty());
  EXPECT_EQ(stepResp.candidates[0], "今天");

  // 按 Backspace 回退已选中的 "我"，恢复原始拼音 "wojintian"
  const auto rollbackResp = server.handleKeyDown(51, "");
  EXPECT_TRUE(rollbackResp.consumed);
  EXPECT_EQ(rollbackResp.action, "UPDATE_PREEDIT");
  EXPECT_EQ(rollbackResp.markedText, "wojintian");

  // 重新选单字 "我" 后直接按 Enter 提交整句预览 "我今天"
  const auto stepAgain = server.handleKeyDown(18 + woDigit - 1, std::to_string(woDigit));
  ASSERT_EQ(stepAgain.markedText, "我 jintian");
  const auto finalCommit = server.handleKeyDown(36, "\r");
  EXPECT_TRUE(finalCommit.consumed);
  EXPECT_EQ(finalCommit.action, "COMMIT_TEXT");
  EXPECT_EQ(finalCommit.commitText, "我今天");
}

TEST(IpcProtocolTest, UnixDomainSocketServerEnterEscapeResetAndModifierPassthrough) {
  auto corrector = std::make_shared<FastCorrector>(makeImeTestDictionary());
  UnixDomainSocketServer server(corrector);

  // 1. 输入字母后按 Enter 原文上屏
  for (const char ch : std::string("hello")) {
    server.handleKeyDown(0, std::string(1, ch));
  }
  const auto enterResp = server.handleKeyDown(36, "\r");
  EXPECT_TRUE(enterResp.consumed);
  EXPECT_EQ(enterResp.action, "COMMIT_TEXT");
  EXPECT_EQ(enterResp.commitText, "hello");

  // 2. Escape 清空取消，之后空格透传
  server.handleKeyDown(13, "w");
  server.handleKeyDown(31, "o");
  const auto escResp = server.handleKeyDown(53, "");
  EXPECT_TRUE(escResp.consumed);
  EXPECT_EQ(escResp.action, "UPDATE_PREEDIT");
  EXPECT_TRUE(escResp.markedText.empty());
  EXPECT_TRUE(escResp.candidates.empty());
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

  // 非组合态下收到携带 "\x08" (<BS>) 控制字符的 Backspace，应透传且不进入组合态
  const auto idleBs = server.handleKeyDown(51, "\x08");
  EXPECT_FALSE(idleBs.consumed);
  EXPECT_EQ(idleBs.action, "NONE");

  // 组合态下收到携带 "\x08" 的 Backspace，应正常回退清空而不是拼入 "\x08"
  const auto letterO = server.handleKeyDown(31, "o");
  EXPECT_TRUE(letterO.consumed);
  EXPECT_EQ(letterO.markedText, "o");

  const auto composingBs = server.handleKeyDown(51, "\x08");
  EXPECT_TRUE(composingBs.consumed);
  EXPECT_EQ(composingBs.action, "UPDATE_PREEDIT");
  EXPECT_TRUE(composingBs.markedText.empty());

  // 删空后再按带 "\x08" 的 Backspace 应恢复透传
  EXPECT_FALSE(server.handleKeyDown(51, "\x08").consumed);
}

TEST(IpcProtocolTest, PollPreviewExportsLiveStateAndResetsWhenIdle) {
  auto corrector = std::make_shared<FastCorrector>(makeImeTestDictionary());
  UnixDomainSocketServer server(corrector);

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
  EXPECT_EQ(active.previewText, "好");
  EXPECT_EQ(active.previewState, "Idle");
  ASSERT_EQ(active.candidates.size(), 9u);

  const auto msg = IpcMessage::makeKeyDownResponse(7, active, MessageType::PollPreview);
  const auto frame = msg.serialize();
  std::vector<uint8_t> buf = frame;
  const auto decoded = tryExtractFrame(buf);
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded->type, MessageType::PollPreview);
  const auto payloadObj = QJsonDocument::fromJson(QByteArray::fromStdString(decoded->rawPayloadJson)).object();
  EXPECT_EQ(payloadObj.value(QStringLiteral("previewText")).toString().toStdString(), "好");
}

TEST(IpcProtocolTest, WorkbenchAndFloatingWindowShareSame007SelectionPipeline) {
  babel::session::SessionController controller;
  controller.setFastCorrector(
      std::make_unique<FastCorrector>(makeImeTestDictionary(), EnglishWordList::fromWords({"hen"})));
  controller.onHotkeyToggled();

  QString replacedText;
  int replacedCursor = -1;
  QObject::connect(&controller, &babel::session::SessionController::candidateReplacementReady,
                   [&replacedText, &replacedCursor](const QString &t, int pos) {
                     replacedText = t;
                     replacedCursor = pos;
                   });

  controller.submitKeystrokes(QStringLiteral("hen"), 3);
  const auto cands = controller.currentCandidates();
  ASSERT_GE(cands.size(), 2);
  EXPECT_EQ(cands[0].toMap().value(QStringLiteral("text")).toString().toStdString(), "hen");

  int chineseHenNum = -1;
  for (const auto &v : cands) {
    const auto m = v.toMap();
    if (m.value(QStringLiteral("text")).toString() == QStringLiteral("很")) {
      chineseHenNum = m.value(QStringLiteral("number")).toInt();
      break;
    }
  }
  ASSERT_GE(chineseHenNum, 2);

  controller.selectCandidate(chineseHenNum);
  EXPECT_EQ(replacedText.toStdString(), "很 ");
  EXPECT_EQ(replacedCursor, 2);

  controller.submitKeystrokes(QStringLiteral("很 hao"), 5);
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "很好");
}

TEST(IpcProtocolTest, All26LettersProduceCandidatesFastUnderRealScale) {
  const auto dictDir = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
                       "babel" / "content" / "dictionaries";
  std::error_code ec;
  if (!std::filesystem::exists(dictDir, ec) || ec) {
    GTEST_SKIP() << "本地未找到随包词库目录（" << dictDir.string() << "），跳过全字母真实词库耗时验证。";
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
    EXPECT_FALSE(resp.candidates.empty()) << "letter=" << ch;
    // 必须远低于 10ms（真实情况下 < 2ms），确保永不触发客户端 Socket 超时断开
    EXPECT_LT(elapsedUs, 10000) << "letter=" << ch << " elapsedUs=" << elapsedUs;
  }
}

