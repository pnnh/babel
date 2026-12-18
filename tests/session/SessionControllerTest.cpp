#include <gtest/gtest.h>

#include <QCoreApplication>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "babel/src/fastpath/FastCorrector.h"
#include "babel/src/fastpath/NeuralContextCache.h"
#include "babel/src/fastpath/NeuralContextPredictor.h"
#include "babel/src/fastpath/StatisticalContextReranker.h"
#include "babel/src/fastpath/UserLexiconStore.h"
#include "babel/src/inject/ClipboardWriter.h"
#include "babel/src/session/ImeKeyEvent.h"
#include "babel/src/session/SessionController.h"
#include "babel/src/slowpath/DebounceScheduler.h"
#include "babel/src/slowpath/LlmEngine.h"
#include "babel/src/slowpath/ModelPaths.h"

using babel::inject::ClipboardWriter;
using babel::session::SessionController;

namespace {

/// 确保测试进程存在一个 QCoreApplication 实例（Qt 事件循环所需），供
/// switchModel() 内部 QMetaObject::invokeMethod(..., Qt::QueuedConnection) 的
/// 跨线程回调得以被 pumpEventsUntil() 实际投递、执行。本文件内全部用例共享同一
/// 实例（进程生命周期内只构造一次）。
void ensureCoreApplication() {
  if (!QCoreApplication::instance()) {
    static int argc = 1;
    static char argv0[] = "SessionControllerTest";
    static char *argv[] = {argv0, nullptr};
    static QCoreApplication app(argc, argv);
  }
}

/// 反复驱动 Qt 事件循环直至 predicate 为真或超时，供测试同步等待
/// switchModel() 后台线程经 QueuedConnection 回传主线程的结果。
template <typename Predicate>
bool pumpEventsUntil(Predicate predicate, std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline) {
    if (predicate()) {
      return true;
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return predicate();
}

/// 构造内容为合法 GGUF 文件头魔数的最小占位文件（非真实可用模型，仅用于驱动
/// ModelCatalog/LlmEngine 加载路径的结构性测试，不要求真实推理）。
std::filesystem::path writeFakeFile(const std::filesystem::path &path, const std::string &content) {
  std::ofstream ofs(path, std::ios::binary);
  ofs << content;
  return path;
}

}  // namespace

namespace {

/// 记录调用顺序的剪贴板写入测试替身（不依赖真实 QClipboard/QGuiApplication）。
class RecordingClipboardWriter : public ClipboardWriter {
 public:
  explicit RecordingClipboardWriter(std::vector<std::string> *log) : m_log(log) {}
  void write(const QString &text) override { m_log->push_back("clipboard:" + text.toStdString()); }

 private:
  std::vector<std::string> *m_log;
};

}  // namespace

// T026 [US3]：switchModel()/openSettings()/closeSettings() 行为与
// modelSwitching/currentModelName/availableModels/recommendedProfiles/
// fallbackNoticeText/settingsVisible 属性、modelSwitchCompleted/
// modelFallbackTriggered 信号（contracts/qml-cpp-session-interface.md）。

TEST(SessionControllerTest, OpenCloseSettingsToggleVisibilityWithoutSideEffects) {
  ensureCoreApplication();
  SessionController controller;
  EXPECT_FALSE(controller.settingsVisible());
  controller.openSettings();
  EXPECT_TRUE(controller.settingsVisible());
  controller.closeSettings();
  EXPECT_FALSE(controller.settingsVisible());
}

TEST(SessionControllerTest, RecommendedProfilesExposesFixedTwoTiers) {
  ensureCoreApplication();
  SessionController controller;
  const auto profiles = controller.recommendedProfiles();
  EXPECT_EQ(profiles.size(), 2);
}

TEST(SessionControllerTest, SwitchModelToValidModelUpdatesStateAndEmitsCompletion) {
  ensureCoreApplication();
  const auto tempDir = std::filesystem::temp_directory_path() / "babel_switchmodel_test_valid";
  std::filesystem::remove_all(tempDir);
  std::filesystem::create_directories(tempDir);
  // 合法 GGUF 文件头魔数但非真实可加载权重数据：babel::slowpath::LlmEngine 对
  // "文件存在且非空但并非真正可用的模型文件" 的处理属于真实 llama.cpp 加载失败
  // 范畴（modelAvailable()==false），用于驱动"切换目标不可用 -> 级联回退"路径
  // （与下一用例区分：本用例改为验证"初始模型缺失 + 切换目标也不可用"时仍能
  // 正确收尾且不崩溃、不挂起）。
  const auto fakeModelPath = writeFakeFile(tempDir / "fake-target.gguf", std::string("GGUF") + std::string(64, '\0'));

  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());
  const auto missingInitialPath = tempDir / "missing-initial.gguf";
  controller.setLlmEngine(std::make_unique<babel::slowpath::LlmEngine>(missingInitialPath));
  ASSERT_FALSE(controller.modelAvailable());

  bool completedSignalFired = false;
  QObject::connect(&controller, &SessionController::modelSwitchCompleted, &controller,
                    [&completedSignalFired](bool, const QString &) { completedSignalFired = true; });

  controller.switchModel(QString::fromStdString(fakeModelPath.string()));
  EXPECT_TRUE(controller.modelSwitching());
  ASSERT_TRUE(pumpEventsUntil([&controller]() { return !controller.modelSwitching(); }));
  EXPECT_TRUE(completedSignalFired);
  // 占位 GGUF 文件头正确但无真实可加载权重数据，llama.cpp 加载 MUST 失败
  // （modelAvailable()==false），因初始模型本就缺失、无其余可回退历史，
  // 最终 modelAvailable 应保持 false 但不崩溃、不挂起（FR-013 终止条件）。
  EXPECT_FALSE(controller.modelAvailable());

  std::filesystem::remove_all(tempDir);
}

TEST(SessionControllerTest, SwitchModelFailureFallsBackToPreviouslyWorkingModel) {
  ensureCoreApplication();
  // 本用例验证"初始模型本身可用 -> 记为 fallbackHistory -> 切换至不可用目标 ->
  // 自动回退至此前可用模型"链路（FR-013，research.md §8）。依赖本机已放置的
  // 真实模型文件；若不可用则跳过（不影响 CI，与既有 LlmEngineGenerateTest 跳过
  // 策略一致）。显式使用 applicationName="Babel" 以解析到生产环境实际放置真实
  // 模型文件的约定目录（而非本文件其余用例使用的隔离测试目录名）。
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));
  const auto workingModelPath = babel::slowpath::ModelPaths::conventionalModelFilePath();
  {
    babel::slowpath::LlmEngine probe(workingModelPath);
    if (!probe.modelAvailable()) {
      GTEST_SKIP() << "本地未放置真实模型文件，跳过回退链路验证。";
    }
  }

  const auto tempDir = std::filesystem::temp_directory_path() / "babel_switchmodel_test_fallback";
  std::filesystem::remove_all(tempDir);
  std::filesystem::create_directories(tempDir);
  const auto unloadablePath = writeFakeFile(tempDir / "unloadable.gguf", std::string("GGUF") + std::string(32, '\0'));

  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());
  controller.setLlmEngine(std::make_unique<babel::slowpath::LlmEngine>(workingModelPath));
  ASSERT_TRUE(controller.modelAvailable());

  QString fallbackNotice;
  QObject::connect(&controller, &SessionController::modelFallbackTriggered, &controller,
                    [&fallbackNotice](const QString &notice) { fallbackNotice = notice; });

  controller.switchModel(QString::fromStdString(unloadablePath.string()));
  ASSERT_TRUE(pumpEventsUntil([&controller]() { return !controller.modelSwitching(); }, std::chrono::seconds(30)));

  // 切换目标不可用，应自动回退至此前已知可用的模型，modelAvailable 恢复 true。
  EXPECT_TRUE(controller.modelAvailable());
  EXPECT_FALSE(fallbackNotice.isEmpty());

  std::filesystem::remove_all(tempDir);
}

TEST(SessionControllerTest, SecondSwitchModelCallWhileSwitchingIsIgnored) {
  ensureCoreApplication();
  const auto tempDir = std::filesystem::temp_directory_path() / "babel_switchmodel_test_concurrent";
  std::filesystem::remove_all(tempDir);
  std::filesystem::create_directories(tempDir);
  const auto targetA = writeFakeFile(tempDir / "target-a.gguf", std::string("GGUF") + std::string(32, '\0'));
  const auto targetB = writeFakeFile(tempDir / "target-b.gguf", std::string("GGUF") + std::string(32, '\0'));

  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());
  controller.setLlmEngine(
      std::make_unique<babel::slowpath::LlmEngine>(tempDir / "missing-initial-concurrent.gguf"));

  controller.switchModel(QString::fromStdString(targetA.string()));
  ASSERT_TRUE(controller.modelSwitching());
  // 契约（qml-cpp-session-interface.md §五）：同一时刻只会有一次切换在进行，
  // 切换中再次调用 MUST 被忽略或排队，不崩溃、不产生第二次并发切换。
  EXPECT_NO_THROW(controller.switchModel(QString::fromStdString(targetB.string())));

  ASSERT_TRUE(pumpEventsUntil([&controller]() { return !controller.modelSwitching(); }));

  std::filesystem::remove_all(tempDir);
}

// T015 [US1]：switchModel() 成功后根据新模型所属档位同步调整防抖窗口时长
// （contracts/debounce-tier-window-internal-contract.md 四/五 2/3）。依赖本机
// 已放置的文件名含 "7b"（新中配）/"14b"（新高配）关键字的真实可加载模型文件
// （research.md §6/quickstart.md 前置条件要求用户预先下载 Qwen2.5-7B-Instruct/
// Qwen2.5-14B-Instruct）；本机未放置时 GTEST_SKIP()，与既有
// SwitchModelFailureFallsBackToPreviouslyWorkingModel 用例的跳过策略一致，不
// 影响 CI。
TEST(SessionControllerTest, SwitchModelToMediumOrHighTierModelLengthensDebounceWindow) {
  ensureCoreApplication();
  QCoreApplication::setApplicationName(QStringLiteral("Babel"));
  const auto modelDir = babel::slowpath::ModelPaths::conventionalModelDirectory();

  std::filesystem::path mediumTierModelPath;
  std::filesystem::path highTierModelPath;
  std::error_code ec;
  if (std::filesystem::exists(modelDir, ec) && !ec && std::filesystem::is_directory(modelDir, ec) && !ec) {
    for (const auto &entry : std::filesystem::directory_iterator(modelDir, ec)) {
      if (ec) {
        break;
      }
      if (!entry.is_regular_file()) {
        continue;
      }
      std::string lower = entry.path().filename().string();
      std::transform(lower.begin(), lower.end(), lower.begin(),
                      [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
      if (lower.find("7b") != std::string::npos && mediumTierModelPath.empty()) {
        mediumTierModelPath = entry.path();
      }
      if (lower.find("14b") != std::string::npos && highTierModelPath.empty()) {
        highTierModelPath = entry.path();
      }
    }
  }
  if (mediumTierModelPath.empty() || highTierModelPath.empty()) {
    GTEST_SKIP() << "本地未放置文件名含 7b（新中配 Qwen2.5-7B-Instruct）/14b（新高配 "
                    "Qwen2.5-14B-Instruct）关键字的真实可加载模型文件（research.md §6/"
                    "quickstart.md 前置条件），跳过档位切换防抖窗口动态调整验证。";
  }
  {
    // 确认两者确实可被 llama.cpp 真实加载（而非仅文件名匹配但内容损坏/占位），
    // 否则 switchModel() 会触发级联回退，掩盖本用例要验证的窗口值变化。
    babel::slowpath::LlmEngine mediumProbe(mediumTierModelPath);
    babel::slowpath::LlmEngine highProbe(highTierModelPath);
    if (!mediumProbe.modelAvailable() || !highProbe.modelAvailable()) {
      GTEST_SKIP() << "本地 7b/14b 命名模型文件存在但未能真实加载，跳过验证。";
    }
  }

  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());
  controller.setLlmEngine(
      std::make_shared<babel::slowpath::LlmEngine>(babel::slowpath::ModelPaths::conventionalModelFilePath()));

  int triggerCount = 0;
  auto scheduler = std::make_unique<babel::slowpath::DebounceScheduler>(
      std::chrono::milliseconds(200), [&triggerCount](const QString &) { ++triggerCount; });
  babel::slowpath::DebounceScheduler *schedulerPtr = scheduler.get();
  controller.setDebounceScheduler(std::move(scheduler));

  // 切换至中配（文件名含 "7b"）：窗口 MUST 变为 500ms（FR-012）。
  controller.switchModel(QString::fromStdString(mediumTierModelPath.string()));
  ASSERT_TRUE(
      pumpEventsUntil([&controller]() { return !controller.modelSwitching(); }, std::chrono::seconds(60)));
  ASSERT_TRUE(controller.modelAvailable());

  const auto t0 = std::chrono::steady_clock::now();
  schedulerPtr->onInputChanged(QStringLiteral("a"), t0);
  // 旧 200ms 窗口下本应已触发；新 500ms 窗口下尚未到期，不应触发。
  schedulerPtr->tick(t0 + std::chrono::milliseconds(250));
  EXPECT_EQ(triggerCount, 0);
  schedulerPtr->tick(t0 + std::chrono::milliseconds(550));
  EXPECT_EQ(triggerCount, 1);
  schedulerPtr->markGenerationComplete();

  // 切换至高配（文件名含 "14b"）：窗口 MUST 变为 800ms（FR-002/FR-012）。
  triggerCount = 0;
  controller.switchModel(QString::fromStdString(highTierModelPath.string()));
  ASSERT_TRUE(
      pumpEventsUntil([&controller]() { return !controller.modelSwitching(); }, std::chrono::seconds(60)));
  ASSERT_TRUE(controller.modelAvailable());

  const auto t1 = std::chrono::steady_clock::now();
  schedulerPtr->onInputChanged(QStringLiteral("a"), t1);
  // 旧 500ms 窗口下本应已触发；新 800ms 窗口下尚未到期，不应触发。
  schedulerPtr->tick(t1 + std::chrono::milliseconds(600));
  EXPECT_EQ(triggerCount, 0);
  schedulerPtr->tick(t1 + std::chrono::milliseconds(850));
  EXPECT_EQ(triggerCount, 1);
}

// T026：ctest --tests-regex "SessionControllerTest|LlmEngineGenerateTest|LlmEngineUnavailableTest"
// 见本文件顶部注释与 tasks.md T026 执行记录。

// ---------------------------------------------------------------------------
// 005-learning-tip-generation（Phase 3 User Story 1）：learningTipEnabled 属性
// 读写/NOTIFY、resetSessionData()/onHotkeyToggled() 对学习提示字段的清空与信号
// 触发——不依赖 onSlowPathTriggered() 私有接线的确定性子集（tasks.md T012
// Notes：方案 C 已与用户确认的测试边界）。
// ---------------------------------------------------------------------------

TEST(SessionControllerTest, LearningTipEnabledDefaultsToTrue) {
  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());
  EXPECT_TRUE(controller.learningTipEnabled());
}

