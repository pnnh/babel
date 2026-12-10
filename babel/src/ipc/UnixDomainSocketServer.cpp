#include "babel/src/ipc/UnixDomainSocketServer.h"

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <spdlog/spdlog.h>

#include "babel/src/slowpath/ModelPaths.h"

namespace babel::ipc {

UnixDomainSocketServer::UnixDomainSocketServer(babel::session::SessionController *sessionController, QObject *parent)
    : QObject(parent), m_sessionController(sessionController), m_server(new QLocalServer(this)) {
  if (!m_sessionController) {
    m_ownedSessionController = std::make_unique<babel::session::SessionController>();
    m_sessionController = m_ownedSessionController.get();
  }
  connect(m_server, &QLocalServer::newConnection, this, &UnixDomainSocketServer::handleNewConnection);
}

UnixDomainSocketServer::UnixDomainSocketServer(std::shared_ptr<babel::fastpath::FastCorrector> fastCorrector,
                                               QObject *parent)
    : QObject(parent),
      m_ownedSessionController(std::make_unique<babel::session::SessionController>()),
      m_sessionController(m_ownedSessionController.get()),
      m_server(new QLocalServer(this)) {
  m_ownedSessionController->setSharedFastCorrector(std::move(fastCorrector));
  connect(m_server, &QLocalServer::newConnection, this, &UnixDomainSocketServer::handleNewConnection);
}

UnixDomainSocketServer::~UnixDomainSocketServer() { stop(); }

bool UnixDomainSocketServer::start(const std::string &socketPath) {
  stop();

  std::string targetPath = socketPath;
  if (targetPath.empty()) {
    const char *home = std::getenv("HOME");
#if defined(_WIN32)
    if (!home) {
      home = std::getenv("USERPROFILE");
    }
#endif
    if (home) {
      targetPath = (std::filesystem::path(home) / ".local" / "run" / "babel.sock").string();
    } else {
      targetPath = "/tmp/babel.sock";
    }
  }
  m_socketPath = targetPath;

  // 确保父目录存在
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::path(m_socketPath).parent_path(), ec);

  // 清理遗留套接字文件
  std::filesystem::remove(m_socketPath, ec);

  m_server->setSocketOptions(QLocalServer::UserAccessOption);
  const bool ok = m_server->listen(QString::fromStdString(m_socketPath));
  if (ok) {
    spdlog::info("[UnixDomainSocketServer] Listening on {}", m_socketPath);
  } else {
    spdlog::error("[UnixDomainSocketServer] Failed to listen on {}: {}", m_socketPath,
                  m_server->errorString().toStdString());
  }
  return ok;
}

void UnixDomainSocketServer::stop() {
  if (m_server && m_server->isListening()) {
    spdlog::info("[UnixDomainSocketServer] Stopping server on {}", m_socketPath);
    m_server->close();
    std::error_code ec;
    std::filesystem::remove(m_socketPath, ec);
  }
  m_receiveBuffers.clear();
}

std::string UnixDomainSocketServer::socketPath() const { return m_socketPath; }

void UnixDomainSocketServer::handleNewConnection() {
  while (m_server->hasPendingConnections()) {
    QLocalSocket *socket = m_server->nextPendingConnection();
    const qintptr desc = socket ? socket->socketDescriptor() : -1;
    m_receiveBuffers[socket];
    spdlog::info("[UnixDomainSocketServer] Client connected (fd={}, ptr={}, activeClients={})", desc,
                 static_cast<const void *>(socket), m_receiveBuffers.size());
    connect(socket, &QLocalSocket::readyRead, this, &UnixDomainSocketServer::handleClientReadyRead);
    connect(socket, &QLocalSocket::disconnected, this, &UnixDomainSocketServer::handleClientDisconnected);
  }
}

void UnixDomainSocketServer::handleClientReadyRead() {
  auto *socket = qobject_cast<QLocalSocket *>(sender());
  if (!socket) {
    return;
  }

  auto &buffer = m_receiveBuffers[socket];
  const QByteArray incoming = socket->readAll();
  buffer.insert(buffer.end(), incoming.begin(), incoming.end());
  spdlog::debug("[UnixDomainSocketServer] Received {} bytes from ptr={} (bufferTotal={})", incoming.size(),
                static_cast<const void *>(socket), buffer.size());

  while (auto msgOpt = tryExtractFrame(buffer)) {
    processMessage(socket, *msgOpt);
  }
}

