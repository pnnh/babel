#include "babel/src/session/SessionController.h"

#include <QMetaObject>
#include <QPointer>
#include <QSettings>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <spdlog/spdlog.h>
#include <sqlite3.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <system_error>
#include <thread>
#include <unordered_set>

#include "babel/src/fastpath/DictionaryPaths.h"
#include "babel/src/fastpath/DictionarySchema.h"
#include "babel/src/fastpath/EnglishWordList.h"
#include "babel/src/fastpath/FastCorrector.h"
#include "babel/src/fastpath/HybridContextReranker.h"
#include "babel/src/fastpath/RimeDictLoader.h"
#include "babel/src/fastpath/StatisticalContextReranker.h"
#include "babel/src/inject/ClipboardWriter.h"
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
  cancelInFlightSlowPath();
  cancelInFlightTeachingTip();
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

  // 017-rime-frost-dictionary-upgrade（T006）：统一复用约定词典索引数据库路径。
  const std::filesystem::path dbPath = babel::fastpath::DictionaryPaths::conventionalDictionaryDbPath();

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

/// 005-learning-tip-generation（T008，data-model.md 一/三.5，contracts/llm-
/// engine-learning-tip-contract.md 三）：`generate(includeLearningTip=true)`
/// 组合输出的解析结果——标准中文译写结果 + 学习提示（若有）+ 是否成功解析出
/// 有效学习提示。
babel::fastpath::ContextWindow buildContextWindow(const babel::fastpath::PinyinLattice &lattice,
                                                  int tokenIndex) {
  babel::fastpath::ContextWindow ctx;
  if (tokenIndex <= 0) {
    return ctx;
  }
  const std::size_t limit = std::min(static_cast<std::size_t>(tokenIndex), lattice.cells.size());
  ctx.precedingTokens.reserve(limit);
  for (std::size_t i = 0; i < limit; ++i) {
    const auto &cell = lattice.cells[i];
    const QString &rawTok = cell.effectiveSurface();
    const std::string normalized = babel::fastpath::UserLexiconStore::normalizeToken(rawTok.toStdString());
    if (!normalized.empty()) {
      ctx.precedingTokens.push_back(normalized);
    }
  }
  return ctx;
}

}  // namespace

std::string SessionController::normalizeClientAppId(const std::string &clientAppId) {
  return clientAppId.empty() ? std::string("default") : clientAppId;
}

InputMode SessionController::activeImeInputMode() const {
  return imeInputModeForApp(m_activeImeClientAppId);
}

QString SessionController::workbenchInputMode() const {
  return QString::fromStdString(inputModeToString(m_workbenchInputMode));
}

void SessionController::setWorkbenchInputMode(const QString &mode) {
  setWorkbenchInputModeEnum(stringToInputMode(mode.toStdString()));
}

void SessionController::setWorkbenchInputModeEnum(InputMode mode) {
  if (m_workbenchInputMode == mode) {
    return;
  }
  const InputMode prev = m_workbenchInputMode;
  const bool hadDraft = !m_rawDraft.content.isEmpty() || !m_normalizedCandidate.content.isEmpty();
  if (prev == InputMode::Sentence && hadDraft) {
    // 从整句模式切出时按与 Enter 相同口径直接提交英文主句（或回退快流）
    confirmWorkbench(false);
    emit workbenchInputClearRequested();
  } else if (hadDraft) {
    // 从字词模式切至其他模式时保留已敲原始输入提交至历史并清空输入槽
    confirmWorkbench(false);
    emit workbenchInputClearRequested();
  } else {
    cancelInFlightSlowPath();
    invalidateTeachingTip();
    if (m_debounceScheduler) {
      m_debounceScheduler->reset();
    }
    if (!m_outputPreview.content.isEmpty() || m_outputPreview.generationState != GenerationState::Idle) {
      m_outputPreview = StandardOutputPreview{};
      emit outputPreviewTextChanged();
      emit outputPreviewStateChanged();
    }
  }
  m_workbenchRollingContext.clear();
  m_workbenchInputMode = mode;
  emit workbenchInputModeChanged();
}

void SessionController::cycleWorkbenchInputMode() {
  setWorkbenchInputModeEnum(nextInputMode(m_workbenchInputMode));
}

InputMode SessionController::imeInputModeForApp(const std::string &clientAppId) const {
  const std::string key = normalizeClientAppId(clientAppId);
  const auto it = m_appInputModes.find(key);
  if (it == m_appInputModes.end()) {
    return InputMode::Word;
  }
  return it->second;
}

void SessionController::setImeInputModeForApp(const std::string &clientAppId, InputMode mode) {
  m_appInputModes[normalizeClientAppId(clientAppId)] = mode;
}

void SessionController::appendRollingContext(QString &buffer, const QString &token) {
  const std::string norm = babel::fastpath::UserLexiconStore::normalizeToken(token.trimmed().toStdString());
  if (norm.empty()) {
    return;
  }
  const QString qNorm = QString::fromStdString(norm);
  if (!buffer.isEmpty()) {
    buffer += QLatin1Char(' ');
  }
  buffer += qNorm;
  while (buffer.size() > kMaxRollingContextChars) {
    const int spaceIdx = buffer.indexOf(QLatin1Char(' '));
    if (spaceIdx >= 0 && spaceIdx + 1 < buffer.size()) {
      buffer = buffer.mid(spaceIdx + 1);
    } else {
      buffer = buffer.right(kMaxRollingContextChars);
      break;
    }
  }
}

babel::fastpath::ContextWindow SessionController::buildModeContextWindow(
    const babel::fastpath::PinyinLattice &lattice, int tokenIndex, InputMode activeMode,
    const QString &rollingBuffer) const {
  if (activeMode != InputMode::Word) {
    return buildContextWindow(lattice, tokenIndex);
  }
  babel::fastpath::ContextWindow ctx;
  if (!rollingBuffer.isEmpty()) {
    const QStringList prevParts = rollingBuffer.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &part : prevParts) {
      const std::string norm = babel::fastpath::UserLexiconStore::normalizeToken(part.toStdString());
      if (!norm.empty()) {
        ctx.precedingTokens.push_back(norm);
      }
    }
  }
  const auto latticeCtx = buildContextWindow(lattice, tokenIndex);
  ctx.precedingTokens.insert(ctx.precedingTokens.end(), latticeCtx.precedingTokens.begin(),
                             latticeCtx.precedingTokens.end());
  return ctx;
}

void SessionController::bootstrapPlatformDefaults() {
  m_schemeSettingsPersistenceEnabled = true;
  m_useProductionSchemePaths = true;
  loadInputSchemeSettings();
  loadSlowPathSettings();
  ensureAuxiliarySchemeDataLoaded();

  babel::fastpath::FastCorrectorOptions fastOpts;
  fastOpts.enablePinyin = m_pinyinSchemeEnabled;
  fastOpts.enableXiaohe = m_xiaoheSchemeEnabled;
  fastOpts.enableGwoyeuRadicals = m_gwoyeuSchemeEnabled;

  m_fastCorrector = std::make_unique<babel::fastpath::FastCorrector>(
      loadProductionDictionaryEntries(), loadProductionCommonEnglishWords(), fastOpts, m_xiaoheShapes,
      m_gwoyeuEntries, m_gwoyeuRadicals);
  emit inputSchemesChanged();
  m_userLexiconStore = std::make_shared<babel::fastpath::UserLexiconStore>(
      babel::fastpath::DictionaryPaths::conventionalUserLexiconDbPath(),
      babel::fastpath::DictionaryPaths::conventionalStaticBigramsFilePath());
  auto neuralPredictor = std::make_shared<babel::fastpath::LlamaNeuralContextPredictor>(
      babel::slowpath::ModelPaths::resolveRerankerModelFilePath());
  m_neuralContextCache = std::make_shared<babel::fastpath::NeuralContextCache>(
      std::move(neuralPredictor), babel::fastpath::NeuralContextCache::kDefaultCacheCapacity,
      m_neuralRerankerEnabled);
  m_contextReranker =
      std::make_shared<babel::fastpath::HybridContextReranker>(m_userLexiconStore, m_neuralContextCache);
  emit userLexiconChanged();
  emit neuralRerankerStateChanged();

  const auto defaultModelPath = babel::slowpath::ModelPaths::resolveModelFilePath();
  auto llmEngine = std::make_shared<babel::slowpath::LlmEngine>(defaultModelPath);
  m_llmEngine = std::move(llmEngine);
  m_remoteBackend = std::make_shared<babel::slowpath::OpenAiCompatibleBackend>(m_remoteConfig);
  m_modelRuntimeState.currentModelPath = defaultModelPath;
  if (m_llmEngine->modelAvailable()) {
    m_modelRuntimeState.fallbackHistory.push_back(defaultModelPath);
  }

  m_debounceScheduler = std::make_unique<babel::slowpath::DebounceScheduler>(
      std::chrono::milliseconds(500), [this](const QString &snapshot) { onSlowPathTriggered(snapshot); });
  recomputeSlowPathAvailabilityAndDebounce();

  m_clipboardWriter = std::make_unique<babel::inject::ClipboardWriter>();
  m_pollTimer->start();
}

void SessionController::setFastCorrector(std::unique_ptr<babel::fastpath::FastCorrector> corrector) {
  m_fastCorrector = std::move(corrector);
  if (!m_imeComposingText.empty()) {
    syncImeComposingPipeline();
  }
}

void SessionController::setSharedFastCorrector(std::shared_ptr<babel::fastpath::FastCorrector> corrector) {
  m_fastCorrector = std::move(corrector);
  if (!m_imeComposingText.empty()) {
    syncImeComposingPipeline();
  }
}

void SessionController::setUserLexiconStore(std::shared_ptr<babel::fastpath::UserLexiconStore> store) {
  m_userLexiconStore = std::move(store);
  if (m_neuralContextCache) {
    m_contextReranker =
        std::make_shared<babel::fastpath::HybridContextReranker>(m_userLexiconStore, m_neuralContextCache);
  }
  emit userLexiconChanged();
  if (!m_rawDraft.content.isEmpty() && m_fastCorrector) {
    submitKeystrokes(m_rawDraft.content, m_lastCursorPosition);
  }
}

void SessionController::setContextReranker(std::shared_ptr<babel::fastpath::IContextReranker> reranker) {
  m_contextReranker = std::move(reranker);
  if (!m_rawDraft.content.isEmpty() && m_fastCorrector) {
    submitKeystrokes(m_rawDraft.content, m_lastCursorPosition);
  }
}

void SessionController::setNeuralContextPredictor(
    std::shared_ptr<babel::fastpath::INeuralContextPredictor> predictor) {
  m_neuralContextCache = predictor
                             ? std::make_shared<babel::fastpath::NeuralContextCache>(
                                   std::move(predictor), babel::fastpath::NeuralContextCache::kDefaultCacheCapacity,
                                   m_neuralRerankerEnabled)
                             : nullptr;
  m_contextReranker =
      std::make_shared<babel::fastpath::HybridContextReranker>(m_userLexiconStore, m_neuralContextCache);
  emit neuralRerankerStateChanged();
  if (!m_rawDraft.content.isEmpty() && m_fastCorrector) {
    submitKeystrokes(m_rawDraft.content, m_lastCursorPosition);
    emit imeCompositionChanged();
  }
}

