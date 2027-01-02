"""Run two isolated, offscreen desktop instances. Uses no production account or model."""

import json
import os
from pathlib import Path
import secrets
import socket
import subprocess
import tempfile
import time

import check_agentclient as ui
from PIL import Image


ROOT = Path(__file__).resolve().parents[2]
CLIENT = ROOT / "dist/remote"
GATEWAY = CLIENT / "codev-gateway.exe"
SERVER = ROOT / "server/dist/codev-server.exe"


def configure(command, *args, stdin=""):
    return subprocess.run([GATEWAY, command, *args], check=True, capture_output=True,
                          input=stdin + "\n", text=True, encoding="utf-8").stdout


def check_chrome(hwnd):
    # Direct WM_LBUTTONDOWN bypasses the system hit test. Windows must classify
    # a real click as client input, otherwise it starts dragging the window.
    _, w, h = ui.client_geometry(hwnd)
    points = [(ui.s(30), ui.s(y)) for y in (64, 120, 176, 232)]
    points += [(ui.s(30), h - ui.s(32)), (w - ui.s(112), ui.s(16)),
               (w - ui.s(23), ui.s(16))]
    for x, y in points:
        hit = ui.send_hit_test_client(hwnd, x, y)
        assert hit == ui.HTCLIENT, (x, y, hit)
    assert ui.send_hit_test_client(hwnd, w - ui.s(68), ui.s(16)) == ui.HTMAXBUTTON
    assert ui.send_hit_test_client(hwnd, *ui.sp(440, 16)) == ui.HTCAPTION
    assert ui.send_hit_test_client(hwnd, *ui.sp(30, 310)) == ui.HTCAPTION


def close_button(hwnd):
    check_chrome(hwnd)
    _, w, _ = ui.client_geometry(hwnd)
    ui.click_design(hwnd, w - ui.s(23), ui.s(16), scale=False)
    ui.wait_for(lambda: not ui.user32.IsWindowVisible(hwnd), "close button", timeout=4)


def attach_samples(hwnd, home):
    pic, doc, folder = home / "image.png", home / "中文 示例.txt", home / "comp"
    color = (215, 60, 110)
    Image.new("RGB", (320, 200), color).save(pic)
    doc.write_text("document", encoding="utf8")
    folder.mkdir()
    (folder / "included.md").write_text("folder content", encoding="utf8")
    (folder / ".private").write_text("omit", encoding="utf8")
    ui.drop_folders(hwnd, list(map(str, [pic, doc, folder, pic])))

    def visible():
        frame, _, _ = ui.capture_client(hwnd)
        return ui.count_color(frame, ui.rect(478, 640, 615, 724), color, 6) > 3000

    ui.wait_for(visible, "large thumbnail in the composer", timeout=4)
    ui.click_design(hwnd, 540, 683)
    ui.wait_for(lambda: ui.color_near(ui.capture_client(hwnd)[0], ui.sp(680, 490), color, 6),
                "enlarged image", timeout=4)
    ui.press_key(hwnd, 27)
    ui.wait_for(visible, "return to composer from preview", timeout=4)
    return pic, doc, folder