TEST(SessionControllerTest, LearningTipEnabledWriteUpdatesValueAndEmitsNotifyOnlyOnActualChange) {
  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());

  int notifyCount = 0;
  QObject::connect(&controller, &SessionController::learningTipEnabledChanged, [&notifyCount]() { ++notifyCount; });

  controller.setLearningTipEnabled(false);
  EXPECT_FALSE(controller.learningTipEnabled());
  EXPECT_EQ(notifyCount, 1);

  // 取值未变化时不应重复 emit。
  controller.setLearningTipEnabled(false);
  EXPECT_EQ(notifyCount, 1);

  controller.setLearningTipEnabled(true);
  EXPECT_TRUE(controller.learningTipEnabled());
  EXPECT_EQ(notifyCount, 2);
}

TEST(SessionControllerTest, ResetSessionDataClearsLearningTipFieldsAndEmitsNotifySignalsOnWorkbenchConfirm) {
  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());

  int textNotifyCount = 0;
  int visibleNotifyCount = 0;
  QObject::connect(&controller, &SessionController::learningTipTextChanged, [&textNotifyCount]() { ++textNotifyCount; });
  QObject::connect(&controller, &SessionController::learningTipVisibleChanged,
                    [&visibleNotifyCount]() { ++visibleNotifyCount; });

  controller.submitKeystrokes(QStringLiteral("today"), 5);
  controller.confirmWorkbench();

  EXPECT_GE(textNotifyCount, 1);
  EXPECT_GE(visibleNotifyCount, 1);
  EXPECT_TRUE(controller.learningTipText().isEmpty());
  EXPECT_FALSE(controller.learningTipVisible());
}

// ---------------------------------------------------------------------------
// 005-learning-tip-generation（Phase 4 User Story 2）：模型不可用时学习提示
// 恒不可见；learningTipVisible()/learningTipText() 一致性不变量。
// ---------------------------------------------------------------------------

TEST(SessionControllerTest, LearningTipStaysInvisibleAndEmptyWhenModelUnavailable) {
  const std::filesystem::path missingPath =
      std::filesystem::temp_directory_path() / "babel_test_learningtip_modelunavailable.gguf";
  std::filesystem::remove(missingPath);

  SessionController controller;
  controller.setLlmEngine(std::make_shared<babel::slowpath::LlmEngine>(missingPath));
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());

  ASSERT_FALSE(controller.modelAvailable());
  controller.submitKeystrokes(QStringLiteral("today"), 5);
  EXPECT_FALSE(controller.learningTipVisible());
  EXPECT_TRUE(controller.learningTipText().isEmpty());
}

TEST(SessionControllerTest, LearningTipVisibleAndTextConsistencyInvariantHoldsAfterConstruction) {
  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());

  // 023：未就绪/模型不可用状态下工作台确认（默认/Alt）与 IMKit Enter/Alt+Enter 均安全回退快流
  controller.setLearningTipEnabled(true);
  EXPECT_TRUE(controller.learningTipEnabled());

  // 023：learningTipVisible() 为 true 当且仅当 learningTipText() 非空。
  EXPECT_EQ(controller.learningTipVisible(), !controller.learningTipText().isEmpty());
}

// ---------------------------------------------------------------------------
// 010-dock-workbench-hybrid-ime：Dock 主窗口显隐、007 候选选择与工作台确认
// ---------------------------------------------------------------------------

TEST(SessionControllerTest, WorkbenchMainWindowVisibilityAndActivationRequestWork) {
  SessionController controller;
  EXPECT_FALSE(controller.mainWindowVisible());

  int visibleNotifyCount = 0;
  int activateNotifyCount = 0;
  QObject::connect(&controller, &SessionController::mainWindowVisibleChanged,
                   [&visibleNotifyCount]() { ++visibleNotifyCount; });
  QObject::connect(&controller, &SessionController::mainWindowActivateRequested,
                   [&activateNotifyCount]() { ++activateNotifyCount; });

  controller.requestShowMainWindow();
  EXPECT_TRUE(controller.mainWindowVisible());
  EXPECT_EQ(visibleNotifyCount, 1);
  EXPECT_EQ(activateNotifyCount, 1);

  // 再次点击 Dock 时窗口保持可见且仅重新发出前置激活信号
  controller.requestShowMainWindow();
  EXPECT_TRUE(controller.mainWindowVisible());
  EXPECT_EQ(visibleNotifyCount, 1);
  EXPECT_EQ(activateNotifyCount, 2);

  controller.setMainWindowVisible(false);
  EXPECT_FALSE(controller.mainWindowVisible());
  EXPECT_EQ(visibleNotifyCount, 2);
}

TEST(SessionControllerTest, SubmitKeystrokesAndSelectCandidateWorkInWorkbenchState) {
  SessionController controller;
  controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
      babel::fastpath::builtinSeedDictionary(), babel::fastpath::EnglishWordList::fromWords({"today", "todays"})));
  controller.setMainWindowVisible(true);

  // 策略 A：未手动选词时，不论输入中文拼音还是英文均原样保留
  controller.submitKeystrokes(QStringLiteral("I hen"), 5);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "I hen");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "I hen");

  // 候选列表按 "<全拼> <汉字>" 展示，但选词后写入纯汉字并立即收起候选栏
  const QVariantList henCands = controller.currentCandidates();
  ASSERT_FALSE(henCands.isEmpty());
  EXPECT_EQ(henCands[0].toMap().value(QStringLiteral("text")).toString().toStdString(), "hen 很");
  controller.selectCandidate(1);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "I 很");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "I很");
  EXPECT_TRUE(controller.currentCandidates().isEmpty());

  // 移动光标至英文前缀 "tod"：重新弹出英文补全候选并可非破坏性选词
  controller.submitKeystrokes(QStringLiteral("I tod hen"), 5);
  const QVariantList enCands = controller.currentCandidates();
  ASSERT_GE(enCands.size(), 1);
  int todayNum = -1;
  for (const auto &v : enCands) {
    if (v.toMap().value(QStringLiteral("text")).toString() == QStringLiteral("today")) {
      todayNum = v.toMap().value(QStringLiteral("number")).toInt();
      break;
    }
  }
  ASSERT_GE(todayNum, 1);

  controller.selectCandidate(todayNum);
  // 首尾对齐保留前一步对末尾词 "hen" 的纠偏 "很"
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "I today 很");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "I today很");
  EXPECT_TRUE(controller.currentCandidates().isEmpty());
}

TEST(SessionControllerTest, NonDestructiveOverrideAlignsHeadTailAndClearsEditedWord) {
  SessionController controller;
  controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
  std::vector<babel::fastpath::DictionaryEntry> entries = babel::fastpath::builtinSeedDictionary();
  entries.push_back({0, "在", "zai", "z", 500.0});
  entries.push_back({0, "杂", "za", "z", 200.0});
  entries.push_back({0, "咋", "za", "z", 100.0});
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
      entries, babel::fastpath::EnglishWordList::fromWords({"I", "today", "actually"})));

  // 输入空格分词的混输句并定位光标到 "za" 末尾（展示文案为 "za 咋"）
  const QString input = QStringLiteral("I today bu za");
  controller.submitKeystrokes(input, static_cast<int>(input.size()));
  const auto zaCands = controller.currentCandidates();
  ASSERT_GE(zaCands.size(), 2);
  int zaNumber = -1;
  for (const auto &v : zaCands) {
    if (v.toMap().value(QStringLiteral("text")).toString() == QStringLiteral("za 咋")) {
      zaNumber = v.toMap().value(QStringLiteral("number")).toInt();
      break;
    }
  }
  ASSERT_GE(zaNumber, 2);

  controller.selectCandidate(zaNumber);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "I today bu 咋");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "I today bu咋");

  // 在句首插入新词 "actually "：通过首尾对齐，原本对 "za" 的手动纠偏 "咋" 仍应保留，不发生下标错位
  const QString inserted = QStringLiteral("actually I today bu za");
  controller.submitKeystrokes(inserted, 9);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "actually I today bu 咋");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "actually I today bu咋");

  // 修改已纠偏词本身（"za" -> "zai"）：该词纠偏记录立即清除且按策略 A 保持原输入 "zai"
  const QString edited = QStringLiteral("actually I today bu zai");
  controller.submitKeystrokes(edited, static_cast<int>(edited.size()));
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "actually I today bu zai");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "actually I today bu zai");
}

