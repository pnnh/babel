#include "babel/src/session/SessionController.h"

#include <QApplication>
#include <QIcon>
#include <QMetaObject>
#include <QPointer>
#include <QStringList>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QVariantMap>
#include <spdlog/spdlog.h>
#include <sqlite3.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <system_error>
#include <thread>
#include <unordered_set>

#include "babel/src/fastpath/DictionaryPaths.h"
#include "babel/src/fastpath/DictionarySchema.h"
#include "babel/src/fastpath/EnglishWordList.h"
#include "babel/src/fastpath/FastCorrector.h"
#include "babel/src/fastpath/RimeDictLoader.h"
#include "babel/src/hotkey/GlobalHotkey.h"
#include "babel/src/inject/ClipboardWriter.h"
#include "babel/src/inject/PasteInjector.h"
#include "babel/src/slowpath/DebounceScheduler.h"
#include "babel/src/slowpath/LlmEngine.h"
#include "babel/src/slowpath/ModelCatalog.h"
#include "babel/src/slowpath/ModelPaths.h"

namespace babel::session {

SessionController::SessionController(QObject *parent) : QObject(parent) {
  m_pollTimer = new QTimer(this);
  m_pollTimer->setInterval(30);
  connect(m_pollTimer, &QTimer::timeout, this, &SessionController::pollSlowPath);
}

SessionController::~SessionController() {
  if (m_globalHotkey) {
    m_globalHotkey->unregisterHotkey();
  }
}

namespace {

/// 002-lattice-dict-model-switch（T011）：打开/建立约定词库 sqlite3 连接 →
/// ensureDictionarySchema() → RimeDictLoader 扫描约定目录写入 →
/// loadAllDictionaryEntries() 读取全部条目；目录为空或全部文件解析失败（条目数
/// 为 0）时回退 builtinSeedDictionary()（FR-005，data-model.md §5）。
std::vector<babel::fastpath::DictionaryEntry> loadProductionDictionaryEntries() {
  const auto dictDir = babel::fastpath::DictionaryPaths::conventionalDictionaryDirectory();
  std::error_code ec;
  std::filesystem::create_directories(dictDir, ec);
  if (ec) {
    spdlog::error("SessionController: 创建约定词库目录失败 {}: {}", dictDir.string(), ec.message());
  }

  // 词典 sqlite3 索引数据库与约定词库目录同级（内部实现细节，宪章原则 IV）。
  const std::filesystem::path dbPath = dictDir.parent_path() / "dictionary.sqlite3";

  std::vector<babel::fastpath::DictionaryEntry> entries;
  sqlite3 *db = nullptr;
  if (sqlite3_open(dbPath.string().c_str(), &db) == SQLITE_OK && db != nullptr &&
      babel::fastpath::ensureDictionarySchema(db)) {
    babel::fastpath::RimeDictLoader::loadDictionaryDirectory(db, dictDir);
    entries = babel::fastpath::loadAllDictionaryEntries(db);
  } else {
    spdlog::error("SessionController: 打开词典 sqlite3 连接/建表失败（{}）", dbPath.string());
  }
  if (db) {
    sqlite3_close(db);
  }

  if (entries.empty()) {
    spdlog::warn(
        "SessionController: 约定词库目录为空或全部文件解析失败，回退 builtinSeedDictionary()（FR-005 最后兜底）");
    entries = babel::fastpath::builtinSeedDictionary();
  } else {
    spdlog::info("SessionController: 已从约定词库目录加载 {} 条真实词库条目（{}）", entries.size(),
                 dictDir.string());
  }
  return entries;
}

/// bugfix: english-word-pinyin-misdetection 候选方向 1 —— 加载随包分发的高频
/// 英文常用词表（`main.cpp` `deployBundledCommonEnglishWordsIfNeeded()` 已在
/// 首次启动时部署到约定词库目录），供 `FastCorrector` 在拼音匹配管线之前拦截
/// 合法英文常用词。文件缺失时返回空词表（`EnglishWordList::loadFromFile()` 静
/// 默兜底），不中断主流程——此时 FastCorrector 退化为仅依赖候选方向 2 的阈值
/// 收紧覆盖面，而非完全无防护。
babel::fastpath::EnglishWordList loadProductionCommonEnglishWords() {
  const auto path = babel::fastpath::DictionaryPaths::conventionalCommonEnglishWordsFilePath();
  auto wordList = babel::fastpath::EnglishWordList::loadFromFile(path);
  if (wordList.size() == 0) {
    spdlog::warn("SessionController: 高频英文常用词表加载为空（{}），英文单词误判拦截将不生效", path.string());
  } else {
    spdlog::info("SessionController: 已加载 {} 条高频英文常用词（{}）", wordList.size(), path.string());
  }
  return wordList;
}

/// 004-speculative-decoding（T012，contracts/model-catalog-draft-pairing-
/// internal-contract.md 三）：与 SessionController::pairedDraftModelPathForTier()
/// 共享的核心查表逻辑，提取为自由函数以便 switchModel() 后台线程直接调用（不
/// 跨线程访问 SessionController 实例本身，`this` 指针/成员状态均不涉及，纯
/// 静态 ModelCatalog 查表逻辑，线程安全）。
///
/// 事后修订（用户决策）：新增 `speculativeDecodingEnabled` 参数，默认关闭时
/// 恒返回空路径，即使已存在匹配的草稿模型文件——因实测当前实现在本机反而显
/// 著变慢（见 quickstart.md"实测记录"），故改为用户需在设置页面显式开启后才
/// 会实际启用投机解码，而非"检测到草稿模型文件即自动启用"。
std::filesystem::path lookupPairedDraftModelPath(babel::slowpath::ModelDescriptor::TierHint tier,
                                                  bool speculativeDecodingEnabled) {
  if (!speculativeDecodingEnabled) {
    return {};
  }
  if (tier != babel::slowpath::ModelDescriptor::TierHint::Medium &&
      tier != babel::slowpath::ModelDescriptor::TierHint::High) {
    return {};
  }
  const auto neededDraft = babel::slowpath::ModelCatalog::pairedDraftCandidate(tier);
  for (const auto &descriptor : babel::slowpath::ModelCatalog::scan()) {
    if (babel::slowpath::ModelCatalog::classifyDraftCandidateByFileName(descriptor.fileName) == neededDraft) {
      return descriptor.filePath;
    }
  }
  return {};
}

/// 005-learning-tip-generation（T008，data-model.md 一/三.5，contracts/llm-
/// engine-learning-tip-contract.md 三）：`generate(includeLearningTip=true)`
/// 组合输出的解析结果——标准中文译写结果 + 学习提示（若有）+ 是否成功解析出
/// 有效学习提示。
struct ParsedLearningTipOutput {
  QString standardOutput;
  QString learningTip;
  bool learningTipPresent = false;
};

/// 按 `babel::slowpath::LlmEngine::kLearningTipSeparator` 解析
/// `generate(includeLearningTip=true)` 的组合输出（data-model.md 三.5 算法）：
/// 纯字符串处理，不依赖 `LlmEngine`/`SessionController` 任何私有状态，线程
/// 安全，仅在 `wantLearningTip == true` 时调用。
ParsedLearningTipOutput parseLearningTipOutput(const QString &raw) {
  ParsedLearningTipOutput parsed;
  const QString separator = QString::fromUtf8(babel::slowpath::LlmEngine::kLearningTipSeparator);
  const int idx = raw.indexOf(separator);
  if (idx < 0) {
    // 未找到分隔符（FR-004：判定为无法产出有效建议）。
    parsed.standardOutput = raw;
    parsed.learningTipPresent = false;
    return parsed;
  }

  const QString candidateStandard = raw.left(idx).trimmed();
  const QString candidateTip = raw.mid(idx + separator.length()).trimmed();
  if (candidateStandard.isEmpty()) {
    // 畸形输出兜底：分隔符之前的标准中文译写结果为空，整段原文兜底展示，避免
    // 核心译文功能因格式异常而显示为空。
    parsed.standardOutput = raw;
    parsed.learningTipPresent = false;
    return parsed;
  }

  parsed.standardOutput = candidateStandard;
  if (!candidateTip.isEmpty()) {
    parsed.learningTip = candidateTip;
    parsed.learningTipPresent = true;
  } else {
    parsed.learningTipPresent = false;
  }
  return parsed;
}

}  // namespace

void SessionController::bootstrapPlatformDefaults() {
  m_fastCorrector = std::make_unique<babel::fastpath::FastCorrector>(loadProductionDictionaryEntries(),
                                                                       loadProductionCommonEnglishWords());

  const auto defaultModelPath = babel::slowpath::ModelPaths::resolveModelFilePath();
  // 004-speculative-decoding（T013，contracts/llm-engine-speculative-internal-
  // contract.md 四）：默认（低配）档位查表得到草稿模型路径（恒为空路径，
  // FR-005/FR-009），一并传给 LlmEngine 构造函数。
  const auto defaultModelFileName = QString::fromStdString(defaultModelPath.filename().string());
  const auto defaultTier = babel::slowpath::ModelCatalog::classifyTierByFileName(defaultModelFileName);
  const auto defaultDraftModelPath = pairedDraftModelPathForTier(defaultTier);
  auto llmEngine = std::make_shared<babel::slowpath::LlmEngine>(defaultModelPath, defaultDraftModelPath);
  m_modelAvailable = llmEngine->modelAvailable();
  m_llmEngine = std::move(llmEngine);
  m_modelRuntimeState.currentModelPath = defaultModelPath;
  if (m_modelAvailable) {
    m_modelRuntimeState.fallbackHistory.push_back(defaultModelPath);
  }
  emit modelAvailableChanged();
  // 004-speculative-decoding（T023）：默认档位提示文案计算（Low/Unknown 恒为空）。
  updateSpeculativeDecodingNoticeText(defaultTier);

  // 防抖窗口按当前模型档位动态确定（FR-010/FR-011，contracts/debounce-tier-
  // window-internal-contract.md 四"启动调用点"）：默认低配模型恒为 Low/200ms，
  // 与 001/002 既有体验一致；复用 ModelCatalog 分档逻辑，不新增平行判断机制。
  const auto defaultDebounceWindow = babel::slowpath::ModelCatalog::tierDebounceWindow(defaultTier);
  m_debounceScheduler = std::make_unique<babel::slowpath::DebounceScheduler>(
      defaultDebounceWindow, [this](const QString &snapshot) { onSlowPathTriggered(snapshot); });

  m_clipboardWriter = std::make_unique<babel::inject::ClipboardWriter>();
  m_pasteInjector = babel::inject::createPlatformPasteInjector();

  m_globalHotkey = babel::hotkey::createPlatformGlobalHotkey();
  if (m_globalHotkey) {
    const bool hotkeyRegistered =
        m_globalHotkey->registerHotkey(babel::hotkey::HotkeyBinding::defaultBinding(), [this]() {
          // 热键回调运行在平台事件线程上，跨线程安全地切回 Qt 主线程再处理状态变更。
          QMetaObject::invokeMethod(this, "onHotkeyToggled", Qt::QueuedConnection);
        });
    // 契约（global-hotkey-contract.md）MUST NOT 发明用户可见的冲突提示，
    // 此处仅记录内部诊断日志，便于排查"热键无响应"问题（如与系统/其他应用已占用的组合键冲突）。
    if (hotkeyRegistered) {
      spdlog::info("全局热键注册成功（默认组合键）");
    } else {
      spdlog::warn("全局热键注册失败：可能与系统或其他应用已占用的快捷键冲突，浮窗将无法通过热键唤起");
    }

    // 006-paste-fallback-hotkey-feedback（T010 [US2]，FR-005/FR-006/FR-008，
    // contracts/hotkey-notice-contract.md，research.md §2）：紧邻既有
    // hotkeyRegistered 判断分支之后新增托盘图标创建 + 条件通知逻辑。
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
      m_trayIcon = std::make_unique<QSystemTrayIcon>();
      m_trayIcon->setIcon(qApp->style()->standardIcon(QStyle::SP_ComputerIcon));
      m_trayIcon->setToolTip(QStringLiteral("Babel"));
      m_trayIcon->show();  // 常驻，不随通知消失而隐藏（用户显式决策，research.md §2）。

      if (!hotkeyRegistered && !m_hotkeyFailureNoticeShown) {
        m_trayIcon->showMessage(/*title=*/QStringLiteral("Babel"),
                                 /*msg=*/QStringLiteral("全局热键当前不可用，可能与其他应用的快捷键冲突"),
                                 QSystemTrayIcon::Warning);
        m_hotkeyFailureNoticeShown = true;
      }
    } else {
      // 可用性兜底（research.md §2）：返回 false 时 MUST NOT 创建图标、MUST NOT
      // 调用 showMessage()，仅保留既有诊断日志（不崩溃、不抛异常）。
      spdlog::warn("当前桌面环境未提供系统托盘支持，跳过托盘图标与热键失败通知创建");
    }
  } else {
    spdlog::warn("当前平台未提供全局热键实现，浮窗将无法通过热键唤起");
  }

