"""Codev 真实 exe 验收脚本。

默认先打包 dist/Codev.exe，再用隔离的 Codex/opencode 夹具启动真实程序，
覆盖静态资源契约、窗口系统边框/命中、聊天会话、文件树/代码编辑器、模型配置、
Codex app-server 流式会话/resume/stop 链路与临时目录清理。所有临时文件位于仓库根目录
``.tmp/codev_check_<pid>``，正常结束或失败时都会自动清理。
"""

import argparse
import ctypes
from ctypes import wintypes
import json
import os
import shutil
import stat
import struct
import subprocess
import sys
import time

from PIL import Image

# 验收进程必须自己声明 Per-Monitor DPI 感知：否则在 150% 缩放的显示器上
# GetClientRect / ClientToScreen 会返回虚拟化坐标，而真实 exe 窗口是物理坐标，
# 命中测试与点击都会错位。
try:
    ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
except Exception:
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(2)
    except Exception:
        pass


HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
CODEV = os.path.dirname(PROJECT)
ROOT = os.path.dirname(CODEV)
DEFAULT_PCC = os.path.join(ROOT, "AiPy", "build", "pcc.exe")
DEFAULT_EXE = os.path.join(CODEV, "dist", "Codev.exe")
ASSETS = os.path.join(PROJECT, "assets")
WINDOW_W = 1360
WINDOW_H = 920
# 交互用例沿用原有坐标，同时确保缩回旧尺寸后各区域仍可用。
TEST_W = 1080
TEST_H = 760

EXPECTED_ASSET_FILES = {
    "images/activity_command.svg",
    "images/activity_files.svg",
    "images/activity_image.svg",
    "images/activity_search.svg",
    "images/activity_compact.svg",
    "images/activity_tool.svg",
    "images/activity_down.svg",
    "images/activity_right.svg",
    "images/codev.ico",
    "images/app_icon.png",
    "images/nav_glow.png",
    "images/icon_file.svg",
    "images/icon_folder.svg",
    "images/icon_html.svg",
    "images/icon_mic.svg",
    "images/icon_plus.svg",
    "images/icon_refresh.svg",
    "images/icon_search.svg",
    "images/icon_voice.svg",
    "images/selector_access.png",
    "images/selector_model.png",
    "images/nav_chat.svg",
    "images/nav_chat_fill.svg",
    "images/nav_file_fill.svg",
    "images/nav_git.svg",
    "images/nav_remote.svg",
    "images/nav_remote_fill.svg",
    "images/nav_remote_prompt.svg",
    "images/device_windows.svg",
    "images/device_apple.svg",
    "images/device_linux.svg",
    "images/device_android.svg",
    "images/device_web.svg",
    "images/nav_git_fill.svg",
    "images/nav_model.svg",
    "images/nav_model_fill.svg",
    "images/nav_settings.svg",
    "images/nav_settings_fill.svg",
    "images/view_source.svg",
    "images/view_preview.svg",
    "images/view_split.svg",
    "images/view_head.svg",
    "images/view_diff.svg",
    "images/audio_play.svg",
    "images/audio_pause.svg",
    "images/fileicon_audio.svg",
    "images/fileicon_c-sharp.svg",
    "images/fileicon_c.svg",
    "images/fileicon_config.svg",
    "images/fileicon_cpp.svg",
    "images/fileicon_file.svg",
    "images/fileicon_git.svg",
    "images/fileicon_go2.svg",
    "images/fileicon_html.svg",
    "images/fileicon_image.svg",
    "images/fileicon_info.svg",
    "images/fileicon_java.svg",
    "images/fileicon_json.svg",
    "images/fileicon_kotlin.svg",
    "images/fileicon_less.svg",
    "images/fileicon_license.svg",
    "images/fileicon_lock.svg",
    "images/fileicon_lua.svg",
    "images/fileicon_makefile.svg",
    "images/fileicon_markdown.svg",
    "images/fileicon_notebook.svg",
    "images/fileicon_pdf.svg",
    "images/fileicon_php.svg",
    "images/fileicon_powershell.svg",
    "images/fileicon_python.svg",
    "images/fileicon_r.svg",
    "images/fileicon_react.svg",
    "images/fileicon_ruby.svg",
    "images/fileicon_rust.svg",
    "images/fileicon_sass.svg",
    "images/fileicon_scala.svg",
    "images/fileicon_shell.svg",
    "images/fileicon_svelte.svg",
    "images/fileicon_svg.svg",
    "images/fileicon_swift.svg",
    "images/fileicon_tex.svg",
    "images/fileicon_time_cop.svg",
    "images/fileicon_todo.svg",
    "images/fileicon_video.svg",
    "images/fileicon_vue.svg",
    "images/fileicon_xml.svg",
    "images/fileicon_zip.svg",
    "images/view_photo.svg",
    "images/view_audio.svg",
    "images/view_video.svg",
    "layouts/chat_row.xml",
    "layouts/file_tree_row.xml",
    "layouts/main.xml",
    "layouts/git_panel.xml",
    "layouts/git_row.xml",
    "layouts/git_confirm.xml",
    "layouts/project_confirm.xml",
    "layouts/project_menu.xml",
    "layouts/project_row.xml",
    "layouts/tree_context_menu.xml",
    "layouts/model_provider_menu.xml",
    "layouts/model_pick_row.xml",
    "layouts/rename_dialog.xml",
    "layouts/remote_chat.xml",
    "layouts/device_row.xml",
    "layouts/remote_devices.xml",
    "layouts/shared_project_row.xml",
    "layouts/remote_setup.xml",
    "layouts/delete_confirm.xml",
}

PRIMARY = (46, 124, 246)
LIST_BG = (230, 230, 232)
CHAT_BG = (255, 255, 255)
USER_BG = (241, 242, 243)
TEXT_DARK = (25, 25, 26)
TEXT_MUTED = (159, 159, 166)
TREE_SELECTED = (219, 234, 254)

WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
WM_LBUTTONDBLCLK = 0x0203
WM_MOUSEWHEEL = 0x020A
WM_CHAR = 0x0102
WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101
WM_CLOSE = 0x0010
WM_NCHITTEST = 0x0084
MK_LBUTTON = 0x0001
GWL_STYLE = -16
GWL_EXSTYLE = -20
WS_CAPTION = 0x00C00000
WS_THICKFRAME = 0x00040000
WS_EX_LAYERED = 0x00080000
SWP_NOSIZE = 0x0001
SWP_NOMOVE = 0x0002
SWP_NOZORDER = 0x0004
SWP_NOACTIVATE = 0x0010
HTCLIENT = 1
HTCAPTION = 2
HTMAXBUTTON = 9
HTLEFT = 10
HTRIGHT = 11
HTTOP = 12
HTBOTTOM = 15
HTBOTTOMLEFT = 16
HTBOTTOMRIGHT = 17
VK_CONTROL = 0x11
VK_A = 0x41
VK_C = 0x43
VK_BACK = 0x08
CF_UNICODETEXT = 13


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wintypes.DWORD),
        ("biWidth", ctypes.c_long),
        ("biHeight", ctypes.c_long),
        ("biPlanes", wintypes.WORD),
        ("biBitCount", wintypes.WORD),
        ("biCompression", wintypes.DWORD),
        ("biSizeImage", wintypes.DWORD),
        ("biXPelsPerMeter", ctypes.c_long),
        ("biYPelsPerMeter", ctypes.c_long),
        ("biClrUsed", wintypes.DWORD),
        ("biClrImportant", wintypes.DWORD),
    ]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [
        ("bmiHeader", BITMAPINFOHEADER),
        ("bmiColors", wintypes.DWORD * 3),
    ]


user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
kernel32 = ctypes.windll.kernel32
user32.EnumWindows.argtypes = [ctypes.c_void_p, wintypes.LPARAM]
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                            ctypes.POINTER(wintypes.DWORD)]
user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.GetWindowLongPtrW.argtypes = [wintypes.HWND, ctypes.c_int]
user32.GetWindowLongPtrW.restype = ctypes.c_ssize_t
user32.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND, ctypes.c_int,
                                ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                ctypes.c_uint]
user32.WindowFromPoint.argtypes = [wintypes.POINT]
user32.WindowFromPoint.restype = wintypes.HWND
user32.SetForegroundWindow.argtypes = [wintypes.HWND]
user32.SetForegroundWindow.restype = wintypes.BOOL
user32.PrintWindow.argtypes = [wintypes.HWND, wintypes.HDC, wintypes.UINT]
user32.PrintWindow.restype = wintypes.BOOL
user32.GetDC.argtypes = [wintypes.HWND]
user32.GetDC.restype = wintypes.HDC
user32.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]
user32.UpdateWindow.argtypes = [wintypes.HWND]
user32.UpdateWindow.restype = wintypes.BOOL
user32.GetDpiForWindow.argtypes = [wintypes.HWND]
user32.GetDpiForWindow.restype = wintypes.UINT
user32.keybd_event.argtypes = [wintypes.BYTE, wintypes.BYTE, wintypes.DWORD,
                               ctypes.c_void_p]
user32.AttachThreadInput.argtypes = [wintypes.DWORD, wintypes.DWORD,
                                     wintypes.BOOL]
user32.AttachThreadInput.restype = wintypes.BOOL
user32.GetKeyboardState.argtypes = [ctypes.c_char_p]
user32.GetKeyboardState.restype = wintypes.BOOL
user32.SetKeyboardState.argtypes = [ctypes.c_char_p]
user32.SetKeyboardState.restype = wintypes.BOOL
user32.OpenClipboard.argtypes = [wintypes.HWND]
user32.OpenClipboard.restype = wintypes.BOOL
user32.CloseClipboard.argtypes = []
user32.IsClipboardFormatAvailable.argtypes = [wintypes.UINT]
user32.IsClipboardFormatAvailable.restype = wintypes.BOOL
user32.GetClipboardData.argtypes = [wintypes.UINT]
user32.GetClipboardData.restype = ctypes.c_void_p
kernel32.GlobalLock.argtypes = [ctypes.c_void_p]
kernel32.GlobalLock.restype = ctypes.c_void_p
kernel32.GlobalUnlock.argtypes = [ctypes.c_void_p]
kernel32.GlobalUnlock.restype = wintypes.BOOL
kernel32.GetModuleHandleW.argtypes = [wintypes.LPCWSTR]
kernel32.GetModuleHandleW.restype = wintypes.HINSTANCE
kernel32.GetCurrentThreadId.argtypes = []
kernel32.GetCurrentThreadId.restype = wintypes.DWORD
gdi32.CreateCompatibleDC.argtypes = [wintypes.HDC]
gdi32.CreateCompatibleDC.restype = wintypes.HDC
gdi32.CreateCompatibleBitmap.argtypes = [wintypes.HDC, ctypes.c_int,
                                         ctypes.c_int]
gdi32.CreateCompatibleBitmap.restype = wintypes.HBITMAP
gdi32.SelectObject.argtypes = [wintypes.HDC, wintypes.HGDIOBJ]
gdi32.SelectObject.restype = wintypes.HGDIOBJ
gdi32.GetDIBits.argtypes = [wintypes.HDC, wintypes.HBITMAP, wintypes.UINT,
                            wintypes.UINT, ctypes.c_void_p, ctypes.c_void_p,
                            wintypes.UINT]
gdi32.GetDIBits.restype = ctypes.c_int
gdi32.DeleteObject.argtypes = [wintypes.HGDIOBJ]
gdi32.DeleteDC.argtypes = [wintypes.HDC]

SCALE = 1.0
OFFSCREEN = True


def s(value):
    return int(float(value) * SCALE + 0.5)


def sp(x, y):
    return s(x), s(y)


def fail(message):
    print("FAIL: " + message)
    raise AssertionError(message)


def check(condition, message):
    if not condition:
        fail(message)
    print("ok: " + message)


def wait_update(seconds=0.32):
    time.sleep(seconds)


def window_rect(hwnd):
    rect = wintypes.RECT()
    if not user32.GetWindowRect(hwnd, ctypes.byref(rect)):
        fail("GetWindowRect 失败")
    return rect.left, rect.top, rect.right, rect.bottom


def client_geometry(hwnd):
    rect = wintypes.RECT()
    if not user32.GetClientRect(hwnd, ctypes.byref(rect)):
        fail("GetClientRect 失败")
    point = wintypes.POINT(0, 0)
    if not user32.ClientToScreen(hwnd, ctypes.byref(point)):
        fail("ClientToScreen 失败")
    width = rect.right - rect.left
    height = rect.bottom - rect.top
    return (point.x, point.y, point.x + width, point.y + height), width, height


def capture_client(hwnd):
    """用 PrintWindow 捕获客户区；不依赖桌面合成，也不会写出截图文件。"""
    wr = window_rect(hwnd)
    bbox, width, height = client_geometry(hwnd)
    ww = wr[2] - wr[0]
    wh = wr[3] - wr[1]
    if ww <= 0 or wh <= 0:
        fail("窗口尺寸无效")
    user32.UpdateWindow(hwnd)
    time.sleep(0.05)
    wdc = user32.GetDC(hwnd)
    mdc = gdi32.CreateCompatibleDC(wdc)
    bmp = gdi32.CreateCompatibleBitmap(wdc, ww, wh)
    old = gdi32.SelectObject(mdc, bmp)
    ok = user32.PrintWindow(hwnd, mdc, 2)
    bmi = BITMAPINFO()
    bmi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bmi.bmiHeader.biWidth = ww
    bmi.bmiHeader.biHeight = -wh
    bmi.bmiHeader.biPlanes = 1
    bmi.bmiHeader.biBitCount = 32
    bmi.bmiHeader.biCompression = 0
    buf = ctypes.create_string_buffer(ww * wh * 4)
    lines = gdi32.GetDIBits(mdc, bmp, 0, wh, buf, ctypes.byref(bmi), 0)
    full = Image.frombuffer("RGBA", (ww, wh), buf.raw, "raw", "BGRA", 0, 1)
    full = full.convert("RGB")
    gdi32.SelectObject(mdc, old)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mdc)
    user32.ReleaseDC(hwnd, wdc)
    if not ok or lines != wh:
        fail("PrintWindow 捕获失败")
    dx = bbox[0] - wr[0]
    dy = bbox[1] - wr[1]
    return full.crop((dx, dy, dx + width, dy + height)), width, height


def find_window(pid, timeout=10.0, exclude=None):
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def callback(hwnd, _lparam):
        proc = wintypes.DWORD(0)
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(proc))
        if proc.value == pid and hwnd != exclude and user32.IsWindowVisible(hwnd):
            found.append(hwnd)
            return False
        return True

    deadline = time.time() + timeout
    while time.time() < deadline:
        found.clear()
        user32.EnumWindows(callback, 0)
        if found:
            return found[0]
        time.sleep(0.05)
    return None


def focus_window(hwnd):
    if not OFFSCREEN:
        user32.SetForegroundWindow(hwnd)
    wait_update(0.15)


def click_design(hwnd, x, y, scale=True):
    if scale:
        x, y = sp(x, y)
    lparam = (int(y) << 16) | (int(x) & 0xFFFF)
    # 离屏窗口没有真实指针。同步发送点击，避免异步队列中穿插鼠标离开事件。
    user32.SendMessageW(hwnd, WM_MOUSEMOVE, 0, lparam)
    user32.SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lparam)
    user32.SendMessageW(hwnd, WM_LBUTTONUP, 0, lparam)
    wait_update()