TEST(SessionControllerTest, CandidatePaginationMinusEqualsAndTwoStageEscapeWork) {
  SessionController controller;
  std::vector<babel::fastpath::DictionaryEntry> entries = babel::fastpath::builtinSeedDictionary();
  const std::vector<std::string> zaChars = {
      "杂", "咋", "砸", "扎", "咱", "匝", "咂", "拶", "臜", "桚", "鉔", "偺",
  };
  double w = 200.0;
  for (const auto &ch : zaChars) {
    entries.push_back({0, ch, "za", "z", w});
    w -= 10.0;
  }
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(entries));

  controller.submitKeystrokes(QStringLiteral("za"), 2);
  EXPECT_EQ(controller.currentCandidatePage(), 0);
  EXPECT_EQ(controller.totalCandidatePages(), 3);
  EXPECT_FALSE(controller.hasPreviousCandidatePage());
  EXPECT_TRUE(controller.hasNextCandidatePage());
  ASSERT_EQ(controller.currentCandidates().size(), 5);
  EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(), "za 杂");

  // 翻到第 2 页（索引 1）与第 3 页（索引 2）并验证 5 项分页及边界保护（共 13 项：5 + 5 + 3）
  controller.nextCandidatePage();
  EXPECT_EQ(controller.currentCandidatePage(), 1);
  EXPECT_TRUE(controller.hasPreviousCandidatePage());
  EXPECT_TRUE(controller.hasNextCandidatePage());
  ASSERT_EQ(controller.currentCandidates().size(), 5);
  EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(), "za 匝");

  controller.nextCandidatePage();
  EXPECT_EQ(controller.currentCandidatePage(), 2);
  EXPECT_TRUE(controller.hasPreviousCandidatePage());
  EXPECT_FALSE(controller.hasNextCandidatePage());
  ASSERT_EQ(controller.currentCandidates().size(), 3);
  EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(), "za 鉔");
  EXPECT_EQ(controller.currentCandidates()[2].toMap().value(QStringLiteral("text")).toString().toStdString(), "zai 在");

  controller.nextCandidatePage();  // 越界保护
  EXPECT_EQ(controller.currentCandidatePage(), 2);

  controller.previousCandidatePage();
  EXPECT_EQ(controller.currentCandidatePage(), 1);
  controller.previousCandidatePage();
  EXPECT_EQ(controller.currentCandidatePage(), 0);

  // 两段式 Esc：首次收起候选栏返回 true；再次调用返回 false；续打字符自动恢复候选
  EXPECT_TRUE(controller.dismissCandidates());
  EXPECT_TRUE(controller.currentCandidates().isEmpty());
  EXPECT_EQ(controller.totalCandidatePages(), 0);
  EXPECT_FALSE(controller.dismissCandidates());

  controller.submitKeystrokes(QStringLiteral("za "), 3);
  EXPECT_TRUE(controller.currentCandidates().isEmpty());
  controller.submitKeystrokes(QStringLiteral("za hao"), 6);
  EXPECT_FALSE(controller.currentCandidates().isEmpty());
}

TEST(SessionControllerTest, ZeroHitAlphabeticShowsNeutralHintPreventsSelectionAndRecoversOnBackspace) {
  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
      babel::fastpath::builtinSeedDictionary(), babel::fastpath::EnglishWordList::fromWords({"today"})));

  // 1) 未收录连打 "wojintian"：零命中展示中性提醒且候选列表为空
  controller.submitKeystrokes(QStringLiteral("wojintian"), 9);
  EXPECT_TRUE(controller.currentCandidates().isEmpty());
  EXPECT_EQ(controller.candidateHintText(), QStringLiteral("词表暂无匹配项，可继续输入或按空格拆分"));

  // 按数字键 1 绝不将提示语误上屏
  controller.selectCandidate(1);
  EXPECT_EQ(controller.debugPreviewText(), QStringLiteral("wojintian"));
  EXPECT_EQ(controller.rawInputSlotText(), QStringLiteral("wojintian"));

  // 首段 Esc 可收起中性提示，再次 Esc 返回 false
  EXPECT_TRUE(controller.dismissCandidates());
  EXPECT_TRUE(controller.candidateHintText().isEmpty());
  EXPECT_FALSE(controller.dismissCandidates());

  // 2) 退格缩短至合法拼音 "wo"：中性提示消失，立即恢复候选列表
  controller.submitKeystrokes(QStringLiteral("wo"), 2);
  EXPECT_TRUE(controller.candidateHintText().isEmpty());
  ASSERT_FALSE(controller.currentCandidates().isEmpty());

  // 3) 纯数字、标点与既有中文不触发零命中提醒
  controller.submitKeystrokes(QStringLiteral("12345"), 5);
  EXPECT_TRUE(controller.candidateHintText().isEmpty());
  controller.submitKeystrokes(QStringLiteral(","), 1);
  EXPECT_TRUE(controller.candidateHintText().isEmpty());
}

TEST(SessionControllerTest, ConfirmWorkbenchWritesClipboardHistoryAndClearsWithoutPaste) {
  SessionController controller;
  controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
      babel::fastpath::builtinSeedDictionary(), babel::fastpath::EnglishWordList::fromWords({"today"})));
  controller.setMainWindowVisible(true);

  std::vector<std::string> log;
  controller.setClipboardWriter(std::make_unique<RecordingClipboardWriter>(&log));

  controller.submitKeystrokes(QStringLiteral("wo today"), 8);
  // 手动选择 "wo 我" 后确认
  ASSERT_FALSE(controller.currentCandidates().isEmpty());
  controller.submitKeystrokes(QStringLiteral("wo"), 2);
  controller.selectCandidate(1);
  controller.submitKeystrokes(QStringLiteral("wo today"), 8);
  controller.confirmWorkbench();

  // 主窗口保持打开、写入剪贴板与历史区并清空输入草稿与调试预览
  EXPECT_TRUE(controller.mainWindowVisible());
  EXPECT_EQ(controller.workbenchCommittedText().toStdString(), "我today");
  ASSERT_EQ(controller.workbenchHistory().size(), 1);
  EXPECT_EQ(controller.workbenchHistory().first().toStdString(), "我today");
  EXPECT_TRUE(controller.rawInputSlotText().isEmpty());
  EXPECT_TRUE(controller.debugPreviewText().isEmpty());
  ASSERT_EQ(log.size(), 1u);
  EXPECT_EQ(log[0], "clipboard:我today");

  controller.clearWorkbenchHistory();
  EXPECT_TRUE(controller.workbenchCommittedText().isEmpty());
  EXPECT_TRUE(controller.workbenchHistory().isEmpty());
}

TEST(SessionControllerTest, ContextRerankingLearnsPersistsAcrossRestartAndClearsCleanly) {
  ensureCoreApplication();
  const auto tempDir = std::filesystem::temp_directory_path() / "babel_session_rerank_test";
  std::error_code ec;
  std::filesystem::remove_all(tempDir, ec);
  std::filesystem::create_directories(tempDir, ec);
  const auto dbPath = tempDir / "user_lexicon.sqlite3";

  const std::vector<babel::fastpath::DictionaryEntry> dict = {
      {0, "我", "wo", "w", 100.0},
      {0, "河", "he", "h", 150.0},
      {0, "和", "he", "h", 120.0},
  };
  const auto makeCorrector = [&]() {
    return std::make_shared<babel::fastpath::FastCorrector>(
        dict, babel::fastpath::EnglishWordList::fromWords({"he", "hello", "today"}));
  };

  // 实例 1：冷启动严格按 013 方案 B（"he" 第 1 位，"河" 第 2 位，"和" 第 3 位）
  {
    auto store = std::make_shared<babel::fastpath::UserLexiconStore>(dbPath);
    auto reranker = std::make_shared<babel::fastpath::StatisticalContextReranker>(store);

    SessionController controller;
    controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
    controller.setSharedFastCorrector(makeCorrector());
    controller.setUserLexiconStore(store);
    controller.setContextReranker(reranker);
    EXPECT_EQ(controller.userLexiconEntryCount(), 0);

    int lexiconChangedCount = 0;
    QObject::connect(&controller, &SessionController::userLexiconChanged, &controller,
                     [&lexiconChangedCount]() { ++lexiconChangedCount; });

    // 输入 "wo" 并选中 "我"
    controller.submitKeystrokes(QStringLiteral("wo"), 2);
    ASSERT_FALSE(controller.currentCandidates().isEmpty());
    controller.selectCandidate(1);
    EXPECT_EQ(controller.userLexiconEntryCount(), 1);
    EXPECT_EQ(lexiconChangedCount, 1);

    // 续打 "wo he"：冷启动下第 1 候选仍为 ExactEnglish "he"，第 3 候选为 "he 和"
    controller.submitKeystrokes(QStringLiteral("wo he"), 5);
    ASSERT_GE(controller.currentCandidates().size(), 3);
    EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(),
              "he");
    EXPECT_EQ(controller.currentCandidates()[2].toMap().value(QStringLiteral("text")).toString().toStdString(),
              "he 和");

    // 策略 A 原文保留检查（未选 he 之前调试预览保留 "我 he"）
    EXPECT_EQ(controller.debugPreviewText().toStdString(), "我 he");

    // 选中第 3 项 "he 和"，触发 ("我", "和") 即时学习
    controller.selectCandidate(3);
    EXPECT_EQ(controller.userLexiconEntryCount(), 3);
    EXPECT_EQ(lexiconChangedCount, 2);
  }

  // 实例 2（模拟重启复用同一 SQLite 文件）+ 验证工作台与 IMKit 双向共享及清空立即复位
  {
    auto store = std::make_shared<babel::fastpath::UserLexiconStore>(dbPath);
    auto reranker = std::make_shared<babel::fastpath::StatisticalContextReranker>(store);

    SessionController controller;
    controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
    controller.setImeInputModeForApp("default", babel::session::InputMode::Sentence);
    controller.setSharedFastCorrector(makeCorrector());
    controller.setUserLexiconStore(store);
    controller.setContextReranker(reranker);
    EXPECT_EQ(controller.userLexiconEntryCount(), 3);

    // 工作台路径：输入 "wo" 选 "我" -> "wo he" 时 "he 和" 浮升至第 1 项
    controller.submitKeystrokes(QStringLiteral("wo"), 2);
    controller.selectCandidate(1);
    controller.submitKeystrokes(QStringLiteral("wo he"), 5);
    ASSERT_GE(controller.currentCandidates().size(), 2);
    EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(),
              "he 和");

    // 无关前文 "today he"：英文 "he" 仍居首位
    controller.submitKeystrokes(QStringLiteral("today he"), 8);
    ASSERT_GE(controller.currentCandidates().size(), 1);
    EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(),
              "he");

    // 验证 IMKit 路径 (`handleImeKeyDown`) 实时共享同一重排结果
    controller.resetImeSession();
    controller.handleImeKeyDown(0, "w");
    controller.handleImeKeyDown(0, "o");
    controller.handleImeKeyDown(0, "1");  // 选 "我"
    controller.handleImeKeyDown(49, " ");
    controller.handleImeKeyDown(0, "h");
    const auto imeResp = controller.handleImeKeyDown(0, "e");
    ASSERT_GE(imeResp.candidates.size(), 2u);
    EXPECT_EQ(imeResp.candidates[0], "he 和");

    // 点击“清空记忆”：计数立即归 0 且工作台与 IMKit 活跃候选立刻恢复 013 方案 B（"he" 第 1 位）
    controller.clearUserLexiconMemory();
    EXPECT_EQ(controller.userLexiconEntryCount(), 0);
    ASSERT_GE(controller.currentCandidates().size(), 1);
    EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(),
              "he");
    const auto polledAfterClear = controller.pollImePreview();
    ASSERT_GE(polledAfterClear.candidates.size(), 1u);
    EXPECT_EQ(polledAfterClear.candidates[0], "he");
  }

  std::filesystem::remove_all(tempDir, ec);
}

namespace {

class ConfigurableSessionPredictor final : public babel::fastpath::INeuralContextPredictor {
 public:
  ConfigurableSessionPredictor(bool available, std::chrono::milliseconds delay,
                               std::unordered_map<std::string, std::unordered_map<std::string, double>> probs)
      : m_available(available), m_delay(delay), m_probs(std::move(probs)) {}

  bool isAvailable() const noexcept override { return m_available; }
  std::string modelName() const override { return m_available ? "qwen2.5-0.5b-mock.gguf" : ""; }

  std::optional<babel::fastpath::NeuralPredictionSnapshot> predictNextTokenProbs(
      const std::string &promptText) override {
    if (!m_available) {
      return std::nullopt;
    }
    if (m_delay.count() > 0) {
      std::this_thread::sleep_for(m_delay);
    }
    babel::fastpath::NeuralPredictionSnapshot snap;
    const auto it = m_probs.find(promptText);
    if (it != m_probs.end()) {
      snap.pieceProbs = it->second;
    }
    return snap;
  }

