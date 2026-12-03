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

  // 输入 "`hao" 进入组合态并触发多页精确拼音候选 + 上层实时预览
  server.handleKeyDown(50, "`");
  server.handleKeyDown(4, "h");
  server.handleKeyDown(0, "a");
  const auto r3 = server.handleKeyDown(31, "o");
  EXPECT_TRUE(r3.consumed);
  EXPECT_EQ(r3.action, "UPDATE_PREEDIT");
  EXPECT_EQ(r3.markedText, "`hao");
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

  // 011 非破坏性选词：数字键 '2' 锁定预览与手动纠偏，保持 markedText 原文 "`hao" 不变
  const auto selectSecond = server.handleKeyDown(19, "2");
  EXPECT_TRUE(selectSecond.consumed);
  EXPECT_EQ(selectSecond.action, "UPDATE_PREEDIT");
  EXPECT_EQ(selectSecond.markedText, "`hao");
  EXPECT_EQ(selectSecond.previewText, "号");

  // 编辑已纠偏词（退格删去 'o'）自动清除纠偏，并刷新剩余精确拼音候选
  const auto afterBs = server.handleKeyDown(51, "");
  EXPECT_TRUE(afterBs.consumed);
  EXPECT_EQ(afterBs.markedText, "`ha");
  EXPECT_NE(afterBs.previewText, "号");

  // 重新输入 'o' 并选 '2' 后按回车一次性提交纠偏结果
  server.handleKeyDown(31, "o");
  server.handleKeyDown(19, "2");
  const auto commitSecond = server.handleKeyDown(36, "\r");
  EXPECT_TRUE(commitSecond.consumed);
  EXPECT_EQ(commitSecond.action, "COMMIT_TEXT");
  EXPECT_EQ(commitSecond.commitText, "号");

  // 整句混输："`wo today `zhege"（未加反引号的 "today" 保留英文，带反引号的才转汉语）
  for (const char ch : std::string("`wo")) {
    server.handleKeyDown(0, std::string(1, ch));
  }
  const auto afterSpace1 = server.handleKeyDown(49, " ");
  EXPECT_TRUE(afterSpace1.consumed);
  EXPECT_EQ(afterSpace1.action, "UPDATE_PREEDIT");
  EXPECT_EQ(afterSpace1.markedText, "`wo ");
  EXPECT_EQ(afterSpace1.previewText, "我");
  EXPECT_TRUE(afterSpace1.candidates.empty());

  for (const char ch : std::string("today `zhege")) {
    server.handleKeyDown(0, std::string(1, ch));
  }
  const auto mixedPreedit = server.pollPreview();
  EXPECT_EQ(mixedPreedit.action, "UPDATE_PREEDIT");
  EXPECT_EQ(mixedPreedit.markedText, "`wo today `zhege");
  EXPECT_EQ(mixedPreedit.previewText, "我today这个");

  const auto mixedCommit = server.handleKeyDown(36, "\r");
  EXPECT_TRUE(mixedCommit.consumed);
  EXPECT_EQ(mixedCommit.action, "COMMIT_TEXT");
  EXPECT_EQ(mixedCommit.commitText, "我today这个");
}

TEST(IpcProtocolTest, UnixDomainSocketServerTwoStageEscapeAndNumericEntryWork) {
  auto corrector = std::make_shared<FastCorrector>(
      makeImeTestDictionary(), EnglishWordList::fromWords({"today", "todays"}));
  UnixDomainSocketServer server(corrector);

  // 1. 输入 "`wojintian" 触发多音节精确合成预览
  KeyDownResponsePayload latest;
  for (const char ch : std::string("`wojintian")) {
    latest = server.handleKeyDown(0, std::string(1, ch));
  }
  EXPECT_TRUE(latest.consumed);
  EXPECT_EQ(latest.markedText, "`wojintian");
  EXPECT_EQ(latest.previewText, "我今天");
  ASSERT_FALSE(latest.candidates.empty());
  EXPECT_EQ(latest.candidates[0], "我今天");

  // 2. 两段式 Esc：第一次仅收起候选栏（保留 markedText 并可继续录入数字/-），第二次清空组合态
  const auto esc1 = server.handleKeyDown(53, "");
  EXPECT_TRUE(esc1.consumed);
  EXPECT_EQ(esc1.action, "UPDATE_PREEDIT");
  EXPECT_EQ(esc1.markedText, "`wojintian");
  EXPECT_TRUE(esc1.candidates.empty());

  const auto digitAfterEsc = server.handleKeyDown(18, "1");
  EXPECT_TRUE(digitAfterEsc.consumed);
  EXPECT_EQ(digitAfterEsc.markedText, "`wojintian1");

  // 按一次 Esc 清空（因为末尾数字 '1' 候选已为空）
  const auto esc2 = server.handleKeyDown(53, "");
  EXPECT_TRUE(esc2.consumed);
  EXPECT_TRUE(esc2.markedText.empty());
  EXPECT_FALSE(server.handleKeyDown(49, " ").consumed);
}

