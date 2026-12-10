import Darwin
import Foundation

/// 按键与预览 IPC 响应结果（包含整句实时预览、AI 生成状态、学习提示与当前词候选列表）
public struct KeyDownResult: Sendable {
    public let consumed: Bool
    public let action: String
    public let markedText: String
    public let commitText: String
    public let candidates: [String]
    public let pageIndex: Int
    public let totalPages: Int
    public let previewText: String
    public let previewState: String
    public let learningTip: String
    public let candidateHint: String
    public let cursorPosition: Int
    public let teachingTip: String
    public let teachingState: String
    public let teachingVisible: Bool
    public let inputMode: String
    public let modeChanged: Bool
}

/// Unix Domain Socket 低延迟 IPC 客户端
public final class IpcClient {
    private var socketFd: Int32 = -1
    private var seq: UInt64 = 0
    private let socketPath: String
    /// 记录最近一次 IPC 请求失败是否由读写超时（EAGAIN/EWOULDBLOCK）触发
    public private(set) var lastFailureWasTimeout: Bool = false

    public init(customPath: String? = nil) {
        if let customPath = customPath {
            self.socketPath = customPath
        } else {
            let home = ProcessInfo.processInfo.environment["HOME"] ?? ""
            self.socketPath = home.isEmpty ? "/tmp/babel.sock" : "\(home)/.local/run/babel.sock"
        }
    }

    deinit {
        disconnect()
    }

    public func isConnected() -> Bool {
        return socketFd >= 0
    }