  m_pollTimer->start();
}

void SessionController::setFastCorrector(std::unique_ptr<babel::fastpath::FastCorrector> corrector) {
  m_fastCorrector = std::move(corrector);
  if (!m_imeComposingText.empty()) {
    refreshImeCandidates();
    emit imeCompositionChanged();
  }
}

void SessionController::setSharedFastCorrector(std::shared_ptr<babel::fastpath::FastCorrector> corrector) {
  m_fastCorrector = std::move(corrector);
  if (!m_imeComposingText.empty()) {
    refreshImeCandidates();
    emit imeCompositionChanged();
  }
}

void SessionController::setDebounceScheduler(std::unique_ptr<babel::slowpath::DebounceScheduler> scheduler) {
  m_debounceScheduler = std::move(scheduler);
}

void SessionController::setLlmEngine(std::shared_ptr<babel::slowpath::LlmEngine> engine) {
  m_modelAvailable = engine && engine->modelAvailable();
  m_llmEngine = std::move(engine);
  emit modelAvailableChanged();
}

void SessionController::setClipboardWriter(std::unique_ptr<babel::inject::ClipboardWriter> writer) {
  m_clipboardWriter = std::move(writer);
}

void SessionController::setPasteInjector(std::unique_ptr<babel::inject::PasteInjector> injector) {
  m_pasteInjector = std::move(injector);
}

void SessionController::setGlobalHotkey(std::unique_ptr<babel::hotkey::GlobalHotkey> hotkey) {
  if (m_globalHotkey) {
    m_globalHotkey->unregisterHotkey();
  }
  m_globalHotkey = std::move(hotkey);
}

QString SessionController::currentModelName() const {
  if (m_modelRuntimeState.currentModelPath.empty()) {
    return QString();
  }
  return QString::fromStdString(m_modelRuntimeState.currentModelPath.filename().string());
}