 private:
  bool m_available;
  std::chrono::milliseconds m_delay;
  std::unordered_map<std::string, std::unordered_map<std::string, double>> m_probs;
};

bool waitForSessionCacheKey(const babel::fastpath::NeuralContextCache &cache,
                            const babel::fastpath::ContextWindow &ctx) {
  const auto [key, prompt] = babel::fastpath::NeuralContextCache::formatPromptAndKey(ctx);
  (void)prompt;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (std::chrono::steady_clock::now() < deadline) {
    if (cache.lookup(key) != nullptr) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return false;
}

}  // namespace

TEST(SessionControllerTest, NeuralRerankerZeroJitterPrefetchToggleFallbackAndImkitSharing) {
  ensureCoreApplication();
  const std::vector<babel::fastpath::DictionaryEntry> dict = {
      {0, "我", "wo", "w", 100.0},
      {0, "河", "he", "h", 150.0},
      {0, "和", "he", "h", 120.0},
  };
  const auto makeCorrector = [&]() {
    return std::make_shared<babel::fastpath::FastCorrector>(
        dict, babel::fastpath::EnglishWordList::fromWords({"he", "hello", "today"}));
  };

  // 1) 不可用模型静默降级（SC-004）
  {
    auto store = std::make_shared<babel::fastpath::UserLexiconStore>();
    auto unavailablePredictor = std::make_shared<ConfigurableSessionPredictor>(
        false, std::chrono::milliseconds(0),
        std::unordered_map<std::string, std::unordered_map<std::string, double>>{});
    SessionController controller;
    controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
    controller.setSharedFastCorrector(makeCorrector());
    controller.setUserLexiconStore(store);
    controller.setNeuralContextPredictor(unavailablePredictor);

    EXPECT_FALSE(controller.neuralRerankerAvailable());
    EXPECT_TRUE(controller.neuralRerankerModelName().isEmpty());
    controller.submitKeystrokes(QStringLiteral("wo he"), 5);
    ASSERT_GE(controller.currentCandidates().size(), 1);
    EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(),
              "he");
  }

  // 2) 慢预测器零跳变 + 冷启动语义跨类浮升 + 开关控制 + 个人习惯反超 + IMKit 实时共享
  {
    auto store = std::make_shared<babel::fastpath::UserLexiconStore>();
    auto slowPredictor = std::make_shared<ConfigurableSessionPredictor>(
        true, std::chrono::milliseconds(100),
        std::unordered_map<std::string, std::unordered_map<std::string, double>>{
            {"我", {{"和", 0.90}}},
            {"wo ", {{"和", 0.85}}},
        });

    SessionController controller;
    controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
    controller.setImeInputModeForApp("default", babel::session::InputMode::Sentence);
    controller.setSharedFastCorrector(makeCorrector());
    controller.setUserLexiconStore(store);
    controller.setNeuralContextPredictor(slowPredictor);

    EXPECT_TRUE(controller.neuralRerankerEnabled());
    EXPECT_TRUE(controller.neuralRerankerAvailable());
    EXPECT_EQ(controller.neuralRerankerModelName(), QStringLiteral("qwen2.5-0.5b-mock.gguf"));

    int candidatesChangedSignals = 0;
    QObject::connect(&controller, &SessionController::currentCandidatesChanged, &controller,
                     [&candidatesChangedSignals]() { ++candidatesChangedSignals; });

    // A) 未命中时即时渲染 013 基线（英文 "he" 居首），等待后台完成后绝不发出额外跳变信号（SC-002）
    controller.submitKeystrokes(QStringLiteral("wo he"), 5);
    ASSERT_GE(controller.currentCandidates().size(), 3);
    EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(),
              "he");
    const int signalCountAtRender = candidatesChangedSignals;

    ASSERT_TRUE(waitForSessionCacheKey(*controller.neuralContextCache(),
                                       babel::fastpath::ContextWindow{{"wo"}}));
    EXPECT_EQ(candidatesChangedSignals, signalCountAtRender);
    // 仍展示未跳变的当前页面（直至下次交互输入）
    EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(),
              "he");

    // B) 下一轮击键命中缓存："he 和" 突破 ExactEnglish 浮升至首位，策略 A 原文保留不变（SC-001）
    controller.submitKeystrokes(QStringLiteral("wo "), 3);
    controller.submitKeystrokes(QStringLiteral("wo he"), 5);
    EXPECT_EQ(controller.debugPreviewText().toStdString(), "wo he");
    ASSERT_GE(controller.currentCandidates().size(), 2);
    EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(),
              "he 和");

    // C) 关闭开关即刻退回 013/015 基线，开启立即恢复（SC-004）
    controller.setNeuralRerankerEnabled(false);
    EXPECT_FALSE(controller.neuralRerankerEnabled());
    EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(),
              "he");
    controller.setNeuralRerankerEnabled(true);
    EXPECT_EQ(controller.currentCandidates()[0].toMap().value(QStringLiteral("text")).toString().toStdString(),
              "he 和");

    // D) IMKit (`handleImeKeyDown`) 实时共享预热缓存与开关（SC-005）
    controller.resetImeSession();
    controller.handleImeKeyDown(0, "w");
    controller.handleImeKeyDown(0, "o");
    controller.handleImeKeyDown(0, "1");  // 选 "我" 触发 "我" 后缀预热
    ASSERT_TRUE(waitForSessionCacheKey(*controller.neuralContextCache(),
                                       babel::fastpath::ContextWindow{{"我"}}));
    controller.handleImeKeyDown(49, " ");
    controller.handleImeKeyDown(0, "h");
    const auto imeResp = controller.handleImeKeyDown(0, "e");
    ASSERT_GE(imeResp.candidates.size(), 2u);
    EXPECT_EQ(imeResp.candidates[0], "he 和");

    // E) 个人二元习惯反超通用神经先验（"he 河" 目前在第 3 项，手动选中 1 次建立 ("我", "河") 习惯）（SC-003）
    // 先验证当前序列中 "he 河" 下标（第 1 为 "he 和"，第 2 为 ExactEnglish "he"，第 3 为 "he 河"）
    ASSERT_GE(imeResp.candidates.size(), 3u);
    ASSERT_EQ(imeResp.candidates[2], "he 河");
    controller.handleImeKeyDown(0, "3");  // 选 "he 河"

    controller.resetImeSession();
    controller.handleImeKeyDown(0, "w");
    controller.handleImeKeyDown(0, "o");
    controller.handleImeKeyDown(0, "1");
    controller.handleImeKeyDown(49, " ");
    controller.handleImeKeyDown(0, "h");
    const auto imeAfterPersonal = controller.handleImeKeyDown(0, "e");
    ASSERT_GE(imeAfterPersonal.candidates.size(), 2u);
    EXPECT_EQ(imeAfterPersonal.candidates[0], "he 河");
  }
}

TEST(SessionControllerTest, MultiSchemeTogglesPersistLinkAutoResolveAndPreventAllDisabled) {
  ensureCoreApplication();
  const auto tempIni = std::filesystem::temp_directory_path() / "babel_session_scheme_settings_test.ini";
  std::filesystem::remove(tempIni);

  {
    SessionController controller;
    controller.setSchemeSettingsFilePath(QString::fromStdString(tempIni.string()));

    // 1) 默认状态：全拼开启、小鹤/国罗关闭
    EXPECT_TRUE(controller.pinyinSchemeEnabled());
    EXPECT_FALSE(controller.xiaoheSchemeEnabled());
    EXPECT_FALSE(controller.gwoyeuSchemeEnabled());

    // 2) 防止三方案全关闭兜底
    controller.setPinyinSchemeEnabled(false);
    EXPECT_TRUE(controller.pinyinSchemeEnabled());

    // 3) 开启国罗+部首后允许关闭全拼
    controller.setGwoyeuSchemeEnabled(true);
    EXPECT_TRUE(controller.gwoyeuSchemeEnabled());

    // 4) 国罗开启时可关闭全拼，之后不允许把最后一个国罗也关闭
    controller.setPinyinSchemeEnabled(false);
    EXPECT_FALSE(controller.pinyinSchemeEnabled());
    controller.setGwoyeuSchemeEnabled(false);
    EXPECT_TRUE(controller.gwoyeuSchemeEnabled());

    // 5) 开启小鹤音形
    controller.setXiaoheSchemeEnabled(true);
    EXPECT_TRUE(controller.xiaoheSchemeEnabled());
  }

  // 6) 模拟应用重启：加载同一配置文件还原全部持久化开关
  {
    SessionController restarted;
    restarted.setSchemeSettingsFilePath(QString::fromStdString(tempIni.string()));
    EXPECT_FALSE(restarted.pinyinSchemeEnabled());
    EXPECT_TRUE(restarted.gwoyeuSchemeEnabled());
    EXPECT_TRUE(restarted.xiaoheSchemeEnabled());
  }

  std::filesystem::remove(tempIni);
}

TEST(SessionControllerTest, WorkbenchSpaceAndPunctuationNeverAutoResolveAuxOrAcronym) {
  ensureCoreApplication();
  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
      std::vector<babel::fastpath::DictionaryEntry>{
          {1, "我", "wo", "w", 5000.0, "wo"},
      },
      babel::fastpath::EnglishWordList::fromWords({"code"}),
      babel::fastpath::FastCorrectorOptions{},
      babel::fastpath::XiaoheEncoder::ShapeMap{},
      std::vector<babel::fastpath::DictionaryEntry>{
          {1, "这", "jey", "j", 900.0, ""},
          {2, "依", "i", "i", 600.0, ""},
      },
      babel::fastpath::GwoyeuRadicalTable::parseContent("依\ti\tp\n")));

  controller.setGwoyeuSchemeEnabled(true);

  // 未选词时：输入未结束保持原文，敲空格或标点同样绝不自动直出（包括 ip 这类未收录缩写）
  controller.submitKeystrokes(QStringLiteral("ip"), 2);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "ip");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "ip");

  controller.submitKeystrokes(QStringLiteral("ip "), 3);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "ip ");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "ip");

  controller.submitKeystrokes(QStringLiteral("jey "), 4);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "jey ");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "jey");

  controller.submitKeystrokes(QStringLiteral("jey,"), 4);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "jey,");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "jey,");

  controller.submitKeystrokes(QStringLiteral("code jey "), 9);
  EXPECT_EQ(controller.debugPreviewText().toStdString(), "code jey ");
  EXPECT_EQ(controller.rawInputSlotText().toStdString(), "code jey");
}

