#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "babel/src/fastpath/ContextReranker.h"
#include "babel/src/fastpath/FastCorrector.h"
#include "babel/src/fastpath/GwoyeuRadicalTable.h"
#include "babel/src/fastpath/NeuralContextCache.h"
#include "babel/src/fastpath/NeuralContextPredictor.h"
#include "babel/src/fastpath/UserLexiconStore.h"
#include "babel/src/fastpath/XiaoheEncoder.h"
#include "babel/src/ipc/IpcMessage.h"
#include "babel/src/session/DraftTypes.h"
#include "babel/src/session/ImeKeyEvent.h"
#include "babel/src/session/InputMode.h"
#include "babel/src/session/OutputPreviewTypes.h"
#include "babel/src/slowpath/ModelCatalog.h"
#include "babel/src/slowpath/OpenAiCompatibleBackend.h"
#include "babel/src/slowpath/SlowPathBackend.h"

class QTimer;

namespace babel::slowpath {
class DebounceScheduler;
class LlmEngine;
}  // namespace babel::slowpath
namespace babel::inject {
class ClipboardWriter;
}  // namespace babel::inject

namespace babel::session {

/// 暴露给 QML 与系统输入法 IPC 服务的统一会话控制器（contracts/qml-cpp-session-interface.md）。
/// 承载主窗口工作台与统一 IMKit 通道的全部可观察状态与快/慢流协同逻辑。
class SessionController : public QObject {
  Q_OBJECT