QVariantList SessionController::availableModels() const {
  QVariantList list;
  for (const auto &descriptor : babel::slowpath::ModelCatalog::scan()) {
    QVariantMap entry;
    entry[QStringLiteral("filePath")] = QString::fromStdString(descriptor.filePath.string());
    entry[QStringLiteral("fileName")] = descriptor.fileName;
    entry[QStringLiteral("sizeBytes")] = static_cast<qlonglong>(descriptor.sizeBytes);
    QString tierStr;
    switch (descriptor.tierHint) {
      case babel::slowpath::ModelDescriptor::TierHint::Low:
        tierStr = QStringLiteral("Low");
        break;
      case babel::slowpath::ModelDescriptor::TierHint::Medium:
        tierStr = QStringLiteral("Medium");
        break;
      case babel::slowpath::ModelDescriptor::TierHint::High:
        tierStr = QStringLiteral("High");
        break;
      case babel::slowpath::ModelDescriptor::TierHint::Unknown:
        tierStr = QStringLiteral("Unknown");
        break;
    }
    entry[QStringLiteral("tierHint")] = tierStr;
    entry[QStringLiteral("availability")] =
        descriptor.availability == babel::slowpath::ModelDescriptor::Availability::KnownUnloadable
            ? QStringLiteral("KnownUnloadable")
            : (descriptor.availability == babel::slowpath::ModelDescriptor::Availability::Verified
                   ? QStringLiteral("Verified")
                   : QStringLiteral("Unverified"));
    list.push_back(entry);
  }
  return list;
}

std::vector<babel::slowpath::RecommendedModelProfile> SessionController::recommendedProfiles() const {
  return babel::slowpath::ModelCatalog::recommendedProfiles();
}

QVariantList SessionController::recommendedProfilesVariant() const {
  QVariantList list;
  for (const auto &profile : recommendedProfiles()) {
    QVariantMap entry;
    QString tierStr;
    switch (profile.tier) {
      case babel::slowpath::RecommendedModelProfile::Tier::Low:
        tierStr = QStringLiteral("Low");
        break;
      case babel::slowpath::RecommendedModelProfile::Tier::Medium:
        tierStr = QStringLiteral("Medium");
        break;
      case babel::slowpath::RecommendedModelProfile::Tier::High:
        tierStr = QStringLiteral("High");
        break;
    }
    entry[QStringLiteral("tier")] = tierStr;
    entry[QStringLiteral("modelName")] = profile.modelName;
    entry[QStringLiteral("quantization")] = profile.quantization;
    entry[QStringLiteral("approxSizeDescription")] = profile.approxSizeDescription;
    entry[QStringLiteral("targetHardwareDescription")] = profile.targetHardwareDescription;
    list.push_back(entry);
  }
  return list;
}

std::vector<babel::slowpath::RecommendedDraftModelProfile> SessionController::recommendedDraftProfiles() const {
  // 004-speculative-decoding（T018，contracts/qml-cpp-session-interface-
  // increment.md 一）：直接转发 ModelCatalog::recommendedDraftProfiles()。
  return babel::slowpath::ModelCatalog::recommendedDraftProfiles();
}

QVariantList SessionController::recommendedDraftProfilesVariant() const {
  QVariantList list;
  for (const auto &profile : recommendedDraftProfiles()) {
    QVariantMap entry;
    QString sizeStr;
    switch (profile.size) {
      case babel::slowpath::ModelDescriptor::DraftCandidate::Size0_5B:
        sizeStr = QStringLiteral("Size0_5B");
        break;
      case babel::slowpath::ModelDescriptor::DraftCandidate::Size1_5B:
        sizeStr = QStringLiteral("Size1_5B");
        break;
      case babel::slowpath::ModelDescriptor::DraftCandidate::None:
      default:
        sizeStr = QStringLiteral("None");
        break;
    }
    entry[QStringLiteral("size")] = sizeStr;
    entry[QStringLiteral("modelName")] = profile.modelName;
    entry[QStringLiteral("quantization")] = profile.quantization;
    entry[QStringLiteral("approxSizeDescription")] = profile.approxSizeDescription;
    list.push_back(entry);
  }
  return list;
}

std::filesystem::path SessionController::pairedDraftModelPathForTier(
    babel::slowpath::ModelDescriptor::TierHint tier) const {
  // 004-speculative-decoding（T012，contracts/model-catalog-draft-pairing-
  // internal-contract.md 三，FR-005/FR-009）：转发匿名命名空间内与 switchModel()
  // 后台线程共享的核心查表逻辑，避免重复定义（Low/Unknown 档位或
  // m_speculativeDecodingEnabled == false 时恒返回空路径，不调用
  // ModelCatalog::scan()，不产生任何额外文件系统开销）。
  return lookupPairedDraftModelPath(tier, m_speculativeDecodingEnabled);
}

void SessionController::updateSpeculativeDecodingNoticeText(babel::slowpath::ModelDescriptor::TierHint tier) {
  // 004-speculative-decoding（T023，data-model.md 三/四）：Low/Unknown 恒为空
  // 字符串（FR-009，不展示任何提示）。
  //
  // 事后修订（用户决策）：Medium/High 档位下，提示文案需先区分"实验性功能开关
  // 是否已开启"（m_speculativeDecodingEnabled），再区分"开启后是否已配置对应
  // 草稿模型文件"——两者分别对应不同的用户行动指引（前者需去设置页面开启开关，
  // 后者需去下载对应草稿模型文件），故此处不能直接调用会因开关关闭而恒返回
  // 空路径的 pairedDraftModelPathForTier()，须分别判断。
  QString noticeText;
  if (tier == babel::slowpath::ModelDescriptor::TierHint::Medium ||
      tier == babel::slowpath::ModelDescriptor::TierHint::High) {
    if (!m_speculativeDecodingEnabled) {
      noticeText = QStringLiteral("投机解码为实验性功能，默认未启用（可在本页面开启尝试）");
    } else {
      const auto draftPath = pairedDraftModelPathForTier(tier);
      if (draftPath.empty()) {
        noticeText = QStringLiteral("已开启投机解码，但未检测到匹配的草稿模型文件，当前仍使用普通生成路径");
      }
      // 已配置时 noticeText 保持为空字符串（无需提示，`data-model.md` 四已注明
      // "可选地展示正向提示"，本实现选择不展示以保持设置页面简洁）。
    }
  }
  if (noticeText != m_speculativeDecodingNoticeText) {
    m_speculativeDecodingNoticeText = noticeText;
    emit speculativeDecodingNoticeTextChanged();
  }
}

void SessionController::setSpeculativeDecodingEnabled(bool enabled) {
  if (m_speculativeDecodingEnabled == enabled) {
    return;
  }
  m_speculativeDecodingEnabled = enabled;
  emit speculativeDecodingEnabledChanged();

  // 立即按新开关状态重新计算当前档位的提示文案；若当前已有模型成功加载，
  // 复用既有 switchModel() 热重载流程对当前模型路径"重新加载自己"，使开关
  // 状态对下一次慢流生成立即生效（而非要求用户手动再切换一次模型）。
  const auto currentFileName = QString::fromStdString(m_modelRuntimeState.currentModelPath.filename().string());
  const auto currentTier = babel::slowpath::ModelCatalog::classifyTierByFileName(currentFileName);
  updateSpeculativeDecodingNoticeText(currentTier);
  if (m_modelAvailable && !m_modelRuntimeState.currentModelPath.empty()) {
    switchModel(QString::fromStdString(m_modelRuntimeState.currentModelPath.string()));
  }
}