bool SessionController::neuralRerankerEnabled() const { return m_neuralRerankerEnabled; }

void SessionController::setNeuralRerankerEnabled(bool enabled) {
  if (m_neuralRerankerEnabled == enabled) {
    return;
  }
  m_neuralRerankerEnabled = enabled;
  if (m_neuralContextCache) {
    m_neuralContextCache->setEnabled(enabled);
  }
  emit neuralRerankerStateChanged();
  if (!m_rawDraft.content.isEmpty() && m_fastCorrector) {
    submitKeystrokes(m_rawDraft.content, m_lastCursorPosition);
    emit imeCompositionChanged();
  }
}

bool SessionController::neuralRerankerAvailable() const {
  return m_neuralContextCache && m_neuralContextCache->isAvailable();
}

QString SessionController::neuralRerankerModelName() const {
  return m_neuralContextCache ? QString::fromStdString(m_neuralContextCache->modelName()) : QString();
}

void SessionController::setSchemeSettingsFilePath(const QString &iniFilePath) {
  m_schemeSettingsFilePath = iniFilePath;
  m_schemeSettingsPersistenceEnabled = true;
  loadInputSchemeSettings();
  loadSlowPathSettings();
  ensureAuxiliarySchemeDataLoaded();
  applyInputSchemeOptionsToCorrector();
  recomputeSlowPathAvailabilityAndDebounce();
  emit inputSchemesChanged();
  emit remoteSlowPathConfigChanged();
}

void SessionController::loadSlowPathSettings() {
  auto loadFrom = [&](QSettings &settings) {
    settings.beginGroup(QStringLiteral("slowPath"));
    m_slowPathProvider = babel::slowpath::stringToSlowPathProvider(
        settings.value(QStringLiteral("provider"), QStringLiteral("Local")).toString());
    m_remoteConfig.baseUrl = settings.value(QStringLiteral("remoteBaseUrl")).toString().trimmed().toStdString();
    m_remoteConfig.modelName = settings.value(QStringLiteral("remoteModelName")).toString().trimmed().toStdString();
    m_remoteConfig.apiKey = settings.value(QStringLiteral("remoteApiKey")).toString().trimmed().toStdString();
    m_remoteConfig.debounceMs =
        std::clamp(settings.value(QStringLiteral("remoteDebounceMs"), 600).toInt(), 100, 2000);
    m_remoteConfig.disableThinking = settings.value(QStringLiteral("remoteDisableThinking"), true).toBool();
    settings.endGroup();
  };

  if (m_schemeSettingsFilePath.isEmpty()) {
    QSettings settings(QStringLiteral("Babel"), QStringLiteral("Babel"));
    loadFrom(settings);
  } else {
    QSettings settings(m_schemeSettingsFilePath, QSettings::IniFormat);
    loadFrom(settings);
  }

  // 环境变量覆盖仅生效于运行时内存，不覆写磁盘配置
  if (const char *envUrl = std::getenv("BABEL_REMOTE_BASE_URL"); envUrl && envUrl[0] != '\0') {
    m_remoteConfig.baseUrl = envUrl;
  }
  if (const char *envModel = std::getenv("BABEL_REMOTE_MODEL"); envModel && envModel[0] != '\0') {
    m_remoteConfig.modelName = envModel;
  }
  if (const char *envKey = std::getenv("BABEL_REMOTE_API_KEY"); envKey && envKey[0] != '\0') {
    m_remoteConfig.apiKey = envKey;
  }

  if (!m_remoteBackend) {
    m_remoteBackend = std::make_shared<babel::slowpath::OpenAiCompatibleBackend>(m_remoteConfig);
  } else {
    m_remoteBackend->updateConfig(m_remoteConfig);
  }
}

void SessionController::saveSlowPathSettings() const {
  if (!m_schemeSettingsPersistenceEnabled) {
    return;
  }
  auto writeTo = [&](QSettings &settings) {
    settings.beginGroup(QStringLiteral("slowPath"));
    settings.setValue(QStringLiteral("provider"), babel::slowpath::slowPathProviderToString(m_slowPathProvider));
    settings.setValue(QStringLiteral("remoteBaseUrl"), QString::fromStdString(m_remoteConfig.baseUrl));
    settings.setValue(QStringLiteral("remoteModelName"), QString::fromStdString(m_remoteConfig.modelName));
    settings.setValue(QStringLiteral("remoteApiKey"), QString::fromStdString(m_remoteConfig.apiKey));
    settings.setValue(QStringLiteral("remoteDebounceMs"), m_remoteConfig.debounceMs);
    settings.setValue(QStringLiteral("remoteDisableThinking"), m_remoteConfig.disableThinking);
    settings.endGroup();
    settings.sync();
  };

  if (m_schemeSettingsFilePath.isEmpty()) {
    QSettings settings(QStringLiteral("Babel"), QStringLiteral("Babel"));
    writeTo(settings);
  } else {
    QSettings settings(m_schemeSettingsFilePath, QSettings::IniFormat);
    writeTo(settings);
  }
}

std::shared_ptr<babel::slowpath::SlowPathBackend> SessionController::activeSlowPathBackend() const {
  if (m_customSlowPathBackend) {
    return m_customSlowPathBackend;
  }
  if (m_slowPathProvider == babel::slowpath::SlowPathProvider::Remote) {
    return m_remoteBackend;
  }
  return m_llmEngine;
}

void SessionController::recomputeSlowPathAvailabilityAndDebounce() {
  const auto backend = activeSlowPathBackend();
  const bool nextAvailable = backend && backend->isAvailable();
  if (m_modelAvailable != nextAvailable) {
    m_modelAvailable = nextAvailable;
    emit modelAvailableChanged();
  }
  if (m_debounceScheduler) {
    if (m_slowPathProvider == babel::slowpath::SlowPathProvider::Remote) {
      m_debounceScheduler->setDebounceWindow(
          std::chrono::milliseconds(std::clamp(m_remoteConfig.debounceMs, 100, 2000)));
    } else if (!m_modelRuntimeState.currentModelPath.empty()) {
      const auto fileName = QString::fromStdString(m_modelRuntimeState.currentModelPath.filename().string());
      const auto tier = babel::slowpath::ModelCatalog::classifyTierByFileName(fileName);
      m_debounceScheduler->setDebounceWindow(babel::slowpath::ModelCatalog::tierDebounceWindow(tier));
    }
  }
}

void SessionController::loadInputSchemeSettings() {
  auto loadFrom = [&](QSettings &settings) {
    settings.beginGroup(QStringLiteral("inputSchemes"));
    m_pinyinSchemeEnabled = settings.value(QStringLiteral("pinyinEnabled"), true).toBool();
    m_xiaoheSchemeEnabled = settings.value(QStringLiteral("xiaoheEnabled"), false).toBool();
    m_gwoyeuSchemeEnabled = settings.value(QStringLiteral("gwoyeuEnabled"), false).toBool();
    settings.endGroup();
  };

  if (m_schemeSettingsFilePath.isEmpty()) {
    QSettings settings(QStringLiteral("Babel"), QStringLiteral("Babel"));
    loadFrom(settings);
  } else {
    QSettings settings(m_schemeSettingsFilePath, QSettings::IniFormat);
    loadFrom(settings);
  }

  // 防全关闭异常配置兜底：至少保证全拼或一种方案处于启用态
  if (!m_pinyinSchemeEnabled && !m_xiaoheSchemeEnabled && !m_gwoyeuSchemeEnabled) {
    m_pinyinSchemeEnabled = true;
  }
}

void SessionController::saveInputSchemeSettings() const {
  if (!m_schemeSettingsPersistenceEnabled) {
    return;
  }
  auto writeTo = [&](QSettings &settings) {
    settings.beginGroup(QStringLiteral("inputSchemes"));
    settings.setValue(QStringLiteral("pinyinEnabled"), m_pinyinSchemeEnabled);
    settings.setValue(QStringLiteral("xiaoheEnabled"), m_xiaoheSchemeEnabled);
    settings.setValue(QStringLiteral("gwoyeuEnabled"), m_gwoyeuSchemeEnabled);
    settings.endGroup();
    settings.sync();
  };

  if (m_schemeSettingsFilePath.isEmpty()) {
    QSettings settings(QStringLiteral("Babel"), QStringLiteral("Babel"));
    writeTo(settings);
  } else {
    QSettings settings(m_schemeSettingsFilePath, QSettings::IniFormat);
    writeTo(settings);
  }
}

void SessionController::ensureAuxiliarySchemeDataLoaded() {
  if (!m_useProductionSchemePaths) {
    return;
  }
  bool loadedAnyNew = false;
  if (m_xiaoheSchemeEnabled && !m_xiaoheDataLoaded) {
    m_xiaoheShapes = babel::fastpath::XiaoheEncoder::loadShapesFromFile(
        babel::fastpath::DictionaryPaths::conventionalXiaoheShapesFilePath());
    m_xiaoheDataLoaded = true;
    loadedAnyNew = true;
    spdlog::info("SessionController: 已按需加载小鹤单字鹤形码 {} 字", m_xiaoheShapes.size());
  }
  if (m_gwoyeuSchemeEnabled && !m_gwoyeuDataLoaded) {
    auto grChars = babel::fastpath::RimeDictLoader::loadEntriesFromFile(
        babel::fastpath::DictionaryPaths::conventionalGwoyeu8105FilePath());
    auto grWords = babel::fastpath::RimeDictLoader::loadEntriesFromFile(
        babel::fastpath::DictionaryPaths::conventionalGwoyeuWordsFilePath());
    m_gwoyeuEntries.clear();
    m_gwoyeuEntries.reserve(grChars.size() + grWords.size());
    m_gwoyeuEntries.insert(m_gwoyeuEntries.end(), std::make_move_iterator(grChars.begin()),
                           std::make_move_iterator(grChars.end()));
    m_gwoyeuEntries.insert(m_gwoyeuEntries.end(), std::make_move_iterator(grWords.begin()),
                           std::make_move_iterator(grWords.end()));
    m_gwoyeuRadicals = babel::fastpath::GwoyeuRadicalTable::loadFromFile(
        babel::fastpath::DictionaryPaths::conventionalGwoyeuRadicalsFilePath());
    m_gwoyeuDataLoaded = true;
    loadedAnyNew = true;
    spdlog::info("SessionController: 已按需加载纯国罗精简码表 {} 条及形码兜底字表 {} 字",
                 m_gwoyeuEntries.size(), m_gwoyeuRadicals.size());
  }
  if (loadedAnyNew && m_fastCorrector) {
    m_fastCorrector->setAuxiliarySchemeData(m_xiaoheShapes, m_gwoyeuEntries, m_gwoyeuRadicals);
  }
}

void SessionController::applyInputSchemeOptionsToCorrector() {
  if (m_fastCorrector) {
    babel::fastpath::FastCorrectorOptions opts = m_fastCorrector->options();
    opts.enablePinyin = m_pinyinSchemeEnabled;
    opts.enableXiaohe = m_xiaoheSchemeEnabled;
    opts.enableGwoyeuRadicals = m_gwoyeuSchemeEnabled;
    m_fastCorrector->updateOptions(opts);
  }
  if (!m_rawDraft.content.isEmpty() && m_fastCorrector) {
    submitKeystrokes(m_rawDraft.content, m_lastCursorPosition);
    emit imeCompositionChanged();
  } else if (!m_imeComposingText.empty() && m_fastCorrector) {
    syncImeComposingPipeline();
  }
}