def type_text(hwnd, text):
    for ch in text:
        user32.PostMessageW(hwnd, WM_CHAR, ord(ch), 1)
        time.sleep(0.015)
    wait_update(0.22)


def key_combo(hwnd, vk_modifier, vk_key):
    """通过附着目标线程输入队列发送快捷键，适配无前台窗口的自动化环境。"""
    target_tid = int(user32.GetWindowThreadProcessId(hwnd, None))
    current_tid = int(kernel32.GetCurrentThreadId())
    attached = False
    if target_tid and target_tid != current_tid:
        attached = bool(
            user32.AttachThreadInput(current_tid, target_tid, True))
    state = ctypes.create_string_buffer(256)
    user32.GetKeyboardState(state)
    old_modifier = state[vk_modifier]
    try:
        state[vk_modifier] = b"\x80"
        user32.SetKeyboardState(state)
        user32.SendMessageW(hwnd, WM_KEYDOWN, vk_key, 1)
        user32.SendMessageW(hwnd, WM_KEYUP, vk_key, 0xC0000001)
    finally:
        if attached:
            state[vk_modifier] = old_modifier
            user32.SetKeyboardState(state)
            user32.AttachThreadInput(current_tid, target_tid, False)
    wait_update(0.25)


def press_key(hwnd, vk):
    user32.SendMessageW(hwnd, WM_KEYDOWN, vk, 1)
    user32.SendMessageW(hwnd, WM_KEYUP, vk, 0xC0000001)
    wait_update(0.18)


def send_wheel(hwnd, x, y, delta):
    bx, by = sp(x, y)
    point = wintypes.POINT(int(bx), int(by))
    user32.ClientToScreen(hwnd, ctypes.byref(point))
    lparam = ((point.y & 0xFFFF) << 16) | (point.x & 0xFFFF)
    wparam = (delta & 0xFFFF) << 16
    user32.PostMessageW(hwnd, WM_MOUSEWHEEL, wparam, lparam)
    wait_update(0.32)


def drag_select(hwnd, x1, y1, x2, y2, steps=8):
    bx1, by1 = sp(x1, y1)
    bx2, by2 = sp(x2, y2)
    lparam = (int(by1) << 16) | (int(bx1) & 0xFFFF)
    user32.PostMessageW(hwnd, WM_MOUSEMOVE, 0, lparam)
    user32.PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lparam)
    for i in range(1, steps + 1):
        x = int(bx1 + (bx2 - bx1) * i / steps)
        y = int(by1 + (by2 - by1) * i / steps)
        user32.PostMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON,
                            (y << 16) | (x & 0xFFFF))
        time.sleep(0.025)
    user32.PostMessageW(hwnd, WM_LBUTTONUP, 0,
                        (int(by2) << 16) | (int(bx2) & 0xFFFF))
    wait_update(0.25)


def read_clipboard():
    opened = False
    for _ in range(20):
        if user32.OpenClipboard(None):
            opened = True
            break
        time.sleep(0.05)
    if not opened:
        return None
    try:
        if not user32.IsClipboardFormatAvailable(CF_UNICODETEXT):
            return ""
        handle = user32.GetClipboardData(CF_UNICODETEXT)
        if not handle:
            return ""
        ptr = kernel32.GlobalLock(handle)
        if not ptr:
            return ""
        try:
            return ctypes.wstring_at(ptr)
        finally:
            kernel32.GlobalUnlock(handle)
    finally:
        user32.CloseClipboard()


def send_hit_test_screen(hwnd, x, y):
    lparam = ((int(y) & 0xFFFF) << 16) | (int(x) & 0xFFFF)
    return int(user32.SendMessageW(hwnd, WM_NCHITTEST, 0, lparam))


def send_hit_test_client(hwnd, x, y):
    point = wintypes.POINT(int(x), int(y))
    user32.ClientToScreen(hwnd, ctypes.byref(point))
    return send_hit_test_screen(hwnd, point.x, point.y)


def own_window_at_screen(hwnd, x, y):
    point = wintypes.POINT(int(x), int(y))
    return int(user32.WindowFromPoint(point) or 0) == int(hwnd)


def color_near(image, xy, expected, tolerance=10):
    actual = image.getpixel(xy)
    return (abs(actual[0] - expected[0]) <= tolerance and
            abs(actual[1] - expected[1]) <= tolerance and
            abs(actual[2] - expected[2]) <= tolerance)


def pixel_diff_count(first, second, box):
    x0, y0, x1, y1 = box
    changed = 0
    for y in range(max(0, y0), min(first.height, y1), 2):
        for x in range(max(0, x0), min(first.width, x1), 2):
            a = first.getpixel((x, y))
            b = second.getpixel((x, y))
            if abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2]) > 30:
                changed += 1
    return changed


def count_color(image, box, expected, tolerance=18):
    x0, y0, x1, y1 = box
    total = 0
    for y in range(max(0, y0), min(image.height, y1)):
        for x in range(max(0, x0), min(image.width, x1)):
            pixel = image.getpixel((x, y))
            if (abs(pixel[0] - expected[0]) <= tolerance and
                    abs(pixel[1] - expected[1]) <= tolerance and
                    abs(pixel[2] - expected[2]) <= tolerance):
                total += 1
    return total


def count_predicate(image, box, predicate):
    x0, y0, x1, y1 = box
    total = 0
    for y in range(max(0, y0), min(image.height, y1)):
        for x in range(max(0, x0), min(image.width, x1)):
            if predicate(*image.getpixel((x, y))):
                total += 1
    return total


def pixel_centroid_x(image, box, predicate):
    x0, y0, x1, y1 = box
    total = 0
    weighted = 0
    for y in range(max(0, y0), min(image.height, y1)):
        for x in range(max(0, x0), min(image.width, x1)):
            if predicate(*image.getpixel((x, y))):
                total += 1
                weighted += x
    if total == 0:
        return None
    return weighted / float(total)


# === STATIC CHECKS ===

def asset_files():
    names = set()
    for base, _dirs, files in os.walk(ASSETS):
        for name in files:
            rel = os.path.relpath(os.path.join(base, name), ASSETS)
            names.add(rel.replace("\\", "/"))
    return names


def expected_resources():
    names = []
    for rel in asset_files():
        stem, _ext = os.path.splitext(rel)
        names.append(stem)
    return sorted(names)


def read_text(path):
    with open(path, "r", encoding="utf-8") as handle:
        return handle.read()


