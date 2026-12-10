import Darwin
import Foundation
import os

/// 线程安全轻量落盘日志器（写入 $HOME/.local/state/babel/imk.log，单文件超 5 MB 自动轮转为 imk.log.1）
private final class BabelFileLogger: @unchecked Sendable {
    static let shared = BabelFileLogger()

    private let lock = NSLock()
    private let logPath: String
    private let backupPath: String
    private let maxBytes: UInt64 = 5 * 1024 * 1024

    private init() {
        let home = ProcessInfo.processInfo.environment["HOME"] ?? NSHomeDirectory()
        let dir = "\(home)/.local/state/babel"
        self.logPath = "\(dir)/imk.log"
        self.backupPath = "\(dir)/imk.log.1"
        try? FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
    }

    func append(category: String, message: String) {
        var tv = timeval()
        gettimeofday(&tv, nil)
        var sec = time_t(tv.tv_sec)
        var tmInfo = tm()
        localtime_r(&sec, &tmInfo)
        let millis = Int(tv.tv_usec / 1000)
        let ts = String(
            format: "%04d-%02d-%02d %02d:%02d:%02d.%03d",
            tmInfo.tm_year + 1900,
            tmInfo.tm_mon + 1,
            tmInfo.tm_mday,
            tmInfo.tm_hour,
            tmInfo.tm_min,
            tmInfo.tm_sec,
            millis
        )
        let line = "[\(ts)] [\(category)] \(message)\n"
        guard let data = line.data(using: .utf8) else { return }

        lock.lock()
        defer { lock.unlock() }

        let fm = FileManager.default
        if let attrs = try? fm.attributesOfItem(atPath: logPath),
           let size = attrs[.size] as? UInt64,
           size >= maxBytes {
            try? fm.removeItem(atPath: backupPath)
            try? fm.moveItem(atPath: logPath, toPath: backupPath)
        }

        if !fm.fileExists(atPath: logPath) {
            fm.createFile(atPath: logPath, contents: data)
            return
        }
        if let handle = FileHandle(forWritingAtPath: logPath) {
            _ = try? handle.seekToEnd()
            try? handle.write(contentsOf: data)
            try? handle.close()
        }
    }
}

/// 统一结构化日志封装（Apple os.Logger + 轻量本地文件诊断日志）
public enum BabelLogger {
    public static let subsystem = "xyz.huable.inputmethod.babel"

    /// 输入法生命周期（激活、失活、模式切换）
    public static let lifecycle = Logger(subsystem: subsystem, category: "lifecycle")

    /// 按键拦截与判定（Key Down, Consume/Pass-through）
    public static let event = Logger(subsystem: subsystem, category: "event")

    /// 跨进程通信（UDS 连接状态、耗时、异常）
    public static let ipc = Logger(subsystem: subsystem, category: "ipc")

    /// 候选浮窗与光标定位日志
    public static let ui = Logger(subsystem: subsystem, category: "ui")

    /// 上屏提交事件
    public static let commit = Logger(subsystem: subsystem, category: "commit")

    /// 写入 $HOME/.local/state/babel/imk.log 便于排查 IMKit 宿主交互时序问题
    public static func logImk(_ category: String, _ message: String) {
        BabelFileLogger.shared.append(category: category, message: message)
    }
}