void SessionController::setLearningTipEnabled(bool enabled) {
  if (m_learningTipEnabled == enabled) {
    return;
  }
  m_learningTipEnabled = enabled;
  emit learningTipEnabledChanged();

  // FR-008："MUST 立即...不等待下一轮生成完成"：当且仅当切换为 false 且当前
  // 已展示内容时，立即清空已展示的学习提示内容；开启（true）时不产生任何立即
  // 副作用，气泡内容仍需等待下一轮慢流生成完成才会出现。
  if (!enabled && m_learningTipVisible) {
    m_learningTipText = QString();
    m_learningTipVisible = false;
    emit learningTipTextChanged();
    emit learningTipVisibleChanged();
  }
}


void SessionController::openSettings() {
  m_settingsVisible = true;
  emit settingsVisibleChanged();
}

void SessionController::closeSettings() {
  m_settingsVisible = false;
  emit settingsVisibleChanged();
}

void SessionController::switchModel(const QString &filePath) {
  // 契约（qml-cpp-session-interface.md §五）：同一时刻只会有一次切换在进行，
  // 切换中再次调用 MUST 被忽略（简单起见选择忽略而非排队，不改变外部可观察
  // 行为——"同一时刻只会有一次切换在进行"本身才是契约要求）。
  if (m_modelRuntimeState.isSwitching) {
    spdlog::warn("SessionController::switchModel() 调用被忽略：已有切换在进行中（{}）", filePath.toStdString());
    return;
  }
  m_modelRuntimeState.isSwitching = true;
  emit modelSwitchingChanged();

  const std::filesystem::path targetPath(filePath.toStdString());
  const QString originalFileName = QString::fromStdString(targetPath.filename().string());
  // 级联回退候选链（research.md §8，FR-013）：此次应用运行期间已知成功加载过
  // 的模型路径（按时间倒序尝试），最终追加低配默认模型兜底。
  std::vector<std::filesystem::path> fallbackCandidates(m_modelRuntimeState.fallbackHistory.rbegin(),
                                                          m_modelRuntimeState.fallbackHistory.rend());
  const auto defaultModelPath = babel::slowpath::ModelPaths::resolveModelFilePath();
  if (std::find(fallbackCandidates.begin(), fallbackCandidates.end(), defaultModelPath) ==
      fallbackCandidates.end()) {
    fallbackCandidates.push_back(defaultModelPath);
  }

  QPointer<SessionController> self(this);
  const bool speculativeDecodingEnabled = m_speculativeDecodingEnabled;
  std::thread([self, targetPath, originalFileName, fallbackCandidates, speculativeDecodingEnabled]() {
    // 004-speculative-decoding（T014，contracts/llm-engine-speculative-internal-
    // contract.md 四）：对初次尝试加载的 targetPath 与级联回退候选分别查表得到
    // 草稿模型路径一并传给 LlmEngine 构造函数；查表仅依赖静态 ModelCatalog 方法
    // （lookupPairedDraftModelPath()，见本文件匿名命名空间），不跨线程访问
    // SessionController 实例本身——`speculativeDecodingEnabled` 已在主线程按值
    // 拷贝进捕获列表，而非在本线程读取 `self->m_speculativeDecodingEnabled`。
    const auto targetFileName = QString::fromStdString(targetPath.filename().string());
    const auto targetTier = babel::slowpath::ModelCatalog::classifyTierByFileName(targetFileName);
    const auto targetDraftPath = lookupPairedDraftModelPath(targetTier, speculativeDecodingEnabled);
    auto newEngine = std::make_shared<babel::slowpath::LlmEngine>(targetPath, targetDraftPath);
    bool success = newEngine->modelAvailable();
    std::filesystem::path finalPath = targetPath;
    QString noticeText;

    if (!success) {
      for (const auto &candidatePath : fallbackCandidates) {
        if (candidatePath == targetPath) {
          continue;
        }
        const auto candidateFileName0 = QString::fromStdString(candidatePath.filename().string());
        const auto candidateTier = babel::slowpath::ModelCatalog::classifyTierByFileName(candidateFileName0);
        const auto candidateDraftPath = lookupPairedDraftModelPath(candidateTier, speculativeDecodingEnabled);
        auto candidateEngine = std::make_shared<babel::slowpath::LlmEngine>(candidatePath, candidateDraftPath);
        if (candidateEngine->modelAvailable()) {
          newEngine = candidateEngine;
          success = true;
          finalPath = candidatePath;
          const QString candidateFileName = QString::fromStdString(candidatePath.filename().string());
          // FR-013 原文模板文案。
          noticeText = QStringLiteral("模型 %1 当前不可用，已自动切换回 %2 继续使用")
                           .arg(originalFileName, candidateFileName);
          break;
        }
      }
    }

    if (!self) {
      return;
    }
    QMetaObject::invokeMethod(
        self.data(),
        [self, newEngine, success, finalPath, noticeText]() {
          if (!self) {
            return;
          }
          self->applyModelSwitchResult(newEngine, success, success ? finalPath : std::filesystem::path{},
                                        noticeText);
        },
        Qt::QueuedConnection);
  }).detach();
}

void SessionController::applyModelSwitchResult(std::shared_ptr<babel::slowpath::LlmEngine> engine, bool success,
                                                const std::filesystem::path &finalModelPath,
                                                const QString &noticeText) {
  m_llmEngine = std::move(engine);
  m_modelAvailable = success;
  if (success) {
    m_modelRuntimeState.currentModelPath = finalModelPath;
    const auto &history = m_modelRuntimeState.fallbackHistory;
    if (std::find(history.begin(), history.end(), finalModelPath) == history.end()) {
      m_modelRuntimeState.fallbackHistory.push_back(finalModelPath);
    }
    // 热切换完成调用点（contracts/debounce-tier-window-internal-contract.md
    // 四）：按新模型所属档位同步调整防抖窗口时长；success == false 分支 MUST
    // NOT 调用该流程。测试（如 SwitchModelToValidModelUpdatesStateAndEmits-
    // Completion）经 setLlmEngine() 直接构造 SessionController 且未调用
    // setDebounceScheduler()，此时 m_debounceScheduler 为 nullptr，须守卫。
    if (m_debounceScheduler) {
      const auto finalModelFileName = QString::fromStdString(finalModelPath.filename().string());
      const auto tier = babel::slowpath::ModelCatalog::classifyTierByFileName(finalModelFileName);
      m_debounceScheduler->setDebounceWindow(babel::slowpath::ModelCatalog::tierDebounceWindow(tier));
    }
    // 004-speculative-decoding（T023，data-model.md 三/四，Edge Cases 第一条）：
    // 切换成功后按新模型所属档位重新计算投机解码提示文案，确保切换档位后自动
    // 重新匹配、不沿用旧档位状态。
    {
      const auto finalModelFileName = QString::fromStdString(finalModelPath.filename().string());
      const auto tier = babel::slowpath::ModelCatalog::classifyTierByFileName(finalModelFileName);
      updateSpeculativeDecodingNoticeText(tier);
    }
  }
  m_modelRuntimeState.lastFallbackNotice = noticeText;
  m_modelRuntimeState.isSwitching = false;

  emit modelSwitchingChanged();
  emit modelAvailableChanged();
  emit currentModelNameChanged();
  emit fallbackNoticeTextChanged();
  if (!noticeText.isEmpty()) {
    emit modelFallbackTriggered(noticeText);
  }
  emit modelSwitchCompleted(success, currentModelName());
}

QString SessionController::outputPreviewState() const {
  switch (m_outputPreview.generationState) {
    case GenerationState::Idle:
      return QStringLiteral("Idle");
    case GenerationState::Debouncing:
      return QStringLiteral("Debouncing");
    case GenerationState::Generating:
      return QStringLiteral("Generating");
    case GenerationState::Ready:
      return QStringLiteral("Ready");
    case GenerationState::Stale:
      return QStringLiteral("Stale");
  }
  return QStringLiteral("Idle");
}