def check_assets_and_contract():
    actual = asset_files()
    check(actual == EXPECTED_ASSET_FILES,
          "assets/images 与布局资源完整且无冗余旧图")

    source_text = "\n".join(
        read_text(os.path.join(base, name))
        for base, _dirs, files in os.walk(os.path.join(PROJECT, "src"))
        for name in files if name.endswith(".py"))
    import_problems = []
    for base, _dirs, files in os.walk(os.path.join(PROJECT, "src")):
        for name in sorted(files):
            if not name.endswith(".py"):
                continue
            path = os.path.join(base, name)
            rel = os.path.relpath(path, PROJECT).replace(os.sep, "/")
            for lineno, line in enumerate(read_text(path).splitlines(), 1):
                stripped = line.strip()
                where = rel + ":" + str(lineno)
                if not stripped.startswith(("import ", "from ")):
                    continue
                if stripped.endswith("(") or " import (" in stripped or stripped.startswith("import ("):
                    import_problems.append(where + " 多行括号导入")
                elif stripped.startswith("from ") and " import *" in stripped:
                    import_problems.append(where + " 星号导入")
                elif stripped.startswith("from ") and " import " in stripped:
                    names = stripped.split(" import ", 1)[1].split("#", 1)[0]
                    if len([part for part in names.split(",") if part.strip()]) > 3:
                        import_problems.append(where + " 长枚举导入")
                elif stripped.startswith("import ") and "," in stripped:
                    import_problems.append(where + " 多模块单行导入")
    check(not import_problems,
          "src 导入保持单行、短列表且无星号导入" +
          ("" if not import_problems else "：" + "; ".join(import_problems[:5])))
    used_text = (source_text + "\n" +
                 read_text(os.path.join(ASSETS, "layouts", "main.xml")) + "\n" +
                 read_text(os.path.join(ASSETS, "layouts", "file_tree_row.xml")) + "\n" +
                 read_text(os.path.join(ASSETS, "layouts", "chat_row.xml")) + "\n" +
                 read_text(os.path.join(PROJECT, "build_dist.py")))
    unused = []
    for rel in sorted(actual):
        if rel.startswith("images/") and os.path.basename(rel) not in used_text:
            unused.append(rel)
    check(not unused, "没有未被引用的图片资源" +
          ("" if not unused else "：" + ", ".join(unused)))

    pngs = sorted(name for name in actual
                  if name.startswith("images/") and name.endswith(".png"))
    check(pngs == ["images/app_icon.png", "images/nav_glow.png",
                   "images/selector_access.png", "images/selector_model.png"],
          "仅保留应用图标、预合成柔光位图与选择器图标，其余功能图标为 SVG")
    svgs = sorted(name for name in actual if name.endswith(".svg"))
    check(len(svgs) >= 11 and all("<svg" in read_text(os.path.join(ASSETS, name))
                                  for name in svgs),
          "所有功能图标均为可缩放 SVG")

    icon = Image.open(os.path.join(ASSETS, "images", "app_icon.png")).convert("RGBA")
    opaque = 0
    colored = 0
    for y in range(0, icon.height, 4):
        for x in range(0, icon.width, 4):
            r, g, b, a = icon.getpixel((x, y))
            if a > 200:
                opaque += 1
                if max(r, g, b) - min(r, g, b) > 40:
                    colored += 1
    check(opaque > 200 and colored > 100,
          "logo 为透明背景的彩色图形")
    nav_chat = read_text(os.path.join(ASSETS, "images", "nav_chat.svg"))
    nav_file_fill = read_text(os.path.join(ASSETS, "images", "nav_file_fill.svg"))
    nav_model = read_text(os.path.join(ASSETS, "images", "nav_model.svg"))
    check("fill=\"none\"" in nav_chat and "fill=\"none\"" in nav_model,
          "未选中侧栏图标为空心描边")
    check("fill=\"currentColor\"" in nav_file_fill and
          "stroke=\"currentColor\"" in nav_file_fill,
          "选中态图标填充时保留同色描边")

    main_xml = read_text(os.path.join(ASSETS, "layouts", "main.xml"))
    chat_row_xml = read_text(os.path.join(ASSETS, "layouts", "chat_row.xml"))
    model_pick_row_xml = read_text(os.path.join(ASSETS, "layouts", "model_pick_row.xml"))
    tree_row_xml = read_text(os.path.join(ASSETS, "layouts", "file_tree_row.xml"))
    # Python 逻辑已按职责拆到 src 下多个模块，静态契约检查合并扫描全部源码。
    main_py = source_text
    codex_py = read_text(os.path.join(PROJECT, "src", "codex_data.py"))

    check("ListView id=\"chatList\"" in main_xml and
          "CodeEditor id=\"codeEditor\"" in main_xml and
          "self.file_tree = agentui.file_tree()" in main_py,
          "会话列表/文件树/代码编辑器均使用 AiPy 原生控件")
    check("ListView id=\"modelPickList\"" in main_xml and
          "self.model_pick_list.row_factory = self.model_dialog.make_model_pick_row" in main_py and
          "self.model_pick_list.on_bind = self.model_dialog.bind_model_pick_row" in main_py and
          "self.model_pick_list.on_select = self.model_dialog.on_model_pick_select" in main_py and
          "id=\"pickCheck\"" in model_pick_row_xml and
          "id=\"pickName\"" in model_pick_row_xml and
          "id=\"pickId\"" in model_pick_row_xml and
          "_handle_model_pick_wheel" not in main_py and
          "model_pick_scroll" not in main_py,
          "模型勾选弹窗使用原生 ListView 与行模板，滚动条由原生列表绘制")
    check("self.file_tree.row_height = common._px(22)" in main_py and
          "self.file_tree.row_gap = 0" in main_py and
          "self.file_tree.pad_x = common._px(8)" in main_py and
          "self.file_tree.indent = common._px(8)" in main_py and
          "self.file_tree.font_size = common._px(13)" in main_py and
          "self.file_tree.font_family" not in main_py and
          "self.file_tree.chevron_size = common._px(16)" in main_py and
          "self.file_tree.vector_chevrons = True" in main_py,
          "文件树对齐 VS Code：行高 22、13px 全局字体、左右 8px 对称内边距、缩进 8、16px 矢量箭头格")
    check("id=\"projectName\"" in main_xml and
          "id=\"projectSwitch\"" in main_xml and 'text="切换项目"' in main_xml and
          "icon=\"chevron-down\"" in main_xml and
          "visible=\"false\"" in main_xml.split("id=\"projectSwitch\"", 1)[1].split("/>", 1)[0],
          "文件模式顶部独立显示当前项目名与切换按钮")
    check('id="projectAdd"' in main_xml and
          'icon="images/icon_plus.svg"' in main_xml.split('id="projectAdd"', 1)[1].split('/>', 1)[0]
          and "os.filedialog.folder(" in main_py and "self.win.drop =" in main_py,
          "文件模式加号选择目录，主窗口支持拖入文件夹")
    check("self.project_info.visible = file_active" in main_py and
          "self.project_switch.visible = file_active" in main_py and
          "self.project_add.visible = file_active" in main_py and
          "self.panel.y = 38" in main_py,
          "源代码管理页不显示顶部项目栏，面板上移到标题栏下方")
    check(main_xml.index("id=\"navFile\"") <
          main_xml.index("id=\"navChat\"") <
          main_xml.index("id=\"navGit\"") and
          "id=\"navModel\"" not in main_xml,
          "左侧导航顺序为文件、会话、源代码管理")
    check('id="navSettings" x="6" y="864"' in main_xml and
          "id=\"titleBar\"" in main_xml and
          "self.nav_settings.y = common._px(max(40, design_h - 56))" in main_py and
          main_xml.index('id="navSettings"') > main_xml.index('id="titleBar"'),
          "设置图标固定在左侧栏左下角")
    remote_xml = main_xml.split('id="navRemote"', 1)[1].split("/>", 1)[0]
    check('icon="images/nav_remote.svg"' in remote_xml and 'text=' not in remote_xml and
          'width="48" height="48"' in remote_xml and 'background="transparent"' in remote_xml and
          'x="6" y="208"' in remote_xml and
          'self.nav_remote.on_click = self.on_nav_devices' in main_py and
          'self.devices_pane = ui.load("layouts/remote_devices")' in main_py,
          "远程图标紧跟 Git，点击打开设备面板")
    remote_fill = read_text(os.path.join(ASSETS, "images", "nav_remote_fill.svg"))
    prompt_xml = main_xml.split('id="navRemotePrompt"', 1)[1].split("/>", 1)[0]
    check('fill="currentColor"' in remote_fill and 'foreground="#FFFFFF"' in prompt_xml and
          'icon="images/nav_remote_prompt.svg"' in prompt_xml and
          'self.nav_remote_prompt.visible = devices_active' in main_py,
          "远程图标选中后填充屏幕并叠加白色终端符号")
    check('("nav_file", 6, 40, 48, 48)' in main_py and
          '("nav_chat", 6, 96, 48, 48)' in main_py and
          '("nav_git", 6, 152, 48, 48)' in main_py and
          '("nav_model"' not in main_py,
          "左侧导航热区为 48×48，菜单项之间有清晰间距")
    settings_xml = main_xml.split("id=\"navSettings\"", 1)[1].split("/>", 1)[0]
    check("id=\"navSettings\"" in main_xml and
          "icon=\"images/nav_settings.svg\"" in settings_xml and
          "background=\"transparent\"" in settings_xml and
          "hover_background" not in settings_xml,
          "设置按钮使用无背景的 SVG 图标且 hover 不加圆角矩形背景")
    check("id=\"navContacts\"" not in main_xml and
          "id=\"navDiscover\"" not in main_xml and
          "id=\"navPin\"" not in main_xml and
          "role=\"pin\"" not in main_xml,
          "侧栏没有多余的旧导航项或钉子按钮")
    check("role=\"minimize\"" in main_xml and "role=\"maximize\"" in main_xml and
          "role=\"close\"" in main_xml,
          "右上角三按钮使用 AiPy 系统窗口角色")
    check("hover_background=\"#B3A6A6A6\"" in main_xml and
          "hover_background=\"#CCC42B1C\"" in main_xml,
          "标题栏按钮 hover 使用半透明灰色/红色过渡")
    check("dragable=\"true\"" in
          main_xml.split("id=\"titleBar\"", 1)[1].split(">", 1)[0] and
          "dragable=\"true\"" in main_xml.split("id=\"sidebarDrag\"", 1)[1].split("/>", 1)[0],
          "顶部标题栏与左侧栏保留系统拖动命中")
    check("rowTitle" in chat_row_xml and "rowPreview" in chat_row_xml and
          "rowTime" not in chat_row_xml and "avatar" not in chat_row_xml.lower(),
          "会话行仅显示标题与最近用户消息，无头像、无时间")
    check("id=\"treeIcon\"" in tree_row_xml and "id=\"treeLabel\"" in tree_row_xml,
          "文件树行包含矢量文件图标与名称")
    git_panel_xml = read_text(os.path.join(ASSETS, "layouts", "git_panel.xml"))
    git_row_xml = read_text(os.path.join(ASSETS, "layouts", "git_row.xml"))
    git_files_decl = git_panel_xml.split("id=\"files\"", 1)[1].split("/>", 1)[0]
    check("row_height=\"22\"" in git_files_decl and
          "row_gap=\"0\"" in git_files_decl and
          "height=\"22\"" in git_row_xml,
          "Git 文件列表行高对齐文件树：22px、无行间距")

    editor_decl = main_xml.split("id=\"codeEditor\"", 1)[1].split("/>", 1)[0]
    check("background=\"transparent\"" in editor_decl and
          "border_width=\"0\"" in editor_decl and
          "line_height=\"0\"" in editor_decl and
          "font_size=\"14\"" in editor_decl,
          "代码编辑器无卡片边框、14px 编程字体、默认贴合行高")
    check("header_h" not in main_py and "文件信息直接排在" not in main_py and
          "p.fill_rect(x, body_y, w, body_h - 8, edit_bg)" in main_py,
          "文件预览无标题/大小栏，正文直接铺满右侧区域")
    check("self.app.code_editor.line_height = 0" in main_py and
          "self.app.code_editor.font_size = _px(14)" in main_py and
          "self.app.code_editor.width = _px(geo[\"w\"])" in main_py and
          "self.app.code_editor.height = _px(state[\"view_h\"])" in main_py,
          "代码编辑器始终铺满右侧预览区并保持 1 倍字号")
    check("_copy_pill_rect" not in main_py and "复制按钮" not in main_py,
          "选中文字后不显示浮动复制按钮")
    check("self.chat_preview.selectable = True" in main_py and
          "self.chat_preview.selection_color = common.SELECTION_BG" in main_py and
          "clipboardInput" not in main_xml and "def _selection_rects" not in main_py,
          "聊天选区与复制由原生 MarkdownPreview 管理")
    check("self.code_editor.background = \"transparent\"" in main_py and
          "self.code_editor.border_width = 0" in main_py,
          "代码编辑器本体透明无边框，由主题底色铺满")

    check("CHROME_BG = \"#8CFBF8F8\"" in main_py and
          "HOVER_BG = \"#33A6A6A6\"" in main_py and
          "PRIMARY = \"#2E7CF6\"" in main_py,
          "亚克力主色为 #FBF8F8/55%，hover 为半透明灰，主色为蓝")
    check("self.win.background = common.CHROME_BG" in main_py and
          "self.win.transparent = True" in main_py and
          "self.win.system_frame = False" in main_py,
          "内容透明交给 AiPy/DWM，系统边框保持启用")
    for token in ("WM_NCHITTEST", "HTTOP", "HTLEFT", "SetCapture", "WM_SIZING"):
        check(token not in main_py,
              "未手写窗口边界拉伸逻辑（无 %s）" % token)
    check("self.file_tree.row_height = common._px(22)" in main_py and
          "self.file_tree.font_size = common._px(13)" in main_py and
          "self.file_tree.font_family" not in main_py and
          "self.file_tree.chevron_size = common._px(16)" in main_py and
          "self.file_tree.vector_chevrons = True" in main_py and
          "self.file_tree.dir_suffix = \"/\"" in main_py and
          "self.file_tree.toggle_on_press = True" in main_py,
          "文件树运行时属性与 VS Code 风格配置一致")
    agentui_dir = os.path.join(PROJECT, "src", "native", "agentui")
    tree_native = read_text(os.path.join(agentui_dir, "file_tree_view.cpp"))
    check("rowHeight = 22;" in tree_native and "fontSize = 13;" in tree_native and
          "treePadX = 8;" in tree_native and "kTreeRightPadding = 8;" in tree_native and
          "fontFamily = kTreeFontFamily;" in tree_native and
          'const char* const kTreeFontFamily = "";' in tree_native and
          "splitFontRuns" not in tree_native and "kTreeCjkFamily" not in tree_native and
          "chevronSize = kTreeIconSize;" in tree_native and
          "vectorChevrons = true;" in tree_native and
          "Segoe UI" not in tree_native,
          "原生文件树左右内边距对称并跟随全局界面字体")
    check("dir_" in tree_native and "!dir_ && icon_" in tree_native,
          "目录行隐藏文件夹图标，由折叠尖括号充当目录图标")
    check("def _compact_dir" in codex_py and "labels.append" in codex_py,
          "文件树支持单目录链自动压缩为单节点")
    check("以文本形式打开" in main_py and "以十六进制形式打开" in main_py and
          "该文件格式不支持直接预览" in main_py,
          "不支持格式提供文本/十六进制两种打开方式")
    check("self.app.code_editor.read_only = True" in main_py and
          "self.app.code_editor.line_numbers = False" in main_py and
          "self.app.code_editor.language = file_helpers._editor_language(node[\"name\"])" in main_py,
          "文本/十六进制预览均为只读，十六进制隐藏行号，文本按后缀高亮")
    check("def _theme_config_path" in main_py and
          "self.app.code_editor.set_highlight(name, rules)" in main_py and
          "self.app.code_editor.highlight_colors = colors" in main_py,
          "支持 theme.json 覆盖全局配色与自定义语言高亮")
    check("self.app.codex.start_run(cwd, msg, session_id, choice, \"run\"," in main_py and
          "session_provider, options)" in main_py and
          "self.app.codex.stop_run(run, False)" in main_py and
          "self.codex.stop_run(run, True)" in main_py and
          "self.codex.cleanup_run(run)" in main_py and
          "app-server" in codex_py and
          "thread/resume" in codex_py and
          "live_items" in main_py and
          "run_status_text" in main_py,
          "聊天输入接入真实 Codex app-server，实时展示状态与流式内容，可启动/停止/清理运行目录")
    check("import process" in codex_py and
          "process.open(" in codex_py and
          "\"initialized\"" in codex_py and
          "turn/interrupt" in codex_py and
          "execCommandApproval" in codex_py and
          "applyPatchApproval" in codex_py and
          "item/commandExecution/requestApproval" in codex_py and
          "def _reply_server_request" in codex_py and
          "def _on_process_event" in codex_py,
          "Codex app-server 使用 AiPy 原生 process 管道做 JSON-RPC 2.0 双向通信"
          "（initialize/initialized、审批请求回复、turn/interrupt）")
    check("self.codex.set_listener(self.agent.on_run)" in main_py and
          "self.app.chat_run._on_codex_run_event(run)" in main_py and
          "def _on_codex_run_event" in main_py and
          "def _finish_active_run" in main_py and
          "def _finish_model_test" in main_py and
          "run_status_detail" in main_py and
          "self.win.after(100, self._poll_run)" not in main_py and
          "self.win.after(250, self._poll_model_test)" not in main_py and
          "def _poll_run" not in main_py and
          "def _poll_model_test" not in main_py and
          "self.codex.poll_run(" not in main_py,
          "界面通过 process 事件回调实时更新，不使用 100ms/250ms 定时轮询")
    check(main_py.count("agentui.chat_preview(") == 1 and
          "agentui.present(" in main_py and "def _chat_parts" in main_py and
          "def _chat_formats" not in main_py and ":::" not in main_py and
          "public aipy::ui::MarkdownPreview" in read_text(os.path.join(agentui_dir, "chat_preview.h")) and
          "setFormattedBlocks(" in read_text(os.path.join(agentui_dir, "chat_preview.cpp")),
          "单个客户端原生 ChatPreview 继承 MarkdownPreview，直接接收结构化消息块")

    ignore = read_text(os.path.join(ROOT, ".gitignore"))
    check(".tmp/" in ignore and ".tmp_*/" in ignore and ".tmp_*" in ignore,
          ".gitignore 已忽略 .tmp 临时截图/探针目录")
    if os.path.isdir(os.path.join(ROOT, ".git")):
        ignored = subprocess.run(
            ["git", "check-ignore", "-q",
             os.path.join(ROOT, ".tmp", "probe.tmp")],
            cwd=ROOT)
        check(ignored.returncode == 0, "git check-ignore 确认 .tmp 内容不会误提交")


def check_resources(pcc, exe):
    listed = subprocess.run(
        [pcc, "--resources", exe], capture_output=True, text=True,
        encoding="utf-8", errors="replace")
    if listed.returncode != 0:
        fail("pcc --resources 失败: " + listed.stderr.strip())
    got = set()
    for line in listed.stdout.splitlines():
        parts = line.strip().split()
        if len(parts) >= 2 and parts[1].isdigit():
            got.add(parts[0])
    wanted = set(expected_resources())
    check(got == wanted,
          "打包资源与 assets 完全一致" +
          ("" if got == wanted else
           "，缺 " + ",".join(sorted(wanted - got)) +
           "，多 " + ",".join(sorted(got - wanted))))


# === FIXTURE ===

def write_bytes(path, data):
    parent = os.path.dirname(path)
    if parent and not os.path.isdir(parent):
        os.makedirs(parent)
    with open(path, "wb") as handle:
        handle.write(data)


def write_text(path, text):
    write_bytes(path, text.encode("utf-8"))


def write_json(path, data):
    write_text(path, json.dumps(data, ensure_ascii=False, indent=2))


def write_jsonl(path, rows):
    text = "\n".join(json.dumps(row, ensure_ascii=False) for row in rows) + "\n"
    write_text(path, text)


def rollout_rows(session_id, cwd, timestamp, messages):
    rows = [{
        "timestamp": timestamp,
        "type": "session_meta",
        "payload": {
            "session_id": session_id,
            "cwd": cwd,
            "timestamp": timestamp,
            "thread_source": "user",
            "originator": "codex-tui",
            "model_provider": "legacy-provider",
            "instructions": "fixture",
        },
    }]
    for role, text in messages:
        kind = "input_text" if role == "user" else "output_text"
        rows.append({
            "timestamp": timestamp,
            "type": "response_item",
            "payload": {
                "type": "message",
                "role": role,
                "content": [{"type": kind, "text": text}],
            },
        })
    return rows


def remove_fixture(root):
    # Windows 的 Git 对象文件默认只读，清理临时仓库时允许重试。
    def retry(function, path, error):
        if isinstance(error[1], PermissionError) and function in (os.remove, os.unlink):
            os.chmod(path, stat.S_IWRITE)
            function(path)
        else:
            raise error[1]

    shutil.rmtree(root, onerror=retry)