  Q_PROPERTY(QString rawInputSlotText READ rawInputSlotText NOTIFY rawInputSlotTextChanged)
  Q_PROPERTY(QString outputPreviewText READ outputPreviewText NOTIFY outputPreviewTextChanged)
  Q_PROPERTY(QString outputPreviewState READ outputPreviewState NOTIFY outputPreviewStateChanged)
  Q_PROPERTY(QString learningTipText READ learningTipText NOTIFY learningTipTextChanged)
  Q_PROPERTY(bool learningTipVisible READ learningTipVisible NOTIFY learningTipVisibleChanged)
  Q_PROPERTY(bool modelAvailable READ modelAvailable NOTIFY modelAvailableChanged)
  // 002-lattice-dict-model-switch（contracts/qml-cpp-session-interface.md 二/三/四）：
  // 设置页面/模型热切换新增只读属性。
  Q_PROPERTY(QString currentModelName READ currentModelName NOTIFY currentModelNameChanged)
  Q_PROPERTY(bool modelSwitching READ modelSwitching NOTIFY modelSwitchingChanged)
  Q_PROPERTY(QVariantList availableModels READ availableModels NOTIFY availableModelsChanged)
  Q_PROPERTY(QVariantList recommendedProfiles READ recommendedProfilesVariant CONSTANT)
  Q_PROPERTY(QString fallbackNoticeText READ fallbackNoticeText NOTIFY fallbackNoticeTextChanged)
  Q_PROPERTY(bool settingsVisible READ settingsVisible NOTIFY settingsVisibleChanged)
  // 005-learning-tip-generation（contracts/qml-cpp-session-interface-increment.md
  // 一，data-model.md 三.1）：学习提示气泡开关，默认开启（FR-008），不跨应用
  // 重启持久化。
  Q_PROPERTY(
      bool learningTipEnabled READ learningTipEnabled WRITE setLearningTipEnabled NOTIFY learningTipEnabledChanged)
  // 统一输入法与同屏工作台核心状态（Daemon IPC、主窗口测试台、独立快捷键浮窗共用同一状态机与 FastCorrector 管线）
  Q_PROPERTY(QVariantList currentCandidates READ currentCandidates NOTIFY currentCandidatesChanged)
  Q_PROPERTY(QString candidateHintText READ candidateHintText NOTIFY currentCandidatesChanged)
  Q_PROPERTY(int currentCandidatePage READ currentCandidatePage NOTIFY currentCandidatesChanged)
  Q_PROPERTY(int totalCandidatePages READ totalCandidatePages NOTIFY currentCandidatesChanged)
  Q_PROPERTY(bool hasPreviousCandidatePage READ hasPreviousCandidatePage NOTIFY currentCandidatesChanged)
  Q_PROPERTY(bool hasNextCandidatePage READ hasNextCandidatePage NOTIFY currentCandidatesChanged)
  Q_PROPERTY(QString debugPreviewText READ debugPreviewText NOTIFY debugPreviewTextChanged)
  Q_PROPERTY(QString slowPathGlossPreviewText READ slowPathGlossPreviewText NOTIFY slowPathGlossPreviewTextChanged)
  Q_PROPERTY(bool mainWindowVisible READ mainWindowVisible WRITE setMainWindowVisible NOTIFY mainWindowVisibleChanged)
  Q_PROPERTY(QString workbenchCommittedText READ workbenchCommittedText NOTIFY workbenchCommittedTextChanged)
  Q_PROPERTY(QStringList workbenchHistory READ workbenchHistory NOTIFY workbenchCommittedTextChanged)
  Q_PROPERTY(QString composingPreeditText READ composingPreeditText NOTIFY imeCompositionChanged)
  Q_PROPERTY(QStringList candidateList READ candidateList NOTIFY imeCompositionChanged)
  Q_PROPERTY(int candidatePageIndex READ candidatePageIndex NOTIFY imeCompositionChanged)
  Q_PROPERTY(int candidateTotalPages READ candidateTotalPages NOTIFY imeCompositionChanged)
  // 015-context-statistical-reranking：已学习个人选词记忆条数（供设置页展示与清空）
  Q_PROPERTY(int userLexiconEntryCount READ userLexiconEntryCount NOTIFY userLexiconChanged)
  // 016-neural-context-reranker：独立轻量小模型语义重排开关与可用性状态
  Q_PROPERTY(bool neuralRerankerEnabled READ neuralRerankerEnabled WRITE setNeuralRerankerEnabled
                 NOTIFY neuralRerankerStateChanged)
  Q_PROPERTY(bool neuralRerankerAvailable READ neuralRerankerAvailable NOTIFY neuralRerankerStateChanged)
  Q_PROPERTY(QString neuralRerankerModelName READ neuralRerankerModelName NOTIFY neuralRerankerStateChanged)
  // 018-multi-scheme-compact-dict：三种中文输入方案开关（持久化）
  Q_PROPERTY(bool pinyinSchemeEnabled READ pinyinSchemeEnabled WRITE setPinyinSchemeEnabled
                 NOTIFY inputSchemesChanged)
  Q_PROPERTY(bool xiaoheSchemeEnabled READ xiaoheSchemeEnabled WRITE setXiaoheSchemeEnabled
                 NOTIFY inputSchemesChanged)
  Q_PROPERTY(bool gwoyeuSchemeEnabled READ gwoyeuSchemeEnabled WRITE setGwoyeuSchemeEnabled
                 NOTIFY inputSchemesChanged)
  // 024-ui-redesign-and-teaching-panel：按需教学提示状态与显隐控制
  Q_PROPERTY(bool canShowTeachingTip READ canShowTeachingTip NOTIFY outputPreviewStateChanged)
  Q_PROPERTY(bool teachingTipVisible READ teachingTipVisible NOTIFY teachingTipStateChanged)
  Q_PROPERTY(QString teachingTipState READ teachingTipState NOTIFY teachingTipStateChanged)
  Q_PROPERTY(QString teachingTipText READ teachingTipText NOTIFY teachingTipTextChanged)
  // 026-input-modes-and-reranker-upgrade：工作台独立输入模式（默认 Word，不跨重启持久化）
  Q_PROPERTY(QString workbenchInputMode READ workbenchInputMode WRITE setWorkbenchInputMode
                 NOTIFY workbenchInputModeChanged)
  // 027-compact-gloss-and-openai-slowpath：慢流推理提供方与 OpenAI 兼容远端配置
  Q_PROPERTY(QString slowPathProvider READ slowPathProvider WRITE setSlowPathProvider
                 NOTIFY remoteSlowPathConfigChanged)
  Q_PROPERTY(QString remoteBaseUrl READ remoteBaseUrl NOTIFY remoteSlowPathConfigChanged)
  Q_PROPERTY(QString remoteModelName READ remoteModelName NOTIFY remoteSlowPathConfigChanged)
  Q_PROPERTY(QString remoteApiKey READ remoteApiKey NOTIFY remoteSlowPathConfigChanged)
  Q_PROPERTY(int remoteDebounceMs READ remoteDebounceMs NOTIFY remoteSlowPathConfigChanged)
  Q_PROPERTY(bool remoteDisableThinking READ remoteDisableThinking NOTIFY remoteSlowPathConfigChanged)
  Q_PROPERTY(QString remoteLastError READ remoteLastError NOTIFY remoteLastErrorChanged)