void SessionController::setState(FloatingSessionState next) { m_state = next; }

void SessionController::resetSessionData() {
  m_rawDraft = RawDraftText{};
  m_normalizedCandidate = NormalizedCandidateText{};
  m_outputPreview = StandardOutputPreview{};
  m_manualPasteHintVisible = false;
  // 005-learning-tip-generation（T010，research.md §2，data-model.md 三.3）：
  // 清空学习提示字段，避免跨会话残留上一次会话的英文建议内容。
  m_learningTipText = QString();
  m_learningTipVisible = false;
  clearImeBuffersOnly();
  emit rawInputSlotTextChanged();
  emit currentCandidatesChanged();
  emit outputPreviewTextChanged();
  emit outputPreviewStateChanged();
  emit manualPasteHintVisibleChanged();
  emit learningTipTextChanged();
  emit learningTipVisibleChanged();
}

void SessionController::onHotkeyToggled() {
  // 诊断日志：确认热键按下事件确实从平台层传递到此处（排查"注册成功但无响应"问题）。
  spdlog::info("收到全局热键触发回调，当前会话状态 = {}", static_cast<int>(m_state));
  if (m_state == FloatingSessionState::Hidden) {
    m_targetFocus = babel::focus::captureCurrentFocus();
    resetSessionData();
    setState(m_modelAvailable ? FloatingSessionState::Invoked : FloatingSessionState::ModelUnavailable);
    emit sessionInvoked();
  } else {
    cancel();
  }
}

void SessionController::submitKeystrokes(const QString &text, int cursorPosition) {
  // 010: 解除 FloatingSessionState::Hidden 提前 return，使主窗口测试台、独立浮窗与 IMKit 共用同一快慢流处理管线
  m_rawDraft.content = text;
  m_rawDraft.lastKeystrokeAt = std::chrono::system_clock::now();

  const int effectiveCursor =
      (cursorPosition < 0) ? static_cast<int>(text.size())
                           : std::clamp(cursorPosition, 0, static_cast<int>(text.size()));

  const babel::fastpath::PinyinLattice lattice =
      m_fastCorrector ? m_fastCorrector->buildLattice(text, effectiveCursor)
                      : babel::fastpath::PinyinLattice{};
  m_normalizedCandidate.content = m_fastCorrector ? lattice.toDisplayText() : text;
  m_normalizedCandidate.lattice = lattice;
  m_normalizedCandidate.updatedAt = std::chrono::system_clock::now();
  emit rawInputSlotTextChanged();
  emit currentCandidatesChanged();

  // T022（research.md §6，FR-008）：对每个存在真实歧义的格位输出开发诊断日志
  if (m_fastCorrector) {
    for (const auto &cell : lattice.cells) {
      if (!cell.isAmbiguous()) {
        continue;
      }
      QStringList parts;
      for (const auto &candidate : cell.candidates) {
        parts << QStringLiteral("%1:%2").arg(candidate.surfaceForm).arg(candidate.normalizedWeight, 0, 'f', 2);
      }
      spdlog::debug("[Lattice] pos={} token={} candidates=[{}]", cell.tokenIndex,
                    cell.originalToken.toStdString(), parts.join(QStringLiteral(", ")).toStdString());
    }
  }

  if (m_state == FloatingSessionState::Invoked) {
    setState(FloatingSessionState::Editing);
  }

  if (text.isEmpty()) {
    m_outputPreview = StandardOutputPreview{};
    m_learningTipText = QString();
    m_learningTipVisible = false;
    emit outputPreviewTextChanged();
    emit outputPreviewStateChanged();
    emit learningTipTextChanged();
    emit learningTipVisibleChanged();
    return;
  }

  if (m_modelAvailable && m_debounceScheduler) {
    // FR-007：转交带 ⟦候选|权重⟧ 标注的提示文本供慢流结合上下文消歧
    const QString slowPathInput = m_fastCorrector ? lattice.toAnnotatedPromptText() : text;
    m_debounceScheduler->onInputChanged(slowPathInput);
    m_outputPreview.generationState = m_debounceScheduler->state();
    emit outputPreviewStateChanged();
  }
}

QVariantList SessionController::currentCandidates() const {
  QVariantList list;
  const auto &lattice = m_normalizedCandidate.lattice;
  if (lattice.currentTokenIndex < 0 ||
      lattice.currentTokenIndex >= static_cast<int>(lattice.cells.size())) {
    return list;
  }
  const auto &cell = lattice.cells[static_cast<std::size_t>(lattice.currentTokenIndex)];
  if (cell.candidates.empty() ||
      (cell.candidates.size() == 1 &&
       cell.candidates.front().source == babel::fastpath::CandidateEntry::Source::Passthrough)) {
    return list;
  }

  const int count = std::min(kImeCandidatePageSize, static_cast<int>(cell.candidates.size()));
  for (int i = 0; i < count; ++i) {
    QVariantMap item;
    item.insert(QStringLiteral("number"), i + 1);
    item.insert(QStringLiteral("text"), cell.candidates[static_cast<std::size_t>(i)].surfaceForm);
    list.push_back(std::move(item));
  }
  return list;
}

void SessionController::selectCandidate(int number) {
  if (number < 1 || number > kImeCandidatePageSize) {
    return;
  }
  const auto &lattice = m_normalizedCandidate.lattice;
  if (lattice.currentTokenIndex < 0 ||
      lattice.currentTokenIndex >= static_cast<int>(lattice.cells.size())) {
    return;
  }
  const auto &cell = lattice.cells[static_cast<std::size_t>(lattice.currentTokenIndex)];
  if (cell.candidates.size() == 1 &&
      cell.candidates.front().source == babel::fastpath::CandidateEntry::Source::Passthrough) {
    return;
  }
  const std::size_t candIdx = static_cast<std::size_t>(number - 1);
  if (candIdx >= cell.candidates.size()) {
    return;
  }

  const QString raw = m_rawDraft.content;
  if (cell.tokenStart < 0 || cell.tokenEnd < cell.tokenStart || cell.tokenEnd > raw.size()) {
    return;
  }

  const QString selected = cell.candidates[candIdx].surfaceForm;
  const QString prefix = raw.left(cell.tokenStart);
  const QString suffix = raw.mid(cell.tokenEnd);
  const bool needSpace =
      suffix.isEmpty() || !babel::fastpath::FastCorrector::isWordBoundaryDelimiter(suffix[0]);
  const QString spacer = needSpace ? QStringLiteral(" ") : QString();
  const QString newText = prefix + selected + spacer + suffix;
  const int newCursor = static_cast<int>(prefix.size() + selected.size() + spacer.size());

  submitKeystrokes(newText, newCursor);
  emit candidateReplacementReady(newText, newCursor);
}

void SessionController::setMainWindowVisible(bool visible) {
  if (m_mainWindowVisible == visible) {
    return;
  }
  m_mainWindowVisible = visible;
  emit mainWindowVisibleChanged();
}

void SessionController::requestShowMainWindow() {
  if (!m_mainWindowVisible) {
    m_mainWindowVisible = true;
    emit mainWindowVisibleChanged();
  }
  emit mainWindowActivateRequested();
}

void SessionController::confirmWorkbench() {
  QString resolved;
  if (m_outputPreview.generationState == GenerationState::Ready && !m_outputPreview.content.isEmpty()) {
    resolved = m_outputPreview.content;
  } else if (!m_normalizedCandidate.content.isEmpty()) {
    resolved = m_normalizedCandidate.content;
  } else {
    resolved = m_rawDraft.content;
  }

  if (m_clipboardWriter && !resolved.isEmpty()) {
    m_clipboardWriter->write(resolved);
  }
  if (!resolved.isEmpty()) {
    m_workbenchCommittedText = resolved;
    m_workbenchHistory.prepend(resolved);
  }
  resetSessionData();
  if (!resolved.isEmpty()) {
    emit workbenchCommittedTextChanged();
  }
}