    public func connectIfNeeded() -> Bool {
        if isConnected() { return true }

        let fd = socket(AF_UNIX, SOCK_STREAM, 0)
        guard fd >= 0 else {
            BabelLogger.ipc.error("Failed to create socket: \(errno)")
            return false
        }

        // 设置读写超时 500ms，兼顾系统调度抖动容忍度与实时体验
        var timeout = timeval(tv_sec: 0, tv_usec: 500_000)
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, socklen_t(MemoryLayout<timeval>.size))
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, socklen_t(MemoryLayout<timeval>.size))

        var addr = sockaddr_un()
        addr.sun_family = sa_family_t(AF_UNIX)

        let maxLen = MemoryLayout.size(ofValue: addr.sun_path)
        guard socketPath.utf8.count < maxLen else {
            BabelLogger.ipc.error("Socket path too long: \(self.socketPath)")
            close(fd)
            return false
        }

        withUnsafeMutablePointer(to: &addr.sun_path.0) { ptr in
            _ = socketPath.withCString { cstr in
                strncpy(ptr, cstr, maxLen)
            }
        }

        let addrLen = socklen_t(MemoryLayout<sockaddr_un>.size)
        let res = withUnsafePointer(to: &addr) { ptr in
            ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sockPtr in
                Darwin.connect(fd, sockPtr, addrLen)
            }
        }

        guard res == 0 else {
            let err = errno
            BabelLogger.ipc.error("Failed to connect \(self.socketPath): errno=\(err) (\(String(cString: strerror(err))))")
            close(fd)
            return false
        }

        self.socketFd = fd
        BabelLogger.ipc.info("Connected to Unix Domain Socket: \(self.socketPath)")
        return true
    }

    public func disconnect() {
        if socketFd >= 0 {
            close(socketFd)
            socketFd = -1
            BabelLogger.ipc.info("Disconnected from Unix Domain Socket")
        }
    }

    public func sendReset() {
        guard isConnected() else {
            return
        }

        seq += 1
        let envelope: [String: Any] = [
            "seq": seq,
            "type": "RESET",
            "payload": [String: Any](),
        ]

        guard let jsonData = try? JSONSerialization.data(withJSONObject: envelope) else {
            return
        }

        var header = UInt32(jsonData.count).bigEndian
        let writeHeader = Darwin.write(socketFd, &header, 4)
        guard writeHeader == 4 else {
            let err = errno
            BabelLogger.ipc.error("sendReset writeHeader failed: ret=\(writeHeader), errno=\(err) (\(String(cString: strerror(err))))")
            disconnect()
            return
        }

        let writeBody = jsonData.withUnsafeBytes { ptr in
            Darwin.write(socketFd, ptr.baseAddress, jsonData.count)
        }
        guard writeBody == jsonData.count else {
            let err = errno
            BabelLogger.ipc.error("sendReset writeBody failed: ret=\(writeBody)/\(jsonData.count), errno=\(err) (\(String(cString: strerror(err))))")
            disconnect()
            return
        }
        BabelLogger.ipc.debug("Sent RESET seq=\(self.seq)")
    }

    public func sendKeyDown(
        keyCode: Int,
        characters: String,
        modifiers: Int,
        clientAppId: String = "default"
    ) -> KeyDownResult? {
        let payload: [String: Any] = [
            "keyCode": keyCode,
            "characters": characters,
            "modifiers": modifiers,
            "clientAppId": clientAppId.isEmpty ? "default" : clientAppId,
        ]
        return sendRequest(type: "KEY_DOWN", payload: payload)
    }

    public func syncMode(clientAppId: String = "default", requestedMode: String? = nil) -> KeyDownResult? {
        var payload: [String: Any] = [
            "clientAppId": clientAppId.isEmpty ? "default" : clientAppId,
        ]
        if let requestedMode = requestedMode, !requestedMode.isEmpty {
            payload["requestedMode"] = requestedMode
        }
        return sendRequest(type: "SYNC_MODE", payload: payload)
    }

    public func pollPreview() -> KeyDownResult? {
        guard isConnected() else {
            return nil
        }
        return sendRequest(type: "POLL_PREVIEW", payload: [:])
    }

    public func requestTeachingTip() -> KeyDownResult? {
        guard isConnected() else {
            return nil
        }
        return sendRequest(type: "REQUEST_TEACHING_TIP", payload: [:])
    }

    private func sendRequest(type: String, payload: [String: Any]) -> KeyDownResult? {
        lastFailureWasTimeout = false
        guard connectIfNeeded() else {
            BabelLogger.ipc.error("\(type) aborted: unable to connect to socket \(self.socketPath)")
            BabelLogger.logImk("ipc", "\(type) aborted: connect failed socket=\(self.socketPath)")
            return nil
        }

        seq += 1
        let currentSeq = seq
        let envelope: [String: Any] = [
            "seq": currentSeq,
            "type": type,
            "payload": payload,
        ]

        guard let jsonData = try? JSONSerialization.data(withJSONObject: envelope) else {
            BabelLogger.ipc.error("\(type) seq=\(currentSeq) JSONSerialization failed")
            return nil
        }

        var header = UInt32(jsonData.count).bigEndian
        let startTime = DispatchTime.now()

        // 发送 4 字节头部 + JSON
        let writeHeader = Darwin.write(socketFd, &header, 4)
        guard writeHeader == 4 else {
            let err = errno
            let isTimeout = (err == EAGAIN || err == EWOULDBLOCK)
            lastFailureWasTimeout = isTimeout
            BabelLogger.ipc.error("\(type) seq=\(currentSeq) writeHeader failed (timeout=\(isTimeout)): ret=\(writeHeader), errno=\(err) (\(String(cString: strerror(err))))")
            BabelLogger.logImk("ipc", "\(type) seq=\(currentSeq) writeHeader failed timeout=\(isTimeout) errno=\(err)")
            disconnect()
            return nil
        }

        let writeBody = jsonData.withUnsafeBytes { ptr in
            Darwin.write(socketFd, ptr.baseAddress, jsonData.count)
        }
        guard writeBody == jsonData.count else {
            let err = errno
            let isTimeout = (err == EAGAIN || err == EWOULDBLOCK)
            lastFailureWasTimeout = isTimeout
            BabelLogger.ipc.error("\(type) seq=\(currentSeq) writeBody failed (timeout=\(isTimeout)): ret=\(writeBody)/\(jsonData.count), errno=\(err) (\(String(cString: strerror(err))))")
            BabelLogger.logImk("ipc", "\(type) seq=\(currentSeq) writeBody failed timeout=\(isTimeout) errno=\(err)")
            disconnect()
            return nil
        }

        // 读取 4 字节响应头部
        var respLenBig: UInt32 = 0
        let readHeader = Darwin.read(socketFd, &respLenBig, 4)
        guard readHeader == 4 else {
            let err = errno
            let isTimeout = (err == EAGAIN || err == EWOULDBLOCK)
            lastFailureWasTimeout = isTimeout
            let elapsedMs = Double(DispatchTime.now().uptimeNanoseconds - startTime.uptimeNanoseconds) / 1_000_000.0
            BabelLogger.ipc.error("\(type) seq=\(currentSeq) readHeader failed after \(elapsedMs)ms (timeout=\(isTimeout)): ret=\(readHeader), errno=\(err) (\(String(cString: strerror(err))))")
            BabelLogger.logImk("ipc", "\(type) seq=\(currentSeq) readHeader failed timeout=\(isTimeout) elapsedMs=\(String(format: "%.2f", elapsedMs)) errno=\(err)")
            disconnect()
            return nil
        }

        let respLen = Int(UInt32(bigEndian: respLenBig))
        guard respLen > 0 && respLen <= 1024 * 1024 else {
            BabelLogger.ipc.error("\(type) seq=\(currentSeq) invalid respLen=\(respLen)")
            BabelLogger.logImk("ipc", "\(type) seq=\(currentSeq) invalid respLen=\(respLen)")
            disconnect()
            return nil
        }

        var buffer = [UInt8](repeating: 0, count: respLen)
        var totalRead = 0
        while totalRead < respLen {
            let n = Darwin.read(socketFd, &buffer[totalRead], respLen - totalRead)
            guard n > 0 else {
                let err = errno
                let isTimeout = (err == EAGAIN || err == EWOULDBLOCK)
                lastFailureWasTimeout = isTimeout
                let elapsedMs = Double(DispatchTime.now().uptimeNanoseconds - startTime.uptimeNanoseconds) / 1_000_000.0
                BabelLogger.ipc.error("\(type) seq=\(currentSeq) readBody failed after \(elapsedMs)ms (timeout=\(isTimeout)): n=\(n) (\(totalRead)/\(respLen)), errno=\(err) (\(String(cString: strerror(err))))")
                BabelLogger.logImk("ipc", "\(type) seq=\(currentSeq) readBody failed timeout=\(isTimeout) elapsedMs=\(String(format: "%.2f", elapsedMs)) errno=\(err)")
                disconnect()
                return nil
            }
            totalRead += n
        }

        let endTime = DispatchTime.now()
        let elapsedUs = Double(endTime.uptimeNanoseconds - startTime.uptimeNanoseconds) / 1000.0
        BabelLogger.ipc.debug("[IPC RTT] \(type) seq=\(currentSeq) elapsed=\(elapsedUs)µs")

        let respData = Data(buffer)
        guard let obj = (try? JSONSerialization.jsonObject(with: respData)) as? [String: Any],
              let payloadObj = obj["payload"] as? [String: Any]
        else {
            return nil
        }

        let consumed = (payloadObj["consumed"] as? Bool) ?? false
        let action = (payloadObj["action"] as? String) ?? "NONE"
        let markedText = (payloadObj["markedText"] as? String) ?? ""
        let commitText = (payloadObj["commitText"] as? String) ?? ""
        let candidates = (payloadObj["candidates"] as? [String]) ?? []
        let pageIndex = (payloadObj["pageIndex"] as? Int) ?? 0
        let totalPages = (payloadObj["totalPages"] as? Int) ?? 0
        let previewText = (payloadObj["previewText"] as? String) ?? ""
        let previewState = (payloadObj["previewState"] as? String) ?? ""
        let learningTip = (payloadObj["learningTip"] as? String) ?? ""
        let candidateHint = (payloadObj["candidateHint"] as? String) ?? ""
        let cursorPosition = (payloadObj["cursorPosition"] as? Int) ?? -1
        let teachingTip = (payloadObj["teachingTip"] as? String) ?? ""
        let teachingState = (payloadObj["teachingState"] as? String) ?? "Idle"
        let teachingVisible = (payloadObj["teachingVisible"] as? Bool) ?? false
        let inputMode = (payloadObj["inputMode"] as? String) ?? "Word"
        let modeChanged = (payloadObj["modeChanged"] as? Bool) ?? false

        return KeyDownResult(
            consumed: consumed,
            action: action,
            markedText: markedText,
            commitText: commitText,
            candidates: candidates,
            pageIndex: pageIndex,
            totalPages: totalPages,
            previewText: previewText,
            previewState: previewState,
            learningTip: learningTip,
            candidateHint: candidateHint,
            cursorPosition: cursorPosition,
            teachingTip: teachingTip,
            teachingState: teachingState,
            teachingVisible: teachingVisible,
            inputMode: inputMode,
            modeChanged: modeChanged
        )
    }
}