 public:
  static constexpr int kImeCandidatePageSize = 5;
  static constexpr int kMaxRollingContextChars = 64;

  explicit SessionController(QObject *parent = nullptr);
  ~SessionController() override;

  /// 装配生产环境的真实依赖（FastCorrector/LlmEngine/DebounceScheduler/ClipboardWriter）
  /// 并启动慢流轮询定时器。仅由 main.cpp 在生产环境调用；单元测试应改用 setXxx() 注入测试替身。
  void bootstrapPlatformDefaults();

  QString rawInputSlotText() const { return m_normalizedCandidate.content; }
  QString outputPreviewText() const { return m_outputPreview.content; }
  QString outputPreviewState() const;
  QString learningTipText() const { return m_learningTipText; }
  bool learningTipVisible() const { return m_learningTipVisible; }
  bool modelAvailable() const { return m_modelAvailable; }

  /// 当前慢流实际加载模型的文件名（不含路径），模型不可用时为空字符串。
  QString currentModelName() const;
  bool modelSwitching() const { return m_modelRuntimeState.isSwitching; }
  /// 约定本地模型目录下扫描到的全部模型文件条目（每次读取时重新扫描，
  /// `ModelCatalog::scan()` 为轻量级文件系统枚举+4 字节头校验，FR-011）。
  QVariantList availableModels() const;
  /// 固定三档推荐模型说明性数据（FR-012），非扫描结果、不持久化。
  std::vector<babel::slowpath::RecommendedModelProfile> recommendedProfiles() const;
  QVariantList recommendedProfilesVariant() const;
  QString fallbackNoticeText() const { return m_modelRuntimeState.lastFallbackNotice; }
  bool settingsVisible() const { return m_settingsVisible; }

  /// 005-learning-tip-generation（T006，FR-008 默认开启，不持久化）。
  bool learningTipEnabled() const { return m_learningTipEnabled; }
  /// 用户在设置页面切换开关时调用（实现见 T007）：当且仅当切换为 false 且
  /// 当前已展示内容时，立即清空已展示的学习提示内容（FR-008"立即生效"）。
  void setLearningTipEnabled(bool enabled);

  /// 015-context-statistical-reranking：当前已学习的个人选词记忆条目总数。
  int userLexiconEntryCount() const;

  /// 016-neural-context-reranker：轻量本地语义重排开关与就绪状态。
  bool neuralRerankerEnabled() const;
  void setNeuralRerankerEnabled(bool enabled);
  bool neuralRerankerAvailable() const;
  QString neuralRerankerModelName() const;

  /// 018-multi-scheme-compact-dict：多中文输入方案开关（支持 QSettings 持久化）。
  bool pinyinSchemeEnabled() const { return m_pinyinSchemeEnabled; }
  void setPinyinSchemeEnabled(bool enabled);
  bool xiaoheSchemeEnabled() const { return m_xiaoheSchemeEnabled; }
  void setXiaoheSchemeEnabled(bool enabled);
  bool gwoyeuSchemeEnabled() const { return m_gwoyeuSchemeEnabled; }
  void setGwoyeuSchemeEnabled(bool enabled);
  /// 供测试注入隔离的 QSettings INI 存储路径（避免读写开发者真实用户偏好文件）。
  void setSchemeSettingsFilePath(const QString &iniFilePath);

