"""Exercise both desktop model pickers with isolated accounts and an SSE fixture."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import threading
import time
from PIL import Image

import check_agentclient as ui


class ModelService(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        data = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        label = self.path.split("/")[1]
        if (self.path != "/" + label + "/v1/responses" or label not in ("A", "B")
                or self.headers.get("Authorization") != "Bearer fixture-key-" + label
                or data["model"] != "fixture-" + label):
            self.send_error(403)
            return
        parts = [part for message in data["input"] if message.get("role") == "user"
                 for part in message.get("content", []) if isinstance(part, dict)]
        self.server.received.append((label, parts))
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.end_headers()
        text = "Codev-local-test-" + label
        message = {"id": "msg_fixture", "type": "message", "role": "assistant",
                   "content": [{"type": "output_text", "text": text, "annotations": []}]}
        frames = [
            {"type": "response.created", "response": {"id": "resp_fixture"}},
            {"type": "response.output_item.added", "item": dict(message, content=[])},
            {"type": "response.output_text.delta", "item_id": message["id"], "delta": text},
            {"type": "response.output_item.done", "item": message},
            {"type": "response.completed", "response": {"id": "resp_fixture", "status": "completed",
             "output": [message], "usage": {"input_tokens": 10, "output_tokens": 5, "total_tokens": 15}}},
        ]
        for frame in frames:
            self.wfile.write(("event: " + frame["type"] + "\ndata: " + json.dumps(frame) + "\n\n").encode())
            self.wfile.flush()
            time.sleep(.04)


def prepare(a, b, fixture):
    api = ThreadingHTTPServer(("127.0.0.1", 0), ModelService)
    api.received = []
    threading.Thread(target=api.serve_forever, daemon=True).start()
    for file, label in ((a, "A"), (b, "B")):
        data = json.loads(file.read_text("utf8"))
        data["relayOnly"] = True
        file.write_text(json.dumps(data), encoding="utf8")
        provider = {"id": "source", "name": "Studio " + label,
                    "base_url": "http://127.0.0.1:%s/%s/v1" % (api.server_port, label),
                    "api_key": "fixture-key-" + label, "models": [{"id": "fixture-" + label, "context": 64000}]}
        file.with_name("models.json").write_text(json.dumps({"providers": [provider]}), encoding="utf8")
    # Only launch the real CLI for the selected, isolated test model.
    cli = Path(os.environ["CODEV_TEST_CODEX_EXE"]).resolve(strict=True)
    cmd = Path(fixture["fakebin"]) / "codex.cmd"
    cmd.write_text('@echo off\r\nif defined CODEV_MODEL_TOKEN (\r\n  "' + str(cli) +
                   '" %*\r\n  exit /b\r\n)\r\n' + cmd.read_text("utf8"), encoding="utf8")
    return api


def exercise(window, host, a, b, api, fixture, home):
    doc = home / '测试 文档.md'
    doc.write_text("known file", encoding="utf8")
    folder = home / '文件夹 with spaces'
    folder.mkdir()
    img = home / "square.png"
    Image.new("RGB", (75, 60), (255, 118, 103)).save(img)

    def select_device(hwnd):
        ui.click_design(hwnd, 30, 232)
        time.sleep(.6)
        ui.click_design(hwnd, 150, 168)
        time.sleep(.4)

    def save(hwnd, y, path, field):
        ui.click_design(hwnd, 1274, y)

        def saved():
            peer = next(iter(json.loads(path.read_text("utf8"))["peers"].values()))
            return bool(peer.get(field))
        ui.wait_for(saved, "save " + field, timeout=5)
        time.sleep(2.5)

    def ask(hwnd, peer):
        ui.click_design(hwnd, 30, 120)
        ui.click_design(hwnd, 290, 56)
        ui.click_design(hwnd, 522, 853)
        ui.click_design(hwnd, 536, 502)
        ui.click_design(hwnd, 732, 470)
        time.sleep(.6)
        ui.drop_folders(hwnd, [str(doc), str(folder), str(img)])
        time.sleep(.4)
        ui.click_design(hwnd, 560, 810)
        ui.type_text(hwnd, "CODEV_REMOTE_TEST_" + peer)
        ui.click_design(hwnd, 1150, 855)

    try:
        select_device(window)
        ui.click_design(window, 942, 369)
        save(window, 255, a, "modelSources")
        select_device(host)
        ui.click_design(host, 368, 448)
        ui.click_design(host, 942, 448)
        save(host, 332, b, "imports")
        select_device(window)
        ui.click_design(window, 368, 369)
        save(window, 255, a, "imports")
        assert json.loads(b.read_text("utf8"))["peers"][json.loads(a.read_text("utf8"))["id"]]["projects"] == ["alpha"]
        ask(window, "B")
        ask(host, "A")
        for label, codex_home in (("B", home / "codex"), ("A", Path(fixture["codex_home"]))):
            def multimodal_request():
                for source, parts in api.received:
                    if source != label:
                        continue
                    text = "\n".join(p.get("text", "") for p in parts)
                    if ("CODEV_REMOTE_TEST_" + label in text and doc.as_posix() in text
                            and folder.as_posix() in text
                            and any(p.get("type") == "input_image" and p["image_url"].startswith("data:image/")
                                    for p in parts)):
                        return True
                return False

            ui.wait_for(multimodal_request, "image and file references " + label, timeout=18)

            def has_reply():
                return any(("Codev-local-test-" + label) in file.read_text("utf8", errors="ignore")
                           for file in (codex_home / "sessions").rglob("rollout-*.jsonl"))
            ui.wait_for(has_reply, "Codex response " + label, timeout=15)
            config = folder / "config.toml"
            if config.exists():
                assert "codev_remote_" not in config.read_text("utf8")
        for file in (a, b):
            assert "codev_remote_" not in file.with_name("models.json").read_text("utf8")
            assert "fixture-key-" not in file.read_text("utf8")
        print("PASS bidirectional shared model selection, real Codex image + file + folder input and SSE")
    finally:
        api.shutdown()
        api.server_close()
