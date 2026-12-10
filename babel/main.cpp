#include <QDebug>
#include <QQmlDebuggingEnabler>
#include <QtQuick>
#include <iostream>
#include <spdlog/spdlog.h>

#include <QApplication>
#include <QCoreApplication>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QTimer>

#include <chrono>
#include <filesystem>
#include <iterator>
#include <memory>
#include <system_error>
#include <thread>

#include "babel/src/fastpath/DictionaryPaths.h"
#include "babel/src/fastpath/RimeDictLoader.h"
#include "babel/src/ipc/UnixDomainSocketServer.h"
#include "babel/src/logging/DaemonLogger.h"
#include "babel/src/session/MacOsAppNapGuard.h"
#include "babel/src/session/SessionController.h"

namespace {

/// 025-english-wordform-dict-upgrade：首次启动或随包词库版本变化时，从内嵌 Qt 资源
/// 覆盖部署随包词库与许可声明文件（含 `common-english-words.txt` 与
/// `NOTICE-english-wordfreq.txt`）、删除旧署名文件并清理派生索引库，仅在全部成功后写入
/// 版本哨兵（绝不触碰 `user_lexicon.sqlite3`、`static-bigrams.tsv` 或用户自定义 `.dict.yaml`）。
void deployBundledDictionariesIfNeeded() {
  const std::filesystem::path destDir = babel::fastpath::DictionaryPaths::conventionalDictionaryDirectory();
  const std::string expectedVersion = babel::fastpath::DictionaryPaths::kBundledDictionaryVersion;

  if (!babel::fastpath::RimeDictLoader::needsBundledDictionarySync(destDir, expectedVersion)) {
    spdlog::info("main: 约定词库目录已与随包版本 {} 同步，跳过覆盖部署与索引重建（{}）",
                 expectedVersion, destDir.string());
    return;
  }

  std::error_code ec;
  std::filesystem::create_directories(destDir / "schemes", ec);
  if (ec) {
    spdlog::error("main: 创建约定词库目录失败 {}: {}", destDir.string(), ec.message());
    return;
  }

  static constexpr const char *kBundledFiles[] = {
      "base.dict.yaml",
      "ext.dict.yaml",
      "8105.dict.yaml",
      "LICENSE-rime-frost.txt",
      "NOTICE-rime-frost.txt",
      "NOTICE-english-wordfreq.txt",
      "common-english-words.txt",
      "schemes/xiaohe_shapes.tsv",
      "schemes/gwoyeu_8105.dict.yaml",
      "schemes/gwoyeu_top100k.dict.yaml",
      "schemes/gwoyeu_radicals.tsv",
  };
  int copiedCount = 0;
  bool allCopied = true;
  for (const char *relPath : kBundledFiles) {
    QFile src(QStringLiteral(":/qt/qml/quick/content/dictionaries/%1").arg(QString::fromLatin1(relPath)));
    if (!src.exists()) {
      spdlog::warn("main: 内嵌词库资源缺失，无法部署 {}", relPath);
      allCopied = false;
      continue;
    }
    const std::filesystem::path destPath = destDir / relPath;
    std::filesystem::remove(destPath, ec);
    const QString destPathQStr = QString::fromStdString(destPath.string());
    if (!src.copy(destPathQStr)) {
      spdlog::warn("main: 复制内嵌词库资源到约定目录失败 {} -> {}", relPath, destPath.string());
      allCopied = false;
      continue;
    }
    QFile::setPermissions(destPathQStr,
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup |
                              QFileDevice::ReadOther);
    ++copiedCount;
  }

  static constexpr const char *kLegacyNoticeFiles[] = {
      "LICENSE-rime-ice.txt",
      "NOTICE-rime-ice.txt",
      "schemes/gwoyeu_radicals_8105.dict.yaml",
      "schemes/gwoyeu_radicals_top30k.dict.yaml",
  };
  for (const char *legacyFile : kLegacyNoticeFiles) {
    std::filesystem::remove(destDir / legacyFile, ec);
  }

  const bool dbResetOk = babel::fastpath::RimeDictLoader::resetDictionaryIndexDatabase(
      babel::fastpath::DictionaryPaths::conventionalDictionaryDbPath());

  if (allCopied && dbResetOk) {
    babel::fastpath::RimeDictLoader::writeBundledDictionaryVersion(
        babel::fastpath::DictionaryPaths::conventionalDictionaryVersionFilePath(), expectedVersion);
    spdlog::info("main: 已将 {} 个随包词库资产文件同步至约定目录并标记版本 {}（{}）",
                 copiedCount, expectedVersion, destDir.string());
  } else {
    spdlog::warn("main: 随包词库同步未完全成功（copied={}/{}, dbResetOk={}），暂不写入版本哨兵以便下次重试",
                 copiedCount, static_cast<int>(std::size(kBundledFiles)), dbResetOk);
  }
}

/// 独立部署随包高频英文常用词表
void deployBundledCommonEnglishWordsIfNeeded() {
  const std::filesystem::path destDir = babel::fastpath::DictionaryPaths::conventionalDictionaryDirectory();
  const std::filesystem::path destPath = babel::fastpath::DictionaryPaths::conventionalCommonEnglishWordsFilePath();

  std::error_code ec;
  if (std::filesystem::exists(destPath, ec) && !ec) {
    spdlog::info("main: 约定词库目录已存在高频英文常用词表，跳过首次部署（{}）", destPath.string());
    return;
  }

  std::filesystem::create_directories(destDir, ec);
  if (ec) {
    spdlog::error("main: 创建约定词库目录失败 {}: {}", destDir.string(), ec.message());
    return;
  }

  QFile src(QStringLiteral(":/qt/qml/quick/content/dictionaries/common-english-words.txt"));
  if (!src.exists()) {
    spdlog::warn("main: 内嵌高频英文常用词表资源缺失，跳过部署");
    return;
  }
  QFile::remove(QString::fromStdString(destPath.string()));
  if (!src.copy(QString::fromStdString(destPath.string()))) {
    spdlog::warn("main: 复制内嵌高频英文常用词表资源到约定目录失败 -> {}", destPath.string());
    return;
  }
  spdlog::info("main: 已将随包高频英文常用词表首次部署到约定目录 {}", destPath.string());
}

/// 监听应用激活事件（点击 macOS Dock 图标）：度过 `--daemon` 启动宽限期后，
/// 唤醒并前置主窗口工作台，避免 `--daemon` 冷启动瞬间被系统激活事件误弹出窗口。
class ApplicationActivateFilter : public QObject {
 public:
  ApplicationActivateFilter(babel::session::SessionController *controller, bool startedAsDaemon,
                            QObject *parent = nullptr)
      : QObject(parent),
        m_controller(controller),
        m_startedAsDaemon(startedAsDaemon),
        m_startedAt(std::chrono::steady_clock::now()) {}