  /// 供测试/集成装配注入依赖（非 QML 可见），均为非拥有裸指针语义以外的所有权转移。
  void setFastCorrector(std::unique_ptr<babel::fastpath::FastCorrector> corrector);
  void setSharedFastCorrector(std::shared_ptr<babel::fastpath::FastCorrector> corrector);
  void setUserLexiconStore(std::shared_ptr<babel::fastpath::UserLexiconStore> store);
  void setContextReranker(std::shared_ptr<babel::fastpath::IContextReranker> reranker);
  void setNeuralContextPredictor(std::shared_ptr<babel::fastpath::INeuralContextPredictor> predictor);
  std::shared_ptr<babel::fastpath::NeuralContextCache> neuralContextCache() const {
    return m_neuralContextCache;
  }
  void setDebounceScheduler(std::unique_ptr<babel::slowpath::DebounceScheduler> scheduler);
  /// 供测试初始化直连 `onSlowPathTriggered` 的防抖调度器（不启动后台定时器）。
  void enableSlowPathTriggering(int debounceWindowMs = 0);
  void setLlmEngine(std::shared_ptr<babel::slowpath::LlmEngine> engine);
  /// 027：注入任意 SlowPathBackend 替身（供 Mock/远端集成测试使用）。
  void setSlowPathBackend(std::shared_ptr<babel::slowpath::SlowPathBackend> backend);
  using TeachingTipGeneratorFn = std::function<QString(const QString &, const QString &, const QString &,
                                                       const std::atomic<bool> *)>;
  /// 供测试注入按需教学提示生成替身（支持模拟异步延迟与协作取消）。
  void setTeachingTipGeneratorForTest(TeachingTipGeneratorFn generator);
  /// 供单元测试直接设置已就绪的慢流输出快照（无需真实 GGUF 模型文件即可测试教学提示状态机）。
  void setReadyPreviewForTest(const QString &rawDraft, const QString &englishOutput,
                              const QString &chineseGloss = QString(), const QString &modelFileName = QString());
  void setClipboardWriter(std::unique_ptr<babel::inject::ClipboardWriter> writer);

  bool canShowTeachingTip() const;
  bool teachingTipVisible() const { return m_teachingTipVisible; }
  QString teachingTipState() const;
  QString teachingTipText() const { return m_teachingTipText; }

  /// 027：慢流推理提供方切换与远端 OpenAI 兼容配置访问接口
  QString slowPathProvider() const;
  void setSlowPathProvider(const QString &provider);
  QString remoteBaseUrl() const { return QString::fromStdString(m_remoteConfig.baseUrl); }
  QString remoteModelName() const { return QString::fromStdString(m_remoteConfig.modelName); }
  QString remoteApiKey() const { return QString::fromStdString(m_remoteConfig.apiKey); }
  int remoteDebounceMs() const { return m_remoteConfig.debounceMs; }
  bool remoteDisableThinking() const { return m_remoteConfig.disableThinking; }
  QString remoteLastError() const { return m_remoteLastError; }

  std::shared_ptr<babel::fastpath::FastCorrector> fastCorrector() const { return m_fastCorrector; }

  QString composingPreeditText() const;
  QStringList candidateList() const;
  int candidatePageIndex() const;
  int candidateTotalPages() const;

  /// 当前光标锚定词的当前页 1–9 手动纠偏/英文补全候选列表（供工作台与 IMKit 共用）
  QVariantList currentCandidates() const;
  /// 纯字母词元在三类词库均无命中时的只读中性提示（不可被数字键选中）
  QString candidateHintText() const;
  int currentCandidatePage() const;
  int totalCandidatePages() const;
  bool hasPreviousCandidatePage() const;
  bool hasNextCandidatePage() const;
  QString debugPreviewText() const { return m_debugPreviewText; }
  QString slowPathGlossPreviewText() const { return m_slowPathGlossPreviewText; }

  bool mainWindowVisible() const { return m_mainWindowVisible; }
  void setMainWindowVisible(bool visible);
  QString workbenchCommittedText() const { return m_workbenchCommittedText; }
  QStringList workbenchHistory() const { return m_workbenchHistory; }

  /// 026：工作台独立输入模式（与外部应用模式彻底隔离，不跨重启持久化）
  QString workbenchInputMode() const;
  void setWorkbenchInputMode(const QString &mode);
  InputMode workbenchInputModeEnum() const noexcept { return m_workbenchInputMode; }
  void setWorkbenchInputModeEnum(InputMode mode);
  Q_INVOKABLE void cycleWorkbenchInputMode();

  /// 026：系统输入法按宿主应用标识隔离的输入模式查询与同步（默认 Word，不跨重启持久化）
  InputMode imeInputModeForApp(const std::string &clientAppId) const;
  void setImeInputModeForApp(const std::string &clientAppId, InputMode mode);
  babel::ipc::KeyDownResponsePayload syncImeMode(const std::string &clientAppId,
                                                   const std::string &requestedMode = "");

  /// 统一处理输入法按键事件（按当前宿主应用模式分派：纯英文直通 / 字词上屏 / 整句混输）
  babel::ipc::KeyDownResponsePayload handleImeKeyDown(int keyCode, const std::string &characters, int modifiers = 0,
                                                        const std::string &clientAppId = "default");
  /// 平台无关输入法按键处理入口（供 macOS / Windows / Linux 适配器统一复用）
  babel::ipc::KeyDownResponsePayload handleImeKeyEvent(const ImeKeyEvent &event,
                                                         const std::string &clientAppId = "default");
  /// 无状态导出当前 IMKit 整句组合态最新预览与候选快照（供 POLL_PREVIEW 异步刷新）
  babel::ipc::KeyDownResponsePayload pollImePreview() const;