void SessionController::setPinyinSchemeEnabled(bool enabled) {
  if (m_pinyinSchemeEnabled == enabled) {
    return;
  }
  if (!enabled && !m_xiaoheSchemeEnabled && !m_gwoyeuSchemeEnabled) {
    emit inputSchemesChanged();  // 至少保留一种方案开启
    return;
  }
  m_pinyinSchemeEnabled = enabled;
  saveInputSchemeSettings();
  emit inputSchemesChanged();
  applyInputSchemeOptionsToCorrector();
}

void SessionController::setXiaoheSchemeEnabled(bool enabled) {
  if (m_xiaoheSchemeEnabled == enabled) {
    return;
  }
  if (!enabled && !m_pinyinSchemeEnabled && !m_gwoyeuSchemeEnabled) {
    emit inputSchemesChanged();  // 至少保留一种方案开启
    return;
  }
  m_xiaoheSchemeEnabled = enabled;
  saveInputSchemeSettings();
  ensureAuxiliarySchemeDataLoaded();
  emit inputSchemesChanged();
  applyInputSchemeOptionsToCorrector();
}

void SessionController::setGwoyeuSchemeEnabled(bool enabled) {
  if (m_gwoyeuSchemeEnabled == enabled) {
    return;
  }
  if (!enabled && !m_pinyinSchemeEnabled && !m_xiaoheSchemeEnabled) {
    emit inputSchemesChanged();  // 至少保留一种方案开启
    return;
  }
  m_gwoyeuSchemeEnabled = enabled;
  saveInputSchemeSettings();
  ensureAuxiliarySchemeDataLoaded();
  emit inputSchemesChanged();
  applyInputSchemeOptionsToCorrector();
}

void SessionController::triggerNeuralPrefetch(const babel::fastpath::ContextWindow &ctx) {
  if (!m_neuralContextCache || !m_neuralContextCache->isEnabled() || !m_neuralContextCache->isAvailable() ||
      ctx.precedingTokens.empty()) {
    return;
  }
  const auto [key, prompt] = babel::fastpath::NeuralContextCache::formatPromptAndKey(ctx);
  m_neuralContextCache->prefetchAsync(key, prompt);
}

int SessionController::userLexiconEntryCount() const {
  return m_userLexiconStore ? m_userLexiconStore->totalUserEntryCount() : 0;
}

void SessionController::clearUserLexiconMemory() {
  if (m_userLexiconStore) {
    m_userLexiconStore->clearAll();
  }
  emit userLexiconChanged();
  if (!m_rawDraft.content.isEmpty() && m_fastCorrector) {
    submitKeystrokes(m_rawDraft.content, m_lastCursorPosition);
    emit imeCompositionChanged();
  }
}

void SessionController::setDebounceScheduler(std::unique_ptr<babel::slowpath::DebounceScheduler> scheduler) {
  m_debounceScheduler = std::move(scheduler);
}

void SessionController::enableSlowPathTriggering(int debounceWindowMs) {
  m_debounceScheduler = std::make_unique<babel::slowpath::DebounceScheduler>(
      std::chrono::milliseconds(debounceWindowMs), [this](const QString &snapshot) { onSlowPathTriggered(snapshot); });
}

void SessionController::setLlmEngine(std::shared_ptr<babel::slowpath::LlmEngine> engine) {
  m_customSlowPathBackend.reset();
  m_llmEngine = std::move(engine);
  recomputeSlowPathAvailabilityAndDebounce();
  emit modelAvailableChanged();
}

void SessionController::setSlowPathBackend(std::shared_ptr<babel::slowpath::SlowPathBackend> backend) {
  m_customSlowPathBackend = std::move(backend);
  recomputeSlowPathAvailabilityAndDebounce();
  emit modelAvailableChanged();
}

void SessionController::setTeachingTipGeneratorForTest(TeachingTipGeneratorFn generator) {
  m_teachingGeneratorOverride = std::move(generator);
}

void SessionController::setReadyPreviewForTest(const QString &rawDraft, const QString &englishOutput,
                                               const QString &chineseGloss, const QString &modelFileName) {
  invalidateTeachingTip();
  m_rawDraft.content = rawDraft;
  m_normalizedCandidate.content = rawDraft;
  m_lastSlowPathInput = rawDraft;
  m_outputPreview.content = englishOutput;
  m_outputPreview.generationState = GenerationState::Ready;
  m_learningTipText = chineseGloss;
  m_learningTipVisible = !chineseGloss.isEmpty();
  m_modelAvailable = true;
  if (!modelFileName.isEmpty()) {
    m_modelRuntimeState.currentModelPath = std::filesystem::path(modelFileName.toStdString());
    emit currentModelNameChanged();
  }
  emit modelAvailableChanged();
  emit rawInputSlotTextChanged();
  emit outputPreviewTextChanged();
  emit learningTipTextChanged();
  emit learningTipVisibleChanged();
  emit outputPreviewStateChanged();
}

bool SessionController::canShowTeachingTip() const {
  return m_modelAvailable && m_outputPreview.generationState == GenerationState::Ready &&
         !m_outputPreview.content.trimmed().isEmpty();
}

QString SessionController::teachingTipState() const {
  switch (m_teachingTipState) {
    case TeachingTipState::Idle:
      return QStringLiteral("Idle");
    case TeachingTipState::Generating:
      return QStringLiteral("Generating");
    case TeachingTipState::Ready:
      return QStringLiteral("Ready");
    case TeachingTipState::Error:
      return QStringLiteral("Error");
  }
  return QStringLiteral("Idle");
}

QString SessionController::slowPathProvider() const {
  return babel::slowpath::slowPathProviderToString(m_slowPathProvider);
}

void SessionController::setSlowPathProvider(const QString &provider) {
  const auto next = babel::slowpath::stringToSlowPathProvider(provider);
  if (m_slowPathProvider == next) {
    return;
  }
  m_slowPathProvider = next;
  if (!m_remoteBackend) {
    m_remoteBackend = std::make_shared<babel::slowpath::OpenAiCompatibleBackend>(m_remoteConfig);
  }
  cancelInFlightSlowPath();
  invalidateTeachingTip();
  m_lastSlowPathInput.clear();
  if (m_debounceScheduler) {
    m_debounceScheduler->reset();
  }
  saveSlowPathSettings();
  recomputeSlowPathAvailabilityAndDebounce();
  emit remoteSlowPathConfigChanged();
  emit currentModelNameChanged();
}

void SessionController::applyRemoteSlowPathConfig(const QString &baseUrl, const QString &modelName,
                                                  const QString &apiKey, int debounceMs, bool disableThinking) {
  m_remoteConfig.baseUrl = baseUrl.trimmed().toStdString();
  m_remoteConfig.modelName = modelName.trimmed().toStdString();
  m_remoteConfig.apiKey = apiKey.trimmed().toStdString();
  m_remoteConfig.debounceMs = std::clamp(debounceMs, 100, 2000);
  m_remoteConfig.disableThinking = disableThinking;
  if (!m_remoteBackend) {
    m_remoteBackend = std::make_shared<babel::slowpath::OpenAiCompatibleBackend>(m_remoteConfig);
  } else {
    m_remoteBackend->updateConfig(m_remoteConfig);
  }
  if (!m_remoteLastError.isEmpty()) {
    m_remoteLastError.clear();
    emit remoteLastErrorChanged();
  }
  cancelInFlightSlowPath();
  invalidateTeachingTip();
  m_lastSlowPathInput.clear();
  if (m_debounceScheduler) {
    m_debounceScheduler->reset();
  }
  saveSlowPathSettings();
  recomputeSlowPathAvailabilityAndDebounce();
  emit remoteSlowPathConfigChanged();
  emit currentModelNameChanged();
}

void SessionController::setClipboardWriter(std::unique_ptr<babel::inject::ClipboardWriter> writer) {
  m_clipboardWriter = std::move(writer);
}

