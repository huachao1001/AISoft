"""Collaboration queue tests without a network connection or model."""

from pathlib import Path
import sys
import unittest
from unittest.mock import Mock


sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from src.agent.turn_inputs import TurnInputs


class TurnInputTests(unittest.TestCase):
    def setUp(self):
        self.client = Mock()
        self.client._send_message.return_value = True
        self.queue = TurnInputs(self.client)
        self.run = {"turn_params": {"approvalPolicy": "on-request", "permissions": ":workspace",
                                   "approvalsReviewer": "user"}}

    def activate(self):
        self.run.update(thread_id="thread", turn_id="turn")
        self.queue.pump(self.run)

    def test_fifo_before_thread_started(self):
        self.assertTrue(self.queue.enqueue(self.run, "first", "A"))
        self.assertTrue(self.queue.enqueue(self.run, "second", "B"))
        self.client._send_message.assert_not_called()
        self.activate()
        first, second = self.run["supplements"]
        self.assertEqual((first["state"], second["state"]), ("sending", "queued"))
        msg = self.client._send_message.call_args.args[1]
        self.assertEqual(msg["method"], "turn/steer")
        self.assertEqual(msg["params"], {"threadId": "thread", "expectedTurnId": "turn",
                                         "input": [{"type": "text", "text": "first"}]})
        self.queue.response(self.run, first["id"], {"error": {"code": -1}})
        self.assertEqual((first["state"], second["state"]), ("failed", "sending"))
        self.queue.response(self.run, first["id"], {"result": {"turnId": "turn"}})
        self.queue.response(self.run, second["id"], {"result": {"turnId": "turn"}})
        self.assertEqual((first["state"], second["state"]), ("failed", "accepted"))
        self.assertEqual(self.client._send_message.call_count, 2)

    def test_closed_turn_never_replays(self):
        self.activate()
        self.queue.enqueue(self.run, "one", "A")
        self.queue.enqueue(self.run, "two", "B")
        self.run["cancelled"] = True
        self.queue.pump(self.run)
        first, second = self.run["supplements"]
        self.queue.response(self.run, first["id"], {"result": {"turnId": "turn"}})
        self.assertEqual((first["state"], second["state"]), ("unknown", "cancelled"))
        self.assertFalse(self.queue.enqueue(self.run, "three", "A"))
        self.client._send_message.assert_called_once()

    def test_reject_wrong_turn_and_unsafe_modes(self):
        self.activate()
        self.queue.enqueue(self.run, "one", "A")
        first = self.run["supplements"][0]
        self.queue.response(self.run, first["id"], {"result": {"turnId": "other"}})
        self.assertEqual(first["state"], "failed")
        for key, value in [("permissions", ":danger-full-access"), ("approvalPolicy", "never"),
                           ("approvalsReviewer", "auto_review")]:
            params = dict(self.run["turn_params"], **{key: value})
            self.assertFalse(self.queue.enqueue({"turn_params": params}, "forbidden", "B"))
        self.client._send_message.assert_called_once()

    def test_queue_limits(self):
        for value in (None, [], "  ", "x" * 32001):
            self.assertFalse(self.queue.enqueue(self.run, value, "A"))
        for _ in range(64):
            self.assertTrue(self.queue.enqueue(self.run, "ok", "A"))
        self.assertFalse(self.queue.enqueue(self.run, "no", "A"))
        other = {"turn_params": self.run["turn_params"]}
        for _ in range(4):
            self.assertTrue(self.queue.enqueue(other, "x" * 32000, "B"))
        self.assertFalse(self.queue.enqueue(other, "no", "B"))