 public slots:
  /// 每次击键或光标移动后由 QML 调用（cursorPosition < 0 时默认光标位于末尾）。
  Q_INVOKABLE void submitKeystrokes(const QString &text, int cursorPosition = -1);
  /// 011 非破坏性手动纠偏选词：将当前词位纠偏为当前页第 `number`（1–9）项候选，不改变原始输入框内容
  Q_INVOKABLE void selectCandidate(int number);
  /// 切换至当前词候选上一页（`-` 键或点击左三角）
  Q_INVOKABLE void previousCandidatePage();
  /// 切换至当前词候选下一页（`=` 键或点击右三角）
  Q_INVOKABLE void nextCandidatePage();
  /// 两段式 Esc：候选栏非空时收起本次候选并返回 true；若候选栏已为空则返回 false
  Q_INVOKABLE bool dismissCandidates();
  /// 响应 Dock 激活请求弹出并前置主窗口
  Q_INVOKABLE void requestShowMainWindow();
  /// 左侧内嵌测试台按回车确认：默认提交英文主句，`commitSecondaryChinese == true` 时提交中文核对句
  Q_INVOKABLE void confirmWorkbench(bool commitSecondaryChinese = false);
  /// 清空左侧内嵌测试台的已确认输出与历史记录
  Q_INVOKABLE void clearWorkbenchHistory();
  /// 重置当前输入法整句混合缓冲会话
  Q_INVOKABLE void resetImeSession();

  /// 主窗口右上角设置按钮触发；置 settingsVisible = true（FR-010）。
  Q_INVOKABLE void openSettings();
  /// 设置页面"返回"按钮触发；置 settingsVisible = false，回到主视图；MUST NOT
  /// 影响既有会话数据（FR-010/FR-014）。
  Q_INVOKABLE void closeSettings();
  /// 热切换至 `filePath` 指定的模型文件（research.md §8）：非 UI 线程构造新
  /// `LlmEngine`，加载失败时按 FR-013 执行级联回退直至低配默认模型。
  Q_INVOKABLE void switchModel(const QString &filePath);
  /// 015-context-statistical-reranking：一键清空全部个人选词记忆并立即恢复冷启动候选排序。
  Q_INVOKABLE void clearUserLexiconMemory();
  /// 024-ui-redesign-and-teaching-panel：切换按需教学提示面板（慢流未就绪时为 no-op）。
  Q_INVOKABLE void toggleTeachingTip();
  /// 024-ui-redesign-and-teaching-panel：收起教学提示面板（生成中则中止后台任务）。
  Q_INVOKABLE void closeTeachingTip();
  /// 027-compact-gloss-and-openai-slowpath：应用并持久化远端 OpenAI 兼容配置。
  Q_INVOKABLE void applyRemoteSlowPathConfig(const QString &baseUrl, const QString &modelName, const QString &apiKey,
                                             int debounceMs, bool disableThinking);

  /// 周期性检查 DebounceScheduler 是否应触发慢流生成（由 bootstrapPlatformDefaults()
  /// 启动的轮询定时器驱动，默认构造不自动启动）。
  void pollSlowPath();

 signals:
  void rawInputSlotTextChanged();
  void outputPreviewTextChanged();
  void outputPreviewStateChanged();
  void learningTipTextChanged();
  void learningTipVisibleChanged();
  void modelAvailableChanged();

  // 002-lattice-dict-model-switch（contracts/qml-cpp-session-interface.md）。
  void currentModelNameChanged();
  void modelSwitchingChanged();
  void availableModelsChanged();
  void fallbackNoticeTextChanged();
  void settingsVisibleChanged();
  /// switchModel() 流程结束时发出：是否成功、最终生效的模型名称（FR-014）。
  void modelSwitchCompleted(bool success, const QString &modelName);
  /// 自动回退发生时发出：提示文案（FR-013）。
  void modelFallbackTriggered(const QString &noticeText);

  /// 005-learning-tip-generation（T006）：learningTipEnabled 取值变化时发出
  /// （构造函数设置初始默认值 true 时不 emit，仅属性变化后才通知）。
  void learningTipEnabledChanged();

