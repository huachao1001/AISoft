"""Build Codex UserInput arrays for both turn/start and turn/steer."""

import os.path


def is_image(path):
    return path.split(".")[-1].lower() in ["png", "jpg", "jpeg", "webp", "gif", "bmp"]


def staged_items(paths):
    items = []
    for path in paths:
        kind = "folder" if os.path.isdir(path) else ("image" if is_image(path) else "file")
        items.append({"path": path, "kind": kind, "name": os.path.basename(path)})
    return items


def summary(text, items):
    names = []
    for item in items:
        name = item["name"]
        if item["kind"] == "image" and name.startswith("paste-{") and name.endswith("}.png"):
            name = "粘贴的图片"
        names.append("[" + name + "]")
    if text.strip():
        names.append(text.strip())
    return " ".join(names)


def local_label(text, items, body):
    # Thumbnails already identify the images. Keep absolute path references in
    # the app-server input, and shorten only mentions added by this composer.
    names = []
    for item in items:
        if item["kind"] != "image":
            names.append("@" + item["name"])
    if not names:
        return body
    return (text.strip() + "\n" + "  ".join(names)).strip()


def image_paths(items):
    paths = []
    for item in items:
        if item["kind"] == "image":
            paths.append(item["path"].replace("\\", "/"))
    return paths


def user_input(text, items):
    # A path mention alone need not be rendered in Responses input. Include
    # an explicit text reference, with UTF-8 byte ranges for app-server clients.
    body = text.strip()
    spans = []
    extra = []
    labels = []
    for item in items:
        path = item["path"]
        if item["kind"] == "image":
            extra.append({"type": "localImage", "path": path})
            labels.append("[Image #" + str(len(labels) + 1) + "]")
            continue
        if body:
            body = body + "\n"
        token = '@"' + path.replace("\\", "/") + '"'
        start = len(body.encode("utf-8"))
        body = body + token
        name = os.path.basename(path) or path
        spans.append({"byteRange": {"start": start, "end": start + len(token.encode("utf-8"))},
                      "placeholder": "@" + name})
        extra.append({"type": "mention", "name": name, "path": path})
    parts = []
    if body:
        part = {"type": "text", "text": body}
        if spans:
            part["text_elements"] = spans
        parts.append(part)
    return [body or " ".join(labels), parts + extra]


def valid_items(items):
    for item in items:
        if item["kind"] == "folder":
            if not os.path.isdir(item["path"]):
                return False
        elif not os.path.isfile(item["path"]):
            return False
    return True