void SessionController::clearWorkbenchHistory() {
  if (m_workbenchCommittedText.isEmpty() && m_workbenchHistory.isEmpty()) {
    return;
  }
  m_workbenchCommittedText.clear();
  m_workbenchHistory.clear();
  emit workbenchCommittedTextChanged();
}

void SessionController::pollSlowPath() {
  if (!m_debounceScheduler) {
    return;
  }
  const auto before = m_debounceScheduler->state();
  m_debounceScheduler->tick();
  const auto after = m_debounceScheduler->state();
  if (before != after) {
    m_outputPreview.generationState = after;
    emit outputPreviewStateChanged();
  }
}

void SessionController::onSlowPathTriggered(const QString &inputSnapshot) {
  m_outputPreview.generationState = babel::session::GenerationState::Generating;
  m_outputPreview.requestedAt = std::chrono::system_clock::now();
  emit outputPreviewStateChanged();

  if (!m_modelAvailable || !m_llmEngine) {
    // 不应到达（modelAvailable=false 时不驱动慢流，见 bootstrapPlatformDefaults()/
    // submitKeystrokes() 的 m_modelAvailable 判定），此处仅作防御性处理。
    if (m_debounceScheduler) {
      m_debounceScheduler->markGenerationComplete();
    }
    return;
  }

  // 在后台线程执行推理，避免阻塞 UI 线程；结果通过 QueuedConnection 回传主线程，
  // 并以 QPointer 守护 SessionController 可能已被销毁（如浮窗已关闭/应用退出）的情况。
  // 002-lattice-dict-model-switch（research.md §8）：按值捕获 shared_ptr 拷贝
  // （而非裸指针），使该 LlmEngine 实例的生命周期由"是否仍有引用持有"决定，
  // 避免 switchModel() 热切换时旧实例被提前析构导致 use-after-free。
  std::shared_ptr<babel::slowpath::LlmEngine> engine = m_llmEngine;
  QPointer<SessionController> self(this);

  // 005-learning-tip-generation（T009，data-model.md 三.4/四，FR-008/FR-009）：
  // 在启动后台线程**之前**（主线程）计算是否请求学习提示——"开关开启 AND
  // 当前档位为中/高配"，低配/未知档位恒为 false，与开关状态无关（FR-009），
  // 不新增独立查表函数，内联布尔表达式。
  const auto currentTier =
      babel::slowpath::ModelCatalog::classifyTierByFileName(QString::fromStdString(
          m_modelRuntimeState.currentModelPath.filename().string()));
  const bool wantLearningTip =
      m_learningTipEnabled && (currentTier == babel::slowpath::ModelDescriptor::TierHint::Medium ||
                                currentTier == babel::slowpath::ModelDescriptor::TierHint::High);

  std::thread([self, engine, inputSnapshot, wantLearningTip]() {
    const QString generated = engine->generate(inputSnapshot, wantLearningTip);
    if (!self) {
      return;
    }
    // 005-learning-tip-generation（T009，data-model.md 三.4）：wantLearningTip
    // 为 true 时在同一后台线程内调用 parseLearningTipOutput()（纯函数、线程
    // 安全）切分双段输出；为 false 时标准输出即整段 generated，不涉及学习提示。
    QString standardOutput = generated;
    QString learningTip;
    bool learningTipPresent = false;
    if (wantLearningTip) {
      const ParsedLearningTipOutput parsed = parseLearningTipOutput(generated);
      standardOutput = parsed.standardOutput;
      learningTip = parsed.learningTip;
      learningTipPresent = parsed.learningTipPresent;
    }
    QMetaObject::invokeMethod(
        self.data(),
        [self, standardOutput, learningTip, learningTipPresent]() {
          if (!self) {
            return;
          }
          self->m_outputPreview.content = standardOutput;
          self->m_outputPreview.readyAt = std::chrono::system_clock::now();
          self->m_learningTipText = learningTipPresent ? learningTip : QString();
          self->m_learningTipVisible = learningTipPresent;
          if (self->m_debounceScheduler) {
            self->m_debounceScheduler->markGenerationComplete();
            self->m_outputPreview.generationState = self->m_debounceScheduler->state();
          } else {
            self->m_outputPreview.generationState = babel::session::GenerationState::Ready;
          }
          emit self->outputPreviewTextChanged();
          emit self->outputPreviewStateChanged();
          emit self->learningTipTextChanged();
          emit self->learningTipVisibleChanged();
        },
        Qt::QueuedConnection);
  }).detach();
}

void SessionController::confirm() {
  if (m_state == FloatingSessionState::Hidden) {
    return;
  }
  if (m_clipboardWriter) {
    m_clipboardWriter->write(m_outputPreview.content);
  }

  // 006-paste-fallback-hotkey-feedback（FR-001，contracts/target-focus-
  // validity-contract.md，data-model.md 三.1）：在调用 attemptPaste() 之前先
  // 判断目标窗口是否仍是系统当前焦点；已失效时 MUST NOT 仍尝试模拟粘贴
  // （FR-004 风险防范），直接复用既有"非 Succeeded"统一降级分支（不新增
  // InjectionOutcome 枚举取值）。
  const bool targetStillValid = !m_pasteInjector || m_pasteInjector->isTargetFocusStillValid(m_targetFocus);

  babel::inject::InjectionOutcome outcome = babel::inject::InjectionOutcome::OtherFailure;
  if (targetStillValid && m_pasteInjector) {
    outcome = m_pasteInjector->attemptPaste(m_targetFocus).outcome;
  }

  if (outcome == babel::inject::InjectionOutcome::Succeeded) {
    // 成功路径：浮窗正常关闭，不展示额外提示（contracts/injection-outcome-contract.md）。
    m_manualPasteHintVisible = false;
    emit manualPasteHintVisibleChanged();
    setState(FloatingSessionState::Confirmed);
    emit sessionClosed(CloseReason::Confirmed);
    setState(FloatingSessionState::Hidden);
  } else {
    // 非 Succeeded（UnsupportedEnvironment/PermissionDenied/OtherFailure）：
    // MUST 统一展示"已复制到剪贴板，请手动粘贴"，不区分具体 outcome（FR-009/FR-012）。
    // 浮窗保持可见以便用户看到提示，由用户按 Esc/再次触发热键（cancel()）关闭。
    m_manualPasteHintVisible = true;
    emit manualPasteHintVisibleChanged();
    setState(FloatingSessionState::Confirmed);
  }
}

void SessionController::cancel() {
  if (m_state == FloatingSessionState::Hidden) {
    return;
  }
  setState(FloatingSessionState::Cancelled);
  emit sessionClosed(CloseReason::Cancelled);
  resetSessionData();
  setState(FloatingSessionState::Hidden);
}