TEST(IpcProtocolTest, UnixDomainSocketServerEnterEscapeResetAndModifierPassthrough) {
  auto corrector = std::make_shared<FastCorrector>(makeImeTestDictionary());
  UnixDomainSocketServer server(corrector);

  // 1. 输入普通英文 "hello" 后按 Enter 原文上屏
  for (const char ch : std::string("hello")) {
    server.handleKeyDown(0, std::string(1, ch));
  }
  const auto enterResp = server.handleKeyDown(36, "\r");
  EXPECT_TRUE(enterResp.consumed);
  EXPECT_EQ(enterResp.action, "COMMIT_TEXT");
  EXPECT_EQ(enterResp.commitText, "hello");

  // 2. "`wo" 激活候选后两段式 Escape 清空取消，之后空格透传
  server.handleKeyDown(50, "`");
  server.handleKeyDown(13, "w");
  server.handleKeyDown(31, "o");
  const auto esc1Resp = server.handleKeyDown(53, "");
  EXPECT_TRUE(esc1Resp.consumed);
  EXPECT_EQ(esc1Resp.markedText, "`wo");
  EXPECT_TRUE(esc1Resp.candidates.empty());
  const auto esc2Resp = server.handleKeyDown(53, "");
  EXPECT_TRUE(esc2Resp.consumed);
  EXPECT_EQ(esc2Resp.action, "UPDATE_PREEDIT");
  EXPECT_TRUE(esc2Resp.markedText.empty());
  EXPECT_TRUE(esc2Resp.candidates.empty());
  EXPECT_FALSE(server.handleKeyDown(49, " ").consumed);

  // 3. 按下 Command 组合键自动清理并透传
  server.handleKeyDown(50, "`");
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

  server.handleKeyDown(50, "`");
  server.handleKeyDown(4, "h");
  server.handleKeyDown(0, "a");
  server.handleKeyDown(31, "o");

  const auto active = server.pollPreview();
  EXPECT_TRUE(active.consumed);
  EXPECT_EQ(active.action, "UPDATE_PREEDIT");
  EXPECT_EQ(active.markedText, "`hao");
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

TEST(IpcProtocolTest, WorkbenchAndFloatingWindowShareSame011NonDestructivePipeline) {
  babel::session::SessionController controller;
  controller.setFastCorrector(
      std::make_unique<FastCorrector>(makeImeTestDictionary(), EnglishWordList::fromWords({"today", "todays"})));
  controller.onHotkeyToggled();

  controller.submitKeystrokes(QStringLiteral("`hao"), 4);
  const auto cands = controller.currentCandidates();
  ASSERT_GE(cands.size(), 2);
  EXPECT_EQ(cands[0].toMap().value(QStringLiteral("text")).toString().toStdString(), "好");
  EXPECT_EQ(cands[1].toMap().value(QStringLiteral("text")).toString().toStdString(), "号");

  // 选第 2 项 "号" 后原文 "`hao" 保持不变，调试预览与快流锁定 "号"
  controller.selectCandidate(2);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "号");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "号");

  // 续打 " today" 保持前置手动纠偏并隔离英文 "today"
  controller.submitKeystrokes(QStringLiteral("`hao today"), 10);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "号 today");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "号today");
}

TEST(IpcProtocolTest, All26LettersProduceCandidatesFastUnderRealScale) {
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
    server.handleKeyDown(50, "`");
    const auto start = std::chrono::steady_clock::now();
    const auto resp = server.handleKeyDown(0, std::string(1, ch));
    const auto elapsedUs =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();

    EXPECT_TRUE(resp.consumed) << "letter=" << ch;
    EXPECT_EQ(resp.action, "UPDATE_PREEDIT") << "letter=" << ch;
    EXPECT_EQ(resp.markedText, std::string("`") + ch) << "letter=" << ch;
    // 在真实 rime-ice 词库下，除 i/u/v 等无常见首字母简拼外均可在 <10ms 返回，绝不超时
    EXPECT_LT(elapsedUs, 10000) << "letter=" << ch << " elapsedUs=" << elapsedUs;
  }
}