def exercise(fixture, home, children):
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    origin = "http://127.0.0.1:" + str(port)
    db = home / "hub.db"
    password = secrets.token_hex()
    subprocess.run([SERVER, "add", db, "owner"], input=password + "\n",
                   text=True, check=True, capture_output=True)
    env = dict(os.environ)
    model_test = bool(env.get("CODEV_TEST_CODEX_EXE"))
    if model_test:
        import check_model_sharing
        with socket.socket() as tunnel:
            tunnel.bind(("127.0.0.1", 0))
            env.update(CODEV_FRP_PORT=str(tunnel.getsockname()[1]), CODEV_FRP_BIND="127.0.0.1")
    children.append(subprocess.Popen([SERVER, "serve", db, str(port), origin], env=env))
    time.sleep(0.6)
    a = home / "remote.json"
    b = Path(fixture["data_dir"]) / "remote.json"
    configure("login", a, origin, "owner", "Desktop A", stdin=password)
    configure("login", b, origin, "owner", "Desktop B", stdin=password)
    aid = json.loads(a.read_text("utf-8"))["id"]
    configure("project", b, "alpha", fixture["alpha"])
    configure("grant", b, aid, "read,run,files,git", "alpha")
    cfg = json.loads(b.read_text("utf-8"))
    configure("accept", a, cfg["id"], stdin=cfg["peers"][aid]["key"])
    if model_test:
        api = check_model_sharing.prepare(a, b, fixture)

    def launch(data, codex, temp, log):
        env = dict(os.environ, USERPROFILE=str(home), CODEV_DATA_DIR=str(data),
                   CODEV_CODEX_HOME=str(codex), CODEV_TEMP_DIR=str(temp),
                   CODEV_OPENCODE_CONFIG=fixture["opencode"], FAKE_CODEX_LOG=str(log),
                   PATH=fixture["fakebin"] + os.pathsep + os.environ["PATH"],
                   AIPY_UI_OFFSCREEN="1")
        proc = subprocess.Popen([CLIENT / "Codev.exe"], env=env, cwd=home)
        children.append(proc)
        return ui.find_window(proc.pid)

    host = launch(b.parent, fixture["codex_home"], fixture["temp_dir"], fixture["fake_log"])
    window = launch(home, home / "codex", home / "temp", home / "other.log")
    assert host and window
    ui.SCALE = (ui.user32.GetDpiForWindow(window) or 96) / 96
    time.sleep(1)
    if model_test:
        return check_model_sharing.exercise(window, host, a, b, api, fixture, home)
    ui.click_design(window, 30, 232)
    time.sleep(0.6)
    check_chrome(window)

    def device_header():
        frame, _, _ = ui.capture_client(window)
        return frame.crop((*ui.sp(340, 46), *ui.sp(800, 72))).tobytes()

    ui.click_design(window, 150, 110)  # This computer
    device_header()  # Flush the previous offscreen paint.
    local_header = device_header()
    ui.click_design(window, 150, 168)  # Paired device
    ui.wait_for(lambda: device_header() != local_header, "device details follow selection", timeout=3)
    ui.click_design(window, 150, 110)
    ui.wait_for(lambda: device_header() == local_header, "local device title restored", timeout=3)
    ui.click_design(window, 150, 168)
    ui.click_design(window, 375, 190)  # First shared project
    time.sleep(0.6)
    check_chrome(window)
    for y in (64, 176, 120):
        ui.click_design(window, 30, y)
        check_chrome(window)
    ui.click_design(window, 135, 130)

    def send(target, text):
        ui.click_design(target, 560, 766)
        ui.type_text(target, text)
        ui.click_design(target, 1150, 855)
        return ui.wait_fake(fixture, text, timeout=6)

    samples = attach_samples(window, home)
    entry = send(window, "FAKE_SLOW_STOP_NATIVE_REMOTE_RESUME")
    inputs = entry["turn_params"]["input"]
    assert [part["type"] for part in inputs] == ["text", "localImage", "mention", "mention"]
    pic, doc, folder = [Path(part["path"]) for part in inputs[1:]]
    assert pic != samples[0] and pic.read_bytes() == samples[0].read_bytes()
    assert doc.name == samples[1].name and doc.read_bytes() == samples[1].read_bytes()
    assert (folder / "included.md").read_text("utf8") == "folder content"
    assert not (folder / ".private").exists()
    print("PASS image preview and encrypted image, file and folder transfer")
    assert entry["thread_method"] == "thread/resume", entry["thread_method"]
    assert os.path.samefile(entry["cwd"], fixture["alpha"])
    assert entry["turn_params"]["permissions"] == ":workspace"
    print("PASS main workspace A -> B, resume authorized thread, restricted workspace")
    time.sleep(0.3)
    remote = send(window, "NATIVE_REMOTE_STEER")
    ui.click_design(host, 30, 232)
    time.sleep(0.4)
    ui.click_design(host, 399, 229)
    time.sleep(0.3)

    def chat_body(target):
        frame, w, h = ui.capture_client(target)
        return frame.crop((w // 4, h // 10, 9 * w // 10, 7 * h // 10)).tobytes()

    # PrintWindow may first return the previous paint of an offscreen frame.
    chat_body(window)
    before = chat_body(window)
    local = send(host, "NATIVE_HOST_STEER")
    assert local["event"] == remote["event"] == "steer"
    assert local["turn_id"] == remote["turn_id"]

    def in_sync():
        body = chat_body(window)
        return body != before and body.count(b"\xff") < len(body) and body == chat_body(host)

    ui.wait_for(in_sync, "both desktops show the same live messages", timeout=5)
    print("PASS both desktop clients steer the same turn and render matching output")
    ui.click_design(window, 1080, 855)
    time.sleep(0.6)
    ui.wait_for(lambda: not pic.parent.parent.exists(), "release attachment copies", timeout=4)
    assert all(path.exists() for path in samples)
    entry = send(host, "NATIVE_HOST_NEXT_TURN")
    assert entry["thread_method"] == "thread/resume"
    assert entry["turn_params"]["threadId"] == entry["thread_params"]["threadId"]
    time.sleep(0.4)
    print("PASS host continues the same session after a remote stop")
    close_button(host)
    assert children[1].poll() is None
    ui.click_design(window, 281, 58)
    entry = send(window, "NATIVE_REMOTE_NEW")
    assert entry["thread_method"] == "thread/start"
    print("PASS host tray and new remote chat")
    time.sleep(0.4)
    ui.click_design(window, 164, 890)

    # A fresh client has no pairing keys. Its account login alone should
    # populate the device page, with live updates and no second login.
    fresh = home / "fresh"
    fresh.mkdir()
    third = launch(fresh, fresh / "codex", fresh / "temp", fresh / "other.log")
    assert third
    time.sleep(0.6)
    for y in (64, 120, 176, 888):
        ui.click_design(third, 30, 232)
        check_chrome(third)
        ui.click_design(third, 30, y)
        check_chrome(third)
    ui.click_design(third, 30, 232)
    close_button(third)
    assert children[-1].wait(timeout=5) == 0
    print("PASS native navigation and title buttons, close without sharing")
    third = launch(fresh, fresh / "codex", fresh / "temp", fresh / "other.log")
    assert third
    time.sleep(0.6)
    ui.click_design(third, 30, 232)
    ui.click_design(third, 140, 890)
    dialog = ui.find_window(children[-1].pid, exclude=third, timeout=4)
    assert dialog, "Server login missing"
    for y, value in [(110, origin), (157, "owner"), (252, password)]:
        ui.click_design(dialog, 102, y)
        ui.type_text(dialog, value)
    ui.click_design(dialog, 420, 348)

    def online_row(index):
        frame, _, _ = ui.capture_client(third)
        y = 82 + 58 * index
        dot = frame.crop((*ui.sp(114, y + 30), *ui.sp(130, y + 49)))
        return any(g > r + 50 and g > b + 15 for r, g, b in dot.getdata())

    ui.wait_for(lambda: online_row(2), "server login automatically lists all three devices", timeout=6)
    assert not json.loads((fresh / "remote.json").read_text("utf-8"))["peers"]
    children[2].terminate()
    children[2].wait(timeout=5)
    ui.wait_for(lambda: online_row(1) and not online_row(2), "offline device removed automatically", timeout=8)
    print("PASS one server login, unpaired device discovery and live presence updates")


if __name__ == "__main__":
    fixture = ui.prepare_fixture()
    children = []
    try:
        with tempfile.TemporaryDirectory(prefix="codev-desktop-") as home:
            try:
                exercise(fixture, Path(home), children)
            finally:
                for child in reversed(children):
                    child.terminate()
                    child.wait(timeout=5)
                time.sleep(0.5)
    finally:
        ui.remove_fixture(fixture["root"])