QString SessionController::currentModelName() const {
  if (m_slowPathProvider == babel::slowpath::SlowPathProvider::Remote) {
    return QString::fromStdString(m_remoteConfig.modelName);
  }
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
  std::thread([self, targetPath, originalFileName, fallbackCandidates]() {
    auto newEngine = std::make_shared<babel::slowpath::LlmEngine>(targetPath);
    bool success = newEngine->modelAvailable();
    std::filesystem::path finalPath = targetPath;
    QString noticeText;

    if (!success) {
      for (const auto &candidatePath : fallbackCandidates) {
        if (candidatePath == targetPath) {
          continue;
        }
        auto candidateEngine = std::make_shared<babel::slowpath::LlmEngine>(candidatePath);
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
  if (m_slowPathProvider == babel::slowpath::SlowPathProvider::Local) {
    m_modelAvailable = success;
  }
  if (success) {
    m_modelRuntimeState.currentModelPath = finalModelPath;
    m_lastSlowPathInput.clear();
    cancelInFlightSlowPath();
    invalidateTeachingTip();
    if (m_debounceScheduler) {
      m_debounceScheduler->reset();
    }
    const auto &history = m_modelRuntimeState.fallbackHistory;
    if (std::find(history.begin(), history.end(), finalModelPath) == history.end()) {
      m_modelRuntimeState.fallbackHistory.push_back(finalModelPath);
    }
    recomputeSlowPathAvailabilityAndDebounce();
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

void SessionController::resetSessionData(bool clearWorkbenchRollingContext) {
  cancelInFlightSlowPath();
  invalidateTeachingTip();
  if (m_debounceScheduler) {
    m_debounceScheduler->reset();
  }
  if (clearWorkbenchRollingContext) {
    m_workbenchRollingContext.clear();
  }
  m_rawDraft = RawDraftText{};
  m_normalizedCandidate = NormalizedCandidateText{};
  m_outputPreview = StandardOutputPreview{};
  // 005-learning-tip-generation（T010，research.md §2，data-model.md 三.3）：
  // 清空学习提示字段，避免跨会话残留上一次会话的英文建议内容。
  m_learningTipText = QString();
  m_learningTipVisible = false;
  m_overrideTokens.clear();
  m_manualOverrides.clear();
  m_debugPreviewText.clear();
  m_slowPathGlossPreviewText.clear();
  m_candidatePageIndex = 0;
  m_candidatesDismissedByEsc = false;
  m_lastCandidateText.clear();
  m_lastAnchorTokenIndex = -1;
  m_lastCursorPosition = -1;
  m_lastSlowPathInput.clear();
  clearImeBuffersOnly();
  emit rawInputSlotTextChanged();
  emit debugPreviewTextChanged();
  emit slowPathGlossPreviewTextChanged();
  emit currentCandidatesChanged();
  emit outputPreviewTextChanged();
  emit outputPreviewStateChanged();
  emit learningTipTextChanged();
  emit learningTipVisibleChanged();
}

void SessionController::alignAndApplyManualOverrides(babel::fastpath::PinyinLattice &lattice) {
  std::vector<QString> newTokens;
  newTokens.reserve(lattice.cells.size());
  for (const auto &cell : lattice.cells) {
    newTokens.push_back(cell.originalToken);
  }

  std::vector<QString> newOverrides(newTokens.size());
  const std::size_t oldCount = m_overrideTokens.size();
  const std::size_t newCount = newTokens.size();

  // 双端精确对齐：保留未修改的首尾词位纠偏，清除中间新增/删除/被修改词位的纠偏记录
  std::size_t prefix = 0;
  while (prefix < oldCount && prefix < newCount && m_overrideTokens[prefix] == newTokens[prefix]) {
    newOverrides[prefix] = m_manualOverrides[prefix];
    ++prefix;
  }
  std::size_t suffix = 0;
  while (oldCount - suffix > prefix && newCount - suffix > prefix &&
         m_overrideTokens[oldCount - 1 - suffix] == newTokens[newCount - 1 - suffix]) {
    newOverrides[newCount - 1 - suffix] = m_manualOverrides[oldCount - 1 - suffix];
    ++suffix;
  }

  m_overrideTokens = std::move(newTokens);
  m_manualOverrides = std::move(newOverrides);
  for (std::size_t i = 0; i < lattice.cells.size() && i < m_manualOverrides.size(); ++i) {
    lattice.cells[i].manualOverride = m_manualOverrides[i];
  }
}

void SessionController::rebuildDebugPreviewText() {
  QString result;
  const QString &raw = m_rawDraft.content;
  const auto &cells = m_normalizedCandidate.lattice.cells;
  if (!raw.isEmpty() && !cells.empty()) {
    int cursor = 0;
    for (const auto &cell : cells) {
      if (cell.tokenStart > cursor && cell.tokenStart <= raw.size()) {
        result += raw.mid(cursor, cell.tokenStart - cursor);
      }
      result += cell.effectiveSurface();
      cursor = std::min(cell.tokenEnd, static_cast<int>(raw.size()));
    }
    if (cursor < raw.size()) {
      result += raw.mid(cursor);
    }
  } else {
    result = raw;
  }
  if (m_debugPreviewText != result) {
    m_debugPreviewText = std::move(result);
    emit debugPreviewTextChanged();
  }
}

void SessionController::refreshNormalizedAndSlowPath(InputMode activeMode) {
  const auto &lattice = m_normalizedCandidate.lattice;
  const QString &text = m_rawDraft.content;
  m_normalizedCandidate.content = m_fastCorrector ? lattice.toDisplayText() : text;
  m_normalizedCandidate.updatedAt = std::chrono::system_clock::now();
  rebuildDebugPreviewText();
  emit rawInputSlotTextChanged();
  emit currentCandidatesChanged();

  if (text.isEmpty() || activeMode != InputMode::Sentence) {
    if (!m_slowPathGlossPreviewText.isEmpty()) {
      m_slowPathGlossPreviewText.clear();
      emit slowPathGlossPreviewTextChanged();
    }
    m_lastSlowPathInput.clear();
    cancelInFlightSlowPath();
    invalidateTeachingTip();
    if (m_debounceScheduler) {
      m_debounceScheduler->reset();
    }
    m_outputPreview = StandardOutputPreview{};
    m_learningTipText = QString();
    m_learningTipVisible = false;
    emit outputPreviewTextChanged();
    emit outputPreviewStateChanged();
    emit learningTipTextChanged();
    emit learningTipVisibleChanged();
    return;
  }

  const babel::fastpath::SlowPathPromptInput promptInput =
      m_fastCorrector ? lattice.toSlowPathPromptInput() : babel::fastpath::SlowPathPromptInput{};
  const QString slowPathInput = m_fastCorrector ? promptInput.formatForSlowPath() : text;
  QString nextGlossPreview;
  if (m_fastCorrector && !promptInput.glosses.empty()) {
    const QString marker = QStringLiteral("歧义词参考：");
    const qsizetype markerIdx = slowPathInput.indexOf(marker);
    if (markerIdx >= 0) {
      nextGlossPreview = slowPathInput.mid(markerIdx).trimmed();
    }
  }
  if (m_slowPathGlossPreviewText != nextGlossPreview) {
    m_slowPathGlossPreviewText = std::move(nextGlossPreview);
    emit slowPathGlossPreviewTextChanged();
  }
  const bool slowPathInputChanged = (slowPathInput != m_lastSlowPathInput);
  if (slowPathInputChanged) {
    invalidateTeachingTip();
  }

  if (m_modelAvailable && m_debounceScheduler) {
    // 方案 A：转交干净的快流规整化纯文本给慢流，不再传递 ⟦...⟧ 格网噪声干扰小模型理解；
    // 仅光标移动而有效预览串未变化时跳过重复触发，避免无谓退回 Stale 并消耗算力
    if (m_outputPreview.generationState == GenerationState::Idle || slowPathInputChanged) {
      m_lastSlowPathInput = slowPathInput;
      cancelInFlightSlowPath();
      m_debounceScheduler->onInputChanged(slowPathInput);
      m_outputPreview.generationState = m_debounceScheduler->state();
      emit outputPreviewStateChanged();
    }
  } else if (slowPathInputChanged) {
    m_lastSlowPathInput = slowPathInput;
  }
}

void SessionController::submitKeystrokes(const QString &text, int cursorPosition) {
  submitKeystrokesInternal(text, cursorPosition, false, m_workbenchInputMode);
}

void SessionController::submitKeystrokesInternal(const QString &text, int cursorPosition, bool fromIme,
                                                 InputMode activeMode) {
  if (activeMode == InputMode::DirectEnglish) {
    cancelInFlightSlowPath();
    invalidateTeachingTip();
    if (m_debounceScheduler) {
      m_debounceScheduler->reset();
    }
    const bool hadState = !m_rawDraft.content.isEmpty() || !m_normalizedCandidate.content.isEmpty() ||
                          !m_debugPreviewText.isEmpty() || !m_slowPathGlossPreviewText.isEmpty() ||
                          !m_outputPreview.content.isEmpty() ||
                          !m_normalizedCandidate.lattice.cells.empty();
    m_rawDraft = RawDraftText{};
    m_normalizedCandidate = NormalizedCandidateText{};
    m_outputPreview = StandardOutputPreview{};
    m_learningTipText = QString();
    m_learningTipVisible = false;
    m_overrideTokens.clear();
    m_manualOverrides.clear();
    m_debugPreviewText.clear();
    m_slowPathGlossPreviewText.clear();
    m_candidatePageIndex = 0;
    m_candidatesDismissedByEsc = false;
    m_lastCandidateText.clear();
    m_lastAnchorTokenIndex = -1;
    m_lastCursorPosition = -1;
    m_lastSlowPathInput.clear();
    if (hadState) {
      emit rawInputSlotTextChanged();
      emit debugPreviewTextChanged();
      emit slowPathGlossPreviewTextChanged();
      emit currentCandidatesChanged();
      emit outputPreviewTextChanged();
      emit outputPreviewStateChanged();
      emit learningTipTextChanged();
      emit learningTipVisibleChanged();
    }
    return;
  }

  m_rawDraft.content = text;
  m_rawDraft.lastKeystrokeAt = std::chrono::system_clock::now();

  const int effectiveCursor =
      (cursorPosition < 0) ? static_cast<int>(text.size())
                           : std::clamp(cursorPosition, 0, static_cast<int>(text.size()));
  m_lastCursorPosition = effectiveCursor;

  const auto tStart = std::chrono::steady_clock::now();
  babel::fastpath::PinyinLattice lattice =
      m_fastCorrector ? m_fastCorrector->buildLattice(text, effectiveCursor)
                      : babel::fastpath::PinyinLattice{};
  alignAndApplyManualOverrides(lattice);
  const auto tAfterLattice = std::chrono::steady_clock::now();

  const QString &rollingBuffer = fromIme ? m_imeRollingContext : m_workbenchRollingContext;
  if (m_contextReranker && lattice.currentTokenIndex >= 0 &&
      lattice.currentTokenIndex < static_cast<int>(lattice.cells.size())) {
    const auto ctx = buildModeContextWindow(lattice, lattice.currentTokenIndex, activeMode, rollingBuffer);
    m_contextReranker->rerank(
        ctx, lattice.cells[static_cast<std::size_t>(lattice.currentTokenIndex)].candidates);
    triggerNeuralPrefetch(ctx);
  } else if (!lattice.cells.empty()) {
    // 尾随空格等词边界场景：在进入下一个字母前提前在后台预热前驱语境概率分布
    int tokensBeforeCursor = 0;
    for (const auto &cell : lattice.cells) {
      if (cell.tokenEnd <= effectiveCursor) {
        ++tokensBeforeCursor;
      } else {
        break;
      }
    }
    if (tokensBeforeCursor > 0) {
      triggerNeuralPrefetch(buildModeContextWindow(lattice, tokensBeforeCursor, activeMode, rollingBuffer));
    }
  }
  const auto tAfterRerank = std::chrono::steady_clock::now();

  if (text != m_lastCandidateText || lattice.currentTokenIndex != m_lastAnchorTokenIndex) {
    m_candidatePageIndex = 0;
    m_candidatesDismissedByEsc = false;
    m_lastCandidateText = text;
    m_lastAnchorTokenIndex = lattice.currentTokenIndex;
  }

  m_normalizedCandidate.lattice = std::move(lattice);

  // T022：对存在多候选的词格输出精简开发诊断日志（仅保留前 10 项，避免 90 项全量拼串拖慢热路径）
  if (m_fastCorrector && spdlog::should_log(spdlog::level::debug)) {
    constexpr std::size_t kMaxLoggedCandidates = 10;
    for (const auto &cell : m_normalizedCandidate.lattice.cells) {
      if (!cell.isAmbiguous()) {
        continue;
      }
      QStringList parts;
      const std::size_t limit = std::min(kMaxLoggedCandidates, cell.candidates.size());
      for (std::size_t i = 0; i < limit; ++i) {
        const auto &candidate = cell.candidates[i];
        const QString &label = candidate.displayText.isEmpty() ? candidate.surfaceForm : candidate.displayText;
        parts << QStringLiteral("%1:%2").arg(label).arg(candidate.normalizedWeight, 0, 'f', 2);
      }
      if (cell.candidates.size() > limit) {
        parts << QStringLiteral("...(total=%1)").arg(cell.candidates.size());
      }
      spdlog::debug("[Lattice] pos={} token={} candidates=[{}]", cell.tokenIndex,
                    cell.originalToken.toStdString(), parts.join(QStringLiteral(", ")).toStdString());
    }
  }

  refreshNormalizedAndSlowPath(activeMode);
  const auto tEnd = std::chrono::steady_clock::now();
  const auto totalUs = std::chrono::duration_cast<std::chrono::microseconds>(tEnd - tStart).count();
  if (totalUs > 20000) {
    const auto buildLatticeUs =
        std::chrono::duration_cast<std::chrono::microseconds>(tAfterLattice - tStart).count();
    const auto rerankUs =
        std::chrono::duration_cast<std::chrono::microseconds>(tAfterRerank - tAfterLattice).count();
    const auto refreshUiUs = std::chrono::duration_cast<std::chrono::microseconds>(tEnd - tAfterRerank).count();
    spdlog::warn("[Perf] submitKeystrokesInternal slow: total={}us buildLattice={}us rerank={}us refreshUi={}us",
                 totalUs, buildLatticeUs, rerankUs, refreshUiUs);
  }
}

const babel::fastpath::PinyinLatticeCell *SessionController::anchoredCell() const {
  if (m_candidatesDismissedByEsc) {
    return nullptr;
  }
  const auto &lattice = m_normalizedCandidate.lattice;
  if (lattice.currentTokenIndex < 0 ||
      lattice.currentTokenIndex >= static_cast<int>(lattice.cells.size())) {
    return nullptr;
  }
  return &lattice.cells[static_cast<std::size_t>(lattice.currentTokenIndex)];
}

const babel::fastpath::PinyinLatticeCell *SessionController::activeCandidateCell() const {
  const auto *cell = anchoredCell();
  if (!cell || cell->candidates.empty()) {
    return nullptr;
  }
  // 仅包含 1 条非字母 Passthrough 透传原词（标点、数字、已有中文）时不弹出候选栏
  if (cell->candidates.size() == 1 &&
      cell->candidates.front().source == babel::fastpath::CandidateEntry::Source::Passthrough) {
    return nullptr;
  }
  return cell;
}

QString SessionController::candidateHintText() const {
  const auto *cell = anchoredCell();
  if (cell && cell->isZeroHitAlphabetic && cell->candidates.empty()) {
    return QStringLiteral("词表暂无匹配项，可继续输入或按空格拆分");
  }
  return QString();
}

int SessionController::totalCandidatePages() const {
  const auto *cell = activeCandidateCell();
  if (!cell) {
    return 0;
  }
  return (static_cast<int>(cell->candidates.size()) + kImeCandidatePageSize - 1) / kImeCandidatePageSize;
}

int SessionController::currentCandidatePage() const {
  const int pages = totalCandidatePages();
  return (pages > 0) ? std::clamp(m_candidatePageIndex, 0, pages - 1) : 0;
}

bool SessionController::hasPreviousCandidatePage() const {
  const int pages = totalCandidatePages();
  return pages > 0 && currentCandidatePage() > 0;
}

bool SessionController::hasNextCandidatePage() const {
  const int pages = totalCandidatePages();
  return pages > 0 && currentCandidatePage() + 1 < pages;
}

QVariantList SessionController::currentCandidates() const {
  QVariantList list;
  const auto *cell = activeCandidateCell();
  if (!cell) {
    return list;
  }
  const int safePage = currentCandidatePage();
  const std::size_t startIdx = static_cast<std::size_t>(safePage) * kImeCandidatePageSize;
  const std::size_t endIdx = std::min(startIdx + kImeCandidatePageSize, cell->candidates.size());
  for (std::size_t i = startIdx; i < endIdx; ++i) {
    const auto &cand = cell->candidates[i];
    QVariantMap item;
    item.insert(QStringLiteral("number"), static_cast<int>(i - startIdx) + 1);
    item.insert(QStringLiteral("text"), cand.displayText.isEmpty() ? cand.surfaceForm : cand.displayText);
    list.push_back(std::move(item));
  }
  return list;
}

void SessionController::previousCandidatePage() {
  if (hasPreviousCandidatePage()) {
    m_candidatePageIndex = currentCandidatePage() - 1;
    emit currentCandidatesChanged();
    emit imeCompositionChanged();
  }
}

void SessionController::nextCandidatePage() {
  if (hasNextCandidatePage()) {
    m_candidatePageIndex = currentCandidatePage() + 1;
    emit currentCandidatesChanged();
    emit imeCompositionChanged();
  }
}

bool SessionController::dismissCandidates() {
  if (!activeCandidateCell() && candidateHintText().isEmpty()) {
    return false;
  }
  m_candidatesDismissedByEsc = true;
  emit currentCandidatesChanged();
  emit imeCompositionChanged();
  return true;
}

void SessionController::selectCandidate(int number) {
  if (number < 1 || number > kImeCandidatePageSize) {
    return;
  }
  const auto *cell = activeCandidateCell();
  if (!cell) {
    return;
  }
  const int safePage = currentCandidatePage();
  const std::size_t candIdx =
      static_cast<std::size_t>(safePage) * kImeCandidatePageSize + static_cast<std::size_t>(number - 1);
  if (candIdx >= cell->candidates.size()) {
    return;
  }

  const int tokenIdx = m_normalizedCandidate.lattice.currentTokenIndex;
  if (tokenIdx < 0 || tokenIdx >= static_cast<int>(m_manualOverrides.size()) ||
      tokenIdx >= static_cast<int>(m_normalizedCandidate.lattice.cells.size())) {
    return;
  }

  const QString selected = cell->candidates[candIdx].surfaceForm;
  if (m_workbenchInputMode == InputMode::Word) {
    // 工作台字词模式：选词后立即提交至历史与滚动前文并清空输入槽，跳过慢流推理
    if (m_userLexiconStore) {
      const auto ctx =
          buildModeContextWindow(m_normalizedCandidate.lattice, tokenIdx, InputMode::Word, m_workbenchRollingContext);
      m_userLexiconStore->recordSelection(ctx.immediatePrevToken(), selected.toStdString());
      emit userLexiconChanged();
    }
    appendRollingContext(m_workbenchRollingContext, selected);
    triggerNeuralPrefetch(buildModeContextWindow({}, 0, InputMode::Word, m_workbenchRollingContext));
    if (m_clipboardWriter && !selected.isEmpty()) {
      m_clipboardWriter->write(selected);
    }
    if (!selected.isEmpty()) {
      m_workbenchCommittedText = selected;
      m_workbenchHistory.prepend(selected);
    }
    resetSessionData(false);
    if (!selected.isEmpty()) {
      emit workbenchCommittedTextChanged();
    }
    emit workbenchInputClearRequested();
    return;
  }

  if (m_workbenchInputMode == InputMode::DirectEnglish) {
    return;
  }

  m_manualOverrides[static_cast<std::size_t>(tokenIdx)] = selected;
  m_normalizedCandidate.lattice.cells[static_cast<std::size_t>(tokenIdx)].manualOverride = selected;
  if (m_userLexiconStore) {
    const auto ctx = buildContextWindow(m_normalizedCandidate.lattice, tokenIdx);
    m_userLexiconStore->recordSelection(ctx.immediatePrevToken(), selected.toStdString());
    emit userLexiconChanged();
  }
  triggerNeuralPrefetch(buildContextWindow(m_normalizedCandidate.lattice, tokenIdx + 1));
  // 选词后立即收起当前词候选栏，避免误触发后续数字或阻塞继续输入
  m_candidatesDismissedByEsc = true;
  // 非破坏性纠偏：保持原始输入文本不变，仅刷新调试预览、快流结果与慢流防抖任务
  refreshNormalizedAndSlowPath(InputMode::Sentence);
  emit imeCompositionChanged();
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

void SessionController::cancelInFlightSlowPath() {
  if (m_activeSlowPathCancel) {
    m_activeSlowPathCancel->store(true, std::memory_order_release);
    m_activeSlowPathCancel.reset();
  }
  ++m_slowPathGenerationSeq;
}

void SessionController::cancelInFlightTeachingTip() {
  if (m_activeTeachingCancel) {
    m_activeTeachingCancel->store(true, std::memory_order_release);
    m_activeTeachingCancel.reset();
  }
  ++m_teachingGenerationSeq;
}

void SessionController::invalidateTeachingTip() {
  cancelInFlightTeachingTip();
  const bool stateOrVisibleChanged = m_teachingTipVisible || (m_teachingTipState != TeachingTipState::Idle);
  const bool textChanged = !m_teachingTipText.isEmpty();
  m_teachingTipVisible = false;
  m_teachingTipState = TeachingTipState::Idle;
  m_teachingTipText.clear();
  m_teachingCacheKey.clear();
  if (textChanged) {
    emit teachingTipTextChanged();
  }
  if (stateOrVisibleChanged) {
    emit teachingTipStateChanged();
  }
}

void SessionController::closeTeachingTip() {
  if (m_teachingTipState == TeachingTipState::Generating) {
    cancelInFlightTeachingTip();
    m_teachingTipState = TeachingTipState::Idle;
  }
  if (m_teachingTipVisible || m_teachingTipState == TeachingTipState::Idle) {
    m_teachingTipVisible = false;
    emit teachingTipStateChanged();
  }
}

void SessionController::toggleTeachingTip() {
  if (!canShowTeachingTip()) {
    return;
  }
  if (m_teachingTipVisible) {
    closeTeachingTip();
    return;
  }

  const QString englishOutput = m_outputPreview.content;
  const QString rawDraft = m_normalizedCandidate.content.isEmpty() ? m_rawDraft.content : m_normalizedCandidate.content;
  const QString chineseGloss = m_learningTipVisible ? m_learningTipText : QString();
  const QString cacheKey = rawDraft + QStringLiteral("\n") + englishOutput;

  if (m_teachingTipState == TeachingTipState::Ready && m_teachingCacheKey == cacheKey && !m_teachingTipText.isEmpty()) {
    m_teachingTipVisible = true;
    emit teachingTipStateChanged();
    return;
  }

  const auto backend = activeSlowPathBackend();
  if (!m_teachingGeneratorOverride && (!backend || !backend->isAvailable())) {
    return;
  }

  cancelInFlightTeachingTip();
  auto cancelFlag = std::make_shared<std::atomic<bool>>(false);
  m_activeTeachingCancel = cancelFlag;
  const std::uint64_t generationSeq = m_teachingGenerationSeq;

  m_teachingTipVisible = true;
  m_teachingTipState = TeachingTipState::Generating;
  if (!m_teachingTipText.isEmpty()) {
    m_teachingTipText.clear();
    emit teachingTipTextChanged();
  }
  emit teachingTipStateChanged();

  TeachingTipGeneratorFn generatorFn = m_teachingGeneratorOverride;
  QPointer<SessionController> self(this);

  std::thread([self, backend, generatorFn, rawDraft, englishOutput, chineseGloss, cacheKey, cancelFlag,
               generationSeq]() {
    const QString tipText =
        generatorFn ? generatorFn(rawDraft, englishOutput, chineseGloss, cancelFlag.get())
                    : backend->generateTeachingTip(rawDraft, englishOutput, chineseGloss, cancelFlag.get());
    const QString backendErr = backend ? backend->lastErrorText() : QString();
    if (!self) {
      return;
    }
    QMetaObject::invokeMethod(
        self.data(),
        [self, tipText, backendErr, cacheKey, cancelFlag, generationSeq]() {
          if (!self) {
            return;
          }
          if (self->m_remoteLastError != backendErr) {
            self->m_remoteLastError = backendErr;
            emit self->remoteLastErrorChanged();
          }
          const bool discarded = cancelFlag->load(std::memory_order_acquire) ||
                                 (generationSeq != self->m_teachingGenerationSeq) ||
                                 !self->canShowTeachingTip();
          if (discarded) {
            return;
          }
          self->m_activeTeachingCancel.reset();
          if (tipText.trimmed().isEmpty()) {
            self->m_teachingTipState = TeachingTipState::Error;
            self->m_teachingTipText.clear();
            emit self->teachingTipTextChanged();
            emit self->teachingTipStateChanged();
            return;
          }
          self->m_teachingCacheKey = cacheKey;
          self->m_teachingTipText = tipText.trimmed();
          self->m_teachingTipState = TeachingTipState::Ready;
          emit self->teachingTipTextChanged();
          emit self->teachingTipStateChanged();
        },
        Qt::QueuedConnection);
  }).detach();
}

void SessionController::confirmWorkbench(bool commitSecondaryChinese) {
  QString resolved;
  if (commitSecondaryChinese && m_outputPreview.generationState == GenerationState::Ready && m_learningTipVisible &&
      !m_learningTipText.isEmpty()) {
    resolved = m_learningTipText;
  } else if (!commitSecondaryChinese && m_outputPreview.generationState == GenerationState::Ready &&
             !m_outputPreview.content.isEmpty()) {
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
  invalidateTeachingTip();
  m_outputPreview.generationState = babel::session::GenerationState::Generating;
  m_outputPreview.requestedAt = std::chrono::system_clock::now();
  emit outputPreviewStateChanged();

  const auto backend = activeSlowPathBackend();
  if (!m_modelAvailable || !backend || !backend->isAvailable()) {
    if (m_debounceScheduler) {
      m_debounceScheduler->markGenerationComplete();
    }
    return;
  }

  QPointer<SessionController> self(this);

  const bool wantLearningTip = m_learningTipEnabled;
  const QString fallbackDraft =
      !m_normalizedCandidate.content.trimmed().isEmpty() ? m_normalizedCandidate.content.trimmed()
                                                         : m_rawDraft.content.trimmed();
  cancelInFlightSlowPath();
  auto cancelFlag = std::make_shared<std::atomic<bool>>(false);
  m_activeSlowPathCancel = cancelFlag;
  const std::uint64_t generationSeq = m_slowPathGenerationSeq;

  std::thread([self, backend, inputSnapshot, wantLearningTip, fallbackDraft, cancelFlag, generationSeq]() {
    const QString generated = backend->generate(inputSnapshot, wantLearningTip, cancelFlag.get());
    const QString backendErr = backend ? backend->lastErrorText() : QString();
    if (!self) {
      return;
    }
    QString standardOutput = generated;
    QString learningTip;
    bool learningTipPresent = false;
    if (!cancelFlag->load(std::memory_order_acquire) && !generated.isEmpty()) {
      const babel::slowpath::SanitizedSlowPathOutput sanitized =
          babel::slowpath::sanitizeSlowPathOutput(generated, wantLearningTip, fallbackDraft);
      standardOutput = sanitized.englishOutput;
      learningTip = sanitized.chineseGloss;
      learningTipPresent = sanitized.chineseGlossPresent;
      if (sanitized.sanitized) {
        spdlog::warn("[SlowPathSanitizer] Filtered extraneous model output (rejected={}): dropped='{}' -> kept='{}'",
                     sanitized.rejectedAsMetaCommentary, sanitized.droppedDiagnostic.toStdString(),
                     standardOutput.toStdString());
      }
    }
    QMetaObject::invokeMethod(
        self.data(),
        [self, standardOutput, learningTip, learningTipPresent, backendErr, cancelFlag, generationSeq]() {
          if (!self) {
            return;
          }
          if (self->m_remoteLastError != backendErr) {
            self->m_remoteLastError = backendErr;
            emit self->remoteLastErrorChanged();
          }
          if (self->m_debounceScheduler) {
            self->m_debounceScheduler->markGenerationComplete();
          }
          const bool discarded = cancelFlag->load(std::memory_order_acquire) ||
                                 (generationSeq != self->m_slowPathGenerationSeq) ||
                                 self->m_rawDraft.content.isEmpty();
          if (discarded) {
            const auto nextState = self->m_debounceScheduler ? self->m_debounceScheduler->state()
                                                             : babel::session::GenerationState::Idle;
            if (self->m_outputPreview.generationState != nextState) {
              self->m_outputPreview.generationState = nextState;
              emit self->outputPreviewStateChanged();
            }
            return;
          }

          self->m_activeSlowPathCancel.reset();
          self->m_outputPreview.content = standardOutput;
          self->m_outputPreview.readyAt = std::chrono::system_clock::now();
          self->m_learningTipText = learningTipPresent ? learningTip : QString();
          self->m_learningTipVisible = learningTipPresent;
          self->m_outputPreview.generationState =
              self->m_debounceScheduler ? self->m_debounceScheduler->state() : babel::session::GenerationState::Ready;
          emit self->outputPreviewTextChanged();
          emit self->outputPreviewStateChanged();
          emit self->learningTipTextChanged();
          emit self->learningTipVisibleChanged();
        },
        Qt::QueuedConnection);
  }).detach();
}

namespace {

int stepLeftUtf16(const QString &text, int pos) {
  int p = std::clamp(pos, 0, static_cast<int>(text.size()));
  if (p <= 0) {
    return 0;
  }
  --p;
  if (p > 0 && text.at(p).isLowSurrogate() && text.at(p - 1).isHighSurrogate()) {
    --p;
  }
  return p;
}

int stepRightUtf16(const QString &text, int pos) {
  const int len = static_cast<int>(text.size());
  const int p = std::clamp(pos, 0, len);
  if (p >= len) {
    return len;
  }
  const bool pair = text.at(p).isHighSurrogate() && (p + 1 < len) && text.at(p + 1).isLowSurrogate();
  return p + (pair ? 2 : 1);
}

bool isWordJumpBoundary(QChar ch) {
  return ch.isSpace() || babel::fastpath::FastCorrector::isWordBoundaryDelimiter(ch);
}

int jumpWordLeftUtf16(const QString &text, int pos) {
  int p = std::clamp(pos, 0, static_cast<int>(text.size()));
  while (p > 0) {
    const int prev = stepLeftUtf16(text, p);
    if (!isWordJumpBoundary(text.at(prev))) {
      break;
    }
    p = prev;
  }
  while (p > 0) {
    const int prev = stepLeftUtf16(text, p);
    if (isWordJumpBoundary(text.at(prev))) {
      break;
    }
    p = prev;
  }
  return p;
}

int jumpWordRightUtf16(const QString &text, int pos) {
  const int len = static_cast<int>(text.size());
  int p = std::clamp(pos, 0, len);
  while (p < len && !isWordJumpBoundary(text.at(p))) {
    p = stepRightUtf16(text, p);
  }
  while (p < len && isWordJumpBoundary(text.at(p))) {
    p = stepRightUtf16(text, p);
  }
  return p;
}

}  // namespace

QString SessionController::composingPreeditText() const { return QString::fromStdString(m_imeComposingText); }

QStringList SessionController::candidateList() const {
  QStringList list;
  const auto *cell = activeCandidateCell();
  if (!cell) {
    return list;
  }
  const int safePage = currentCandidatePage();
  const std::size_t startIdx = static_cast<std::size_t>(safePage) * kImeCandidatePageSize;
  const std::size_t endIdx = std::min(startIdx + kImeCandidatePageSize, cell->candidates.size());
  for (std::size_t i = startIdx; i < endIdx; ++i) {
    const auto &cand = cell->candidates[i];
    list.push_back(cand.displayText.isEmpty() ? cand.surfaceForm : cand.displayText);
  }
  return list;
}

int SessionController::candidatePageIndex() const { return currentCandidatePage(); }

int SessionController::candidateTotalPages() const { return totalCandidatePages(); }

void SessionController::clearImeBuffersOnly() {
  const bool hadState = !m_imeComposingText.empty() || m_imeCursorPosition != 0;
  m_imeComposingText.clear();
  m_imeCursorPosition = 0;
  if (hadState) {
    emit imeCompositionChanged();
  }
}

void SessionController::clearImeWordCompositionKeepRollingContext() {
  cancelInFlightSlowPath();
  invalidateTeachingTip();
  if (m_debounceScheduler) {
    m_debounceScheduler->reset();
  }
  const bool hadSessionContent =
      !m_imeComposingText.empty() || m_imeCursorPosition != 0 || !m_rawDraft.content.isEmpty() ||
      !m_outputPreview.content.isEmpty();
  clearImeBuffersOnly();
  if (hadSessionContent) {
    m_rawDraft = RawDraftText{};
    m_normalizedCandidate = NormalizedCandidateText{};
    m_outputPreview = StandardOutputPreview{};
    m_learningTipText = QString();
    m_learningTipVisible = false;
    m_overrideTokens.clear();
    m_manualOverrides.clear();
    m_debugPreviewText.clear();
    m_slowPathGlossPreviewText.clear();
    m_candidatePageIndex = 0;
    m_candidatesDismissedByEsc = false;
    m_lastCandidateText.clear();
    m_lastAnchorTokenIndex = -1;
    m_lastCursorPosition = -1;
    m_lastSlowPathInput.clear();
    emit rawInputSlotTextChanged();
    emit debugPreviewTextChanged();
    emit slowPathGlossPreviewTextChanged();
    emit currentCandidatesChanged();
    emit outputPreviewTextChanged();
    emit outputPreviewStateChanged();
    emit learningTipTextChanged();
    emit learningTipVisibleChanged();
  }
}

void SessionController::resetImeSession() {
  m_imeRollingContext.clear();
  clearImeWordCompositionKeepRollingContext();
  spdlog::debug("[IME] resetImeSession cleared active composition, rolling context, and shared preview");
}

void SessionController::syncImeComposingPipeline() {
  const QString qBuffer = QString::fromStdString(m_imeComposingText);
  m_imeCursorPosition = std::clamp(m_imeCursorPosition, 0, static_cast<int>(qBuffer.size()));
  submitKeystrokesInternal(qBuffer, m_imeCursorPosition, true, activeImeInputMode());
  emit imeCompositionChanged();
}

std::string SessionController::resolveCurrentImePreviewText(bool commitSecondaryChinese) const {
  if (activeImeInputMode() != InputMode::Sentence) {
    return m_normalizedCandidate.content.isEmpty() ? m_imeComposingText : m_normalizedCandidate.content.toStdString();
  }
  if (commitSecondaryChinese && m_outputPreview.generationState == GenerationState::Ready && m_learningTipVisible &&
      !m_learningTipText.isEmpty()) {
    return m_learningTipText.toStdString();
  }
  if (!commitSecondaryChinese && m_outputPreview.generationState == GenerationState::Ready &&
      !m_outputPreview.content.isEmpty()) {
    return m_outputPreview.content.toStdString();
  }
  if (!m_normalizedCandidate.content.isEmpty()) {
    return m_normalizedCandidate.content.toStdString();
  }
  return m_imeComposingText;
}

babel::ipc::KeyDownResponsePayload SessionController::buildImePreeditResponse() const {
  const InputMode mode = activeImeInputMode();
  babel::ipc::KeyDownResponsePayload resp;
  resp.consumed = true;
  resp.action = "UPDATE_PREEDIT";
  resp.markedText = m_imeComposingText;
  const int utf16Len = static_cast<int>(QString::fromStdString(m_imeComposingText).size());
  resp.cursorPosition = std::clamp(m_imeCursorPosition, 0, utf16Len);
  resp.inputMode = inputModeToString(mode);
  if (mode == InputMode::Sentence) {
    resp.previewText = resolveCurrentImePreviewText();
    resp.previewState = outputPreviewState().toStdString();
    if (m_learningTipVisible && !m_learningTipText.isEmpty()) {
      resp.learningTip = m_learningTipText.toStdString();
    }
    resp.teachingState = teachingTipState().toStdString();
    resp.teachingVisible = m_teachingTipVisible;
    if (m_teachingTipState == TeachingTipState::Ready && !m_teachingTipText.isEmpty()) {
      resp.teachingTip = m_teachingTipText.toStdString();
    }
  } else {
    resp.previewState = "Idle";
    resp.teachingState = "Idle";
    resp.teachingVisible = false;
  }

  resp.candidateHint = candidateHintText().toStdString();
  const int pages = totalCandidatePages();
  resp.totalPages = pages;
  resp.pageIndex = currentCandidatePage();
  const auto *cell = activeCandidateCell();
  if (cell && pages > 0) {
    const std::size_t startIdx = static_cast<std::size_t>(resp.pageIndex) * kImeCandidatePageSize;
    const std::size_t endIdx = std::min(startIdx + kImeCandidatePageSize, cell->candidates.size());
    for (std::size_t i = startIdx; i < endIdx; ++i) {
      const auto &cand = cell->candidates[i];
      const QString &label = cand.displayText.isEmpty() ? cand.surfaceForm : cand.displayText;
      resp.candidates.push_back(label.toStdString());
    }
  }
  return resp;
}

babel::ipc::KeyDownResponsePayload SessionController::pollImePreview() const {
  if (m_imeComposingText.empty()) {
    babel::ipc::KeyDownResponsePayload resp{false, "NONE", "", "", {}, 0, 0, "", "Idle", ""};
    resp.inputMode = inputModeToString(activeImeInputMode());
    return resp;
  }
  return buildImePreeditResponse();
}

babel::ipc::KeyDownResponsePayload SessionController::switchImeModeAndMaybeCommit(const std::string &appKey,
                                                                                   InputMode nextMode) {
  const InputMode prevMode = imeInputModeForApp(appKey);
  m_activeImeClientAppId = appKey;

  babel::ipc::KeyDownResponsePayload resp;
  resp.consumed = true;
  if (!m_imeComposingText.empty()) {
    resp.action = "COMMIT_TEXT";
    resp.commitText = (prevMode == InputMode::Sentence) ? resolveCurrentImePreviewText(false) : m_imeComposingText;
    resetImeSession();
  } else {
    m_imeRollingContext.clear();
    resp.action = "NONE";
  }

  m_appInputModes[appKey] = nextMode;
  resp.inputMode = inputModeToString(nextMode);
  resp.modeChanged = (nextMode != prevMode);
  return resp;
}

babel::ipc::KeyDownResponsePayload SessionController::syncImeMode(const std::string &clientAppId,
                                                                   const std::string &requestedMode) {
  const std::string appKey = normalizeClientAppId(clientAppId);
  m_activeImeClientAppId = appKey;
  if (!requestedMode.empty()) {
    const InputMode targetMode = stringToInputMode(requestedMode);
    if (targetMode != imeInputModeForApp(appKey)) {
      return switchImeModeAndMaybeCommit(appKey, targetMode);
    }
  }
  babel::ipc::KeyDownResponsePayload resp;
  resp.consumed = false;
  resp.action = "NONE";
  resp.inputMode = inputModeToString(imeInputModeForApp(appKey));
  resp.modeChanged = false;
  return resp;
}

babel::ipc::KeyDownResponsePayload SessionController::handleImeKeyDown(int keyCode, const std::string &characters,
                                                                       int modifiers,
                                                                       const std::string &clientAppId) {
  return handleImeKeyEvent(translateMacOsKeyEvent(keyCode, characters, modifiers), clientAppId);
}

babel::ipc::KeyDownResponsePayload SessionController::handleImeKeyEvent(const ImeKeyEvent &event,
                                                                        const std::string &clientAppId) {
  const auto startTime = std::chrono::steady_clock::now();
  const std::string appKey = normalizeClientAppId(clientAppId);
  m_activeImeClientAppId = appKey;

  const auto finishWithLog = [&](babel::ipc::KeyDownResponsePayload resp) {
    if (resp.inputMode.empty()) {
      resp.inputMode = inputModeToString(imeInputModeForApp(appKey));
    }
    const auto elapsedUs =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - startTime).count();
    spdlog::debug(
        "[IME] keyEvent(app={}, mode={}, key={}, chars='{}', mods=0x{:x}) -> action={} consumed={} marked='{}' "
        "cursor={} preview='{}' state={} commit='{}' cands={} hint='{}' page={}/{} ({}us)",
        appKey, resp.inputMode, static_cast<int>(event.key), event.characters, event.modifiers, resp.action,
        resp.consumed, resp.markedText, resp.cursorPosition, resp.previewText, resp.previewState, resp.commitText,
        resp.candidates.size(), resp.candidateHint, resp.pageIndex, resp.totalPages, elapsedUs);
    if (elapsedUs > 5000) {
      spdlog::warn("[IME] Slow keyDown handling detected: {}us for composing='{}'", elapsedUs, m_imeComposingText);
    }
    return resp;
  };

  const InputMode curMode = imeInputModeForApp(appKey);
  const bool hasCtrlOrMeta =
      hasImeModifier(event.modifiers, ImeModifier::Control) || hasImeModifier(event.modifiers, ImeModifier::Meta);

  // 最高优先级：跨平台统一 Alt+\ 在 纯英文 -> 字词 -> 整句 -> 纯英文 间循环切换（无视预编辑态与当前模式）
  const bool isModeToggle = !hasCtrlOrMeta && hasImeModifier(event.modifiers, ImeModifier::Alt) &&
                            !hasImeModifier(event.modifiers, ImeModifier::Shift) &&
                            event.key == ImeKey::Backslash;
  if (isModeToggle) {
    return finishWithLog(switchImeModeAndMaybeCommit(appKey, nextInputMode(curMode)));
  }

  // 纯英文直通模式：除 Alt+\ 外一律放行透传
  if (curMode == InputMode::DirectEnglish) {
    babel::ipc::KeyDownResponsePayload passthrough{false, "NONE", "", "", {}, 0, 0, "", "Idle", ""};
    passthrough.inputMode = "DirectEnglish";
    return finishWithLog(std::move(passthrough));
  }

  const bool isComposingWordJump = !m_imeComposingText.empty() && !hasCtrlOrMeta &&
                                   hasImeModifier(event.modifiers, ImeModifier::Alt) &&
                                   !hasImeModifier(event.modifiers, ImeModifier::Shift) &&
                                   (event.key == ImeKey::Left || event.key == ImeKey::Right);
  const bool isComposingAltEnter = curMode == InputMode::Sentence && !m_imeComposingText.empty() && !hasCtrlOrMeta &&
                                   hasImeModifier(event.modifiers, ImeModifier::Alt) &&
                                   !hasImeModifier(event.modifiers, ImeModifier::Shift) &&
                                   event.key == ImeKey::Enter;
  const bool isComposingAltSlash = curMode == InputMode::Sentence && !m_imeComposingText.empty() && !hasCtrlOrMeta &&
                                   hasImeModifier(event.modifiers, ImeModifier::Alt) &&
                                   !hasImeModifier(event.modifiers, ImeModifier::Shift) &&
                                   event.key == ImeKey::Slash;
  if (hasCtrlOrMeta ||
      (hasImeModifier(event.modifiers, ImeModifier::Alt) && !isComposingWordJump && !isComposingAltEnter &&
       !isComposingAltSlash)) {
    if (!m_imeComposingText.empty() || !m_imeRollingContext.isEmpty()) {
      resetImeSession();
    }
    return finishWithLog(babel::ipc::KeyDownResponsePayload{false, "NONE", "", "", {}, 0, 0, "", "", ""});
  }

  // 空组字态：仅接受英文字母进入混输组字会话（导航键、Delete、Home/End、Option+/ 等全部透传宿主）
  if (m_imeComposingText.empty()) {
    if (curMode == InputMode::Word && event.key == ImeKey::Enter && !m_imeRollingContext.isEmpty()) {
      m_imeRollingContext.clear();
    }
    if (event.key == ImeKey::Printable && event.characters.size() == 1 &&
        ((event.characters[0] >= 'a' && event.characters[0] <= 'z') ||
         (event.characters[0] >= 'A' && event.characters[0] <= 'Z'))) {
      m_imeComposingText.push_back(event.characters[0]);
      m_imeCursorPosition = 1;
      syncImeComposingPipeline();
      return finishWithLog(buildImePreeditResponse());
    }
    return finishWithLog(babel::ipc::KeyDownResponsePayload{false, "NONE", "", "", {}, 0, 0, "", "", ""});
  }

  if (isComposingAltSlash) {
    // 预编辑态下 Option+/（Alt+/）：慢流已就绪时切换教学提示；未就绪时消费为 no-op，严禁泄漏字符或终止预编辑
    toggleTeachingTip();
    return finishWithLog(buildImePreeditResponse());
  }

  const auto insertTextAtCursor = [&](const std::string &utf8) {
    QString text = QString::fromStdString(m_imeComposingText);
    const int pos = std::clamp(m_imeCursorPosition, 0, static_cast<int>(text.size()));
    const QString qInsert = QString::fromStdString(utf8);
    text.insert(pos, qInsert);
    m_imeComposingText = text.toStdString();
    m_imeCursorPosition = pos + static_cast<int>(qInsert.size());
    syncImeComposingPipeline();
    return finishWithLog(buildImePreeditResponse());
  };

  if (event.key == ImeKey::Escape) {
    // 两段式 Esc：候选栏非空时先收起候选（保留预编辑以便继续移动光标或键入字符）；为空时再取消会话
    if (dismissCandidates()) {
      return finishWithLog(buildImePreeditResponse());
    }
    resetImeSession();
    return finishWithLog(
        babel::ipc::KeyDownResponsePayload{true, "UPDATE_PREEDIT", "", "", {}, 0, 0, "", "Idle", "", "", 0});
  }

  if (event.key == ImeKey::Enter) {
    // 整句模式：默认 Enter 提交英文主句、Alt+Enter 提交中文；字词模式：直接提交当前词形并清空上下文
    babel::ipc::KeyDownResponsePayload commitResp;
    commitResp.consumed = true;
    commitResp.action = "COMMIT_TEXT";
    commitResp.commitText = (curMode == InputMode::Sentence)
                                ? resolveCurrentImePreviewText(isComposingAltEnter)
                                : m_imeComposingText;
    resetImeSession();
    return finishWithLog(std::move(commitResp));
  }

  if (event.key == ImeKey::Left || event.key == ImeKey::Right) {
    if (!hasImeModifier(event.modifiers, ImeModifier::Shift)) {
      const QString text = QString::fromStdString(m_imeComposingText);
      if (event.key == ImeKey::Left) {
        m_imeCursorPosition = isComposingWordJump ? jumpWordLeftUtf16(text, m_imeCursorPosition)
                                                  : stepLeftUtf16(text, m_imeCursorPosition);
      } else {
        m_imeCursorPosition = isComposingWordJump ? jumpWordRightUtf16(text, m_imeCursorPosition)
                                                  : stepRightUtf16(text, m_imeCursorPosition);
      }
      syncImeComposingPipeline();
    }
    return finishWithLog(buildImePreeditResponse());
  }

  if (event.key == ImeKey::Home || event.key == ImeKey::End) {
    if (!hasImeModifier(event.modifiers, ImeModifier::Shift)) {
      const int len = static_cast<int>(QString::fromStdString(m_imeComposingText).size());
      m_imeCursorPosition = (event.key == ImeKey::Home) ? 0 : len;
      syncImeComposingPipeline();
    }
    return finishWithLog(buildImePreeditResponse());
  }

  if (event.key == ImeKey::Backspace) {
    QString text = QString::fromStdString(m_imeComposingText);
    const int pos = std::clamp(m_imeCursorPosition, 0, static_cast<int>(text.size()));
    if (pos > 0) {
      const int prev = stepLeftUtf16(text, pos);
      text.remove(prev, pos - prev);
      m_imeComposingText = text.toStdString();
      m_imeCursorPosition = prev;
    }
    if (m_imeComposingText.empty()) {
      if (curMode == InputMode::Word) {
        clearImeWordCompositionKeepRollingContext();
      } else {
        resetImeSession();
      }
      return finishWithLog(
          babel::ipc::KeyDownResponsePayload{true, "UPDATE_PREEDIT", "", "", {}, 0, 0, "", "Idle", "", "", 0});
    }
    if (pos > 0) {
      syncImeComposingPipeline();
    }
    return finishWithLog(buildImePreeditResponse());
  }

  if (event.key == ImeKey::ForwardDelete) {
    QString text = QString::fromStdString(m_imeComposingText);
    const int len = static_cast<int>(text.size());
    const int pos = std::clamp(m_imeCursorPosition, 0, len);
    if (pos < len) {
      const int next = stepRightUtf16(text, pos);
      text.remove(pos, next - pos);
      m_imeComposingText = text.toStdString();
      m_imeCursorPosition = pos;
    }
    if (m_imeComposingText.empty()) {
      if (curMode == InputMode::Word) {
        clearImeWordCompositionKeepRollingContext();
      } else {
        resetImeSession();
      }
      return finishWithLog(
          babel::ipc::KeyDownResponsePayload{true, "UPDATE_PREEDIT", "", "", {}, 0, 0, "", "Idle", "", "", 0});
    }
    if (pos < len) {
      syncImeComposingPipeline();
    }
    return finishWithLog(buildImePreeditResponse());
  }

  // 字词模式选词与分隔符直出：选词（Tab / 1–5）立即上屏候选；Space 或界符直接上屏原文+符号
  if (curMode == InputMode::Word) {
    const auto commitWordCandidate = [&](int number) -> std::optional<babel::ipc::KeyDownResponsePayload> {
      if (number < 1 || number > kImeCandidatePageSize) {
        return std::nullopt;
      }
      const auto *cell = activeCandidateCell();
      if (!cell) {
        return std::nullopt;
      }
      const int safePage = currentCandidatePage();
      const std::size_t candIdx =
          static_cast<std::size_t>(safePage) * kImeCandidatePageSize + static_cast<std::size_t>(number - 1);
      if (candIdx >= cell->candidates.size()) {
        return std::nullopt;
      }
      const int tokenIdx = m_normalizedCandidate.lattice.currentTokenIndex;
      const QString selected = cell->candidates[candIdx].surfaceForm;
      if (m_userLexiconStore && tokenIdx >= 0 &&
          tokenIdx < static_cast<int>(m_normalizedCandidate.lattice.cells.size())) {
        const auto ctx =
            buildModeContextWindow(m_normalizedCandidate.lattice, tokenIdx, InputMode::Word, m_imeRollingContext);
        m_userLexiconStore->recordSelection(ctx.immediatePrevToken(), selected.toStdString());
        emit userLexiconChanged();
      }
      appendRollingContext(m_imeRollingContext, selected);
      triggerNeuralPrefetch(buildModeContextWindow({}, 0, InputMode::Word, m_imeRollingContext));
      clearImeWordCompositionKeepRollingContext();

      babel::ipc::KeyDownResponsePayload commitResp;
      commitResp.consumed = true;
      commitResp.action = "COMMIT_TEXT";
      commitResp.commitText = selected.toStdString();
      commitResp.inputMode = "Word";
      return commitResp;
    };

    if (event.key == ImeKey::Tab && !hasImeModifier(event.modifiers, ImeModifier::Shift)) {
      if (auto committed = commitWordCandidate(1)) {
        return finishWithLog(std::move(*committed));
      }
      return finishWithLog(buildImePreeditResponse());
    }

    if (const auto *activeCell = activeCandidateCell()) {
      const int pageCount = [&]() {
        const int total = static_cast<int>(activeCell->candidates.size());
        const int start = currentCandidatePage() * kImeCandidatePageSize;
        return std::clamp(total - start, 0, kImeCandidatePageSize);
      }();
      if (!hasImeModifier(event.modifiers, ImeModifier::Shift) && event.characters.size() == 1 &&
          event.characters[0] >= '1' && event.characters[0] <= static_cast<char>('0' + kImeCandidatePageSize)) {
        const int num = event.characters[0] - '0';
        if (num <= pageCount) {
          if (auto committed = commitWordCandidate(num)) {
            return finishWithLog(std::move(*committed));
          }
        }
        return finishWithLog(buildImePreeditResponse());
      }
      if (event.key == ImeKey::Minus) {
        previousCandidatePage();
        return finishWithLog(buildImePreeditResponse());
      }
      if (event.key == ImeKey::Equal) {
        nextCandidatePage();
        return finishWithLog(buildImePreeditResponse());
      }
    }

    const bool isWordCommitDelimiter =
        (event.key == ImeKey::Space) ||
        (!hasImeModifier(event.modifiers, ImeModifier::Alt) && event.characters.size() == 1 &&
         babel::fastpath::FastCorrector::isWordBoundaryDelimiter(
             QChar(static_cast<unsigned char>(event.characters[0]))));
    if (isWordCommitDelimiter) {
      const std::string delim = (event.key == ImeKey::Space) ? std::string(" ") : event.characters;
      QString committed = QString::fromStdString(m_imeComposingText);
      const int pos = std::clamp(m_imeCursorPosition, 0, static_cast<int>(committed.size()));
      const QString rawWordBeforeDelim = committed;
      committed.insert(pos, QString::fromStdString(delim));
      appendRollingContext(m_imeRollingContext, rawWordBeforeDelim);
      triggerNeuralPrefetch(buildModeContextWindow({}, 0, InputMode::Word, m_imeRollingContext));
      clearImeWordCompositionKeepRollingContext();

      babel::ipc::KeyDownResponsePayload commitResp;
      commitResp.consumed = true;
      commitResp.action = "COMMIT_TEXT";
      commitResp.commitText = committed.toStdString();
      commitResp.inputMode = "Word";
      return finishWithLog(std::move(commitResp));
    }

    if ((event.key == ImeKey::Printable || event.key == ImeKey::Minus || event.key == ImeKey::Equal ||
         event.key == ImeKey::Slash || event.key == ImeKey::Backslash) &&
        !event.characters.empty()) {
      const unsigned char first = static_cast<unsigned char>(event.characters[0]);
      if (first >= 0x20 && first != 0x7F) {
        return insertTextAtCursor(event.characters);
      }
    }
    return finishWithLog(buildImePreeditResponse());
  }

  // 整句模式：Space 在当前光标处插入空格，触发词切分与整句更新（不触发隐式直出）
  if (event.key == ImeKey::Space) {
    return insertTextAtCursor(" ");
  }

  // 整句模式：在 IMKit 内执行非破坏性手选覆盖（使用当前句 lattice，不触碰工作台属性）
  const auto selectSentenceCandidateInIme = [&](int number) {
    if (number < 1 || number > kImeCandidatePageSize) {
      return;
    }
    const auto *cell = activeCandidateCell();
    if (!cell) {
      return;
    }
    const int safePage = currentCandidatePage();
    const std::size_t candIdx =
        static_cast<std::size_t>(safePage) * kImeCandidatePageSize + static_cast<std::size_t>(number - 1);
    if (candIdx >= cell->candidates.size()) {
      return;
    }
    const int tokenIdx = m_normalizedCandidate.lattice.currentTokenIndex;
    if (tokenIdx < 0 || tokenIdx >= static_cast<int>(m_manualOverrides.size()) ||
        tokenIdx >= static_cast<int>(m_normalizedCandidate.lattice.cells.size())) {
      return;
    }
    const QString selected = cell->candidates[candIdx].surfaceForm;
    m_manualOverrides[static_cast<std::size_t>(tokenIdx)] = selected;
    m_normalizedCandidate.lattice.cells[static_cast<std::size_t>(tokenIdx)].manualOverride = selected;
    if (m_userLexiconStore) {
      const auto ctx = buildContextWindow(m_normalizedCandidate.lattice, tokenIdx);
      m_userLexiconStore->recordSelection(ctx.immediatePrevToken(), selected.toStdString());
      emit userLexiconChanged();
    }
    triggerNeuralPrefetch(buildContextWindow(m_normalizedCandidate.lattice, tokenIdx + 1));
    m_candidatesDismissedByEsc = true;
    refreshNormalizedAndSlowPath(InputMode::Sentence);
    emit imeCompositionChanged();
  };

  // Tab（非 Shift+Tab）：候选栏可见时等效于按数字 1 确认当前页第 1 候选；已收起或无候选时仅消费按键不插字符
  if (event.key == ImeKey::Tab) {
    if (!hasImeModifier(event.modifiers, ImeModifier::Shift) && activeCandidateCell() != nullptr) {
      selectSentenceCandidateInIme(1);
    }
    return finishWithLog(buildImePreeditResponse());
  }

  // 候选栏非空时：1–5 执行非破坏性手动纠偏选词，-/= 执行上下翻页；候选为空时允许作为字符录入
  if (const auto *activeCell = activeCandidateCell()) {
    const int pageCount = [&]() {
      const int total = static_cast<int>(activeCell->candidates.size());
      const int start = currentCandidatePage() * kImeCandidatePageSize;
      return std::clamp(total - start, 0, kImeCandidatePageSize);
    }();
    if (!hasImeModifier(event.modifiers, ImeModifier::Shift) && event.characters.size() == 1 &&
        event.characters[0] >= '1' && event.characters[0] <= static_cast<char>('0' + kImeCandidatePageSize)) {
      const int num = event.characters[0] - '0';
      if (num <= pageCount) {
        selectSentenceCandidateInIme(num);
      }
      return finishWithLog(buildImePreeditResponse());
    }
    if (event.key == ImeKey::Minus) {
      previousCandidatePage();
      return finishWithLog(buildImePreeditResponse());
    }
    if (event.key == ImeKey::Equal) {
      nextCandidatePage();
      return finishWithLog(buildImePreeditResponse());
    }
  }

  // 在当前光标处插入可打印字符（含候选收起时的 `-`/`=`、普通 `/` / `\` 以及字母、标点、数字等）
  if ((event.key == ImeKey::Printable || event.key == ImeKey::Minus || event.key == ImeKey::Equal ||
       event.key == ImeKey::Slash || event.key == ImeKey::Backslash) &&
      !event.characters.empty()) {
    const unsigned char first = static_cast<unsigned char>(event.characters[0]);
    if (first >= 0x20 && first != 0x7F) {
      return insertTextAtCursor(event.characters);
    }
  }

  return finishWithLog(buildImePreeditResponse());
}

}  // namespace babel::session