TEST(SessionControllerTest, ImeTabSelectsFirstCandidateAcrossSchemesAndRespectsBoundaryGuards) {
  ensureCoreApplication();
  SessionController controller;
  controller.setImeInputModeForApp("default", babel::session::InputMode::Sentence);

  std::vector<babel::fastpath::DictionaryEntry> pinyinEntries = {
      {1, "今天", "jintian", "jt", 4000.0, "jin tian"},
      {2, "啊", "a", "a", 5000.0, "a"},
      {3, "阿", "a", "a", 4900.0, "a"},
      {4, "呵", "a", "a", 4800.0, "a"},
      {5, "腌", "a", "a", 4700.0, "a"},
      {6, "嗄", "a", "a", 4600.0, "a"},
      {7, "吖", "a", "a", 4500.0, "a"},
      {8, "锕", "a", "a", 4400.0, "a"},
      {9, "錒", "a", "a", 4300.0, "a"},
      {10, "埃", "a", "a", 4250.0, "a"},
      {11, "癌", "a", "a", 4200.0, "a"},
      {12, "爱", "ai", "a", 4150.0, "ai"},
      {13, "哎", "ai", "a", 4100.0, "ai"},
      {14, "唉", "ai", "a", 4000.0, "ai"},
  };
  const auto enList = babel::fastpath::EnglishWordList::fromWords({"work", "world"});
  const auto xiaoheShapes = babel::fastpath::XiaoheEncoder::parseShapesContent("中\tll\n");
  pinyinEntries.push_back({15, "中", "zhong", "z", 5000.0, "zhong"});
  const std::vector<babel::fastpath::DictionaryEntry> gwoyeuEntries = {
      {1, "这", "jey", "j", 900.0, ""},
  };

  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
      pinyinEntries, enList, babel::fastpath::FastCorrectorOptions{}, xiaoheShapes, gwoyeuEntries));
  controller.setGwoyeuSchemeEnabled(true);
  controller.setXiaoheSchemeEnabled(true);

  constexpr int kTabKeyCode = 48;
  constexpr int kEqualKeyCode = 24;
  constexpr int kEscKeyCode = 53;
  constexpr int kShiftMask = 1 << 17;

  // 1) 空闲态（无预编辑）按 Tab：不拦截，consumed == false
  const auto idleTab = controller.handleImeKeyDown(kTabKeyCode, "", 0);
  EXPECT_FALSE(idleTab.consumed);
  EXPECT_EQ(idleTab.action, "NONE");

  // 2) 英文前缀输入按 Tab 选中第 1 候选且不自动追加空格
  controller.handleImeKeyDown(0, "w");
  controller.handleImeKeyDown(0, "o");
  const auto beforeEnTab = controller.handleImeKeyDown(0, "r");
  ASSERT_FALSE(beforeEnTab.candidates.empty());
  EXPECT_EQ(beforeEnTab.candidates[0], "work");
  const auto afterEnTab = controller.handleImeKeyDown(kTabKeyCode, "", 0);
  EXPECT_TRUE(afterEnTab.consumed);
  EXPECT_EQ(afterEnTab.markedText, "wor");  // 未向草稿末尾追加空格
  EXPECT_EQ(afterEnTab.previewText, "work");
  EXPECT_TRUE(afterEnTab.candidates.empty());

  // 3) 翻页后按 Tab：选中第 2 页第 1 个候选（等效于按 1）
  controller.resetImeSession();
  const auto page0 = controller.handleImeKeyDown(0, "a");
  ASSERT_EQ(page0.totalPages, 2);
  const auto paged = controller.handleImeKeyDown(kEqualKeyCode, "=", 0);
  ASSERT_EQ(paged.pageIndex, 1);
  ASSERT_FALSE(paged.candidates.empty());
  const std::string page2FirstDisplay = paged.candidates[0];
  const auto afterPagedTab = controller.handleImeKeyDown(kTabKeyCode, "", 0);
  EXPECT_TRUE(afterPagedTab.consumed);
  EXPECT_EQ(page2FirstDisplay, "a " + afterPagedTab.previewText);

  // 4) 国罗 + 小鹤输入按 Tab 选第 1 候选
  controller.resetImeSession();
  controller.handleImeKeyDown(0, "j");
  controller.handleImeKeyDown(0, "e");
  controller.handleImeKeyDown(0, "y");
  const auto afterGwoyeuTab = controller.handleImeKeyDown(kTabKeyCode, "", 0);
  EXPECT_TRUE(afterGwoyeuTab.consumed);
  EXPECT_EQ(afterGwoyeuTab.previewText, "这");

  controller.resetImeSession();
  controller.handleImeKeyDown(0, "v");
  controller.handleImeKeyDown(0, "s");
  controller.handleImeKeyDown(0, "l");
  controller.handleImeKeyDown(0, "l");
  const auto afterXiaoheTab = controller.handleImeKeyDown(kTabKeyCode, "", 0);
  EXPECT_TRUE(afterXiaoheTab.consumed);
  EXPECT_EQ(afterXiaoheTab.previewText, "中");

  // 5) Shift+Tab 在预编辑有候选时不触发选第 1 候选
  controller.resetImeSession();
  controller.handleImeKeyDown(0, "w");
  controller.handleImeKeyDown(0, "o");
  controller.handleImeKeyDown(0, "r");
  const auto shiftTabResp = controller.handleImeKeyDown(kTabKeyCode, "", kShiftMask);
  EXPECT_TRUE(shiftTabResp.consumed);
  EXPECT_EQ(shiftTabResp.previewText, "wor");
  EXPECT_FALSE(shiftTabResp.candidates.empty());

  // 6) Esc 收起候选栏后按 Tab：消费按键且无操作
  const auto afterEsc = controller.handleImeKeyDown(kEscKeyCode, "", 0);
  EXPECT_TRUE(afterEsc.candidates.empty());
  const auto tabAfterEsc = controller.handleImeKeyDown(kTabKeyCode, "", 0);
  EXPECT_TRUE(tabAfterEsc.consumed);
  EXPECT_EQ(tabAfterEsc.markedText, "wor");
  EXPECT_EQ(tabAfterEsc.previewText, "wor");

  // 7) 零命中无候选词元按 Tab：消费按键且不插制表符、不改写文本
  controller.resetImeSession();
  controller.handleImeKeyDown(0, "x");
  controller.handleImeKeyDown(0, "q");
  controller.handleImeKeyDown(0, "z");
  const auto zeroHit = controller.handleImeKeyDown(0, "w");
  EXPECT_TRUE(zeroHit.candidates.empty());
  const auto tabOnZeroHit = controller.handleImeKeyDown(kTabKeyCode, "", 0);
  EXPECT_TRUE(tabOnZeroHit.consumed);
  EXPECT_EQ(tabOnZeroHit.markedText, "xqzw");
  EXPECT_EQ(tabOnZeroHit.previewText, "xqzw");
}

TEST(SessionControllerTest, SlowPathStaleStateTracksLatestPreviewAndSkipsCursorOnlyRetrigger) {
  ensureCoreApplication();

  // 1) 无条件验证 DebounceScheduler Ready -> Stale -> Generating -> Ready 状态推进
  {
    int triggers = 0;
    babel::slowpath::DebounceScheduler sched(std::chrono::milliseconds(10),
                                             [&triggers](const QString &) { ++triggers; });
    const auto t0 = std::chrono::steady_clock::now();
    sched.onInputChanged(QStringLiteral("没有吃饭也饿"), t0);
    EXPECT_EQ(sched.state(), babel::session::GenerationState::Debouncing);
    sched.tick(t0 + std::chrono::milliseconds(20));
    EXPECT_EQ(sched.state(), babel::session::GenerationState::Generating);
    sched.markGenerationComplete();
    EXPECT_EQ(sched.state(), babel::session::GenerationState::Ready);

    // 2) Ready 后继续追加新输入：进入 Stale，待新防抖完成后再次生成并回归 Ready
    sched.onInputChanged(QStringLiteral("没有吃饭也饿为什么"), t0 + std::chrono::milliseconds(30));
    EXPECT_EQ(sched.state(), babel::session::GenerationState::Stale);
    sched.tick(t0 + std::chrono::milliseconds(50));
    EXPECT_EQ(sched.state(), babel::session::GenerationState::Generating);
    sched.markGenerationComplete();
    EXPECT_EQ(sched.state(), babel::session::GenerationState::Ready);
    EXPECT_EQ(triggers, 2);
  }

  // 3) 若本地存在可用模型，验证 SessionController：仅移动光标不触发 Stale，追加修改才推进至 Stale
  const auto modelPath = babel::slowpath::ModelPaths::resolveModelFilePath();
  auto engine = std::make_shared<babel::slowpath::LlmEngine>(modelPath);
  if (!engine->modelAvailable()) {
    return;
  }

  SessionController controller;
  controller.setImeInputModeForApp("default", babel::session::InputMode::Sentence);
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
      std::vector<babel::fastpath::DictionaryEntry>{
          {1, "也", "ye", "y", 5000.0, "ye"},
          {2, "饿", "e", "e", 5000.0, "e"},
      },
      babel::fastpath::EnglishWordList::fromWords({})));
  controller.setLlmEngine(engine);

  int slowTriggerCount = 0;
  auto scheduler = std::make_unique<babel::slowpath::DebounceScheduler>(
      std::chrono::milliseconds(0), [&slowTriggerCount](const QString &) { ++slowTriggerCount; });
  auto *schedPtr = scheduler.get();
  controller.setDebounceScheduler(std::move(scheduler));

  controller.handleImeKeyDown(0, "y");
  controller.handleImeKeyDown(0, "e");
  EXPECT_EQ(controller.pollImePreview().previewState, "Debouncing");
  schedPtr->tick(std::chrono::steady_clock::now() + std::chrono::milliseconds(5));
  EXPECT_EQ(slowTriggerCount, 1);
  schedPtr->markGenerationComplete();
  controller.pollSlowPath();
  EXPECT_EQ(schedPtr->state(), babel::session::GenerationState::Ready);

  // 光标左移而不修改文本内容：不得退化为 Stale 或增加慢流触发次数
  const auto afterLeft = controller.handleImeKeyDown(123, "", 0);
  EXPECT_TRUE(afterLeft.consumed);
  EXPECT_EQ(afterLeft.cursorPosition, 1);
  EXPECT_EQ(schedPtr->state(), babel::session::GenerationState::Ready);
  EXPECT_EQ(slowTriggerCount, 1);

  // 追加输入新内容：进入 Stale，pollImePreview() 如实暴露 "Stale" 以保持客户端轮询
  controller.handleImeKeyDown(119, "", 0);  // End
  controller.handleImeKeyDown(49, " ");
  controller.handleImeKeyDown(0, "e");
  EXPECT_EQ(controller.pollImePreview().previewState, "Stale");
}

TEST(SessionControllerTest, ImeCursorNavigationInsertionDeletionAndMiddleCommit) {
  ensureCoreApplication();
  SessionController controller;
  controller.setImeInputModeForApp("default", babel::session::InputMode::Sentence);
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
      std::vector<babel::fastpath::DictionaryEntry>{
          {1, "没有", "meiyou", "my", 5000.0, "mei you"},
          {2, "吃饭", "chifan", "cf", 5000.0, "chi fan"},
          {3, "也", "ye", "y", 5000.0, "ye"},
          {4, "野", "ye", "y", 3000.0, "ye"},
          {5, "不", "bu", "b", 5000.0, "bu"},
          {6, "饿", "e", "e", 5000.0, "e"},
      },
      babel::fastpath::EnglishWordList::fromWords({})));

  const auto typeWord = [&](const std::string &word) {
    for (char ch : word) {
      controller.handleImeKeyDown(0, std::string(1, ch));
    }
  };

  // 输入 "meiyou chifan ye e" 并逐词手动选定：没有 吃饭 也 饿
  typeWord("meiyou");
  controller.handleImeKeyDown(48, "", 0);  // Tab -> 没有
  controller.handleImeKeyDown(49, " ");
  typeWord("chifan");
  controller.handleImeKeyDown(48, "", 0);  // Tab -> 吃饭
  controller.handleImeKeyDown(49, " ");
  typeWord("ye");
  controller.handleImeKeyDown(48, "", 0);  // Tab -> 也
  controller.handleImeKeyDown(49, " ");
  typeWord("e");
  const auto beforeMove = controller.handleImeKeyDown(48, "", 0);  // Tab -> 饿
  EXPECT_EQ(beforeMove.markedText, "meiyou chifan ye e");
  EXPECT_EQ(beforeMove.cursorPosition, 18);
  EXPECT_EQ(beforeMove.previewText, "没有吃饭也饿");
  EXPECT_TRUE(beforeMove.candidates.empty());  // 选完后已收起

  // 1) 按 Left 跨过 'e' 再跨过 'ye'：回到 "ye" 词元时自动重弹 "ye" 的候选框
  auto r1 = controller.handleImeKeyDown(123, "", 0);  // cursor 17 (e 左侧)
  EXPECT_EQ(r1.cursorPosition, 17);
  auto r2 = controller.handleImeKeyDown(123, "", 0);  // cursor 16 ("ye" 右侧)
  EXPECT_EQ(r2.cursorPosition, 16);
  EXPECT_FALSE(r2.candidates.empty());
  EXPECT_EQ(r2.candidates[0], "ye 也");

  // 若用户在句中按 '2' 改选为 "野"
  const auto reselected = controller.handleImeKeyDown(0, "2");
  EXPECT_EQ(reselected.previewText, "没有吃饭野饿");

  // 2) 在 "ye" 与 "e" 之间按空格隔出词位，输入 "bx" 后用 Backspace 修正为 "bu"，再按 Tab 选 "不"
  controller.handleImeKeyDown(49, " ");    // "meiyou chifan ye  e", cursor 17
  typeWord("bx");                          // "meiyou chifan ye bx e", cursor 19
  controller.handleImeKeyDown(51, "", 0);  // Backspace 删 'x' -> "meiyou chifan ye b e", cursor 18
  typeWord("u");                           // "meiyou chifan ye bu e", cursor 19
  const auto withBu = controller.handleImeKeyDown(48, "", 0);  // Tab -> 不
  EXPECT_EQ(withBu.markedText, "meiyou chifan ye bu e");
  EXPECT_EQ(withBu.cursorPosition, 19);
  // 验证左右两端既定手选词（没有/吃饭/野/饿）全部双端保留
  EXPECT_EQ(withBu.previewText, "没有吃饭野不饿");

  // 3) 无论光标在句中（cursor=19 < 21）还是句尾，按 Enter 提交完整整句预览
  const auto committed = controller.handleImeKeyDown(36, "\r", 0);
  EXPECT_TRUE(committed.consumed);
  EXPECT_EQ(committed.action, "COMMIT_TEXT");
  EXPECT_EQ(committed.commitText, "没有吃饭野不饿");
  EXPECT_TRUE(controller.composingPreeditText().isEmpty());

  // 4) 多字节 UTF-8（含非 BMP 代理对）句中删除安全性检查
  typeWord("ab");
  controller.handleImeKeyEvent({babel::session::ImeKey::Printable, "😀", 0});  // UTF-16 长度 2
  typeWord("c");
  EXPECT_EQ(controller.composingPreeditText().toStdString(), "ab😀c");
  controller.handleImeKeyDown(123, "", 0);  // cursor 在 c 左（😀 右），UTF-16=4
  const auto afterDelEmoji = controller.handleImeKeyDown(51, "", 0);  // Backspace 应完整删掉整个 😀
  EXPECT_EQ(afterDelEmoji.markedText, "abc");
  EXPECT_EQ(afterDelEmoji.cursorPosition, 2);
}

