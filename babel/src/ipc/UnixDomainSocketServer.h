#pragma once

#include <QByteArray>
#include <QObject>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "babel/src/fastpath/FastCorrector.h"
#include "babel/src/ipc/IpcMessage.h"
#include "babel/src/session/SessionController.h"

class QLocalServer;
class QLocalSocket;

namespace babel::ipc {

/// Unix Domain Socket 守护进程服务端
/// 负责在 $HOME/.local/run/babel.sock 监听来自 Swift IMKit 前端的击键请求，
/// 所有按键处理与拼音组合逻辑统一委托给 SessionController（与浮窗模式共享核心路径）。
class UnixDomainSocketServer : public QObject {
  Q_OBJECT

 public:
  static constexpr int kCandidatePageSize = babel::session::SessionController::kImeCandidatePageSize;

  explicit UnixDomainSocketServer(babel::session::SessionController *sessionController, QObject *parent = nullptr);
  explicit UnixDomainSocketServer(std::shared_ptr<babel::fastpath::FastCorrector> fastCorrector,
                                  QObject *parent = nullptr);
  ~UnixDomainSocketServer() override;

  /// 启动监听。socketPath 为空时使用约定路径 $HOME/.local/run/babel.sock
  bool start(const std::string &socketPath = "");

  /// 停止监听并释放套接字
  void stop();

  /// 当前监听的物理文件路径
  std::string socketPath() const;

  /// 处理按键事件并更新内部拼音组合状态机（委托给 SessionController）
  KeyDownResponsePayload handleKeyDown(int keyCode, const std::string &characters, int modifiers = 0,
                                       const std::string &clientAppId = "default");

  /// 同步或切换指定宿主应用的输入模式并返回最新快照（026）
  KeyDownResponsePayload syncMode(const std::string &clientAppId, const std::string &requestedMode = "");

  /// 无状态导出当前整句混合缓冲预览与候选快照（供慢流异步刷新轮询）
  KeyDownResponsePayload pollPreview() const;

  /// 重置当前拼音组合会话（委托给 SessionController）
  void resetSession();

  /// 切换按需教学提示面板并返回最新整句快照（委托给 SessionController）
  KeyDownResponsePayload requestTeachingTip();

 private slots:
  void handleNewConnection();
  void handleClientReadyRead();
  void handleClientDisconnected();

 private:
  void processMessage(QLocalSocket *socket, const IpcMessage &msg);

  std::unique_ptr<babel::session::SessionController> m_ownedSessionController;
  babel::session::SessionController *m_sessionController = nullptr;
  QLocalServer *m_server = nullptr;
  std::string m_socketPath;
  std::unordered_map<QLocalSocket *, std::vector<uint8_t>> m_receiveBuffers;
};

}  // namespace babel::ipc