  /// 检查宽限期，满足条件时唤醒主窗口工作台
  void tryActivateMainWindow() {
    if (!m_controller) {
      return;
    }
    const auto elapsed = std::chrono::steady_clock::now() - m_startedAt;
    const bool pastDaemonGrace = !m_startedAsDaemon || elapsed > std::chrono::milliseconds(600);
    if (pastDaemonGrace) {
      m_controller->requestShowMainWindow();
    }
  }

 protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (event && event->type() == QEvent::ApplicationActivate) {
      tryActivateMainWindow();
    }
    return QObject::eventFilter(watched, event);
  }

 private:
  babel::session::SessionController *m_controller = nullptr;
  bool m_startedAsDaemon = false;
  std::chrono::steady_clock::time_point m_startedAt;
};

}  // namespace

int main(int argc, char *argv[]) {
  bool isDaemon = false;
  for (int i = 1; i < argc; ++i) {
    if (std::string(argv[i]) == "--daemon") {
      isDaemon = true;
      break;
    }
  }

  babel::logging::DaemonLogger::initialize();

  QApplication app(argc, argv);
  // 禁用 macOS App Nap，避免后台常驻期间 IPC 线程被系统降频导致按键响应超时
  babel::session::MacOsAppNapGuard appNapGuard;
  app.setQuitOnLastWindowClosed(false);
  app.setApplicationDisplayName(QStringLiteral("Babel"));
  app.setOrganizationDomain(QStringLiteral("huable.xyz"));
  app.setOrganizationName(QStringLiteral("Huable"));

#if defined(__APPLE__)
  // 统一设置 Dock / 窗口图标为 AppIcon.icns（优先读取 App Bundle 内部 Resources）
  const QString bundleIconPath = QCoreApplication::applicationDirPath() + QStringLiteral("/../Resources/AppIcon.icns");
  if (QFile::exists(bundleIconPath)) {
    app.setWindowIcon(QIcon(bundleIconPath));
  }
#endif

  deployBundledDictionariesIfNeeded();
  deployBundledCommonEnglishWordsIfNeeded();

  spdlog::info("main: 启动统一单进程运行时（初始主窗口可见: {}, IPC Daemon 常驻开启）", !isDaemon);
  babel::session::SessionController sessionController;
  sessionController.bootstrapPlatformDefaults();
  sessionController.setMainWindowVisible(!isDaemon);

  auto server = std::make_unique<babel::ipc::UnixDomainSocketServer>(&sessionController, &app);
  if (!server->start()) {
    spdlog::error("main: 启动 Unix Domain Socket 服务失败");
    if (isDaemon) {
      return -1;
    }
  }

  ApplicationActivateFilter activateFilter(&sessionController, isDaemon);
  app.installEventFilter(&activateFilter);
  QObject::connect(&app, &QGuiApplication::applicationStateChanged, &activateFilter,
                   [&activateFilter](Qt::ApplicationState state) {
                     if (state == Qt::ApplicationActive) {
                       activateFilter.tryActivateMainWindow();
                     }
                   });

  QQmlApplicationEngine engine;
  qmlRegisterSingletonInstance<babel::session::SessionController>("quick", 1, 0, "SessionController",
                                                                  &sessionController);
  engine.loadFromModule("quick", "Main");

  const auto &rootObjects = engine.rootObjects();
  if (rootObjects.isEmpty()) {
    qWarning() << "No root objects loaded!";
    return -1;
  }

  return app.exec();
}