TEST(SessionControllerTest, CrossPlatformKeyTranslationWordJumpHomeEndForwardDeleteAndGuards) {
  ensureCoreApplication();
  SessionController controller;
  controller.setImeInputModeForApp("default", babel::session::InputMode::Sentence);
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
      std::vector<babel::fastpath::DictionaryEntry>{
          {1, "我", "wo", "w", 5000.0, "wo"},
          {2, "好", "hao", "h", 5000.0, "hao"},
      },
      babel::fastpath::EnglishWordList::fromWords({"today"})));

  // 1) 三平台按键抽象翻译一致性（macOS / Windows / Linux）
  using babel::session::ImeKey;
  using babel::session::ImeModifier;
  using babel::session::hasImeModifier;
  using babel::session::translateLinuxKeyEvent;
  using babel::session::translateMacOsKeyEvent;
  using babel::session::translateWindowsKeyEvent;

  const auto macWordLeft = translateMacOsKeyEvent(123, "", 1 << 19);         // Option + Left
  const auto winWordLeft = translateWindowsKeyEvent(0x25u, "", 0x01u);       // MOD_ALT + VK_LEFT
  const auto linWordLeft = translateLinuxKeyEvent(0xFF51u, "", 1u << 3);     // Mod1 + XK_Left
  for (const auto &ev : {macWordLeft, winWordLeft, linWordLeft}) {
    EXPECT_EQ(ev.key, ImeKey::Left);
    EXPECT_TRUE(hasImeModifier(ev.modifiers, ImeModifier::Alt));
  }

  EXPECT_EQ(translateMacOsKeyEvent(117, "", 0).key, ImeKey::ForwardDelete);
  EXPECT_EQ(translateWindowsKeyEvent(0x2Eu, "", 0).key, ImeKey::ForwardDelete);
  EXPECT_EQ(translateLinuxKeyEvent(0xFFFFu, "", 0).key, ImeKey::ForwardDelete);
  EXPECT_EQ(translateMacOsKeyEvent(115, "", 0).key, ImeKey::Home);
  EXPECT_EQ(translateWindowsKeyEvent(0x24u, "", 0).key, ImeKey::Home);
  EXPECT_EQ(translateLinuxKeyEvent(0xFF50u, "", 0).key, ImeKey::Home);
  EXPECT_EQ(translateMacOsKeyEvent(119, "", 0).key, ImeKey::End);
  EXPECT_EQ(translateWindowsKeyEvent(0x23u, "", 0).key, ImeKey::End);
  EXPECT_EQ(translateLinuxKeyEvent(0xFF57u, "", 0).key, ImeKey::End);

  // 2) 空闲态下全部导航/删除/组合键均透传宿主（consumed == false）
  for (int keyCode : {123, 124, 115, 119, 117, 51}) {
    EXPECT_FALSE(controller.handleImeKeyDown(keyCode, "", 0).consumed) << "idle keyCode=" << keyCode;
  }
  EXPECT_FALSE(controller.handleImeKeyDown(123, "", 1 << 19).consumed);
  EXPECT_FALSE(controller.handleImeKeyDown(124, "", 1 << 19).consumed);

  // 3) 组字态下 Option/Alt+Left/Right 按词跳转、Home/End、首尾钳位与 ForwardDelete
  for (char ch : std::string("wo today hao")) {
    controller.handleImeKeyDown(0, std::string(1, ch));
  }
  // Option+Left 连续按词跳：12 -> 9 (hao) -> 3 (today) -> 0 (wo) -> 0 (首部钳位)
  EXPECT_EQ(controller.handleImeKeyDown(123, "", 1 << 19).cursorPosition, 9);
  EXPECT_EQ(controller.handleImeKeyDown(123, "", 1 << 19).cursorPosition, 3);
  EXPECT_EQ(controller.handleImeKeyDown(123, "", 1 << 19).cursorPosition, 0);
  EXPECT_EQ(controller.handleImeKeyDown(123, "", 1 << 19).cursorPosition, 0);
  EXPECT_EQ(controller.handleImeKeyDown(51, "", 0).cursorPosition, 0);  // 句首 Backspace 无操作不清空

  // Option+Right 连续按词跳：0 -> 3 (today) -> 9 (hao) -> 12 (end) -> 12 (尾部钳位)
  EXPECT_EQ(controller.handleImeKeyDown(124, "", 1 << 19).cursorPosition, 3);
  EXPECT_EQ(controller.handleImeKeyDown(124, "", 1 << 19).cursorPosition, 9);
  EXPECT_EQ(controller.handleImeKeyDown(124, "", 1 << 19).cursorPosition, 12);
  EXPECT_EQ(controller.handleImeKeyDown(124, "", 0).cursorPosition, 12);
  EXPECT_EQ(controller.handleImeKeyDown(117, "", 0).markedText, "wo today hao");  // 句尾 ForwardDelete 无操作

  // Home 跳 0，ForwardDelete 向前删除 'w' -> "o today hao"，光标保持 0；End 跳 11
  EXPECT_EQ(controller.handleImeKeyDown(115, "", 0).cursorPosition, 0);
  const auto fwdDel = controller.handleImeKeyDown(117, "", 0);
  EXPECT_EQ(fwdDel.markedText, "o today hao");
  EXPECT_EQ(fwdDel.cursorPosition, 0);
  EXPECT_EQ(controller.handleImeKeyDown(119, "", 0).cursorPosition, 11);

  // Shift+方向键不崩且保持位置与文本
  const auto shiftLeft = controller.handleImeKeyDown(123, "", 1 << 17);
  EXPECT_TRUE(shiftLeft.consumed);
  EXPECT_EQ(shiftLeft.cursorPosition, 11);
  EXPECT_EQ(shiftLeft.markedText, "o today hao");

  // 非导航 Option 快捷键（如 Option+Space）维持重置会话与透传
  const auto optSpace = controller.handleImeKeyDown(49, " ", 1 << 19);
  EXPECT_FALSE(optSpace.consumed);
  EXPECT_TRUE(controller.composingPreeditText().isEmpty());

  // 通过 Windows/Linux Delete (ForwardDelete) 删空最后一个字符：会话重置回 Idle
  controller.handleImeKeyDown(0, "a");
  controller.handleImeKeyDown(115, "", 0);  // Home -> cursor 0
  const auto delLast = controller.handleImeKeyEvent(translateWindowsKeyEvent(0x2Eu, "", 0));
  EXPECT_TRUE(delLast.consumed);
  EXPECT_EQ(delLast.previewState, "Idle");
  EXPECT_TRUE(delLast.markedText.empty());
}

TEST(SessionControllerTest, EnglishPrimaryEnterAndAltEnterCommitWithFallbackAndSlowPathCancellation) {
  ensureCoreApplication();

  // 1) 空闲态 Option/Alt+Enter 一律透传宿主，不拦截
  {
    SessionController idleController;
    idleController.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());
    EXPECT_FALSE(idleController.handleImeKeyDown(36, "\r", 1 << 19).consumed);
    EXPECT_FALSE(idleController.handleImeKeyDown(76, "\r", 1 << 19).consumed);
  }

  // 2) 模型不可用（未就绪/无慢流）时 Enter 与 Alt+Enter 均安全回退快流规整文本
  {
    std::vector<std::string> log;
    SessionController controller;
    controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
    controller.setImeInputModeForApp("default", babel::session::InputMode::Sentence);
    controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
        std::vector<babel::fastpath::DictionaryEntry>{
            {1, "我", "wo", "w", 5000.0, "wo"},
        },
        babel::fastpath::EnglishWordList::fromWords({"today"})));
    controller.setClipboardWriter(std::make_unique<RecordingClipboardWriter>(&log));

    controller.submitKeystrokes(QStringLiteral("wo today"), 8);
    controller.confirmWorkbench(true);  // Alt+Enter 回退
    ASSERT_EQ(log.size(), 1u);
    EXPECT_EQ(log.back(), "clipboard:wo today");

    controller.handleImeKeyDown(0, "w");
    controller.handleImeKeyDown(0, "o");
    controller.handleImeKeyDown(48, "", 0);  // Tab -> 我
    const auto fallbackIme = controller.handleImeKeyDown(36, "\r", 1 << 19);
    EXPECT_TRUE(fallbackIme.consumed);
    EXPECT_EQ(fallbackIme.action, "COMMIT_TEXT");
    EXPECT_EQ(fallbackIme.commitText, "我");
  }

  // 3) 若本地存在 3B/默认模型，完整验证：全档位输出中文核对、Enter 交英文、Alt+Enter 交中文、重置取消防污染
  const auto modelPath = babel::slowpath::ModelPaths::conventionalModelFilePath();
  auto engine = std::make_shared<babel::slowpath::LlmEngine>(modelPath);
  if (!engine->modelAvailable()) {
    return;
  }

  std::vector<std::string> log;
  SessionController controller;
  controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
  controller.setImeInputModeForApp("default", babel::session::InputMode::Sentence);
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());
  controller.setLlmEngine(engine);
  controller.enableSlowPathTriggering(0);
  controller.setClipboardWriter(std::make_unique<RecordingClipboardWriter>(&log));

  // 3a) 验证 IMKit Enter (英文主句) 与 Option+Enter (中文核对句)
  for (char ch : std::string("please send me a letter.")) {
    controller.handleImeKeyDown(0, std::string(1, ch));
  }
  controller.pollSlowPath();
  ASSERT_TRUE(pumpEventsUntil(
      [&controller]() { return controller.outputPreviewState() == QStringLiteral("Ready"); },
      std::chrono::seconds(20)));
  const std::string primaryEn = controller.outputPreviewText().toStdString();
  const std::string secondaryZh = controller.learningTipText().toStdString();
  ASSERT_FALSE(primaryEn.empty());
  ASSERT_TRUE(controller.learningTipVisible());
  ASSERT_FALSE(secondaryZh.empty());

  const auto commitEn = controller.handleImeKeyDown(36, "\r", 0);
  EXPECT_TRUE(commitEn.consumed);
  EXPECT_EQ(commitEn.action, "COMMIT_TEXT");
  EXPECT_EQ(commitEn.commitText, primaryEn);

  // 重新输入并测试 Option+Enter 提交中文核对句 + 工作台 confirmWorkbench(true)
  for (char ch : std::string("please send me a letter.")) {
    controller.handleImeKeyDown(0, std::string(1, ch));
  }
  controller.pollSlowPath();
  ASSERT_TRUE(pumpEventsUntil(
      [&controller]() { return controller.outputPreviewState() == QStringLiteral("Ready"); },
      std::chrono::seconds(20)));
  const auto commitZh = controller.handleImeKeyDown(36, "\r", 1 << 19);
  EXPECT_EQ(commitZh.commitText, controller.learningTipVisible() ? secondaryZh : commitZh.commitText);
  EXPECT_EQ(commitZh.commitText, secondaryZh);

  controller.submitKeystrokes(QStringLiteral("please send me a letter."), 24);
  controller.pollSlowPath();
  ASSERT_TRUE(pumpEventsUntil(
      [&controller]() { return controller.outputPreviewState() == QStringLiteral("Ready"); },
      std::chrono::seconds(20)));
  controller.confirmWorkbench(true);
  ASSERT_FALSE(log.empty());
  EXPECT_EQ(log.back(), "clipboard:" + secondaryZh);

  // 3b) 验证 Low (3B) 档位同样生成并展示中文核对提示
  const auto lowPath = babel::slowpath::ModelPaths::conventionalModelDirectory() /
                       babel::slowpath::ModelPaths::kLowSlowPathModelFileName;
  auto lowEngine = std::make_shared<babel::slowpath::LlmEngine>(lowPath);
  if (lowEngine->modelAvailable()) {
    SessionController lowController;
    lowController.setWorkbenchInputMode(QStringLiteral("Sentence"));
    lowController.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());
    lowController.setLlmEngine(lowEngine);
    lowController.enableSlowPathTriggering(0);
    lowController.submitKeystrokes(QStringLiteral("she want buy an book yesterday"), 30);
    lowController.pollSlowPath();
    ASSERT_TRUE(pumpEventsUntil(
        [&lowController]() { return lowController.outputPreviewState() == QStringLiteral("Ready"); },
        std::chrono::seconds(20)));
    EXPECT_FALSE(lowController.outputPreviewText().isEmpty());
    EXPECT_TRUE(lowController.learningTipVisible());
    EXPECT_FALSE(lowController.learningTipText().isEmpty());
  }

  // 3c) 在飞取消与防污染验证：触发慢流后立即重置，旧异步结果不得写入新空会话，且随后新会话仍可正常生成
  controller.submitKeystrokes(QStringLiteral("wo today bu xiang work at all"), 29);
  controller.pollSlowPath();  // 进入 Generating
  ASSERT_EQ(controller.outputPreviewState(), QStringLiteral("Generating"));
  controller.resetImeSession();  // 取消在飞推理并清空会话
  EXPECT_EQ(controller.outputPreviewState(), QStringLiteral("Idle"));
  EXPECT_TRUE(controller.outputPreviewText().isEmpty());
  // 驱动事件循环等旧后台线程彻底返回归位
  ASSERT_TRUE(pumpEventsUntil(
      [&controller]() { return controller.outputPreviewState() == QStringLiteral("Idle"); },
      std::chrono::seconds(10)));
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
  EXPECT_TRUE(controller.outputPreviewText().isEmpty());
  EXPECT_FALSE(controller.learningTipVisible());
}

