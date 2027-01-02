"""把同时到达的补充指令按执行端接收顺序送入同一 Codex 回合。"""


INPUT_LABELS = {"queued": "排队中", "sending": "发送中",
                "failed": "发送失败", "cancelled": "未发送", "unknown": "结果未知"}


def input_text(item):
    status = INPUT_LABELS.get(item["state"], "")
    if status:
        return item["text"] + "  ·  " + status
    return item["text"]


def can_share_turn(run):
    if run is None or run.get("finished") or run.get("cancelled") or run.get("turn_done"):
        return False
    # Never inject a remote command into an unrestricted local CLI run.
    params = run.get("turn_params", {})
    return (params.get("permissions") == ":workspace" and
            params.get("approvalPolicy") == "on-request" and
            params.get("approvalsReviewer") == "user")


class TurnInputs:
    def __init__(self, client):
        self.client = client
        self.serial = 0

    def enqueue(self, run, text, sender, parts=None, images=None):
        if not can_share_turn(run) or not isinstance(text, str) or not text.strip():
            return False
        if "supplements" not in run:
            run["supplements"] = []
            run["input_size"] = 0
        if (len(text) > 32000 or len(run["supplements"]) >= 64 or
                run["input_size"] + len(text) > 128000):
            return False
        self.serial = self.serial + 1
        run["input_size"] = run["input_size"] + len(text)
        entry = {"id": "input-" + str(self.serial), "sender": sender,
                 "text": text, "state": "queued"}
        if parts:
            entry["input"] = parts
            entry["images"] = images or []
        run["supplements"].append(entry)
        self.pump(run)
        return True

    def pump(self, run):
        if not run.get("supplements"):
            return
        closed = not can_share_turn(run)
        for entry in run["supplements"]:
            if closed:
                if entry["state"] == "queued":
                    entry["state"] = "cancelled"
                elif entry["state"] == "sending":
                    entry["state"] = "unknown"
            elif entry["state"] == "sending":
                return
            elif entry["state"] == "queued":
                if not run.get("thread_id") or not run.get("turn_id"):
                    return
                params = {"threadId": run["thread_id"], "expectedTurnId": run["turn_id"],
                          "input": entry.get("input") or [{"type": "text", "text": entry["text"]}]}
                sent = self.client._send_message(run, {"jsonrpc": "2.0", "id": entry["id"],
                                                       "method": "turn/steer", "params": params})
                if sent:
                    entry["state"] = "sending"
                    return
                entry["state"] = "failed"

    def response(self, run, rid, obj):
        for entry in run.get("supplements", []):
            if entry["id"] == rid and entry["state"] == "sending":
                result = obj.get("result") or {}
                ok = isinstance(result, dict) and not obj.get("error") and result.get("turnId") == run["turn_id"]
                entry["state"] = "accepted" if ok else "failed"
                self.pump(run)
                return
