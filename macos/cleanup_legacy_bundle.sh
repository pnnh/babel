#!/usr/bin/env bash
set -euo pipefail

# 彻底清理旧版 com.babel.inputmethod.* 在 HIToolbox 偏好与 LaunchServices 中的残留记录
REAL_USER="${SUDO_USER:-$(whoami)}"
if [[ "$EUID" -eq 0 ]] && [[ -n "${SUDO_USER:-}" ]]; then
    USER_HOME="$(eval echo "~${SUDO_USER}")"
else
    USER_HOME="${HOME}"
fi

HITOOLBOX_PLIST="${USER_HOME}/Library/Preferences/com.apple.HIToolbox.plist"
LSREGISTER="/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"

echo "==> 清理旧版 com.babel.inputmethod 残留记录 (用户: ${REAL_USER})..."

# 1. 停止旧版 Babel 输入法前端进程（不影响其它同名目录外进程可通过 Bundle 路径进一步确认，这里仅按安装路径杀进程）
pkill -f "/Library/Input Methods/Babel.app/Contents/MacOS/Babel" 2>/dev/null || true
pkill -f "${USER_HOME}/Library/Input Methods/Babel.app/Contents/MacOS/Babel" 2>/dev/null || true

# 2. 若系统已存在旧版 App 残留于用户目录，一并清理
if [[ -d "${USER_HOME}/Library/Input Methods/Babel.app" ]]; then
    echo "    注销并删除用户目录旧包: ${USER_HOME}/Library/Input Methods/Babel.app"
    "$LSREGISTER" -u "${USER_HOME}/Library/Input Methods/Babel.app" 2>/dev/null || true
    rm -rf "${USER_HOME}/Library/Input Methods/Babel.app"
fi

# 3. 注销系统目录的 LaunchServices 旧记录（安装脚本随后会重新注册新版）
if [[ -d "/Library/Input Methods/Babel.app" ]]; then
    "$LSREGISTER" -u "/Library/Input Methods/Babel.app" 2>/dev/null || true
fi

# 4. 清理 ~/Library/Preferences/com.apple.HIToolbox.plist 中残留的 com.babel.inputmethod* 条目
if [[ -f "$HITOOLBOX_PLIST" ]]; then
    python3 - "$HITOOLBOX_PLIST" << 'PYEOF'
import plistlib
import sys

plist_path = sys.argv[1]
with open(plist_path, "rb") as f:
    data = plistlib.load(f)

LEGACY_PREFIX = "com.babel.inputmethod"
TARGET_KEYS = [
    "AppleEnabledInputSources",
    "AppleSelectedInputSources",
    "AppleInputSourceHistory",
    "AppleCurrentKeyboardLayoutInputSourceID",
]

def is_legacy_entry(entry):
    if not isinstance(entry, dict):
        return False
    for k in ("Bundle ID", "Input Mode", "InputSourceID"):
        val = entry.get(k)
        if isinstance(val, str) and val.startswith(LEGACY_PREFIX):
            return True
    return False

removed_count = 0
for key in TARGET_KEYS:
    val = data.get(key)
    if isinstance(val, list):
        new_list = [item for item in val if not is_legacy_entry(item)]
        removed_count += len(val) - len(new_list)
        data[key] = new_list
    elif isinstance(val, str) and val.startswith(LEGACY_PREFIX):
        del data[key]
        removed_count += 1

if removed_count > 0:
    with open(plist_path, "wb") as f:
        plistlib.dump(data, f, fmt=plistlib.FMT_BINARY)
    print(f"    ✓ 已从 {plist_path} 移除 {removed_count} 条旧版输入源记录")
else:
    print("    ✓ com.apple.HIToolbox.plist 中无旧版输入源残留")
PYEOF
    if [[ "$EUID" -eq 0 ]] && [[ -n "${SUDO_USER:-}" ]]; then
        chown "${SUDO_USER}" "$HITOOLBOX_PLIST" 2>/dev/null || true
    fi
fi

# 5. 刷新偏好守护进程与输入法菜单缓存（以实际用户执行）
if [[ "$EUID" -eq 0 ]] && [[ -n "${SUDO_USER:-}" ]]; then
    sudo -u "$REAL_USER" killall cfprefsd 2>/dev/null || true
    sudo -u "$REAL_USER" killall -9 TextInputMenuAgent TextInputSwitcher 2>/dev/null || true
else
    killall cfprefsd 2>/dev/null || true
    killall -9 TextInputMenuAgent TextInputSwitcher 2>/dev/null || true
fi

echo "==> 旧版 Bundle ID 清理完成。"

