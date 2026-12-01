#!/bin/bash
set -eu
# 在已安装 WebKitWebDriver、xdotool、dbus-x11 和 Xvfb 的 Linux 测试桌面运行。
# 第三个参数选用 old、clean、discard 或 save，只传入临时测试城市。
script_dir=$(cd "$(dirname "$0")" && pwd)
export NO_AT_BRIDGE=1 LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe
export WEBKIT_DISABLE_DMABUF_RENDERER=1 GDK_BACKEND=x11
exec dbus-run-session -- xvfb-run -a -s '-screen 0 1440x900x24' \
    python3 "$script_dir/verify_webkit.py" "$@"