def prepare_fixture():
    root = os.path.join(ROOT, ".tmp", "codev_check_%d" % os.getpid())
    if os.path.isdir(root):
        remove_fixture(root)
    os.makedirs(root)
    codex_home = os.path.join(root, "codex")
    temp_dir = os.path.join(root, "temp")
    data_dir = os.path.join(root, "data")
    fakebin = os.path.join(root, "fakebin")
    workspace = os.path.join(root, "workspace")
    alpha = os.path.join(workspace, "alpha")
    beta = os.path.join(workspace, "beta")
    for folder in (codex_home, temp_dir, data_dir, fakebin, alpha, beta):
        os.makedirs(folder, exist_ok=True)

    beta_messages = []
    for index in range(1, 47):
        beta_messages.append((
            "user",
            "BETA_%02d 请检查 %s 模块的构建、日志与异常处理，确保输出稳定。" %
            (index, "alpha" if index % 2 == 0 else "beta")))
        beta_messages.append((
            "assistant",
            "BETA_REPLY_%02d 已检查模块并给出重构建议，包含长文本换行测试：" %
            index + "detail-" * 8))
    beta_messages[1] = ("assistant", beta_messages[1][1] +
                        '\n\n:codex-file-citation{path="C:/示例/研究院（修订版）.pptx"\\\npurpose="output"}')
    beta_messages.append(("user", "BETA_COPY_MARKER 最终确认"))
    beta_messages.append(("assistant", "BETA_FINAL_REPLY 已经完成全部检查。"))
    build_messages = [
        ("user", "**ALPHA_COPY_MARKER** 检查 `alpha` 的构建脚本"),
        ("assistant",
         "## ALPHA_REPLY 构建脚本正常。\n\n"
         "**重点**：`npm run build` 已经通过。\n\n"
         "- 检查依赖\n"
         "- 运行测试\n\n"
         "```json\n{\"ok\": true}\n```\n\n"
         "> 引用说明\n\n"
         "| 列A | 列B |\n| --- | --- |\n| 值1 | *值2* |"),
    ]
    date_dir = os.path.join(codex_home, "sessions", "2026", "12", "27")
    os.makedirs(date_dir, exist_ok=True)
    beta_rollout = os.path.join(
        date_dir, "rollout-2026-12-27T11-00-00-sess-beta.jsonl")
    alpha_rollout = os.path.join(
        date_dir, "rollout-2026-12-27T10-00-00-sess-alpha.jsonl")
    write_jsonl(beta_rollout, rollout_rows(
        "sess-beta", beta, "2026-12-27T11:00:00Z", beta_messages))
    write_jsonl(alpha_rollout, rollout_rows(
        "sess-alpha", alpha, "2026-12-27T10:00:00Z",
        [("user", "ONLY_IN_ALPHA"), ("assistant", "ALPHA_HISTORY_OK")]))
    build_rows = rollout_rows("sess-build", beta, "2026-12-27T09:00:00Z", build_messages)
    build_rows[-1]["payload"]["phase"] = "final_answer"
    build_rows[-1:-1] = [
        {"type": "response_item", "payload": {"type": "message", "role": "assistant",
         "phase": "commentary", "content": [{"type": "output_text", "text": "检查构建流程"}]}},
        {"type": "response_item", "payload": {"type": "custom_tool_call", "name": "exec"}},
        {"type": "event_msg", "payload": {"type": "item_completed", "item": {
            "type": "CommandExecution", "command": ["pwsh", "-Command", "Get-Content README.md"],
            "duration": {"secs": 2, "nanos": 0}}}},
        {"type": "event_msg", "payload": {"type": "item_completed", "item": {
            "type": "CommandExecution", "command": ["pwsh", "-Command", "git status"]}}},
        {"type": "event_msg", "payload": {"type": "item_completed", "item": {
            "type": "ImageView", "path": os.path.join(ASSETS, "images", "app_icon.png")}}},
        {"type": "response_item", "payload": {"type": "reasoning",
         "summary": [{"type": "summary_text", "text": "构建摘要"}]}},
    ]
    build_rows.append({"type": "event_msg",
                       "payload": {"type": "task_complete", "duration_ms": 187000}})
    write_jsonl(os.path.join(date_dir, "rollout-2026-12-27T09-00-00-sess-build.jsonl"),
                build_rows)
    write_jsonl(os.path.join(codex_home, "session_index.jsonl"), [
        {"id": "sess-beta", "thread_name": "Beta 项目会话",
         "updated_at": "2026-12-27T11:00:00Z"},
        {"id": "sess-alpha", "thread_name": "Alpha 项目会话",
         "updated_at": "2026-12-27T10:00:00Z"},
        {"id": "sess-build", "thread_name": "Alpha 模块构建",
         "updated_at": "2026-12-27T09:00:00Z"},
    ])
    write_jsonl(os.path.join(codex_home, "history.jsonl"), [
        {"session_id": "sess-beta", "text": "帮我重构 beta 的入口"},
        {"session_id": "sess-alpha", "text": "ONLY_IN_ALPHA"},
        {"session_id": "sess-build", "text": "检查 alpha 的构建脚本"},
    ])

    main_py_lines = [
        "\"\"\"PYTHON_COPY_MARKER demo module\"\"\"",
        "import os",
        "from pathlib import Path",
        "",
        "# PYTHON_GREEN_COMMENT",
        "class DemoService:",
        "    def run(self, value: int) -> str:",
        "        text = \"hello-python-string\"",
        "        count = 42",
        "        if value > 0:",
        "            return text",
        "        return \"fallback\"",
        "",
    ]
    main_py_lines.extend("# filler line %04d" % i for i in range(1200))
    write_text(os.path.join(beta, "src", "main.py"),
               "\n".join(main_py_lines) + "\n")
    write_text(os.path.join(beta, "src", "util.ts"), "\n".join([
        "// TS_GREEN_COMMENT",
        "export interface DemoItem { id: number; name: string }",
        "export const demoValue: string = \"hello-typescript\";",
        "export function runDemo(item: DemoItem): number {",
        "  if (item.id > 0) { return item.id; }",
        "  return 7;",
        "}",
    ]) + "\n")
    write_text(os.path.join(beta, "src", "app.go"), "\n".join([
        "// GO_GREEN_COMMENT",
        "package main",
        "import \"fmt\"",
        "func main() {",
        "    value := 42",
        "    text := \"hello-go\"",
        "    if value > 0 { fmt.Println(text) }",
        "}",
    ]) + "\n")
    write_text(os.path.join(beta, "src", "sample.html"), "\n".join([
        "<!-- HTML_GREEN_COMMENT -->",
        "<!DOCTYPE html>",
        "<html lang=\"zh-CN\">",
        "<body class=\"page\">",
        "  <h1 id=\"title\">HTML_SAMPLE</h1>",
        "  <script>const count = 42;</script>",
        "</body>",
        "</html>",
    ]) + "\n")
    write_text(os.path.join(beta, "welcome.md"),
               "# Welcome\n\nMARKDOWN_COPY_MARKER\n")
    write_text(os.path.join(beta, "chain", "one", "two", "three", "deep.txt"),
               "DEEP_CHAIN_FILE_CONTENT\n")
    write_text(os.path.join(beta, "assets", "logo.svg"),
               "<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>\n")
    binary = bytes([0, 1, 2, 3, 0x5B, 0x42, 0x49, 0x4E, 0x41, 0x52, 0x59,
                    0x5D, 0x7F, 0xFF]) + b"A" * 32
    write_bytes(os.path.join(beta, "sample.bin"), binary)

    write_text(os.path.join(alpha, "README.md"), "# Alpha\n")
    write_text(os.path.join(alpha, "docs", "guide.md"), "# Guide\n")
    write_text(os.path.join(alpha, "server.rs"),
               "fn main() { println!(\"alpha\"); }\n")

    opencode_path = os.path.join(root, "opencode.json")
    write_json(opencode_path, {
        "provider": {
            "fake": {
                "name": "Fake OpenCode",
                "options": {
                    "baseURL": "https://example.invalid/v1",
                    "apiKey": "sk-dummy-secret-123456",
                },
                "models": {
                    "fake-model": {
                        "name": "Fake Model",
                        "limit": {"context": 64000, "output": 8000},
                    }
                },
            }
        }
    })

    fake_codex = os.path.join(fakebin, "fake_codex.py")
    write_text(fake_codex, r'''import json
import os
import sys
import threading
import time


def emit(obj):
    sys.stdout.write(json.dumps(obj, ensure_ascii=False) + "\n")
    sys.stdout.flush()


def log_entry(entry):
    path = os.environ.get("FAKE_CODEX_LOG", "")
    if not path:
        return
    with open(path, "a", encoding="utf-8") as handle:
        handle.write(json.dumps(entry, ensure_ascii=False) + "\n")


def read_msg():
    raw = sys.stdin.buffer.readline()
    if not raw:
        return None
    text = raw.decode("utf-8")
    if text.startswith("\ufeff"):
        sys.stderr.write("unexpected utf-8 bom on stdin\n")
        sys.stderr.flush()
        sys.exit(9)
    return json.loads(text)


args = sys.argv[1:]
overrides = {}
for i in range(len(args)):
    if args[i] == "-c" and i + 1 < len(args):
        pair = args[i + 1]
        if "=" in pair:
            key, val = pair.split("=", 1)
            overrides[key] = val

init = read_msg()
if init is None:
    sys.exit(0)
emit({"jsonrpc": "2.0", "id": init.get("id", 1),
      "result": {"userAgent": "fake-codex/1.0"}})
initialized = read_msg()
if initialized is None:
    sys.exit(0)
log_entry({"event": "connected", "pid": os.getpid(),
           "cwd": os.getcwd(), "args": args, "overrides": overrides})
thread_method = ""
thread_params = {}
turn_seq = 0
while True:
    req = read_msg()
    if req is None:
        break
    method = req.get("method", "")
    rid = req.get("id", None)
    params = req.get("params", {})
    if not isinstance(params, dict):
        params = {}
    if method == "thread/start" or method == "thread/resume":
        thread_method = method
        thread_params = params
        thread_id = str(params.get("threadId", "") or "fake-new-thread")
        emit({"jsonrpc": "2.0", "method": "thread/started",
              "params": {"thread": {"id": thread_id}}})
        emit({"jsonrpc": "2.0", "id": rid,
              "result": {"thread": {"id": thread_id}}})
        continue
    if method != "turn/start":
        continue
    turn_seq = turn_seq + 1
    turn_id = "turn-" + str(turn_seq)
    turn_params = params
    prompt = ""
    inputs = turn_params.get("input", [])
    if isinstance(inputs, list) and len(inputs) > 0 and isinstance(inputs[0], dict):
        prompt = str(inputs[0].get("text", ""))
    mode = "slow" if "FAKE_SLOW_STOP" in prompt else "ok"
    entry = {
        "pid": os.getpid(),
        "mode": mode,
        "cwd": os.getcwd(),
        "codex_home": os.environ.get("CODEX_HOME", ""),
        "args": args,
        "overrides": overrides,
        "thread_method": thread_method,
        "thread_params": thread_params,
        "turn_params": turn_params,
        "prompt": prompt.strip(),
    }
    log_entry(entry)
    emit({"jsonrpc": "2.0", "method": "turn/started",
          "params": {"turn": {"id": turn_id, "status": "inProgress", "items": []}}})
    emit({"jsonrpc": "2.0", "id": rid,
          "result": {"turn": {"id": turn_id, "status": "inProgress", "items": []}}})
    if mode == "slow":
        while True:
            msg = read_msg()
            if msg is None:
                sys.exit(0)
            if msg.get("method") == "turn/steer":
                steer = msg["params"]
                assert steer["expectedTurnId"] == turn_id and steer["threadId"] == thread_id
                text = steer["input"][0]["text"]
                log_entry({"event": "steer", "prompt": text, "turn_id": turn_id})
                emit({"jsonrpc": "2.0", "id": msg["id"], "result": {"turnId": turn_id}})
                emit({"jsonrpc": "2.0", "method": "item/agentMessage/delta",
                      "params": {"itemId": "shared", "delta": "Received " + text + " "}})
            if msg.get("method") == "turn/interrupt":
                emit({"jsonrpc": "2.0", "method": "turn/completed",
                      "params": {"turn": {"id": turn_id,
                                          "status": "interrupted",
                                          "items": []}}})
                break
        continue
    answer = "OK" if "Reply with exactly OK." in prompt else "FAKE_CODEX_REPLY_OK"
    if "FAKE_STREAM_PROMPT" in prompt:
        emit({"jsonrpc": "2.0", "method": "item/started",
              "params": {"item": {"id": "c1", "type": "agentMessage", "phase": "commentary"}}})
        emit({"jsonrpc": "2.0", "method": "item/completed",
              "params": {"item": {"id": "c1", "type": "agentMessage", "text": "STREAM_PROGRESS"}}})
        emit({"jsonrpc": "2.0", "method": "item/reasoning/summaryTextDelta",
              "params": {"itemId": "r1", "delta": "STREAM_SUMMARY"}})
    first = answer
    rest = ""
    if "FAKE_STREAM_PROMPT" in prompt and len(answer) > 2:
        cut = len(answer) // 2
        first = answer[:cut]
        rest = answer[cut:]
    emit({"jsonrpc": "2.0", "method": "item/started",
          "params": {"item": {"id": "i1", "type": "agentMessage", "text": ""}}})
    emit({"jsonrpc": "2.0", "method": "item/agentMessage/delta",
          "params": {"itemId": "i1", "delta": first}})
    if rest != "":
        time.sleep(0.9)
        emit({"jsonrpc": "2.0", "method": "item/agentMessage/delta",
              "params": {"itemId": "i1", "delta": rest}})
    emit({"jsonrpc": "2.0", "method": "item/completed",
          "params": {"item": {"id": "i1", "type": "agentMessage", "text": answer}}})
    if answer != "OK":
        emit({"jsonrpc": "2.0", "method": "item/started",
              "params": {"item": {"id": "i2", "type": "agentMessage", "text": ""}}})
        emit({"jsonrpc": "2.0", "method": "item/agentMessage/delta",
              "params": {"itemId": "i2", "delta": "world"}})
        emit({"jsonrpc": "2.0", "method": "item/completed",
              "params": {"item": {"id": "i2", "type": "agentMessage", "text": "world"}}})
    emit({"jsonrpc": "2.0", "method": "turn/completed",
          "params": {"turn": {"id": turn_id, "status": "completed", "durationMs": 65000, "items": []}}})
sys.exit(0)
''')
    codex_cmd = os.path.join(fakebin, "codex.cmd")
    write_text(codex_cmd,
               '@echo off\r\n"%s" "%s" %%*\r\n' %
               (sys.executable, fake_codex))
    return {
        "root": root,
        "codex_home": codex_home,
        "temp_dir": temp_dir,
        "data_dir": data_dir,
        "fakebin": fakebin,
        "opencode": opencode_path,
        "fake_log": os.path.join(root, "fake_codex.jsonl"),
        "alpha": alpha,
        "beta": beta,
    }


# === RUNTIME CHECKS ===

kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
kernel32.OpenProcess.restype = wintypes.HANDLE
kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
kernel32.WaitForSingleObject.restype = wintypes.DWORD
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
kernel32.CloseHandle.restype = wintypes.BOOL


def rect(x0, y0, x1, y1):
    return s(x0), s(y0), s(x1), s(y1)