namespace {

void popLastUtf8Char(std::string &utf8) {
  while (!utf8.empty()) {
    const unsigned char last = static_cast<unsigned char>(utf8.back());
    utf8.pop_back();
    if ((last & 0xC0) != 0x80) {
      break;
    }
  }
}

bool isPureAsciiLatinToken(const QString &qToken) {
  if (qToken.isEmpty()) {
    return false;
  }
  bool hasAlpha = false;
  for (const QChar ch : qToken) {
    const ushort uc = ch.unicode();
    if ((uc >= 'a' && uc <= 'z') || (uc >= 'A' && uc <= 'Z')) {
      hasAlpha = true;
    } else if (uc != '\'') {
      return false;
    }
  }
  return hasAlpha;
}

std::string toLowerAsciiCopy(const std::string &s) {
  std::string out(s.size(), '\0');
  std::transform(s.begin(), s.end(), out.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return out;
}

}  // namespace

QString SessionController::composingPreeditText() const { return QString::fromStdString(m_imeComposingText); }

QStringList SessionController::candidateList() const {
  QStringList list;
  const int pages = totalImePages();
  if (pages <= 0) {
    return list;
  }
  const int safePage = std::clamp(m_imeCurrentPage, 0, pages - 1);
  const std::size_t startIdx = static_cast<std::size_t>(safePage) * kImeCandidatePageSize;
  const std::size_t endIdx = std::min(startIdx + kImeCandidatePageSize, m_imeAllCandidates.size());
  for (std::size_t i = startIdx; i < endIdx; ++i) {
    list.push_back(QString::fromStdString(m_imeAllCandidates[i].surfaceForm));
  }
  return list;
}

int SessionController::candidatePageIndex() const {
  const int pages = totalImePages();
  return (pages > 0) ? std::clamp(m_imeCurrentPage, 0, pages - 1) : 0;
}

int SessionController::candidateTotalPages() const { return totalImePages(); }

void SessionController::clearImeBuffersOnly() {
  const bool hadState = !m_imeComposingText.empty() || !m_imeHistoryStack.empty() || !m_imeAllCandidates.empty();
  m_imeComposingText.clear();
  m_imeHistoryStack.clear();
  m_imeAllCandidates.clear();
  m_imeTrailingWordStartByte = 0;
  m_imeCurrentPage = 0;
  if (hadState) {
    emit imeCompositionChanged();
  }
}

void SessionController::resetImeSession() {
  const bool hadSessionContent = !m_imeComposingText.empty() || !m_imeHistoryStack.empty() ||
                                 !m_imeAllCandidates.empty() || !m_rawDraft.content.isEmpty() ||
                                 !m_outputPreview.content.isEmpty();
  clearImeBuffersOnly();
  if (hadSessionContent) {
    m_rawDraft = RawDraftText{};
    m_normalizedCandidate = NormalizedCandidateText{};
    m_outputPreview = StandardOutputPreview{};
    m_learningTipText = QString();
    m_learningTipVisible = false;
    emit rawInputSlotTextChanged();
    emit currentCandidatesChanged();
    emit outputPreviewTextChanged();
    emit outputPreviewStateChanged();
    emit learningTipTextChanged();
    emit learningTipVisibleChanged();
    spdlog::debug("[IME] resetImeSession cleared active composition and shared session preview");
  }
}

void SessionController::syncImeComposingPipeline() {
  const QString qBuffer = QString::fromStdString(m_imeComposingText);
  submitKeystrokes(qBuffer, static_cast<int>(qBuffer.size()));
  refreshImeCandidates();
  emit imeCompositionChanged();
}

void SessionController::refreshImeCandidates() {
  m_imeAllCandidates.clear();
  m_imeTrailingWordStartByte = 0;

  if (m_imeComposingText.empty()) {
    m_imeCurrentPage = 0;
    return;
  }

  const QString qText = QString::fromStdString(m_imeComposingText);
  int idx = static_cast<int>(qText.size()) - 1;
  while (idx >= 0 && !babel::fastpath::FastCorrector::isWordBoundaryDelimiter(qText[idx])) {
    --idx;
  }
  const int tokenCharStart = idx + 1;
  const QString trailingQ = qText.mid(tokenCharStart);
  m_imeTrailingWordStartByte = static_cast<std::size_t>(qText.left(tokenCharStart).toUtf8().size());

  if (!isPureAsciiLatinToken(trailingQ)) {
    m_imeCurrentPage = 0;
    return;
  }

  const std::string trailingAscii = trailingQ.toStdString();
  const std::string lowerTrailing = toLowerAsciiCopy(trailingAscii);

  if (!m_fastCorrector) {
    m_imeAllCandidates.push_back(babel::fastpath::ImeCandidate{trailingAscii, trailingAscii.size(), 1.0});
    m_imeCurrentPage = 0;
    return;
  }

  std::unordered_set<std::string> seen;
  const auto &lattice = m_normalizedCandidate.lattice;
  if (lattice.currentTokenIndex >= 0 &&
      lattice.currentTokenIndex < static_cast<int>(lattice.cells.size())) {
    const auto &activeCell = lattice.cells[static_cast<std::size_t>(lattice.currentTokenIndex)];
    for (const auto &cand : activeCell.candidates) {
      if (cand.source == babel::fastpath::CandidateEntry::Source::EnglishWordListPassthrough ||
          cand.source == babel::fastpath::CandidateEntry::Source::EnglishPrefixTrie) {
        const std::string surface = cand.surfaceForm.toStdString();
        if (seen.insert(surface).second) {
          m_imeAllCandidates.push_back(
              babel::fastpath::ImeCandidate{surface, trailingAscii.size(), cand.rawWeight});
        }
      }
    }
  }

  const auto seg = m_fastCorrector->queryImePinyin(lowerTrailing, 90);
  for (const auto &cand : seg.candidates) {
    if (seen.insert(cand.surfaceForm).second) {
      m_imeAllCandidates.push_back(cand);
    }
  }

  if (m_imeAllCandidates.empty()) {
    m_imeAllCandidates.push_back(babel::fastpath::ImeCandidate{trailingAscii, trailingAscii.size(), 1.0});
  }

  const int pages = totalImePages();
  m_imeCurrentPage = (pages > 0) ? std::clamp(m_imeCurrentPage, 0, pages - 1) : 0;
}

std::string SessionController::resolveCurrentImePreviewText() const {
  if (m_outputPreview.generationState == GenerationState::Ready && !m_outputPreview.content.isEmpty()) {
    return m_outputPreview.content.toStdString();
  }
  if (!m_normalizedCandidate.content.isEmpty()) {
    return m_normalizedCandidate.content.toStdString();
  }
  return m_imeComposingText;
}

int SessionController::totalImePages() const {
  if (m_imeAllCandidates.empty()) {
    return 0;
  }
  return (static_cast<int>(m_imeAllCandidates.size()) + kImeCandidatePageSize - 1) / kImeCandidatePageSize;
}

babel::ipc::KeyDownResponsePayload SessionController::buildImePreeditResponse() const {
  babel::ipc::KeyDownResponsePayload resp;
  resp.consumed = true;
  resp.action = "UPDATE_PREEDIT";
  resp.markedText = m_imeComposingText;
  resp.previewText = resolveCurrentImePreviewText();
  resp.previewState = outputPreviewState().toStdString();
  if (m_learningTipVisible && !m_learningTipText.isEmpty()) {
    resp.learningTip = m_learningTipText.toStdString();
  }

  const int pages = totalImePages();
  resp.totalPages = pages;
  resp.pageIndex = (pages > 0) ? std::clamp(m_imeCurrentPage, 0, pages - 1) : 0;
  if (pages > 0) {
    const std::size_t startIdx = static_cast<std::size_t>(resp.pageIndex) * kImeCandidatePageSize;
    const std::size_t endIdx = std::min(startIdx + kImeCandidatePageSize, m_imeAllCandidates.size());
    for (std::size_t i = startIdx; i < endIdx; ++i) {
      resp.candidates.push_back(m_imeAllCandidates[i].surfaceForm);
    }
  }
  return resp;
}

babel::ipc::KeyDownResponsePayload SessionController::pollImePreview() const {
  if (m_imeComposingText.empty()) {
    return babel::ipc::KeyDownResponsePayload{false, "NONE", "", "", {}, 0, 0, "", "", ""};
  }
  return buildImePreeditResponse();
}

babel::ipc::KeyDownResponsePayload SessionController::selectImeCandidateInPage(int indexInPage) {
  if (indexInPage < 0 || indexInPage >= kImeCandidatePageSize || m_imeAllCandidates.empty()) {
    return buildImePreeditResponse();
  }

  const std::size_t globalIdx =
      static_cast<std::size_t>(m_imeCurrentPage) * kImeCandidatePageSize + static_cast<std::size_t>(indexInPage);
  if (globalIdx >= m_imeAllCandidates.size() || m_imeTrailingWordStartByte > m_imeComposingText.size()) {
    return buildImePreeditResponse();
  }

  const auto cand = m_imeAllCandidates[globalIdx];
  const std::string trailing = m_imeComposingText.substr(m_imeTrailingWordStartByte);
  const std::size_t consumeLen =
      (cand.matchedLength > 0 && cand.matchedLength <= trailing.size()) ? cand.matchedLength : trailing.size();

  const std::string previousText = m_imeComposingText;
  const std::string prefix = m_imeComposingText.substr(0, m_imeTrailingWordStartByte);
  std::string remainingInWord = trailing.substr(consumeLen);
  while (!remainingInWord.empty() && remainingInWord.front() == '\'') {
    remainingInWord.erase(remainingInWord.begin());
  }

  std::string updated = prefix + cand.surfaceForm;
  updated.push_back(' ');
  if (!remainingInWord.empty()) {
    updated += remainingInWord;
  }

  m_imeHistoryStack.push_back(ImeHistoryEntry{updated, previousText});
  m_imeComposingText = std::move(updated);
  m_imeCurrentPage = 0;
  syncImeComposingPipeline();
  return buildImePreeditResponse();
}

babel::ipc::KeyDownResponsePayload SessionController::handleImeKeyDown(int keyCode, const std::string &characters,
                                                                       int modifiers) {
  const auto startTime = std::chrono::steady_clock::now();

  const auto finishWithLog = [&](babel::ipc::KeyDownResponsePayload resp) {
    const auto elapsedUs =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - startTime).count();
    spdlog::debug(
        "[IME] keyDown(keyCode={}, chars='{}', mods=0x{:x}) -> action={} consumed={} marked='{}' preview='{}' "
        "state={} commit='{}' cands={} page={}/{} ({}us)",
        keyCode, characters, modifiers, resp.action, resp.consumed, resp.markedText, resp.previewText,
        resp.previewState, resp.commitText, resp.candidates.size(), resp.pageIndex, resp.totalPages, elapsedUs);
    if (elapsedUs > 5000) {
      spdlog::warn("[IME] Slow keyDown handling detected: {}us for composing='{}'", elapsedUs, m_imeComposingText);
    }
    return resp;
  };

