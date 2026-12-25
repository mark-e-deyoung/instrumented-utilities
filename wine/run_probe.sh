#!/bin/bash
# Container-side orchestration for the Wine 11+ UIA measurement.
# Everything observable lands in /out (mounted as the workflow artifact dir).
set -u
OUT=/out
mkdir -p "$OUT"
export DISPLAY=:99
export WINEPREFIX=/root/.wine
export WINEDEBUG=-all
export WINEDLLOVERRIDES='mscoree,mshtml='

{
  echo "== wine =="
  wine --version
  dpkg-query -W -f='${Package} ${Version}\n' winehq-stable 2>/dev/null
  echo "== host =="
  cat /etc/os-release | head -3
} > "$OUT/versions.txt" 2>&1

Xvfb :99 -screen 0 1280x800x24 > "$OUT/xvfb.log" 2>&1 &
sleep 2

timeout 180 wineboot -u > "$OUT/wineboot.log" 2>&1
echo "wineboot exit: $?" >> "$OUT/versions.txt"

# VC++ runtime (pywin32's win32ui module needs mfc140u.dll; a stock Wine
# prefix has no MFC. Run 1 failed to import pywinauto for exactly this
# harness reason, before any UIA operation was reached.)
timeout 600 wine /opt/probe/vc_redist.x64.exe /install /quiet /norestart \
  > "$OUT/vcredist-install.log" 2>&1
echo "vcredist install exit: $?" >> "$OUT/versions.txt"

# Windows Python into the prefix (installer hash-verified at image build).
timeout 600 wine /opt/probe/python-installer.exe /quiet InstallAllUsers=1 \
  TargetDir=C:\\Python312 PrependPath=1 Include_test=0 Include_launcher=0 \
  > "$OUT/python-install.log" 2>&1
echo "python install exit: $?" >> "$OUT/versions.txt"

PY='C:\Python312\python.exe'
timeout 120 wine "$PY" --version >> "$OUT/versions.txt" 2>&1

timeout 900 wine "$PY" -m pip install --disable-pip-version-check \
  pywinauto==0.6.9 > "$OUT/pip-install.log" 2>&1
echo "pip install exit: $?" >> "$OUT/versions.txt"

timeout 300 wine "$PY" -m pip freeze > "$OUT/pip-freeze.txt" 2>&1

# pywin32 postinstall: registers pywintypes/pythoncom DLLs (run 1 harness fix).
timeout 300 wine "$PY" 'C:\Python312\Scripts\pywin32_postinstall.py' -install \
  > "$OUT/pywin32-postinstall.log" 2>&1
echo "pywin32 postinstall exit: $?" >> "$OUT/versions.txt"

# Compile the direct-COM UIA runtime client (mingw-w64 headers = an
# independent transcription of the Windows SDK contract; no typelib use).
x86_64-w64-mingw32-gcc -O2 /opt/probe/uia_client.c -o /opt/probe/uia_client.exe \
  -lole32 -loleaut32 -luuid > "$OUT/uia-client-build.log" 2>&1
echo "uia_client build exit: $?" >> "$OUT/versions.txt"
x86_64-w64-mingw32-gcc --version | head -1 >> "$OUT/versions.txt"

# Substantive test application: Wine's bundled Notepad.
wine notepad.exe > "$OUT/notepad.log" 2>&1 &
sleep 10

timeout 300 wine /opt/probe/uia_client.exe > "$OUT/uia-client.json" \
  2> "$OUT/uia-client-stderr.log"
echo "uia_client exit: $?" >> "$OUT/versions.txt"

timeout 600 wine "$PY" 'Z:\opt\probe\probe.py' 'Z:\out\results.json' \
  > "$OUT/probe-console.log" 2>&1
echo "probe exit: $?" >> "$OUT/versions.txt"

wineserver -k > /dev/null 2>&1 || true
ls -la "$OUT"
