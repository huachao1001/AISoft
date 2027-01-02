"""Contract for Codex turn/start and turn/steer attachment inputs."""

from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from src.agent import attachments
from src.agent.turn_inputs import TurnInputs


class AttachmentsTest(unittest.TestCase):
    def test_image_only(self):
        items = [{"kind":"image", "path":"C:/a.PNG"}, {"kind":"image", "path":"C:/b.jpg"}]
        label, parts = attachments.user_input("", items)
        self.assertEqual(label, "[Image #1] [Image #2]")
        self.assertEqual(parts, [{"type":"localImage", "path":item["path"]} for item in items])

    def test_utf8_mention_ranges_and_mixed_steer(self):
        text = "请比较 📄"
        items = [{"kind":"file", "name":"对照 表.md", "path":"C:/测试/对照 表.md"},
                 {"kind":"image", "name":"image.png", "path":"C:/image.png"},
                 {"kind":"folder", "name":"dir A", "path":"C:/dir A"}]
        body, parts = attachments.user_input(text, items)
        self.assertEqual(body, '请比较 📄\n@"C:/测试/对照 表.md"\n@"C:/dir A"')
        self.assertEqual(attachments.local_label(text,items,body), '请比较 📄\n@对照 表.md  @dir A')
        self.assertEqual([p["type"] for p in parts], ["text", "mention", "localImage", "mention"])
        self.assertEqual(len(parts[0]["text_elements"]), 2)
        for elem, part in zip(parts[0]["text_elements"], [parts[1], parts[3]]):
            region = elem["byteRange"]
            self.assertEqual(body.encode()[region["start"]:region["end"]].decode(), '@"' + part["path"] + '"')
            self.assertEqual(elem["placeholder"], "@" + part["name"])
        client = Mock()
        run = {"turn_params":{"approvalPolicy":"on-request", "approvalsReviewer":"user",
                              "permissions":":workspace"}, "thread_id":"thread", "turn_id":"turn"}
        self.assertTrue(TurnInputs(client).enqueue(run, body, "peer", parts, attachments.image_paths(items)))
        request = client._send_message.call_args.args[1]
        self.assertEqual(request["method"], "turn/steer")
        self.assertEqual(request["params"]["input"], parts)
        self.assertEqual(run["supplements"][0]["images"], ["C:/image.png"])

    def test_moved_files_and_folder_named_like_an_image(self):
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp) / "test.png"
            folder.mkdir()
            img = folder / "image.WEBP"
            img.touch()
            items = attachments.staged_items([str(folder), str(img)])
            self.assertEqual([item["kind"] for item in items], ["folder", "image"])
            self.assertTrue(attachments.valid_items(items))
            img.unlink()
            self.assertFalse(attachments.valid_items(items))