  // macOS NSEventModifierFlag: Control(1<<18), Option(1<<19), Command(1<<20)
  constexpr int kControlMask = 1 << 18;
  constexpr int kOptionMask = 1 << 19;
  constexpr int kCommandMask = 1 << 20;
  if ((modifiers & (kControlMask | kOptionMask | kCommandMask)) != 0) {
    if (!m_imeComposingText.empty()) {
      resetImeSession();
    }
    return finishWithLog(babel::ipc::KeyDownResponsePayload{false, "NONE", "", "", {}, 0, 0, "", "", ""});
  }

  if (m_imeComposingText.empty()) {
    if (characters.size() == 1 &&
        ((characters[0] >= 'a' && characters[0] <= 'z') || (characters[0] >= 'A' && characters[0] <= 'Z'))) {
      m_imeComposingText.push_back(characters[0]);
      m_imeCurrentPage = 0;
      syncImeComposingPipeline();
      return finishWithLog(buildImePreeditResponse());
    }
    return finishWithLog(babel::ipc::KeyDownResponsePayload{false, "NONE", "", "", {}, 0, 0, "", "", ""});
  }

  // macOS 键码对应（US ANSI）：53=Escape, 36/76=Return/Enter, 51=Backspace, 49=Space, 27=Minus, 24=Equal
  if (keyCode == 53) {
    resetImeSession();
    return finishWithLog(
        babel::ipc::KeyDownResponsePayload{true, "UPDATE_PREEDIT", "", "", {}, 0, 0, "", "Idle", ""});
  }

  if (keyCode == 36 || keyCode == 76) {
    babel::ipc::KeyDownResponsePayload commitResp;
    commitResp.consumed = true;
    commitResp.action = "COMMIT_TEXT";
    commitResp.commitText = resolveCurrentImePreviewText();
    resetImeSession();
    return finishWithLog(std::move(commitResp));
  }

  if (keyCode == 51) {
    if (!m_imeHistoryStack.empty() && m_imeHistoryStack.back().textAfter == m_imeComposingText) {
      m_imeComposingText = m_imeHistoryStack.back().textBefore;
      m_imeHistoryStack.pop_back();
    } else {
      popLastUtf8Char(m_imeComposingText);
    }

    if (m_imeComposingText.empty()) {
      resetImeSession();
      return finishWithLog(
          babel::ipc::KeyDownResponsePayload{true, "UPDATE_PREEDIT", "", "", {}, 0, 0, "", "Idle", ""});
    }
    m_imeCurrentPage = 0;
    syncImeComposingPipeline();
    return finishWithLog(buildImePreeditResponse());
  }

  // 方案 A：Space 追加空格进整句缓冲草稿，触发词切分与整句更新，不强行单字提交
  if (keyCode == 49 || characters == " ") {
    m_imeComposingText.push_back(' ');
    m_imeCurrentPage = 0;
    syncImeComposingPipeline();
    return finishWithLog(buildImePreeditResponse());
  }

  // 仅当末尾存在有效候选时，数字键 1–9 与 `-`/`=` 执行候选替换与翻页；否则按普通字符追加进混输句
  if (!m_imeAllCandidates.empty()) {
    if (characters.size() == 1 && characters[0] >= '1' && characters[0] <= '9') {
      const int idxInPage = characters[0] - '1';
      const std::size_t globalIdx =
          static_cast<std::size_t>(m_imeCurrentPage) * kImeCandidatePageSize + static_cast<std::size_t>(idxInPage);
      if (globalIdx < m_imeAllCandidates.size()) {
        return finishWithLog(selectImeCandidateInPage(idxInPage));
      }
      return finishWithLog(buildImePreeditResponse());
    }
    if (characters == "-" || keyCode == 27) {
      if (m_imeCurrentPage > 0) {
        --m_imeCurrentPage;
        emit imeCompositionChanged();
      }
      return finishWithLog(buildImePreeditResponse());
    }
    if (characters == "=" || keyCode == 24) {
      if (m_imeCurrentPage + 1 < totalImePages()) {
        ++m_imeCurrentPage;
        emit imeCompositionChanged();
      }
      return finishWithLog(buildImePreeditResponse());
    }
  }

  // 追加可打印字符（字母、标点、数字等）继续混合整句组合
  if (!characters.empty()) {
    const unsigned char first = static_cast<unsigned char>(characters[0]);
    if (first >= 0x20 && first != 0x7F) {
      m_imeComposingText += characters;
      m_imeCurrentPage = 0;
      syncImeComposingPipeline();
      return finishWithLog(buildImePreeditResponse());
    }
  }

  return finishWithLog(buildImePreeditResponse());
}

}  // namespace babel::session