  /// 统一输入法预编辑或候选列表状态变化时发出
  void imeCompositionChanged();
  /// 当前词候选列表或页码状态变化时发出
  void currentCandidatesChanged();
  /// 调试预览文本（原文叠加手动纠偏）变更时发出
  void debugPreviewTextChanged();
  /// 整句模式发往慢流的紧凑歧义词参考预览变更时发出（仅调试展示，不影响上屏）
  void slowPathGlossPreviewTextChanged();
  /// 保留兼容信号（011 非破坏性选词不再修改原始输入框文本）
  void candidateReplacementReady(const QString &newText, int newCursorPosition);
  /// 主窗口可见性变化或 Dock 激活请求前置时发出
  void mainWindowVisibleChanged();
  void mainWindowActivateRequested();
  /// 内嵌测试台已确认输出或历史记录变更时发出
  void workbenchCommittedTextChanged();
  /// 015-context-statistical-reranking：选词学习写入或一键清空个人记忆后发出
  void userLexiconChanged();
  /// 016-neural-context-reranker：轻量语义重排开关、模型加载状态变化后发出
  void neuralRerankerStateChanged();
  /// 018-multi-scheme-compact-dict：任一中文输入方案开关或自动转写开关变化时发出
  void inputSchemesChanged();
  /// 024-ui-redesign-and-teaching-panel：教学提示显隐或生命周期状态变化时发出
  void teachingTipStateChanged();
  /// 024-ui-redesign-and-teaching-panel：教学提示正文变更时发出
  void teachingTipTextChanged();
  /// 026-input-modes-and-reranker-upgrade：工作台输入模式变化或模式切换提交需清空工作台输入槽时发出
  void workbenchInputModeChanged();
  void workbenchInputClearRequested();
  /// 027-compact-gloss-and-openai-slowpath：慢流推理提供方/远端配置/错误状态变更
  void remoteSlowPathConfigChanged();
  void remoteLastErrorChanged();

 private:
  static std::string normalizeClientAppId(const std::string &clientAppId);
  InputMode activeImeInputMode() const;
  void clearImeBuffersOnly();
  void clearImeWordCompositionKeepRollingContext();
  void syncImeComposingPipeline();
  void submitKeystrokesInternal(const QString &text, int cursorPosition, bool fromIme, InputMode activeMode);
  std::string resolveCurrentImePreviewText(bool commitSecondaryChinese = false) const;
  babel::ipc::KeyDownResponsePayload switchImeModeAndMaybeCommit(const std::string &appKey, InputMode nextMode);
  void appendRollingContext(QString &buffer, const QString &token);
  babel::fastpath::ContextWindow buildModeContextWindow(const babel::fastpath::PinyinLattice &lattice, int tokenIndex,
                                                        InputMode activeMode, const QString &rollingBuffer) const;
  void cancelInFlightSlowPath();
  void cancelInFlightTeachingTip();
  void invalidateTeachingTip();
  const babel::fastpath::PinyinLatticeCell *anchoredCell() const;
  const babel::fastpath::PinyinLatticeCell *activeCandidateCell() const;
  void alignAndApplyManualOverrides(babel::fastpath::PinyinLattice &lattice);
  void triggerNeuralPrefetch(const babel::fastpath::ContextWindow &ctx);
  void rebuildDebugPreviewText();
  void refreshNormalizedAndSlowPath(InputMode activeMode);
  void loadInputSchemeSettings();
  void saveInputSchemeSettings() const;
  void loadSlowPathSettings();
  void saveSlowPathSettings() const;
  std::shared_ptr<babel::slowpath::SlowPathBackend> activeSlowPathBackend() const;
  void recomputeSlowPathAvailabilityAndDebounce();
  void ensureAuxiliarySchemeDataLoaded();
  void applyInputSchemeOptionsToCorrector();
  babel::ipc::KeyDownResponsePayload buildImePreeditResponse() const;

  void onSlowPathTriggered(const QString &inputSnapshot);
  void resetSessionData(bool clearWorkbenchRollingContext = true);
  void applyModelSwitchResult(std::shared_ptr<babel::slowpath::LlmEngine> engine, bool success,
                              const std::filesystem::path &finalModelPath, const QString &noticeText);

  RawDraftText m_rawDraft;
  NormalizedCandidateText m_normalizedCandidate;
  StandardOutputPreview m_outputPreview;

