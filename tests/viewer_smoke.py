"""Windows viewer smoke test. Run after staging with python tests/viewer_smoke.py."""
import ctypes as ct
from ctypes import wintypes as win
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

from PIL import Image


def main():
    root = Path(__file__).resolve().parents[1]
    output = root / "build/test-output"
    output.mkdir(parents=True, exist_ok=True)
    user = ct.WinDLL("user32", use_last_error=True)
    callback = ct.WINFUNCTYPE(win.BOOL, win.HWND, win.LPARAM)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        folder = Path(temp)
        Image.new("RGB", (251, 210), "red").save(folder / "0.png")
        Image.new("RGB", (4000, 3000), "green").save(folder / "1.bmp")
        shutil.copy(root / "tests/fixtures/syn/rgb8_raw.psd", folder / "2.psd")
        Image.new("RGB", (317, 220), "blue").save(folder / "3.png")
        env = dict(os.environ, V233_LOG=temp, LOCALAPPDATA=temp)
        proc = subprocess.Popen([root / "dist/233View.exe", folder / "0.png"], env=env)
        windows = []

        @callback
        def collect(hwnd, _):
            pid = win.DWORD()
            user.GetWindowThreadProcessId(win.HWND(hwnd), ct.byref(pid))
            if pid.value == proc.pid and user.IsWindowVisible(win.HWND(hwnd)):
                windows.append(win.HWND(hwnd))
            return True

        def wait_for(text):
            for _ in range(150):
                log = "".join(f.read_text(encoding="utf8") for f in folder.glob("app-*.log"))
                if text in log:
                    return log
                if proc.poll() is not None:
                    break
                time.sleep(.05)
            raise RuntimeError(f"Missing {text}: {log[-1600:]}")

        try:
            wait_for("251x210")
            user.EnumWindows(collect, 0)
            hwnd = windows[0]
            for _ in range(3):
                user.PostMessageW(hwnd, 0x100, 0x27, 1)
                user.PostMessageW(hwnd, 0x101, 0x27, 0xC0000001)
            wait_for("317x220")
            log = wait_for("胶片条视口填充完成")
            assert "1.bmp" in log and "2.psd" in log and "3.png" in log, log
            assert len(list((folder / "233View/thumbs").glob("*.png"))) == 4, log
            print("PASS: rapid navigation and four cold filmstrip thumbnails")
        finally:
            if not windows:
                user.EnumWindows(collect, 0)
            for hwnd in windows:
                user.PostMessageW(hwnd, 0x10, 0, 0)
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
                raise
            assert proc.returncode == 0, proc.returncode


if __name__ == "__main__":
    main()