void UnixDomainSocketServer::handleClientDisconnected() {
  auto *socket = qobject_cast<QLocalSocket *>(sender());
  const int errCode = socket ? static_cast<int>(socket->error()) : -1;
  const std::string errStr = socket ? socket->errorString().toStdString() : "unknown";
  std::size_t pendingBytes = 0;
  if (auto it = m_receiveBuffers.find(socket); it != m_receiveBuffers.end()) {
    pendingBytes = it->second.size();
    m_receiveBuffers.erase(it);
  }
  const std::string preeditPreserved =
      m_sessionController ? m_sessionController->composingPreeditText().toStdString() : "";

  // 仅清理该连接独占缓冲，绝不因被动断连或非活跃窗口断开而清空当前活跃预编辑会话
  spdlog::info(
      "[UnixDomainSocketServer] Client disconnected (ptr={}, socketError={} '{}', remainingBufferBytes={}, "
      "preservedPreedit='{}', activeClients={})",
      static_cast<const void *>(socket), errCode, errStr, pendingBytes, preeditPreserved, m_receiveBuffers.size());

  if (socket) {
    socket->deleteLater();
  }
}

void UnixDomainSocketServer::resetSession() {
  if (m_sessionController) {
    m_sessionController->resetImeSession();
  }
}

KeyDownResponsePayload UnixDomainSocketServer::handleKeyDown(int keyCode, const std::string &characters,
                                                             int modifiers, const std::string &clientAppId) {
  if (!m_sessionController) {
    return KeyDownResponsePayload{false, "NONE", "", "", {}, 0, 0, "", "", ""};
  }
  return m_sessionController->handleImeKeyDown(keyCode, characters, modifiers, clientAppId);
}

KeyDownResponsePayload UnixDomainSocketServer::syncMode(const std::string &clientAppId,
                                                        const std::string &requestedMode) {
  if (!m_sessionController) {
    return KeyDownResponsePayload{false, "NONE", "", "", {}, 0, 0, "", "", ""};
  }
  return m_sessionController->syncImeMode(clientAppId, requestedMode);
}

KeyDownResponsePayload UnixDomainSocketServer::pollPreview() const {
  if (!m_sessionController) {
    return KeyDownResponsePayload{false, "NONE", "", "", {}, 0, 0, "", "", ""};
  }
  return m_sessionController->pollImePreview();
}

KeyDownResponsePayload UnixDomainSocketServer::requestTeachingTip() {
  if (!m_sessionController) {
    return KeyDownResponsePayload{false, "NONE", "", "", {}, 0, 0, "", "", ""};
  }
  m_sessionController->toggleTeachingTip();
  return m_sessionController->pollImePreview();
}

