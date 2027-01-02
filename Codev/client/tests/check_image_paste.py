"""Paste actual Windows bitmaps in an isolated window station. Requires pywin32."""

import ctypes as ct
from ctypes import wintypes as wt
import io
import os
from pathlib import Path
import sys
import time


def isolated_desktop():
    # Never empty or modify the user's desktop clipboard, even if setup fails.
    user = ct.WinDLL("user32", use_last_error=True)

    def call(name, result, types, *args):
        fn = getattr(user, name)
        fn.argtypes, fn.restype = types, result
        value = fn(*args)
        if not value:
            raise ct.WinError(ct.get_last_error())
        return value

    station = "CodevPasteTest" + str(os.getpid())
    h = wt.HANDLE
    handle = call("CreateWindowStationW", h, [wt.LPCWSTR, wt.DWORD, wt.DWORD, h],
                  station, 0, 0xF037F, None)
    call("SetProcessWindowStation", wt.BOOL, [h], handle)
    desktop = call("CreateDesktopW", h, [wt.LPCWSTR, h, h, wt.DWORD, wt.DWORD, h],
                   "Test", None, None, 0, 0xF01FF, None)
    call("SetThreadDesktop", wt.BOOL, [h], desktop)
    if user.CountClipboardFormats():
        raise RuntimeError("Expected an empty test station")
    return station + "\\Test", desktop


def main(exe):
    station, desktop = isolated_desktop()
    import win32clipboard as clip
    import win32con
    import win32event
    import win32process as wp
    from PIL import Image
    import check_agentclient as ui

    fixture = ui.prepare_fixture()
    proc = None
    try:
        env = dict(os.environ, AIPY_UI_OFFSCREEN="1", USERPROFILE=fixture["root"],
                   CODEV_DATA_DIR=fixture["data_dir"], CODEV_TEMP_DIR=fixture["temp_dir"],
                   CODEV_CODEX_HOME=fixture["codex_home"], CODEV_OPENCODE_CONFIG=fixture["opencode"],
                   FAKE_CODEX_LOG=fixture["fake_log"], PATH=fixture["fakebin"] + os.pathsep + os.environ["PATH"])
        info = wp.STARTUPINFO()
        info.lpDesktop = station
        proc, _, pid, _ = wp.CreateProcess(str(exe), None, None, None, False,
                                          win32con.CREATE_UNICODE_ENVIRONMENT, env, fixture["root"], info)
        found = []

        @ct.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
        def visit(hwnd, unused):
            task = wt.DWORD()
            ui.user32.GetWindowThreadProcessId(hwnd, ct.byref(task))
            title = ct.create_unicode_buffer(64)
            ui.user32.GetWindowTextW(hwnd, title, 64)
            if task.value == pid and title.value == "Codev":
                found.append(hwnd)
            return True

        def window():
            ui.user32.EnumDesktopWindows(ct.c_void_p(desktop), visit, 0)
            return found[0] if found else None

        hwnd = ui.wait_for(window, "private desktop window")
        ui.SCALE = (ui.user32.GetDpiForWindow(hwnd) or 96) / 96
        time.sleep(.7)
        ui.click_design(hwnd, 30, 120)
        ui.click_design(hwnd, 290, 56)
        ui.click_design(hwnd, 560, 760)
        for fmt, color in [("BMP", (20,136,240)), ("PNG", (244,161,31))]:
            data = io.BytesIO()
            Image.new("RGB", (156, 94), color).save(data, format=fmt)
            clip.OpenClipboard()
            try:
                clip.EmptyClipboard()
                if fmt == "BMP":
                    clip.SetClipboardData(win32con.CF_DIB, data.getvalue()[14:])
                else:
                    clip.SetClipboardData(clip.RegisterClipboardFormat("PNG"), data.getvalue())
                    clip.SetClipboardText("do not paste the URL")
            finally:
                clip.CloseClipboard()
            ui.key_combo(hwnd, 17, 86)

        def pasted():
            return list(Path(fixture["temp_dir"]).rglob("paste-*.png"))

        ui.wait_for(lambda: len(pasted()) == 2, "two pasted previews")
        ui.click_design(hwnd, 601, 655)  # × on the first thumbnail
        ui.wait_for(lambda: len(pasted()) == 1, "thumbnail removal")
        ui.click_design(hwnd, 1150, 855)
        parts = ui.wait_for(lambda: next((row["turn_params"]["input"] for row in ui.fake_entries(fixture)
                                         if "turn_params" in row), None), "image-only turn")
        assert parts == [{"type":"localImage", "path":str(pasted()[0])}]
        with Image.open(parts[0]["path"]) as im:
            assert im.format == "PNG" and im.convert("RGB").getpixel((0,0)) == (244,161,31)
        print("PASS isolated DIB and PNG paste, preview removal and image-only Codex input")
    finally:
        if proc is not None:
            if wp.GetExitCodeProcess(proc) == 259:
                wp.TerminateProcess(proc, 0)
            win32event.WaitForSingleObject(proc, 5000)
        time.sleep(.4)
        ui.remove_fixture(fixture["root"])


if __name__ == "__main__":
    default = Path(__file__).resolve().parents[2] / "dist/remote/Codev.exe"
    main(Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else default)