TEST(SessionControllerTest, TeachingTipStateMachineCachingCancellationAndLowTierHint) {
  ensureCoreApplication();
  using babel::session::ImeKey;
  using babel::session::ImeModifier;
  using babel::session::translateLinuxKeyEvent;
  using babel::session::translateMacOsKeyEvent;
  using babel::session::translateWindowsKeyEvent;

  // 1) 三平台 Alt+/ 键码统一映射至 ImeKey::Slash + ImeModifier::Alt，同时普通 '/' 与 '?' 保持可用
  const auto macAltSlash = translateMacOsKeyEvent(44, "÷", 1 << 19);
  EXPECT_EQ(macAltSlash.key, ImeKey::Slash);
  EXPECT_TRUE(babel::session::hasImeModifier(macAltSlash.modifiers, ImeModifier::Alt));

  const auto winAltSlash = translateWindowsKeyEvent(0xBFu, "/", 0x01u);
  EXPECT_EQ(winAltSlash.key, ImeKey::Slash);
  EXPECT_TRUE(babel::session::hasImeModifier(winAltSlash.modifiers, ImeModifier::Alt));

  const auto linuxAltSlash = translateLinuxKeyEvent(0x002Fu, "/", 1u << 3);
  EXPECT_EQ(linuxAltSlash.key, ImeKey::Slash);
  EXPECT_TRUE(babel::session::hasImeModifier(linuxAltSlash.modifiers, ImeModifier::Alt));

  SessionController controller;
  controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
  controller.setImeInputModeForApp("default", babel::session::InputMode::Sentence);
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>());
  // 2) 未就绪（canShowTeachingTip == false）时 toggleTeachingTip() 必须为 no-op
  EXPECT_FALSE(controller.canShowTeachingTip());
  EXPECT_FALSE(controller.teachingTipVisible());
  controller.toggleTeachingTip();
  EXPECT_FALSE(controller.teachingTipVisible());
  EXPECT_EQ(controller.teachingTipState(), QStringLiteral("Idle"));

  // 3) 注入可控延迟的测试生成器，验证 3B 低配档位识别、异步生成、收起后同草稿缓存复用
  std::atomic<int> callCount{0};
  std::atomic<bool> observedCancelled{false};
  controller.setTeachingTipGeneratorForTest(
      [&](const QString &raw, const QString &en, const QString &, const std::atomic<bool> *cancelFlag) {
        const int runIdx = ++callCount;
        if (runIdx == 1) {
          return QStringLiteral("1. 冠词：an system 改为 a system（%1 -> %2）").arg(raw, en);
        }
        for (int i = 0; i < 40; ++i) {
          if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
            observedCancelled.store(true, std::memory_order_release);
            return QString();
          }
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return QStringLiteral("SHOULD_BE_DISCARDED");
      });

  controller.setReadyPreviewForTest(QStringLiteral("an system method"), QStringLiteral("A system method."),
                                   QStringLiteral("一个系统方法。"),
                                   QStringLiteral("qwen2.5-7b-instruct-q4_k_m.gguf"));
  EXPECT_TRUE(controller.canShowTeachingTip());
  EXPECT_FALSE(controller.teachingTipVisible());

  controller.toggleTeachingTip();
  EXPECT_TRUE(controller.teachingTipVisible());
  ASSERT_TRUE(pumpEventsUntil(
      [&controller]() { return controller.teachingTipState() == QStringLiteral("Ready"); },
      std::chrono::seconds(5)));
  EXPECT_TRUE(controller.teachingTipText().contains(QStringLiteral("a system")));
  EXPECT_EQ(callCount.load(), 1);

  // 再次按 Alt+/ / toggleTeachingTip() 关闭，再打开同一草稿应直接复用缓存不再调用生成器
  controller.toggleTeachingTip();
  EXPECT_FALSE(controller.teachingTipVisible());
  controller.toggleTeachingTip();
  EXPECT_TRUE(controller.teachingTipVisible());
  EXPECT_EQ(controller.teachingTipState(), QStringLiteral("Ready"));
  EXPECT_EQ(callCount.load(), 1);

  // 4) 新会话触发教学提示生成途中继续键入新内容 -> 立即置位 cancelFlag 并丢弃过期输出
  controller.setReadyPreviewForTest(QStringLiteral("he go school"), QStringLiteral("He goes to school."),
                                   QStringLiteral("他去上学。"),
                                   QStringLiteral("qwen2.5-14b-instruct-q4_k_m.gguf"));
  controller.toggleTeachingTip();
  EXPECT_TRUE(controller.teachingTipVisible());
  EXPECT_EQ(controller.teachingTipState(), QStringLiteral("Generating"));

  controller.submitKeystrokes(QStringLiteral("he go school now"), 16);
  EXPECT_FALSE(controller.teachingTipVisible());
  EXPECT_EQ(controller.teachingTipState(), QStringLiteral("Idle"));
  EXPECT_TRUE(controller.teachingTipText().isEmpty());
  ASSERT_TRUE(pumpEventsUntil([&observedCancelled]() { return observedCancelled.load(std::memory_order_acquire); },
                              std::chrono::seconds(3)));
  QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
  EXPECT_TRUE(controller.teachingTipText().isEmpty());
  EXPECT_FALSE(controller.teachingTipVisible());

  // 5) IMKit 预编辑态普通 '/' 字符可正常录入
  controller.resetImeSession();
  controller.handleImeKeyDown(0, "a");
  const auto slashInsert = controller.handleImeKeyDown(44, "/", 0);
  EXPECT_TRUE(slashInsert.consumed);
  EXPECT_EQ(slashInsert.markedText, "a/");
}

TEST(SessionControllerTest, InputModesDefaultCyclingCrossPlatformAltBackslashAndIsolation) {
  ensureCoreApplication();
  using babel::session::ImeKey;
  using babel::session::ImeModifier;
  using babel::session::InputMode;

  // 1) 三平台 Alt+\ 映射一致性校验
  const auto macToggle = babel::session::translateMacOsKeyEvent(42, "«", 1 << 19);
  const auto winToggle = babel::session::translateWindowsKeyEvent(0xDCu, "\\", 0x01u);
  const auto linToggle = babel::session::translateLinuxKeyEvent(0x005Cu, "\\", 1u << 3);
  for (const auto &ev : {macToggle, winToggle, linToggle}) {
    EXPECT_EQ(ev.key, ImeKey::Backslash);
    EXPECT_TRUE(babel::session::hasImeModifier(ev.modifiers, ImeModifier::Alt));
  }

  SessionController controller;
  // 2) 默认模式均为 Word，且按 纯英文 -> 字词 -> 整句 -> 纯英文 顺序严格循环
  EXPECT_EQ(controller.workbenchInputMode(), QStringLiteral("Word"));
  EXPECT_EQ(controller.imeInputModeForApp("com.apple.Terminal"), InputMode::Word);
  EXPECT_EQ(controller.imeInputModeForApp("com.tencent.xinWeChat"), InputMode::Word);

  int workbenchClearCount = 0;
  QObject::connect(&controller, &SessionController::workbenchInputClearRequested, &controller,
                   [&workbenchClearCount]() { ++workbenchClearCount; });

  controller.cycleWorkbenchInputMode();
  EXPECT_EQ(controller.workbenchInputMode(), QStringLiteral("Sentence"));
  // 修改工作台模式不得影响任何外部应用
  EXPECT_EQ(controller.imeInputModeForApp("com.apple.Terminal"), InputMode::Word);
  EXPECT_EQ(controller.imeInputModeForApp("com.tencent.xinWeChat"), InputMode::Word);

  controller.cycleWorkbenchInputMode();
  EXPECT_EQ(controller.workbenchInputMode(), QStringLiteral("DirectEnglish"));
  controller.cycleWorkbenchInputMode();
  EXPECT_EQ(controller.workbenchInputMode(), QStringLiteral("Word"));

  // 3) 外部应用各自独立维护：Terminal 切为 DirectEnglish，微信保持 Word
  const auto term1 = controller.handleImeKeyEvent(winToggle, "com.apple.Terminal");
  EXPECT_EQ(term1.inputMode, "Sentence");
  const auto term2 = controller.handleImeKeyEvent(linToggle, "com.apple.Terminal");
  EXPECT_EQ(term2.inputMode, "DirectEnglish");
  EXPECT_EQ(controller.imeInputModeForApp("com.apple.Terminal"), InputMode::DirectEnglish);
  EXPECT_EQ(controller.imeInputModeForApp("com.tencent.xinWeChat"), InputMode::Word);
  EXPECT_EQ(controller.workbenchInputMode(), QStringLiteral("Word"));
}

TEST(SessionControllerTest, WordModeImmediateCommitDelimiterPassthroughAndRollingContextIsolation) {
  ensureCoreApplication();
  const auto tempDir = std::filesystem::temp_directory_path() / "babel_word_mode_rolling_test";
  std::error_code ec;
  std::filesystem::remove_all(tempDir, ec);
  std::filesystem::create_directories(tempDir, ec);
  const auto dbPath = tempDir / "user_lexicon.sqlite3";

  const std::vector<babel::fastpath::DictionaryEntry> dict = {
      {0, "我", "wo", "w", 100.0},
      {0, "河", "he", "h", 150.0},
      {0, "和", "he", "h", 120.0},
      {0, "爱", "ai", "a", 500.0},
  };
  auto store = std::make_shared<babel::fastpath::UserLexiconStore>(dbPath);
  auto reranker = std::make_shared<babel::fastpath::StatisticalContextReranker>(store);

  SessionController controller;
  controller.setSharedFastCorrector(std::make_shared<babel::fastpath::FastCorrector>(
      dict, babel::fastpath::EnglishWordList::fromWords({"he", "hello"})));
  controller.setUserLexiconStore(store);
  controller.setContextReranker(reranker);

  // 预先注入单次个人 Bigram 习惯 ("我", "和")，仅前文为 "我" 时触发跨词 Bigram 浮升（不触发全局 Unigram）
  store->recordSelection("我", "和");

  int slowTriggerCount = 0;
  controller.setDebounceScheduler(std::make_unique<babel::slowpath::DebounceScheduler>(
      std::chrono::milliseconds(0), [&slowTriggerCount](const QString &) { ++slowTriggerCount; }));

  // 1) 字词模式输入 "wo" -> 按 Tab 立即上屏 "我" 并清空预编辑，同时绝不触发慢流
  controller.handleImeKeyDown(0, "w", 0, "com.tencent.xinWeChat");
  const auto preHe = controller.handleImeKeyDown(0, "o", 0, "com.tencent.xinWeChat");
  EXPECT_EQ(preHe.inputMode, "Word");
  EXPECT_TRUE(preHe.previewText.empty());
  const auto tabCommit = controller.handleImeKeyDown(48, "", 0, "com.tencent.xinWeChat");
  EXPECT_TRUE(tabCommit.consumed);
  EXPECT_EQ(tabCommit.action, "COMMIT_TEXT");
  EXPECT_EQ(tabCommit.commitText, "我");
  EXPECT_TRUE(controller.composingPreeditText().isEmpty());
  EXPECT_EQ(slowTriggerCount, 0);

  // 2) 连续输入 "he" 时利用滚动前文 "我" 将 "he 和" 浮升至候选第 1 项；然后按 Space 直接上屏 "he " 不替换中文
  controller.handleImeKeyDown(0, "h", 0, "com.tencent.xinWeChat");
  const auto heWord = controller.handleImeKeyDown(0, "e", 0, "com.tencent.xinWeChat");
  ASSERT_GE(heWord.candidates.size(), 2u);
  EXPECT_EQ(heWord.candidates[0], "he 和");

  const auto spaceCommit = controller.handleImeKeyDown(49, " ", 0, "com.tencent.xinWeChat");
  EXPECT_TRUE(spaceCommit.consumed);
  EXPECT_EQ(spaceCommit.action, "COMMIT_TEXT");
  EXPECT_EQ(spaceCommit.commitText, "he ");

  // 3) 输入 "ip" 后按逗号直接提交 "ip,"（不替换）
  controller.handleImeKeyDown(0, "i", 0, "com.tencent.xinWeChat");
  controller.handleImeKeyDown(0, "p", 0, "com.tencent.xinWeChat");
  const auto punctCommit = controller.handleImeKeyDown(43, ",", 0, "com.tencent.xinWeChat");
  EXPECT_EQ(punctCommit.commitText, "ip,");

  // 4) 重置会话（切窗口失焦）立即清空滚动前文：新窗口中输入 "he" 第 1 候选恢复基线英文 "he"
  controller.resetImeSession();
  controller.handleImeKeyDown(0, "h", 0, "com.apple.Notes");
  const auto afterReset = controller.handleImeKeyDown(0, "e", 0, "com.apple.Notes");
  ASSERT_FALSE(afterReset.candidates.empty());
  EXPECT_EQ(afterReset.candidates[0], "he");
  EXPECT_EQ(slowTriggerCount, 0);

  // 5) 工作台字词模式选词立即提交历史并清空输入槽
  std::vector<std::string> clipLog;
  controller.setClipboardWriter(std::make_unique<RecordingClipboardWriter>(&clipLog));
  int clearReq = 0;
  QObject::connect(&controller, &SessionController::workbenchInputClearRequested, &controller,
                   [&clearReq]() { ++clearReq; });
  controller.submitKeystrokes(QStringLiteral("wo"), 2);
  controller.selectCandidate(1);
  EXPECT_EQ(controller.workbenchCommittedText().toStdString(), "我");
  EXPECT_EQ(clearReq, 1);
  EXPECT_EQ(slowTriggerCount, 0);

  std::filesystem::remove_all(tempDir, ec);
}