void UnixDomainSocketServer::processMessage(QLocalSocket *socket, const IpcMessage &msg) {
  if (!socket || socket->state() != QLocalSocket::ConnectedState) {
    spdlog::warn("[UnixDomainSocketServer] Drop message seq={} because socket is not connected", msg.seq);
    return;
  }

  if (msg.type == MessageType::Hello) {
    HelloResponsePayload helloPayload;
    helloPayload.version = "0.2.0";
    helloPayload.daemonStatus = "READY";
    const auto modelPath = babel::slowpath::ModelPaths::resolveModelFilePath();
    std::error_code ec;
    helloPayload.modelAvailable = std::filesystem::exists(modelPath, ec) && !ec;
    helloPayload.modelPath = modelPath.string();
    std::string clientAppId = "default";
    const QByteArray helloBytes(msg.rawPayloadJson.data(), static_cast<qsizetype>(msg.rawPayloadJson.size()));
    const QJsonDocument helloDoc = QJsonDocument::fromJson(helloBytes);
    if (helloDoc.isObject()) {
      const QString appId = helloDoc.object().value(QStringLiteral("clientAppId")).toString();
      if (!appId.isEmpty()) {
        clientAppId = appId.toStdString();
      }
    }
    if (m_sessionController) {
      helloPayload.inputMode = babel::session::inputModeToString(m_sessionController->imeInputModeForApp(clientAppId));
    }

    const IpcMessage resp = IpcMessage::makeHelloResponse(msg.seq, helloPayload);
    const auto frame = resp.serialize();
    socket->write(reinterpret_cast<const char *>(frame.data()), static_cast<qint64>(frame.size()));
    socket->flush();
    spdlog::info("[UnixDomainSocketServer] HELLO seq={} replied ({} bytes, modelAvailable={})", msg.seq, frame.size(),
                 helloPayload.modelAvailable);
    return;
  }

  if (msg.type == MessageType::Reset) {
    spdlog::debug("[UnixDomainSocketServer] RESET seq={} -> resetSession()", msg.seq);
    resetSession();
    return;
  }

  if (msg.type == MessageType::PollPreview) {
    const KeyDownResponsePayload previewResp = pollPreview();
    const IpcMessage resp = IpcMessage::makeKeyDownResponse(msg.seq, previewResp, MessageType::PollPreview);
    const auto frame = resp.serialize();
    const qint64 written =
        socket->write(reinterpret_cast<const char *>(frame.data()), static_cast<qint64>(frame.size()));
    socket->flush();
    spdlog::debug("[UnixDomainSocketServer] POLL_PREVIEW seq={} -> action={} previewState={} written={}B", msg.seq,
                  previewResp.action, previewResp.previewState, written);
    return;
  }

  if (msg.type == MessageType::RequestTeachingTip) {
    const KeyDownResponsePayload tipResp = requestTeachingTip();
    const IpcMessage resp = IpcMessage::makeKeyDownResponse(msg.seq, tipResp, MessageType::RequestTeachingTip);
    const auto frame = resp.serialize();
    const qint64 written =
        socket->write(reinterpret_cast<const char *>(frame.data()), static_cast<qint64>(frame.size()));
    socket->flush();
    spdlog::debug(
        "[UnixDomainSocketServer] REQUEST_TEACHING_TIP seq={} -> teachingVisible={} teachingState={} written={}B",
        msg.seq, tipResp.teachingVisible, tipResp.teachingState, written);
    return;
  }

  if (msg.type == MessageType::SyncMode) {
    std::string clientAppId = "default";
    std::string requestedMode;
    const QByteArray bytes(msg.rawPayloadJson.data(), static_cast<qsizetype>(msg.rawPayloadJson.size()));
    const QJsonDocument doc = QJsonDocument::fromJson(bytes);
    if (doc.isObject()) {
      const QJsonObject obj = doc.object();
      const QString appId = obj.value(QStringLiteral("clientAppId")).toString();
      if (!appId.isEmpty()) {
        clientAppId = appId.toStdString();
      }
      requestedMode = obj.value(QStringLiteral("requestedMode")).toString().toStdString();
    }
    const KeyDownResponsePayload syncResp = syncMode(clientAppId, requestedMode);
    const IpcMessage resp = IpcMessage::makeKeyDownResponse(msg.seq, syncResp, MessageType::SyncMode);
    const auto frame = resp.serialize();
    const qint64 written =
        socket->write(reinterpret_cast<const char *>(frame.data()), static_cast<qint64>(frame.size()));
    socket->flush();
    spdlog::debug("[UnixDomainSocketServer] SYNC_MODE seq={} app={} mode={} -> {} written={}B", msg.seq, clientAppId,
                  requestedMode, syncResp.inputMode, written);
    return;
  }

  if (msg.type == MessageType::KeyDown) {
    const auto startTime = std::chrono::steady_clock::now();
    KeyDownResponsePayload keyResp;
    keyResp.consumed = false;
    keyResp.action = "NONE";

    const QByteArray bytes(msg.rawPayloadJson.data(), static_cast<qsizetype>(msg.rawPayloadJson.size()));
    const QJsonDocument doc = QJsonDocument::fromJson(bytes);
    int keyCode = 0;
    std::string characters;
    int modifiers = 0;
    std::string clientAppId = "default";
    if (doc.isObject()) {
      const QJsonObject obj = doc.object();
      keyCode = obj.value(QStringLiteral("keyCode")).toInt(0);
      characters = obj.value(QStringLiteral("characters")).toString().toStdString();
      modifiers = obj.value(QStringLiteral("modifiers")).toInt(0);
      const QString appId = obj.value(QStringLiteral("clientAppId")).toString();
      if (!appId.isEmpty()) {
        clientAppId = appId.toStdString();
      }
      keyResp = handleKeyDown(keyCode, characters, modifiers, clientAppId);
    } else {
      spdlog::warn("[UnixDomainSocketServer] KEY_DOWN seq={} has invalid JSON payload: {}", msg.seq,
                   msg.rawPayloadJson);
    }

    const IpcMessage resp = IpcMessage::makeKeyDownResponse(msg.seq, keyResp);
    const auto frame = resp.serialize();
    const qint64 written =
        socket->write(reinterpret_cast<const char *>(frame.data()), static_cast<qint64>(frame.size()));
    socket->flush();
    const auto elapsedUs =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - startTime).count();

    if (written != static_cast<qint64>(frame.size())) {
      spdlog::warn("[UnixDomainSocketServer] KEY_DOWN seq={} partial/failed socket write ({}/{})", msg.seq, written,
                   frame.size());
    } else {
      spdlog::debug(
          "[UnixDomainSocketServer] KEY_DOWN seq={} keyCode={} chars='{}' -> action={} consumed={} cands={} "
          "written={}B ({}us)",
          msg.seq, keyCode, characters, keyResp.action, keyResp.consumed, keyResp.candidates.size(), written,
          elapsedUs);
    }
  } else {
    spdlog::warn("[UnixDomainSocketServer] Unknown/unhandled message seq={} type={}", msg.seq,
                 static_cast<int>(msg.type));
  }
}

}  // namespace babel::ipc