  QString m_learningTipText;
  bool m_learningTipVisible = false;
  bool m_modelAvailable = false;
  bool m_settingsVisible = false;
  babel::slowpath::ActiveModelRuntimeState m_modelRuntimeState;

  /// 005-learning-tip-generation（T006，FR-008 默认开启，research.md §8 同类
  /// 先例，不跨应用重启持久化）。
  bool m_learningTipEnabled = true;

  std::shared_ptr<babel::fastpath::FastCorrector> m_fastCorrector;
  std::shared_ptr<babel::fastpath::UserLexiconStore> m_userLexiconStore;
  std::shared_ptr<babel::fastpath::NeuralContextCache> m_neuralContextCache;
  std::shared_ptr<babel::fastpath::IContextReranker> m_contextReranker;
  bool m_neuralRerankerEnabled = true;

  // 018-multi-scheme-compact-dict：输入方案开关状态、持久化路径与按需辅助数据缓存
  bool m_pinyinSchemeEnabled = true;
  bool m_xiaoheSchemeEnabled = false;
  bool m_gwoyeuSchemeEnabled = false;
  bool m_schemeSettingsPersistenceEnabled = false;
  QString m_schemeSettingsFilePath;
  bool m_useProductionSchemePaths = false;
  bool m_xiaoheDataLoaded = false;
  bool m_gwoyeuDataLoaded = false;
  babel::fastpath::XiaoheEncoder::ShapeMap m_xiaoheShapes;
  std::vector<babel::fastpath::DictionaryEntry> m_gwoyeuEntries;
  babel::fastpath::GwoyeuRadicalTable m_gwoyeuRadicals;
  std::unique_ptr<babel::slowpath::DebounceScheduler> m_debounceScheduler;
  // 002-lattice-dict-model-switch（research.md §8）：由 unique_ptr 改为
  // shared_ptr，使 onSlowPathTriggered() 后台线程按值捕获的拷贝可延长旧实例
  // 生命周期至"在飞"调用结束，避免 switchModel() 热切换时发生 use-after-free。
  std::shared_ptr<babel::slowpath::LlmEngine> m_llmEngine;
  std::shared_ptr<babel::slowpath::OpenAiCompatibleBackend> m_remoteBackend;
  std::shared_ptr<babel::slowpath::SlowPathBackend> m_customSlowPathBackend;
  babel::slowpath::SlowPathProvider m_slowPathProvider = babel::slowpath::SlowPathProvider::Local;
  babel::slowpath::RemoteSlowPathConfig m_remoteConfig;
  QString m_remoteLastError;
  std::unique_ptr<babel::inject::ClipboardWriter> m_clipboardWriter;
  QTimer *m_pollTimer = nullptr;

  // 统一输入法整句混合缓冲状态、句中 UTF-16 光标位置、词数组非破坏性纠偏状态与多页候选状态
  std::string m_imeComposingText;
  int m_imeCursorPosition = 0;
  QString m_lastSlowPathInput;
  std::uint64_t m_slowPathGenerationSeq = 0;
  std::shared_ptr<std::atomic<bool>> m_activeSlowPathCancel;
  TeachingTipState m_teachingTipState = TeachingTipState::Idle;
  bool m_teachingTipVisible = false;
  QString m_teachingTipText;
  QString m_teachingCacheKey;
  std::uint64_t m_teachingGenerationSeq = 0;
  std::shared_ptr<std::atomic<bool>> m_activeTeachingCancel;
  TeachingTipGeneratorFn m_teachingGeneratorOverride;
  std::vector<QString> m_overrideTokens;
  std::vector<QString> m_manualOverrides;
  QString m_debugPreviewText;
  QString m_slowPathGlossPreviewText;
  int m_candidatePageIndex = 0;
  bool m_candidatesDismissedByEsc = false;
  QString m_lastCandidateText;
  int m_lastAnchorTokenIndex = -1;
  int m_lastCursorPosition = -1;
  bool m_mainWindowVisible = false;
  QString m_workbenchCommittedText;
  QStringList m_workbenchHistory;

  // 026-input-modes-and-reranker-upgrade：模式状态表与隔离滚动前文缓冲（不持久化）
  InputMode m_workbenchInputMode = InputMode::Word;
  std::unordered_map<std::string, InputMode> m_appInputModes;
  std::string m_activeImeClientAppId = "default";
  QString m_workbenchRollingContext;
  QString m_imeRollingContext;
};

}  // namespace babel::session