TEST(SessionControllerTest, SentenceSwitchOutCommitsDraftAndDirectEnglishPassesThrough) {
  ensureCoreApplication();
  std::vector<std::string> log;
  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
      babel::fastpath::builtinSeedDictionary(), babel::fastpath::EnglishWordList::fromWords({"today"})));
  controller.setClipboardWriter(std::make_unique<RecordingClipboardWriter>(&log));

  // 1) IMKit 在整句模式下慢流已 Ready，按 Option+\ 切往 DirectEnglish 时直接提交英文主句
  controller.setImeInputModeForApp("com.apple.TextEdit", babel::session::InputMode::Sentence);
  controller.handleImeKeyDown(0, "w", 0, "com.apple.TextEdit");
  controller.handleImeKeyDown(0, "o", 0, "com.apple.TextEdit");
  controller.setReadyPreviewForTest(QStringLiteral("wo"), QStringLiteral("I am ready."), QStringLiteral("我准备好了。"));
  const auto switchCommit = controller.handleImeKeyDown(42, "«", 1 << 19, "com.apple.TextEdit");
  EXPECT_TRUE(switchCommit.consumed);
  EXPECT_EQ(switchCommit.action, "COMMIT_TEXT");
  EXPECT_EQ(switchCommit.commitText, "I am ready.");
  EXPECT_EQ(switchCommit.inputMode, "DirectEnglish");
  EXPECT_TRUE(switchCommit.modeChanged);
  EXPECT_TRUE(controller.composingPreeditText().isEmpty());

  // 2) DirectEnglish 下字母/空格/Enter 全部透传（consumed == false），直到 Option+\ 切回 Word
  EXPECT_FALSE(controller.handleImeKeyDown(0, "a", 0, "com.apple.TextEdit").consumed);
  EXPECT_FALSE(controller.handleImeKeyDown(49, " ", 0, "com.apple.TextEdit").consumed);
  EXPECT_FALSE(controller.handleImeKeyDown(36, "\r", 0, "com.apple.TextEdit").consumed);
  const auto backToWord = controller.handleImeKeyDown(42, "«", 1 << 19, "com.apple.TextEdit");
  EXPECT_TRUE(backToWord.consumed);
  EXPECT_EQ(backToWord.inputMode, "Word");
  EXPECT_TRUE(backToWord.modeChanged);

  // 3) 工作台从整句模式切出时同样按 Enter 口径自动提交草稿
  controller.setWorkbenchInputMode(QStringLiteral("Sentence"));
  controller.submitKeystrokes(QStringLiteral("today"), 5);
  controller.setReadyPreviewForTest(QStringLiteral("today"), QStringLiteral("Today is good."), QStringLiteral("今天不错。"));
  controller.cycleWorkbenchInputMode();
  EXPECT_EQ(controller.workbenchInputMode(), QStringLiteral("DirectEnglish"));
  EXPECT_EQ(controller.workbenchCommittedText().toStdString(), "Today is good.");
  ASSERT_FALSE(log.empty());
  EXPECT_EQ(log.back(), "clipboard:Today is good.");
}

TEST(SessionControllerTest, SentenceModePreservedOnNoneActionResponses) {
  ensureCoreApplication();
  SessionController controller;
  controller.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
      babel::fastpath::builtinSeedDictionary(), babel::fastpath::EnglishWordList::fromWords({"today"})));

  controller.setImeInputModeForApp("com.macromates.TextMate", babel::session::InputMode::Sentence);

  // 空预编辑下触发 Backspace 与未拦截 Ctrl 快捷键，均返回 action=NONE，但 inputMode 必须保持 Sentence
  const auto emptyBackspace = controller.handleImeKeyDown(51, "", 0, "com.macromates.TextMate");
  EXPECT_FALSE(emptyBackspace.consumed);
  EXPECT_EQ(emptyBackspace.action, "NONE");
  EXPECT_EQ(emptyBackspace.inputMode, "Sentence");

  const auto ctrlShortcut = controller.handleImeKeyDown(0, "a", 1 << 18, "com.macromates.TextMate");
  EXPECT_FALSE(ctrlShortcut.consumed);
  EXPECT_EQ(ctrlShortcut.action, "NONE");
  EXPECT_EQ(ctrlShortcut.inputMode, "Sentence");

  // 验证内部模式仍为 Sentence，后续键入仍进入整句预编辑
  const auto typed = controller.handleImeKeyDown(17, "t", 0, "com.macromates.TextMate");
  EXPECT_TRUE(typed.consumed);
  EXPECT_EQ(typed.action, "UPDATE_PREEDIT");
  EXPECT_EQ(typed.inputMode, "Sentence");
  EXPECT_EQ(typed.previewText, "t");
}

namespace {

class RecordingSlowPathBackend final : public babel::slowpath::SlowPathBackend {
 public:
  bool isAvailable() const noexcept override { return true; }
  QString generate(const QString &promptInput, bool /*includeLearningTip*/,
                   const std::atomic<bool> * /*cancelFlag*/) const override {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_capturedPrompts.push_back(promptInput);
    return QStringLiteral("I use a computer.<<<ZH_GLOSS>>>我用电脑。");
  }
  QString generateTeachingTip(const QString & /*rawDraft*/, const QString & /*englishOutput*/,
                              const QString & /*chineseGloss*/,
                              const std::atomic<bool> * /*cancelFlag*/) const override {
    return QStringLiteral("1. 示例提示");
  }

  std::vector<QString> capturedPrompts() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_capturedPrompts;
  }

 private:
  mutable std::mutex m_mutex;
  mutable std::vector<QString> m_capturedPrompts;
};

}  // namespace

TEST(SessionControllerTest, RemoteSlowPathConfigPersistsAndReceivesCompactGlossInput) {
  ensureCoreApplication();
  const auto tempDir = std::filesystem::temp_directory_path() / "babel_remote_slowpath_test";
  std::filesystem::remove_all(tempDir);
  std::filesystem::create_directories(tempDir);
  const QString iniPath = QString::fromStdString((tempDir / "settings.ini").string());

  {
    SessionController controller;
    controller.setSchemeSettingsFilePath(iniPath);
    EXPECT_EQ(controller.slowPathProvider(), QStringLiteral("Local"));
    EXPECT_FALSE(controller.modelAvailable());

    // 切换为远端 OpenAI 兼容模式，无需本地 .gguf 即标记慢流可用
    controller.setSlowPathProvider(QStringLiteral("Remote"));
    controller.applyRemoteSlowPathConfig(QStringLiteral("http://127.0.0.1:11434/v1"),
                                         QStringLiteral("qwen3:30b-a3b"), QStringLiteral("secret-key"), 280, true);
    EXPECT_EQ(controller.slowPathProvider(), QStringLiteral("Remote"));
    EXPECT_TRUE(controller.modelAvailable());
    EXPECT_EQ(controller.currentModelName(), QStringLiteral("qwen3:30b-a3b"));
    EXPECT_EQ(controller.remoteDebounceMs(), 280);
    EXPECT_TRUE(controller.remoteDisableThinking());
  }

  // 新建 SessionController 重新加载同一 INI，验证远端配置持久化恢复
  {
    SessionController reloaded;
    reloaded.setSchemeSettingsFilePath(iniPath);
    EXPECT_EQ(reloaded.slowPathProvider(), QStringLiteral("Remote"));
    EXPECT_TRUE(reloaded.modelAvailable());
    EXPECT_EQ(reloaded.remoteBaseUrl(), QStringLiteral("http://127.0.0.1:11434/v1"));
    EXPECT_EQ(reloaded.remoteModelName(), QStringLiteral("qwen3:30b-a3b"));
    EXPECT_EQ(reloaded.remoteApiKey(), QStringLiteral("secret-key"));
    EXPECT_EQ(reloaded.remoteDebounceMs(), 280);

    auto dict = babel::fastpath::builtinSeedDictionary();
    dict.push_back({0, "我", "wo", "w", 200.0});
    reloaded.setFastCorrector(std::make_unique<babel::fastpath::FastCorrector>(
        std::move(dict), babel::fastpath::EnglishWordList::fromWords({"computer"})));
    auto fakeBackend = std::make_shared<RecordingSlowPathBackend>();
    reloaded.setSlowPathBackend(fakeBackend);
    reloaded.enableSlowPathTriggering(0);
    reloaded.setWorkbenchInputMode(QStringLiteral("Sentence"));

    reloaded.submitKeystrokes(QStringLiteral("wo computer"), 11);
    reloaded.pollSlowPath();
    ASSERT_TRUE(pumpEventsUntil([&reloaded]() {
      return reloaded.outputPreviewState() == QStringLiteral("Ready");
    }));

    // UI 草稿槽保持干净原文，而慢流后端实际收到紧凑歧义参考表，调试预览属性单独暴露歧义词参考区块
    EXPECT_EQ(reloaded.rawInputSlotText(), QStringLiteral("wo computer"));
    EXPECT_FALSE(reloaded.rawInputSlotText().contains(QStringLiteral("歧义词参考：")));
    EXPECT_TRUE(reloaded.slowPathGlossPreviewText().contains(QStringLiteral("歧义词参考：\nwo=")));
    EXPECT_FALSE(reloaded.slowPathGlossPreviewText().contains(QStringLiteral("computer=")));
    EXPECT_EQ(reloaded.outputPreviewText(), QStringLiteral("I use a computer."));
    const auto prompts = fakeBackend->capturedPrompts();
    ASSERT_FALSE(prompts.empty());
    EXPECT_TRUE(prompts.back().contains(QStringLiteral("wo computer\n歧义词参考：\nwo=")));
    EXPECT_FALSE(prompts.back().contains(QStringLiteral("computer=")));

    // 切回字词模式或重置会话后，slowPathGlossPreviewText 清空
    reloaded.setWorkbenchInputMode(QStringLiteral("Word"));
    EXPECT_TRUE(reloaded.slowPathGlossPreviewText().isEmpty());
  }

  std::filesystem::remove_all(tempDir);
}