def read_json(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            return json.load(handle)
    except Exception:
        return None


def fake_entries(fixture):
    path = fixture["fake_log"]
    if not os.path.isfile(path):
        return []
    entries = []
    try:
        with open(path, "r", encoding="utf-8") as handle:
            for line in handle:
                line = line.strip()
                if line == "":
                    continue
                try:
                    entries.append(json.loads(line))
                except Exception:
                    pass
    except Exception:
        return []
    return entries


def wait_for(predicate, label, timeout=10.0, interval=0.1):
    deadline = time.time() + timeout
    while time.time() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(interval)
    fail("等待超时：" + label)


def wait_fake(fixture, prompt_marker, timeout=10.0):
    def find():
        for entry in fake_entries(fixture):
            if prompt_marker in str(entry.get("prompt", "")):
                return entry
        return None
    return wait_for(find, "fake codex: " + prompt_marker, timeout=timeout)


def wait_connected(fixture, timeout=10.0):
    def find():
        for entry in fake_entries(fixture):
            if entry.get("event") == "connected":
                return entry
        return None
    return wait_for(find, "Codev 启动建立常驻 Codex 连接", timeout=timeout)


def runs_are_clean(fixture):
    runs = os.path.join(fixture["temp_dir"], "runs")
    if os.path.isdir(runs):
        for name in os.listdir(runs):
            if os.path.isdir(os.path.join(runs, name)):
                return False
    for name in os.listdir(fixture["codex_home"]):
        if name.startswith("agentclient-") and name.endswith(".config.toml"):
            return False
    return True


def wait_runs_clean(fixture, timeout=10.0):
    return wait_for(lambda: runs_are_clean(fixture), "运行目录与临时 profile 清理",
                    timeout=timeout, interval=0.12)


def process_alive(pid):
    handle = kernel32.OpenProcess(0x00100000 | 0x1000, False, int(pid))
    if not handle:
        return False
    try:
        return kernel32.WaitForSingleObject(handle, 0) == 258
    finally:
        kernel32.CloseHandle(handle)


def model_store_path(fixture):
    return os.path.join(fixture["data_dir"], "models.json")


def provider_by_id(store, provider_id):
    if not isinstance(store, dict):
        return None
    for provider in store.get("providers", []):
        if provider.get("id", "") == provider_id:
            return provider
    return None


def check_startup_size(hwnd):
    image, width, height = capture_client(hwnd)
    check((width, height) == sp(WINDOW_W, WINDOW_H),
          "默认客户区为 1360×920，按显示器 DPI 缩放")
    check(send_hit_test_client(hwnd, *sp(WINDOW_W - 68, 10)) == HTMAXBUTTON and
          send_hit_test_client(hwnd, *sp(30, 300)) == HTCAPTION,
          "大窗口的最大化按钮和左侧拖动区域位置正确")
    # 输入区与聊天正文共用 736px 最大宽度，发送按钮随居中的输入区移动。
    content_x = 317
    input_area = WINDOW_W - 4 - content_x
    box_width = min(736, max(200, input_area - 14))
    composer_x = content_x + (input_area - box_width) // 2
    check(color_near(image, sp(composer_x + box_width - 60, WINDOW_H - 44),
                     (237, 237, 237), 8),
          "发送按钮随默认窗口移动到右下角")
    wr = window_rect(hwnd)
    user32.SetWindowPos(hwnd, 0, wr[0], wr[1],
                        wr[2] - wr[0] - width + s(TEST_W),
                        wr[3] - wr[1] - height + s(TEST_H),
                        SWP_NOZORDER | SWP_NOACTIVATE)
    wait_for(lambda: client_geometry(hwnd)[1:] == sp(TEST_W, TEST_H),
             "窗口允许缩回 1080×760")


def check_window_features(hwnd):
    style = int(user32.GetWindowLongPtrW(hwnd, GWL_STYLE)) & 0xFFFFFFFF
    ex_style = int(user32.GetWindowLongPtrW(hwnd, GWL_EXSTYLE)) & 0xFFFFFFFF
    check(not (ex_style & WS_EX_LAYERED),
          "未使用 WS_EX_LAYERED，内容透明不改写窗口样式")
    check(bool(style & WS_THICKFRAME), "保留系统可缩放边框 WS_THICKFRAME")
    check(bool(style & WS_CAPTION), "保留 AiPy 隐藏标题栏样式 WS_CAPTION")

    wr = window_rect(hwnd)
    bbox, _width, _height = client_geometry(hwnd)
    check(wr[1] == bbox[1], "客户区顶部与窗口顶部齐平，无残留系统标题栏")
    check(wr[0] < bbox[0] and wr[2] > bbox[2] and wr[3] > bbox[3],
          "左/右/下系统边框仍存在")
    mid_x = (wr[0] + wr[2]) // 2
    mid_y = (wr[1] + wr[3]) // 2

    check(send_hit_test_client(hwnd, *sp(400, 3)) == HTTOP,
          "顶部 3px 命中 HTTOP（AiPy 自带缩放带）")
    check(send_hit_test_client(hwnd, *sp(400, 12)) == HTCAPTION,
          "顶部标题栏命中 HTCAPTION，可拖动")
    check(send_hit_test_client(hwnd, *sp(30, 300)) == HTCAPTION,
          "左侧栏空白区命中 HTCAPTION，可拖动")
    check(send_hit_test_client(hwnd, *sp(30, 64)) == HTCLIENT,
          "文件导航按钮命中 HTCLIENT")
    check(send_hit_test_client(hwnd, *sp(30, 120)) == HTCLIENT,
          "会话导航按钮命中 HTCLIENT")
    check(send_hit_test_client(hwnd, *sp(30, 176)) == HTCLIENT,
          "模型导航按钮命中 HTCLIENT")
    check(send_hit_test_client(hwnd, *sp(30, 232)) == HTCLIENT,
          "版本管理导航按钮命中 HTCLIENT")
    check(send_hit_test_client(hwnd, *sp(926, 16)) == HTCLIENT,
          "设置按钮命中 HTCLIENT")
    check(send_hit_test_client(hwnd, *sp(620, 10)) == HTCAPTION,
          "标题栏中部（无钉子按钮）命中 HTCAPTION")
    check(send_hit_test_client(hwnd, *sp(968, 10)) == HTCLIENT,
          "最小化按钮命中 HTCLIENT")
    check(send_hit_test_client(hwnd, *sp(1012, 10)) == HTMAXBUTTON,
          "最大化按钮命中 HTMAXBUTTON")
    check(send_hit_test_client(hwnd, *sp(1057, 10)) == HTCLIENT,
          "关闭按钮命中 HTCLIENT")

    check(send_hit_test_screen(hwnd, wr[0], mid_y) == HTLEFT,
          "左侧系统边框命中 HTLEFT")
    check(send_hit_test_screen(hwnd, wr[2] - 1, mid_y) == HTRIGHT,
          "右侧系统边框命中 HTRIGHT")
    check(send_hit_test_screen(hwnd, mid_x, wr[3] - 1) == HTBOTTOM,
          "下侧系统边框命中 HTBOTTOM")
    check(send_hit_test_screen(hwnd, wr[0], wr[3] - 1) == HTBOTTOMLEFT,
          "左下角命中 HTBOTTOMLEFT")
    check(send_hit_test_screen(hwnd, wr[2] - 1, wr[3] - 1) == HTBOTTOMRIGHT,
          "右下角命中 HTBOTTOMRIGHT")

    if not OFFSCREEN:
        initial = window_rect(hwnd)
        user32.SetWindowPos(hwnd, 0, initial[0], 0, 0, 0,
                            SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE)
        wait_update(0.25)
        top_wr = window_rect(hwnd)
        check(top_wr[1] == 0, "窗口可贴紧屏幕顶部")
        check(send_hit_test_screen(hwnd, mid_x, 0) == HTTOP,
              "贴紧顶部时最外沿仍命中 HTTOP")
        check(own_window_at_screen(hwnd, mid_x, 0),
              "贴紧顶部时 WindowFromPoint 命中自身，可接收鼠标")
        user32.SetWindowPos(hwnd, 0, initial[0], initial[1],
                            initial[2] - initial[0], initial[3] - initial[1],
                            SWP_NOZORDER | SWP_NOACTIVATE)
        wait_update(0.25)


def check_initial_chat(hwnd):
    image, width, height = capture_client(hwnd)
    check((width, height) == sp(TEST_W, TEST_H), "缩放后保持控件设计尺寸")
    check(color_near(image, sp(65, 112), PRIMARY, 8),
          "首屏第一行会话选中态为主题蓝")
    check(color_near(image, sp(65, 177), LIST_BG, 8),
          "首屏第二行会话为未选中列表底色")
    check(color_near(image, sp(65, 250), LIST_BG, 8),
          "会话列表只有两行，第三行区域为空")
    check(color_near(image, sp(350, 290), CHAT_BG, 6),
          "右侧聊天内容区保持不透明")
    check(color_near(image, sp(150, 55), (247, 247, 248), 8),
          "会话模式顶部显示搜索框")
    check(color_near(image, sp(1020, 716), (237, 237, 237), 8),
          "空输入时发送按钮为禁用灰")

    selected_title = count_predicate(
        image, rect(74, 85, 306, 109),
        lambda r, g, b: r > 190 and g > 215 and b > 225)
    selected_preview = count_predicate(
        image, rect(74, 110, 306, 131),
        lambda r, g, b: r > 150 and g > 180 and b > 220)
    row2_title = count_predicate(
        image, rect(74, 141, 306, 165),
        lambda r, g, b: r < 110 and g < 110 and b < 110)
    row2_preview = count_predicate(
        image, rect(74, 166, 306, 186),
        lambda r, g, b: 110 <= r <= 200 and 110 <= g <= 200 and 110 <= b <= 205)
    check(selected_title > 10 and selected_preview > 5 and
          row2_title > 10 and row2_preview > 5,
          "会话行第一行标题、第二行最近用户消息清晰可见")
    row_avatar_blue = count_predicate(
        image, rect(62, 82, 72, 134),
        lambda r, g, b: abs(r - PRIMARY[0]) <= 12 and
        abs(g - PRIMARY[1]) <= 12 and abs(b - PRIMARY[2]) <= 12)
    check(row_avatar_blue > 60, "会话行左侧无头像，直接铺满选中底色")

    blue = lambda r, g, b: b > 180 and b > r + 90 and b > g + 45
    neutral = lambda r, g, b: (abs(r - g) <= 10 and abs(g - b) <= 10 and
                               max(r, g, b) <= 105 and min(r, g, b) >= 25)
    chat_box = rect(10, 99, 50, 144)
    file_box = rect(10, 43, 50, 88)
    model_box = rect(10, 155, 50, 200)
    settings_box = rect(906, 0, 946, 32)
    check(count_predicate(image, chat_box, blue) >= 80,
          "从左到右：会话图标选中时蓝色实心填充")
    check(count_predicate(image, file_box, neutral) >= 20 and
          not neutral(*image.getpixel(sp(30, 64))),
          "文件图标未选中时为空心中性灰描边")
    check(count_predicate(image, model_box, neutral) >= 20 and
          not neutral(*image.getpixel(sp(30, 176))),
          "模型图标未选中时为空心中性灰描边")
    check(count_predicate(image, settings_box, neutral) >= 20,
          "设置按钮只显示中性灰矢量图标，无背景卡片")
    chat_cx = pixel_centroid_x(image, chat_box, blue)
    file_cx = pixel_centroid_x(image, file_box, neutral)
    settings_cx = pixel_centroid_x(image, settings_box, neutral)
    check(chat_cx is not None and abs(chat_cx - s(30)) <= 2.5 * SCALE,
          "会话图标水平居中")
    check(file_cx is not None and abs(file_cx - s(30)) <= 2.5 * SCALE,
          "文件图标水平居中")
    check(settings_cx is not None and abs(settings_cx - s(926)) <= 2.5 * SCALE,
          "设置图标水平居中")

    user_background = count_color(image, rect(1016, 80, 1035, 596),
                                  USER_BG, 3)
    check(user_background > 100,
          "聊天区用户消息右对齐，圆角背景延伸至正文区右侧")
    check(not os.path.exists(os.path.join(ASSETS, "images", "bg_avatar_me.png")),
          "头像资源已移除，左上角不再预留头像区域")
    return image


def check_chat_interactions(hwnd):
    focus_window(hwnd)
    before = capture_client(hwnd)[0]
    click_design(hwnd, 150, 164)
    second = capture_client(hwnd)[0]
    check(color_near(second, sp(65, 164), PRIMARY, 8),
          "点击第二行列表项：第二会话显示主题蓝选中态")
    check(color_near(second, sp(65, 108), LIST_BG, 8),
          "切换会话后首行取消选中")
    check(pixel_diff_count(before, second, rect(317, 80, 1076, 596)) > 120,
          "切换会话后聊天正文同步更新")

    drag_select(hwnd, 600, 114, 620, 212)
    key_combo(hwnd, VK_CONTROL, VK_C)
    part = read_clipboard()
    check(part is not None and "ALPHA_COPY_MARKER" in part and
          "ALPHA_REPLY" in part and "重点" not in part and ":::" not in part,
          "一次拖选可以跨过用户消息和 AI 回复，复制时仅包含选中的正文")

    click_design(hwnd, 500, 200)
    wait_update(0.15)
    key_combo(hwnd, VK_CONTROL, VK_A)
    selected = capture_client(hwnd)[0]
    check(pixel_diff_count(second, selected, rect(317, 80, 1076, 596)) > 80,
          "聊天区 Ctrl+A 显示整段会话选区")
    key_combo(hwnd, VK_CONTROL, VK_C)
    text = read_clipboard()
    check(text is not None and "ALPHA_COPY_MARKER" in text and
          "ALPHA_REPLY" in text and ":::" not in text,
          "Ctrl+C 复制双方正文，隐藏自定义块标记")
    check(text is not None and "**" not in text and "`" not in text and
          "##" not in text and "```" not in text and
          "重点：npm run build 已经通过。" in text and
          "• 检查依赖" in text and
          "{\"ok\": true}" in text and
          "引用说明" in text and
          "列A" in text and "列B" in text and
          "值1" in text and "值2" in text,
          "AI 回复按 Markdown 直接渲染：标题/粗体/行内代码/列表/代码块/引用/表格标记已转换")
    table_border_pixels = count_predicate(
        selected, rect(317, 80, 1076, 596),
        lambda r, g, b: abs(r - 184) <= 8 and abs(g - 186) <= 8 and
        abs(b - 194) <= 8)
    check(table_border_pixels > 150,
          "AI 回复中的表格按完整网格绘制（边框与表头底色）")
    # 单个预览中的用户块收紧到实际行宽，右侧不保留头像或尖角。
    soft = USER_BG
    check(color_near(second, sp(1052, 116), soft, 3) and
          color_near(second, sp(1054, 99), CHAT_BG, 3) and
          color_near(second, sp(1060, 115), CHAT_BG, 3) and
          color_near(second, sp(480, 115), CHAT_BG, 3),
          "用户消息为靠右的圆角矩形，背景按短消息宽度收紧且没有尖角")
    click_design(hwnd, 900, 116)
    wait_update(0.15)
    key_combo(hwnd, VK_CONTROL, VK_A)
    key_combo(hwnd, VK_CONTROL, VK_C)
    user_text = read_clipboard()
    check(user_text == text and "alpha" in user_text and
          "**" not in user_text and "`" not in user_text,
          "从用户消息全选也能复制整段会话，粗体和行内代码保留正文")
    check("用时 3 分 7 秒" in text and "构建摘要" not in text and
          "检查构建流程" not in text and "agentclient:" not in text,
          "历史会话默认收起思考过程，正文与耗时仍可见")
    # 先从标题拖出再松开，不应启动选区或误展开。双击的第二次按下也不能选词。
    drag_select(hwnd, 380, 174, 580, 211)
    after_drag = capture_client(hwnd)[0]
    check(pixel_diff_count(second, after_drag, rect(333, 161, 750, 230)) < 15,
          "从折叠标题拖到正文松手，不选中文字也不展开")
    x, y = sp(380, 174)
    point = (y << 16) | x
    user32.SendMessageW(hwnd, WM_LBUTTONDBLCLK, MK_LBUTTON, point)
    user32.SendMessageW(hwnd, WM_LBUTTONUP, 0, point)
    wait_update()
    check(pixel_diff_count(second, capture_client(hwnd)[0], rect(333, 161, 750, 230)) < 15,
          "灰色折叠标题不触发双击选词")
    drag_select(hwnd, 380, 174, 396, 175, steps=3)
    key_combo(hwnd, VK_CONTROL, VK_A)
    key_combo(hwnd, VK_CONTROL, VK_C)
    expanded = read_clipboard()
    check("检查构建流程" in expanded and "运行 2 条命令" in expanded and
          "构建摘要" in expanded and "ALPHA_REPLY" in expanded,
          "点击耗时并轻微移动后仍能展开进度、操作统计和摘要")
    check("已查看 1 张图像" in expanded and "Get-Content" not in expanded and
          "app_icon.png" not in expanded, "命令与图像分组默认收起")
    drag_select(hwnd, 385, 251, 405, 251, steps=3)
    key_combo(hwnd, VK_CONTROL, VK_A)
    key_combo(hwnd, VK_CONTROL, VK_C)
    commands = read_clipboard()
    check("已在 2s 内运行 Get-Content README.md" in commands and "git status" in commands and
          "app_icon.png" not in commands, "命令标题内移动后仍能单独展开并显示执行用时")
    click_design(hwnd, 385, 251)
    click_design(hwnd, 385, 288)
    gallery = capture_client(hwnd)[0]
    check(count_predicate(gallery, rect(350, 308, 485, 410),
                          lambda r, g, b: b > r + 100 and b > g + 30) > 500,
          "图像组展开后渲染本地图片的真实缩略图")
    click_design(hwnd, 405, 350)
    photo = capture_client(hwnd)[0]
    check(not color_near(photo, sp(65, 164), PRIMARY, 8) and
          pixel_diff_count(photo, gallery, rect(320, 88, 1040, 580)) > 10000,
          "点击缩略图进入大图预览")
    send_wheel(hwnd, 540, 387, 120)
    wait_update()
    zoomed = capture_client(hwnd)[0]
    check(pixel_diff_count(photo, zoomed, rect(330, 150, 750, 650)) > 100,
          "预览支持滚轮缩放")
    press_key(hwnd, 0x1B)
    restored_gallery = capture_client(hwnd)[0]
    check(color_near(restored_gallery, sp(65, 164), PRIMARY, 8) and
          pixel_diff_count(restored_gallery, gallery, rect(318, 80, 1050, 590)) < 200,
          "Esc 关闭图片并保留会话位置及展开状态")
    click_design(hwnd, 380, 174)
    key_combo(hwnd, VK_CONTROL, VK_A)
    key_combo(hwnd, VK_CONTROL, VK_C)
    check(read_clipboard() == text, "再次点击收起，复制时不带隐藏内容")

    click_design(hwnd, 150, 108)
    wait_update(0.35)
    beta_img = capture_client(hwnd)[0]
    check(pixel_diff_count(before, beta_img, rect(317, 80, 1060, 596)) < 200,
          "首次打开长会话和重新切回时都定位到末尾")
    send_wheel(hwnd, 700, 300, 120)
    scrolled = capture_client(hwnd)[0]
    check(pixel_diff_count(beta_img, scrolled, rect(317, 80, 1076, 596)) > 80,
          "长聊天记录支持滚轮向上滚动")
    send_wheel(hwnd, 700, 300, -120)
    restored = capture_client(hwnd)[0]
    check(pixel_diff_count(beta_img, restored, rect(317, 80, 1076, 596)) < 200,
          "滚轮向下可回到聊天底部")

    click_design(hwnd, 650, 368)
    for expected in (20, 40, 47):
        if expected == 40:
            send_wheel(hwnd, 700, 300, 120 * 150)
        elif expected == 47:
            press_key(hwnd, 0x24)
        wait_update(0.5)
        key_combo(hwnd, VK_CONTROL, VK_A)
        key_combo(hwnd, VK_CONTROL, VK_C)
        history = read_clipboard() or ""
        press_key(hwnd, 0x1B)
        check(history.count("BETA_REPLY_") == expected - 1 and
              history.count("BETA_FINAL_REPLY") == 1,
              "上翻按需增补历史，已载入 %d 轮" % expected)
    check(all(history.count("BETA_REPLY_%02d " % n) == 1 for n in range(1, 47)),
          "历史回溯到首轮，无重复或遗漏")
    check("研究院（修订版）.pptx" in history and "打开" in history and
          ":codex-file-citation" not in history and "C:/示例/" not in history,
          "输出文件以文件名和打开按钮呈现，复制时隐藏协议与路径")
    press_key(hwnd, 0x23)
    wait_update()

    wr = window_rect(hwnd)
    w, h = wr[2] - wr[0], wr[3] - wr[1]
    # 加宽 320 后正文整体平移 160，用户消息右边缘仍在居中的正文区内。
    user32.SetWindowPos(hwnd, 0, wr[0], wr[1], w + s(320), h,
                        SWP_NOZORDER | SWP_NOACTIVATE)

    def wide_chat_centered():
        image = capture_client(hwnd)[0]
        return (count_color(image, rect(1200, 80, 1220, 596), soft, 3) > 100 and
                count_color(image, rect(1226, 80, 1375, 596), soft, 3) < 10)

    wait_for(wide_chat_centered, "宽窗口中聊天正文居中且不超过 736", timeout=3.0)
    # 窗口收窄时消息会重新折行，末条短消息应仍留在输入框上方并靠右。
    user32.SetWindowPos(hwnd, 0, wr[0], wr[1], w - s(140), h - s(60),
                        SWP_NOZORDER | SWP_NOACTIVATE)
    wait_for(lambda: count_color(capture_client(hwnd)[0], rect(860, 424, 916, 490),
                                 soft, 3) > 120,
             "窗口收窄后末条用户消息仍在视口底部靠右显示", timeout=3.0)
    user32.SetWindowPos(hwnd, 0, wr[0], wr[1], w, h, SWP_NOZORDER | SWP_NOACTIVATE)
    wait_for(lambda: pixel_diff_count(beta_img, capture_client(hwnd)[0],
                                      rect(317, 80, 1060, 596)) < 200,
             "恢复原窗口大小后会话仍然贴底", timeout=3.0)

    click_design(hwnd, 150, 55)
    type_text(hwnd, "Alpha")
    searched = capture_client(hwnd)[0]
    check(not color_near(searched, sp(65, 108), PRIMARY, 15) and
          not color_near(searched, sp(65, 164), PRIMARY, 15),
          "搜索过滤后只保留匹配会话且不保留旧选中行")
    check(pixel_diff_count(restored, searched, rect(60, 80, 316, 300)) > 80,
          "搜索输入实时重绑会话列表")
    click_design(hwnd, 150, 55)
    key_combo(hwnd, VK_CONTROL, VK_A)
    press_key(hwnd, VK_BACK)
    wait_for(lambda: color_near(capture_client(hwnd)[0], sp(65, 108), PRIMARY, 8),
             "清空搜索后恢复两行会话及当前选中态", timeout=3.0)

    def no_session_selected():
        fresh = capture_client(hwnd)[0]
        return (color_near(fresh, sp(65, 108), LIST_BG, 15) and
                color_near(fresh, sp(65, 164), LIST_BG, 15))

    click_design(hwnd, 290, 56)
    wait_for(no_session_selected, "点击加号新建 Codex 会话，列表取消选中", timeout=3.0)
    click_design(hwnd, 150, 108)

    click_design(hwnd, 346, 727)
    active = capture_client(hwnd)[0]
    check(color_near(active, sp(1020, 716), PRIMARY, 10),
          "工具栏表情插入内容后发送按钮变为主题蓝")
    click_design(hwnd, 461, 727)
    cleared_composer = capture_client(hwnd)[0]
    check(color_near(cleared_composer, sp(1020, 716), (237, 237, 237), 10),
          "工具栏剪切清空输入后发送按钮恢复禁用灰")


# === MODEL & CODEX CHECKS ===

def check_model_page(hwnd, fixture):
    focus_window(hwnd)
    startup_conn = wait_connected(fixture, timeout=10.0)
    check(startup_conn.get("args", [])[-2:] == ["app-server", "--stdio"] and
          process_alive(startup_conn.get("pid", -1)),
          "Codev 启动即建立常驻 Codex app-server 连接")
    store_path = model_store_path(fixture)
    store = wait_for(lambda: read_json(store_path),
                     "启动时自动导入 opencode 配置")
    provider = provider_by_id(store, "fake")
    check(provider is not None and len(provider.get("models", [])) == 1 and
          provider["models"][0].get("id") == "fake-model",
          "启动时从 opencode.json 自动导入 Provider 与模型")
    check(store.get("current_provider", "") == "" and
          store.get("current_model", "") == "",
          "首次导入不擅自覆盖当前模型")

    click_design(hwnd, 30, 160)
    image = capture_client(hwnd)[0]
    blue = lambda r, g, b: b > 180 and b > r + 90 and b > g + 45
    neutral = lambda r, g, b: (abs(r - g) <= 10 and abs(g - b) <= 10 and
                               max(r, g, b) <= 105 and min(r, g, b) >= 25)
    check(count_predicate(image, rect(10, 155, 50, 200), blue) >= 80,
          "点击模型导航：模型图标蓝色实心选中")
    check(count_predicate(image, rect(10, 99, 50, 144), neutral) >= 20 and
          not neutral(*image.getpixel(sp(30, 120))),
          "离开会话页后会话图标恢复空心中性灰")
    check(count_color(image, rect(331, 108, 395, 132), PRIMARY, 18) > 80,
          "模型页显示导入配置/新增 Provider/模型/测试连接操作区")

    click_design(hwnd, 363, 120)
    store = read_json(store_path)
    check(len(store.get("providers", [])) == 1 and
          len(store.get("providers", [])[0].get("models", [])) == 1,
          "重复点击导入配置不会产生重复 Provider 或模型")

    click_design(hwnd, 546, 120)
    wait_update(0.2)
    click_design(hwnd, 859, 522)
    store = read_json(store_path)
    check(len(store.get("providers", [])) == 1,
          "Provider 必填校验：空表单不会写入配置")

    click_design(hwnd, 600, 356)
    type_text(hwnd, "TestProvider")
    click_design(hwnd, 600, 412)
    type_text(hwnd, "https://example.com/v1")
    click_design(hwnd, 600, 468)
    type_text(hwnd, "sk-dummy-test-9999")
    click_design(hwnd, 859, 522)
    store = wait_for(
        lambda: (read_json(store_path) if provider_by_id(
            read_json(store_path) or {}, "testprovider") else None),
        "新增 Provider 保存到 models.json")
    added = provider_by_id(store, "testprovider")
    check(added is not None and added.get("name") == "TestProvider" and
          added.get("base_url") == "https://example.com/v1" and
          added.get("api_key") == "sk-dummy-test-9999" and
          added.get("models") == [],
          "界面可新增 LLM Provider（名称/Base URL/API Key）")

    click_design(hwnd, 359, 148)
    wait_update(0.18)
    click_design(hwnd, 600, 356)
    key_combo(hwnd, VK_CONTROL, VK_A)
    press_key(hwnd, VK_BACK)
    type_text(hwnd, "TestProviderRenamed")
    click_design(hwnd, 859, 522)
    store = wait_for(
        lambda: (read_json(store_path) if (
            (provider_by_id(read_json(store_path) or {}, "testprovider") or
             {}).get("name") == "TestProviderRenamed") else None),
        "编辑 Provider 名称保存")
    renamed = provider_by_id(store, "testprovider")
    check(renamed is not None and renamed.get("api_key") == "sk-dummy-test-9999",
          "编辑 Provider 时留空 API Key 会保留原值")

    click_design(hwnd, 730, 120)
    wait_update(0.18)
    click_design(hwnd, 600, 385)
    type_text(hwnd, "model-alpha")
    click_design(hwnd, 600, 441)
    type_text(hwnd, "Model Alpha")
    click_design(hwnd, 859, 493)
    store = wait_for(
        lambda: (read_json(store_path) if len(
            (provider_by_id(read_json(store_path) or {}, "testprovider") or
             {}).get("models", [])) == 1 else None),
        "新增模型保存到 models.json")
    models = provider_by_id(store, "testprovider").get("models", [])
    check(models[0].get("id") == "model-alpha" and
          models[0].get("name") == "Model Alpha" and
          models[0].get("context") == 200000 and
          models[0].get("output") == 32000,
          "界面可新增模型并写入默认上下文/输出限制")

    click_design(hwnd, 789, 120)
    wait_update(0.18)
    click_design(hwnd, 600, 385)
    key_combo(hwnd, VK_CONTROL, VK_A)
    press_key(hwnd, VK_BACK)
    type_text(hwnd, "model-beta")
    click_design(hwnd, 600, 441)
    key_combo(hwnd, VK_CONTROL, VK_A)
    press_key(hwnd, VK_BACK)
    type_text(hwnd, "Model Beta")
    click_design(hwnd, 859, 493)
    store = wait_for(
        lambda: (read_json(store_path) if any(
            item.get("id") == "model-beta"
            for item in (provider_by_id(
                read_json(store_path) or {}, "testprovider") or {}
            ).get("models", [])) else None),
        "编辑模型重命名保存")
    models = provider_by_id(store, "testprovider").get("models", [])
    check(len(models) == 1 and models[0].get("id") == "model-beta" and
          models[0].get("name") == "Model Beta",
          "编辑模型会原地替换 ID，不残留旧模型")

    click_design(hwnd, 500, 192)
    click_design(hwnd, 800, 189)
    click_design(hwnd, 734, 148)
    store = wait_for(
        lambda: (read_json(store_path) if (
            (read_json(store_path) or {}).get("current_provider") == "fake" and
            (read_json(store_path) or {}).get("current_model") == "fake-model"
        ) else None),
        "设为当前模型")
    check(store.get("current_provider") == "fake" and
          store.get("current_model") == "fake-model",
          "可将 opencode 导入的模型设为当前模型")

    before_test = capture_client(hwnd)[0]
    click_design(hwnd, 811, 148)
    entry = wait_fake(fixture, "Reply with exactly OK.", timeout=12.0)
    args = entry.get("args", [])
    overrides = entry.get("overrides", {})
    thread_params = entry.get("thread_params", {})
    check(entry.get("thread_method") == "thread/start" and
          thread_params.get("ephemeral") is True and
          "threadId" not in thread_params and
          args[-2:] == ["app-server", "--stdio"],
          "测试连接通过 app-server thread/start ephemeral 执行")
    check(thread_params.get("modelProvider") == "fake" and
          thread_params.get("model") == "fake-model" and
          overrides.get("model_provider") == '"fake"' and
          overrides.get("model") == '"fake-model"' and
          overrides.get("model_providers.fake.base_url") ==
          '"https://example.invalid/v1"' and
          overrides.get("model_providers.fake.wire_api") == '"responses"' and
          overrides.get("model_providers.fake.requires_openai_auth") == "false" and
          overrides.get("model_providers.fake.experimental_bearer_token") ==
          '"sk-dummy-secret-123456"',
          "测试连接通过 -c 覆盖当前模型、Base URL 与 Bearer Token")
    wait_runs_clean(fixture)
    wait_update(0.55)
    after_test = capture_client(hwnd)[0]
    check(pixel_diff_count(before_test, after_test,
                           rect(701, 720, 1060, 750)) > 10,
          "测试连接完成后界面展示连接结果")

    click_design(hwnd, 500, 240)
    click_design(hwnd, 800, 189)
    click_design(hwnd, 843, 120)
    wait_update(0.18)
    click_design(hwnd, 859, 468)
    store = wait_for(
        lambda: (read_json(store_path) if len(
            (provider_by_id(read_json(store_path) or {}, "testprovider") or
             {}).get("models", [])) == 0 else None),
        "删除模型")
    check(len(provider_by_id(store, "testprovider").get("models", [])) == 0,
          "可删除模型")

    click_design(hwnd, 421, 148)
    wait_update(0.18)
    click_design(hwnd, 859, 468)
    store = wait_for(
        lambda: (read_json(store_path) if provider_by_id(
            read_json(store_path) or {}, "testprovider") is None else None),
        "删除 Provider")
    check([item.get("id") for item in store.get("providers", [])] == ["fake"],
          "可删除 Provider 及其模型")

    click_design(hwnd, 30, 112)
    wait_update(0.2)
    back = capture_client(hwnd)[0]
    check(color_near(back, sp(65, 108), PRIMARY, 8),
          "从模型页返回会话页，列表状态保持")


def check_codex_chat(hwnd, fixture):
    focus_window(hwnd)
    click_design(hwnd, 30, 112)
    click_design(hwnd, 150, 108)
    wait_update(0.2)
    before_send = capture_client(hwnd)[0]

    click_design(hwnd, 500, 620)
    type_text(hwnd, "FAKE_STREAM_PROMPT FAKE_RESUME_PROMPT")
    active = capture_client(hwnd)[0]
    check(color_near(active, sp(1020, 716), PRIMARY, 12),
          "输入聊天消息后发送按钮变为主题蓝")
    click_design(hwnd, 1032, 725)
    resume_entry = wait_fake(fixture, "FAKE_RESUME_PROMPT", timeout=12.0)
    args = resume_entry.get("args", [])
    overrides = resume_entry.get("overrides", {})
    thread_params = resume_entry.get("thread_params", {})
    check(resume_entry.get("thread_method") == "thread/resume" and
          thread_params.get("threadId") == "sess-beta" and
          thread_params.get("excludeTurns") is True and
          args[-2:] == ["app-server", "--stdio"],
          "已有会话通过 app-server thread/resume 发送消息")
    check(thread_params.get("modelProvider") == "legacy-provider" and
          thread_params.get("model") == "fake-model" and
          overrides.get("model_provider") == '"legacy-provider"' and
          overrides.get("model") == '"fake-model"' and
          overrides.get("model_providers.legacy-provider.base_url") ==
          '"https://example.invalid/v1"' and
          overrides.get("model_providers.legacy-provider.experimental_bearer_token") ==
          '"sk-dummy-secret-123456"',
          "恢复会话继承 thread 原 modelProvider 并注入当前模型配置")
    check(os.path.normcase(str(resume_entry.get("cwd", ""))) ==
          os.path.normcase(fixture["beta"]),
          "Codex CLI 工作目录为当前会话对应项目根目录")
    wait_update(0.45)
    streaming = capture_client(hwnd)[0]
    check(color_near(streaming, sp(1012, 726), (217, 83, 79), 18),
          "流式回复期间发送按钮切换为红色停止按钮")
    check(pixel_diff_count(before_send, streaming,
                           rect(317, 80, 1076, 596)) > 80,
          "流式回复进行中聊天区实时显示状态与增量内容")
    wait_runs_clean(fixture)
    wait_update(0.55)
    after_send = capture_client(hwnd)[0]
    check(pixel_diff_count(streaming, after_send,
                           rect(317, 80, 1076, 596)) > 10 and
          pixel_diff_count(before_send, after_send,
                           rect(317, 80, 1076, 596)) > 80,
          "Codex 回复完成后聊天区显示最终完整消息")
    click_design(hwnd, 640, 540)
    key_combo(hwnd, VK_CONTROL, VK_A)
    key_combo(hwnd, VK_CONTROL, VK_C)
    finished = read_clipboard()
    check("用时 1 分 5 秒" in finished and "FAKE_CODEX_REPLY_OK" in finished and
          "STREAM_PROGRESS" not in finished and "STREAM_SUMMARY" not in finished,
          "实时回合在历史尚未写入时保留耗时，进度与思考摘要默认收起")

    click_design(hwnd, 290, 56)
    wait_update(0.2)
    click_design(hwnd, 500, 620)
    type_text(hwnd, "FAKE_NEW_PROMPT")
    click_design(hwnd, 1032, 725)
    new_entry = wait_fake(fixture, "FAKE_NEW_PROMPT", timeout=12.0)
    args = new_entry.get("args", [])
    overrides = new_entry.get("overrides", {})
    thread_params = new_entry.get("thread_params", {})
    check(new_entry.get("thread_method") == "thread/start" and
          "threadId" not in thread_params and
          "ephemeral" not in thread_params and
          args[-2:] == ["app-server", "--stdio"] and
          overrides.get("model_provider") == '"fake"' and
          overrides.get("model") == '"fake-model"',
          "新会话通过 app-server thread/start 新建对话（无 resume）")
    check(os.path.normcase(str(thread_params.get("cwd", ""))) ==
          os.path.normcase(fixture["beta"]),
          "新会话工作目录为当前项目根目录")
    wait_runs_clean(fixture)
    wait_update(0.45)

    click_design(hwnd, 500, 620)
    type_text(hwnd, "FAKE_SLOW_STOP_NOW")
    click_design(hwnd, 1032, 725)
    slow_entry = wait_fake(fixture, "FAKE_SLOW_STOP_NOW", timeout=12.0)
    check(slow_entry.get("mode") == "slow",
          "慢速 fake Codex 已进入运行中状态")
    check(slow_entry.get("pid") == new_entry.get("pid"),
          "连续聊天复用同一个常驻 Codex 进程（PID 不变）")
    wait_update(0.35)
    running = capture_client(hwnd)[0]
    check(color_near(running, sp(1012, 726), (217, 83, 79), 18),
          "Codex 运行中发送按钮切换为红色停止按钮")
    click_design(hwnd, 1032, 725)
    wait_runs_clean(fixture)
    wait_update(0.35)
    check(process_alive(slow_entry.get("pid", -1)),
          "停止当前回合后常驻 Codex 进程仍保持连接")
    stopped = capture_client(hwnd)[0]
    check(color_near(stopped, sp(1012, 726), (237, 237, 237), 12),
          "停止后按钮恢复禁用灰，运行状态复位")

    rollouts = []
    for base, _dirs, files in os.walk(os.path.join(fixture["codex_home"], "sessions")):
        for name in files:
            if name.startswith("rollout-") and name.endswith(".jsonl"):
                rollouts.append(name)
    check(len(rollouts) == 3, "fake 运行不会污染会话列表，仍只保留 2 个项目的 3 个会话")
    check(runs_are_clean(fixture),
          "运行结束/停止后临时 runs 目录已清理")


# === FILE & EDITOR CHECKS ===

def check_files_and_editor(hwnd, fixture):
    focus_window(hwnd)
    click_design(hwnd, 30, 64)
    wait_update(0.25)
    initial, _width, _height = capture_client(hwnd)
    blue = lambda r, g, b: b > 180 and b > r + 90 and b > g + 45
    neutral = lambda r, g, b: (abs(r - g) <= 10 and abs(g - b) <= 10 and
                               max(r, g, b) <= 105 and min(r, g, b) >= 25)
    dark = lambda r, g, b: max(r, g, b) <= 120

    check(count_predicate(initial, rect(10, 43, 50, 88), blue) >= 80,
          "文件导航选中时蓝色实心填充")
    check(count_predicate(initial, rect(10, 99, 50, 144), neutral) >= 20 and
          not neutral(*initial.getpixel(sp(30, 120))),
          "离开会话页后会话图标恢复空心中性灰")
    check(count_predicate(initial, rect(73, 38, 137, 53), dark) > 10 and
          count_predicate(initial, rect(73, 53, 137, 74), dark) > 10,
          "文件模式顶部显示当前项目标签和项目名")
    check(color_near(initial, sp(190, 55), (216, 217, 222), 12) and
          count_predicate(initial, rect(190, 42, 260, 70), dark) > 15 and
          count_predicate(initial, rect(280, 42, 305, 70), dark) > 10,
          "切换项目按钮及其右侧加号可见")
    check(not color_near(initial, sp(65, 108), PRIMARY, 12),
          "文件模式不显示聊天列表选中底色")
    check(count_predicate(initial, rect(60, 80, 316, 190), dark) > 100,
          "文件目录树已在左侧渲染")

    # 点击名称、取消选择和重复选择当前项目均不应重置目录。
    tree_box = rect(60, 80, 316, 240)
    click_design(hwnd, 95, 60)
    check(pixel_diff_count(initial, capture_client(hwnd)[0], tree_box) < 80,
          "点击当前项目名不切换目录")
    click_design(hwnd, 260, 55)
    menu = capture_client(hwnd)[0]
    check(color_near(menu, sp(80, 100), (219, 234, 254), 12) and
          color_near(menu, sp(80, 160), (255, 255, 255), 12) and
          count_predicate(menu, rect(415, 84, 462, 108), blue) > 10 and
          pixel_diff_count(initial, menu, rect(320, 36, 570, 73)) < 10,
          "菜单高亮并标记当前项目，打开时右侧标题保持不变")
    press_key(hwnd, 0x1B)
    wait_update()
    check(pixel_diff_count(initial, capture_client(hwnd)[0], tree_box) < 80,
          "Esc 关闭项目菜单，保留当前项目")
    click_design(hwnd, 260, 55)
    click_design(hwnd, 160, 156)
    wait_update(0.22)
    alpha_image = capture_client(hwnd)[0]
    check(pixel_diff_count(initial, alpha_image, tree_box) > 80 and
          pixel_diff_count(initial, alpha_image, rect(73, 53, 205, 74)) > 20,
          "选中 alpha 后更新项目名和根目录")
    click_design(hwnd, 30, 112)
    alpha_chat = capture_client(hwnd)[0]
    check(color_near(alpha_chat, sp(65, 108), PRIMARY, 8) and
          count_predicate(alpha_chat, rect(75, 140, 305, 188), dark) < 5,
          "切换项目后会话列表只显示 alpha 的一条记录")
    click_design(hwnd, 620, 200)
    key_combo(hwnd, VK_CONTROL, VK_A)
    key_combo(hwnd, VK_CONTROL, VK_C)
    transcript = read_clipboard() or ""
    check("ALPHA_HISTORY_OK" in transcript and "BETA_" not in transcript,
          "聊天正文同步打开 alpha 的会话历史")
    click_design(hwnd, 30, 64)
    click_design(hwnd, 260, 55)
    click_design(hwnd, 160, 104)
    wait_update(0.22)
    beta_again = capture_client(hwnd)[0]
    check(pixel_diff_count(initial, beta_again,
                           rect(60, 80, 316, 240)) < 80,
          "明确选择 beta 后切回原目录")

    # 展开 src，点击 main.py 打开 Python 预览。
    click_design(hwnd, 74, 145)
    wait_update(0.22)
    expanded = capture_client(hwnd)[0]
    check(pixel_diff_count(beta_again, expanded,
                           rect(60, 80, 316, 320)) > 80,
          "点击 src 折叠箭头展开子文件")
    click_design(hwnd, 130, 197)
    wait_update(0.25)
    main_image = capture_client(hwnd)[0]
    editor_box = rect(317, 80, 1076, 756)
    check(pixel_diff_count(expanded, main_image, editor_box) > 300,
          "点击 main.py 在右侧打开代码编辑器")
    check(color_near(main_image, sp(317, 80), (255, 255, 255), 8) and
          color_near(main_image, sp(900, 500), (255, 255, 255), 8) and
          color_near(main_image, sp(1075, 500), (255, 255, 255), 8),
          "代码编辑器铺满右侧区域，无卡片边框和独立标题栏")

    selected_ys = [y for y in range(s(178), s(216))
                   if color_near(main_image, (s(65), y), TREE_SELECTED, 10)]
    check(s(26) - 2 <= len(selected_ys) <= s(26) + 2 and
          s(183) <= min(selected_ys) <= s(185) and
          s(208) <= max(selected_ys) <= s(210),
          "文件树行高 26px、间距为零，点击文件后整行选中填充")

    blue_kw = count_predicate(
        main_image, rect(330, 80, 1076, 300),
        lambda r, g, b: b > 120 and b > r + 80 and b > g + 60)
    red_str = count_predicate(
        main_image, rect(330, 80, 1076, 300),
        lambda r, g, b: r > 100 and r > g + 40 and r > b + 40)
    green_comment = count_predicate(
        main_image, rect(330, 80, 1076, 300),
        lambda r, g, b: g > 60 and g > r + 20 and g > b + 20)
    check(blue_kw > 30 and red_str > 15 and green_comment > 20,
          "Python 预览显示 VS Code 风格关键字/字符串/注释高亮")

    for x, y in [(620, 310), (165, 105)]:
        click_design(hwnd, 260, 55)
        click_design(hwnd, x, y)
        kept = capture_client(hwnd)[0]
        check(pixel_diff_count(main_image, kept, rect(60, 80, 316, 300)) < 80 and
              pixel_diff_count(main_image, kept, rect(320, 80, 1058, 560)) < 80,
              "点击菜单外部或重选当前项目保留目录展开状态和文件预览")

    # 点击目录名选中并折叠/展开，不切换右侧编辑器内容。
    click_design(hwnd, 130, 145)
    wait_update(0.22)
    dir_collapsed = capture_client(hwnd)[0]
    check(color_near(dir_collapsed, sp(65, 145), TREE_SELECTED, 10),
          "点击目录行显示蓝色选中填充")
    check(pixel_diff_count(main_image, dir_collapsed, editor_box) == 0,
          "点击目录不触发右侧代码编辑器内容切换")
    check(pixel_diff_count(main_image, dir_collapsed,
                           rect(60, 80, 316, 320)) > 80,
          "点击目录行即可折叠 src 子文件")
    click_design(hwnd, 130, 145)
    wait_update(0.22)
    reopened = capture_client(hwnd)[0]
    check(pixel_diff_count(main_image, reopened, editor_box) == 0,
          "再次点击目录展开后右侧仍保持 main.py 内容")
    check(pixel_diff_count(dir_collapsed, reopened,
                           rect(60, 80, 316, 320)) > 80,
          "再次点击目录行恢复 src 子文件")

    # 可视行虚拟化滚动（先测滚动，避免 Ctrl+A 将光标移到底部）。
    click_design(hwnd, 650, 300)
    wait_update(0.2)
    before_scroll = capture_client(hwnd)[0]
    send_wheel(hwnd, 650, 300, -1200)
    scrolled = capture_client(hwnd)[0]
    check(pixel_diff_count(before_scroll, scrolled, editor_box) > 300,
          "1200+ 行文件支持滚轮滚动，虚拟化行按视口重新渲染")
    send_wheel(hwnd, 650, 300, 1200)
    back_to_top = capture_client(hwnd)[0]
    check(pixel_diff_count(before_scroll, back_to_top, editor_box) < 300,
          "大文件滚回顶部后内容恢复正常")

    # 编辑器全选/复制与选区贴合。
    click_design(hwnd, 600, 300)
    wait_update(0.16)
    key_combo(hwnd, VK_CONTROL, VK_A)
    selected_image = capture_client(hwnd)[0]
    selection_color = (173, 214, 255)
    gaps = [y for y in range(s(82), s(300))
            if not color_near(selected_image, (s(1000), y), selection_color, 10)]
    check(not gaps,
          "代码选区逐行贴合、行与行之间没有间隙")
    key_combo(hwnd, VK_CONTROL, VK_C)
    copied_python = read_clipboard()
    check(copied_python is not None and
          "PYTHON_COPY_MARKER" in copied_python and
          "hello-python-string" in copied_python and
          "# filler line 1199" in copied_python,
          "编辑器支持 Ctrl+A / Ctrl+C 复制大文件完整正文")

    # 拉伸窗口后编辑器必须随窗口重新布局并重新渲染，不能变白/空白。
    initial_wr = window_rect(hwnd)
    _bbox, client_w, client_h = client_geometry(hwnd)
    grow_w = s(140)
    grow_h = s(60)
    user32.SetWindowPos(
        hwnd, 0, initial_wr[0], initial_wr[1],
        initial_wr[2] - initial_wr[0] + grow_w,
        initial_wr[3] - initial_wr[1] + grow_h,
        SWP_NOZORDER | SWP_NOACTIVATE)
    wait_update(0.45)
    resized_image, resized_w, resized_h = capture_client(hwnd)
    check(resized_w == client_w + grow_w and resized_h == client_h + grow_h,
          "拉伸窗口后客户区宽高同步更新")
    resized_colored = count_predicate(
        resized_image, rect(317, 80, 1080 + 140 - 4, 760 + 60 - 4),
        lambda r, g, b: max(r, g, b) - min(r, g, b) > 30)
    check(resized_colored > 150,
          "窗口拉伸后代码编辑器自动重新渲染，不出现纯白/空白")
    user32.SetWindowPos(
        hwnd, 0, initial_wr[0], initial_wr[1],
        initial_wr[2] - initial_wr[0], initial_wr[3] - initial_wr[1],
        SWP_NOZORDER | SWP_NOACTIVATE)
    wait_update(0.4)
    _restored, restored_w, restored_h = capture_client(hwnd)
    check(restored_w == client_w and restored_h == client_h,
          "窗口尺寸恢复后布局重新对齐")

    # 多语言文件预览：Go / HTML / TypeScript 均按后缀高亮。
    previous = capture_client(hwnd)[0]
    language_cases = [
        ("app.go", 171, "Go"),
        ("sample.html", 223, "HTML"),
        ("util.ts", 249, "TypeScript"),
    ]
    for name, y, label in language_cases:
        click_design(hwnd, 130, y)
        wait_update(0.24)
        current = capture_client(hwnd)[0]
        check(pixel_diff_count(previous, current, editor_box) > 100,
              "点击 %s 切换右侧编辑器内容" % name)
        colored = count_predicate(
            current, rect(317, 80, 1076, 756),
            lambda r, g, b: max(r, g, b) - min(r, g, b) > 28)
        check(colored > 120, "%s 文件使用内置语法高亮" % label)
        previous = current

    # 单链目录 chain/one/two/three 自动压缩为单个节点，展开后可打开深层文件。
    click_design(hwnd, 74, 119)
    wait_update(0.24)
    chain_expanded = capture_client(hwnd)[0]
    check(pixel_diff_count(previous, chain_expanded,
                           rect(60, 80, 316, 360)) > 80,
          "单目录链 chain/one/two/three 压缩为单节点并可展开")
    check(pixel_diff_count(previous, chain_expanded, editor_box) == 0,
          "展开单链目录不切换右侧编辑器内容")
    click_design(hwnd, 130, 145)
    wait_update(0.24)
    deep_image = capture_client(hwnd)[0]
    check(pixel_diff_count(chain_expanded, deep_image, editor_box) > 50,
          "点击深层文件 deep.txt 后右侧切换预览")
    click_design(hwnd, 600, 300)
    wait_update(0.15)
    key_combo(hwnd, VK_CONTROL, VK_A)
    key_combo(hwnd, VK_CONTROL, VK_C)
    deep_text = read_clipboard()
    check(deep_text is not None and "DEEP_CHAIN_FILE_CONTENT" in deep_text,
          "深层文本文件支持选中并复制")

    # 不支持的二进制格式：先提示，再选择文本或十六进制打开。
    # 展开 chain 后 sample.bin 位于第 9 行，中心 y=301。
    click_design(hwnd, 130, 301)
    wait_update(0.25)
    prompt_image = capture_client(hwnd)[0]
    notice_yellow = count_color(
        prompt_image, rect(317, 80, 1076, 120), (255, 247, 232), 10)
    check(notice_yellow > 12000,
          "不支持格式显示黄色 notice 提示与打开方式按钮")
    check(color_near(prompt_image, sp(900, 400), (255, 255, 255), 8),
          "不支持格式未打开前显示提示页而不是空白编辑器")

    click_design(hwnd, 995, 100)
    wait_update(0.25)
    hex_image = capture_client(hwnd)[0]
    check(pixel_diff_count(prompt_image, hex_image, editor_box) > 100,
          "点击“以十六进制形式打开”后展示十六进制内容")
    check(count_color(hex_image, rect(926, 87, 1064, 113), PRIMARY, 16) > 150,
          "十六进制按钮进入主题蓝选中态")
    click_design(hwnd, 650, 300)
    wait_update(0.15)
    key_combo(hwnd, VK_CONTROL, VK_A)
    key_combo(hwnd, VK_CONTROL, VK_C)
    hex_text = read_clipboard()
    check(hex_text is not None and hex_text.startswith("00000000") and
          "5B 42 49 4E 41 52 59" in hex_text,
          "十六进制视图支持 Ctrl+A / Ctrl+C 复制并包含原始字节")

    click_design(hwnd, 859, 100)
    wait_update(0.25)
    text_image = capture_client(hwnd)[0]
    check(count_color(text_image, rect(800, 87, 918, 113), PRIMARY, 16) > 150,
          "点击“以文本形式打开”后文本按钮进入选中态")
    check(count_color(text_image, rect(317, 80, 1076, 120),
                      (255, 247, 232), 10) > 12000,
          "以文本形式打开后仍保留“不支持的格式”顶部说明")
    click_design(hwnd, 650, 300)
    wait_update(0.15)
    key_combo(hwnd, VK_CONTROL, VK_A)
    key_combo(hwnd, VK_CONTROL, VK_C)
    binary_text = read_clipboard()
    check(binary_text is not None and "BINARY" in binary_text,
          "不支持的格式以文本形式打开后可选中复制原始内容")


def drop_folders(hwnd, paths):
    # 向隔离的验收窗口投递资源管理器使用的宽字符 DROPFILES。
    data = struct.pack("<IiiII", 20, 0, 0, 0, 1) + ("\0".join(paths) + "\0\0").encode("utf-16-le")
    kernel32.GlobalAlloc.argtypes = [wintypes.UINT, ctypes.c_size_t]
    kernel32.GlobalAlloc.restype = ctypes.c_void_p
    kernel32.GlobalFree.argtypes = [ctypes.c_void_p]
    memory = kernel32.GlobalAlloc(0x42, len(data))
    dest = kernel32.GlobalLock(memory)
    if not dest:
        kernel32.GlobalFree(memory)
        fail("无法准备拖放数据")
    ctypes.memmove(dest, data, len(data))
    kernel32.GlobalUnlock(memory)
    if not user32.PostMessageW(hwnd, 0x0233, memory, 0):
        kernel32.GlobalFree(memory)
        fail("无法投递 WM_DROPFILES")


def prepare_file_views(folder):
    # 使用独立仓库，以便真实验证 HEAD、工作区、未改动文件和目录状态。
    os.makedirs(folder)
    readme = os.path.join(folder, "README.md")
    write_text(readme, "# Original\n\nBefore change\n")
    if not shutil.which("git"):
        return False
    root = os.path.dirname(folder)
    write_text(os.path.join(folder, "src", "demo.py"), "print(1)\n")
    write_text(os.path.join(folder, "CLEAN.md"), "# Unchanged\n")
    for args in (["init", "-q"], ["add", "."], ["commit", "-qm", "fixture"]):
        subprocess.run(["git", "-C", root, "-c", "user.name=Codev Test",
                        "-c", "user.email=test@example.invalid", "-c", "core.autocrlf=false",
                        "-c", "commit.gpgsign=false", "-c", "core.hooksPath=NUL", *args],
                       check=True, capture_output=True)
    write_text(readme, "# Current\n\nLatest **Markdown**\n")
    write_text(os.path.join(folder, "src", "demo.py"), "print(2)\n")
    return True


def check_file_views(hwnd):
    def selected(x):
        return count_color(capture_client(hwnd)[0], rect(x - 14, 42, x + 14, 70),
                           (220, 235, 255), 5) > 130

    def copy_pane(x):
        click_design(hwnd, x, 125)
        key_combo(hwnd, VK_CONTROL, VK_A)
        key_combo(hwnd, VK_CONTROL, VK_C)
        return read_clipboard() or ""

    modified = (180, 83, 9)
    wait_for(lambda: count_color(capture_client(hwnd)[0], rect(75, 80, 300, 100),
                                 modified, 12) > 6, "目录 Git 修改颜色")
    check(count_color(capture_client(hwnd)[0], rect(75, 132, 300, 158),
                      modified, 12) > 10, "浅色文件树中修改过的目录和文件均显示黄色")
    click_design(hwnd, 130, 119)
    wait_for(lambda: selected(977), "未修改的 Markdown 以源码打开")
    click_design(hwnd, 130, 145)
    wait_for(lambda: selected(977) and (
        count_color(capture_client(hwnd)[0], rect(320, 80, 1076, 300), (251, 233, 235), 8) > 100 or
        count_color(capture_client(hwnd)[0], rect(320, 80, 1076, 300), (230, 244, 234), 8) > 100),
        "修改后的 Markdown 默认打开差异视图")
    click_design(hwnd, 909, 56)
    check(selected(909) and "# Current" in copy_pane(450), "切换到最新单栏源码")
    click_design(hwnd, 943, 56)
    check(selected(943) and "# Original" in copy_pane(450), "切换到修改前 HEAD")
    click_design(hwnd, 1011, 56)
    preview = copy_pane(450)
    check(selected(1011) and "Current" in preview and "# Current" not in preview and
          "Latest Markdown" in preview, "Markdown 预览使用最新正文并解析标题与粗体")
    click_design(hwnd, 1045, 56)
    source, rendered = copy_pane(450), copy_pane(850)
    check(selected(1045) and "# Current" in source and "Current" in rendered and "# Current" not in rendered,
          "双栏左侧显示源码，右侧显示渲染结果")
    click_design(hwnd, 977, 56)
    diff = copy_pane(450)
    check(selected(977) and "Original" in diff and "Current" in diff,
          "重新切回统一差异视图保留两个版本")


def check_project_drop(hwnd, pid, fixture):
    folder = os.path.join(fixture["root"], "file-views", "新增项目 目录")
    with_git = prepare_file_views(folder)
    prefs = os.path.join(fixture["data_dir"], "projects.json")
    before = read_json(prefs)
    click_design(hwnd, 30, 112)
    click_design(hwnd, 150, 108)
    click_design(hwnd, 510, 620)
    type_text(hwnd, "draft-beta")
    # In chat, a dropped folder now belongs to the outgoing message.
    click_design(hwnd, 30, 64)
    drop_folders(hwnd, [folder])
    dialog = find_window(pid, timeout=3.0, exclude=hwnd)
    check(dialog and not user32.IsWindowEnabled(hwnd) and read_json(prefs) == before,
          "拖入文件夹先显示确认窗口，确认前不添加项目")
    press_key(dialog, 0x1B)
    wait_update()
    check(user32.IsWindowEnabled(hwnd) and read_json(prefs) == before,
          "取消拖放保持项目列表及当前目录不变")

    drop_folders(hwnd, [folder, folder, os.path.join(folder, "README.md")])
    dialog = find_window(pid, timeout=3.0, exclude=hwnd)
    check(dialog is not None, "重新拖入文件夹可以再次确认")
    _, _, height = client_geometry(dialog)
    click_design(dialog, 444, height / SCALE - 36)
    wait_update(0.35)
    saved = read_json(prefs)
    check(user32.IsWindowEnabled(hwnd) and saved["current"] == folder and saved["paths"] == [folder],
          "确认后进入新项目，路径去重且忽略一起拖入的普通文件")
    if with_git:
        check_file_views(hwnd)
    click_design(hwnd, 30, 112)
    empty = capture_client(hwnd)[0]
    check(color_near(empty, sp(65, 108), LIST_BG, 10) and
          color_near(empty, sp(1020, 716), (237, 237, 237), 10) and
          count_color(empty, rect(1016, 80, 1035, 596), USER_BG, 3) < 5,
          "新项目无会话时不显示其他项目的历史或草稿")
    click_design(hwnd, 30, 64)
    click_design(hwnd, 220, 56)
    click_design(hwnd, 150, 108)
    click_design(hwnd, 30, 112)
    restored = capture_client(hwnd)[0]
    check(read_json(prefs)["current"] == fixture["beta"] and
          read_json(prefs)["paths"] == [folder] and
          color_near(restored, sp(65, 108), PRIMARY, 10) and
          color_near(restored, sp(1020, 716), PRIMARY, 10),
          "切回原项目时会话和草稿恢复，已添加目录保留")


def parse_args():
    parser = argparse.ArgumentParser(description="Codev 真实 exe 验收")
    parser.add_argument("--no-build", action="store_true",
                        help="不重新运行 build_dist.py，直接验收已有 exe")
    parser.add_argument("--exe", default=DEFAULT_EXE,
                        help="待验收的 Codev.exe")
    parser.add_argument("--pcc", default=DEFAULT_PCC,
                        help="用于读取打包资源清单的 pcc.exe")
    return parser.parse_args()


def print_process_logs(out_path, err_path):
    for label, path in (("stdout", out_path), ("stderr", err_path)):
        try:
            with open(path, "r", encoding="utf-8", errors="replace") as handle:
                text = handle.read().strip()
        except Exception:
            text = ""
        if text != "":
            print("--- Codev %s ---" % label)
            print(text[-4000:])


def main():
    global SCALE
    args = parse_args()
    exe = os.path.abspath(args.exe)
    pcc = os.path.abspath(args.pcc)

    if not args.no_build:
        print("building Codev.exe ...")
        built = subprocess.run(
            [sys.executable, os.path.join(PROJECT, "build_dist.py")],
            cwd=PROJECT)
        if built.returncode != 0:
            fail("build_dist.py 打包失败")

    check(os.path.isfile(exe), "Codev.exe 存在")
    check(os.path.isfile(pcc), "pcc.exe 存在")
    check_assets_and_contract()
    check_resources(pcc, exe)

    fixture = None
    proc = None
    hwnd = None
    out_path = ""
    err_path = ""
    try:
        fixture = prepare_fixture()
        out_path = os.path.join(fixture["root"], "codev.stdout.log")
        err_path = os.path.join(fixture["root"], "codev.stderr.log")
        env = os.environ.copy()
        env["AIPY_UI_OFFSCREEN"] = "1"
        env["CODEV_CODEX_HOME"] = fixture["codex_home"]
        env["CODEV_TEMP_DIR"] = fixture["temp_dir"]
        env["CODEV_DATA_DIR"] = fixture["data_dir"]
        env["CODEV_OPENCODE_CONFIG"] = fixture["opencode"]
        env["FAKE_CODEX_LOG"] = fixture["fake_log"]
        env["PATH"] = fixture["fakebin"] + os.pathsep + env.get("PATH", "")
        with open(out_path, "wb") as out_handle, \
                open(err_path, "wb") as err_handle:
            proc = subprocess.Popen(
                [exe], cwd=PROJECT, env=env, stdout=out_handle,
                stderr=err_handle)

        hwnd = find_window(proc.pid, timeout=12.0)
        if not hwnd:
            fail("真实 exe 启动后未找到可见主窗口")
        dpi = int(user32.GetDpiForWindow(hwnd)) or 96
        SCALE = dpi / 96.0
        print("window: hwnd=%s dpi=%s scale=%.2f" % (hwnd, dpi, SCALE))

        check_startup_size(hwnd)
        check_window_features(hwnd)
        check_initial_chat(hwnd)
        check_chat_interactions(hwnd)
        check_model_page(hwnd, fixture)
        check_codex_chat(hwnd, fixture)
        check_files_and_editor(hwnd, fixture)
        check_project_drop(hwnd, proc.pid, fixture)

        user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
        wait_for(lambda: proc.poll() is not None,
                 "Codev 正常退出", timeout=10.0, interval=0.1)
        hwnd = None
        check(proc.returncode == 0, "窗口关闭后后台任务正常结束，进程退出码为 0")
        check(runs_are_clean(fixture),
              "退出后临时 runs 目录与 Codex profile 已全部清理")
        leftover = [entry.get("pid", -1) for entry in fake_entries(fixture)
                    if process_alive(entry.get("pid", -1))]
        check(not leftover,
              "验收结束后没有残留 fake Codex 子进程")
    except Exception:
        if fixture is not None:
            print_process_logs(out_path, err_path)
        raise
    finally:
        if proc is not None and proc.poll() is None:
            if hwnd:
                try:
                    user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
                    proc.wait(timeout=2.0)
                except Exception:
                    pass
            if proc.poll() is None:
                subprocess.run(
                    ["taskkill", "/PID", str(proc.pid), "/T", "/F"],
                    capture_output=True)
        if fixture is not None:
            try:
                remove_fixture(fixture["root"])
            except OSError as error:
                print("WARN: 未能完全清理临时夹具目录：" + str(error))

    print("PASS: Codev 真实 exe 全部验收通过")
    return 0


if __name__ == "__main__":
    sys.exit(main())
