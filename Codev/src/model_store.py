"""LLM Provider / Model 配置存储、opencode 导入与 Codex 配置同步。

配置保存在 ``~/.config/codev/models.json``。首次没有配置文件时，
会自动尝试导入本机 opencode 配置，方便直接用现有供应商测试 Codex CLI。
启动时若本机 ``~/.codex/config.toml`` 的模型选择发生变化，会同步一次到
Codev；之后在 Codev 内切换模型会持久化并同步写回 ``~/.codex/config.toml``，
不会被旧配置覆盖。API Key 写入本地配置文件和 Codex 配置文件，界面只显示
掩码，不写日志。
"""

import json
import os
import os.path

import fs


DEFAULT_CONTEXT = 200000
DEFAULT_OUTPUT = 32000

REASONING_LEVEL_ORDER = [
    "default", "none", "minimal", "low", "medium", "high", "xhigh", "max",
    "ultra", "persistent",
]
REASONING_LEVEL_INFO = {
    "default": ("默认", "使用模型默认推理强度"),
    "none": ("关闭", "不启用额外推理"),
    "minimal": ("极低", "最小推理，优先响应速度"),
    "low": ("低", "快速响应，适合简单任务"),
    "medium": ("中", "平衡速度与质量，适合日常任务"),
    "high": ("高", "深入思考，适合复杂任务"),
    "xhigh": ("极高", "更深推理，适合高难度任务"),
    "max": ("最高", "最大推理强度，耗时较长"),
    "ultra": ("极致", "极致推理强度，适合最难任务"),
    "persistent": ("持续", "持续深入推理"),
}


def normalize_reasoning_levels(raw):
    if not isinstance(raw, list):
        return []
    result = []
    seen = {}
    for item in raw:
        key = str(item).strip().lower()
        if key in REASONING_LEVEL_INFO and not seen.get(key, False):
            seen[key] = True
            result.append(key)
    return result


def reasoning_levels_for(model):
    levels = []
    if isinstance(model, dict):
        explicit = normalize_reasoning_levels(
            model.get("reasoning_levels", None))
        if len(explicit) > 0:
            levels = explicit
    if len(levels) == 0:
        model_id = ""
        model_name = ""
        if isinstance(model, dict):
            model_id = str(model.get("id", "") or "")
            model_name = str(model.get("name", "") or "")
        key = (model_id + " " + model_name).lower()
        if "deepseek-v4.1-flash" in key:
            levels = ["minimal", "low", "medium", "high", "xhigh"]
        elif "glm-5.3" in key or "glm-5.2" in key:
            levels = ["low", "medium", "high"]
        elif "qwen3.8" in key:
            levels = ["low", "high"]
        else:
            levels = ["low", "medium", "high"]
    result = []
    result.append("default")
    i = 0
    while i < len(levels):
        if levels[i] != "default":
            result.append(levels[i])
        i = i + 1
    return result


def reasoning_level_info(level):
    info = REASONING_LEVEL_INFO.get(str(level), None)
    if info is None:
        return (str(level), "")
    return info


def data_dir():
    override = os.getenv("CODEV_DATA_DIR", "")
    if override.strip() == "":
        override = os.getenv("AGENTCLIENT_DATA_DIR", "")
    if override.strip() != "":
        return os.path.abspath(os.path.expanduser(override.strip()))
    home = os.path.expanduser("~")
    return os.path.join(home, ".config", "codev")


def _legacy_data_dirs():
    roaming = os.getenv("APPDATA", "")
    if roaming.strip() == "":
        roaming = os.path.join(os.path.expanduser("~"), "AppData", "Roaming")
    home = os.path.expanduser("~")
    return [os.path.join(roaming, "AgentClient"),
            os.path.join(home, ".config", "agentclient")]


def _legacy_data_dir():
    return _legacy_data_dirs()[0]


def _copy_missing_tree(source, target):
    if not os.path.isdir(target):
        os.makedirs(target)
    entries = os.listdir(source)
    if entries is None:
        return
    for name in entries:
        src = os.path.join(source, name)
        dst = os.path.join(target, name)
        if os.path.isdir(src):
            _copy_missing_tree(src, dst)
        elif os.path.isfile(src) and not os.path.exists(dst):
            try:
                with fs.open(src, "rb") as reader:
                    data = reader.read()
                if data is not None:
                    with fs.open(dst, "wb") as writer:
                        writer.write(data)
            except Exception:
                pass


def migrate_legacy_config():
    """把旧版 %APPDATA%\\AgentClient 与 ~/.config/agentclient 配置迁移到 ~/.config/codev。"""
    if (os.getenv("CODEV_DATA_DIR", "").strip() != "" or
            os.getenv("AGENTCLIENT_DATA_DIR", "").strip() != ""):
        return False
    target = os.path.abspath(data_dir())
    migrated = False
    for legacy in _legacy_data_dirs():
        legacy_path = os.path.abspath(legacy)
        if legacy_path == target or not os.path.isdir(legacy_path):
            continue
        _copy_missing_tree(legacy_path, target)
        migrated = True
    return migrated


def models_path():
    return os.path.join(data_dir(), "models.json")


def opencode_candidates():
    home = os.path.expanduser("~")
    candidates = []
    override = os.getenv("CODEV_OPENCODE_CONFIG", "")
    if override.strip() == "":
        override = os.getenv("AGENTCLIENT_OPENCODE_CONFIG", "")
    if override.strip() != "":
        candidates.append(os.path.abspath(os.path.expanduser(override.strip())))
    candidates.extend([
        os.path.join(home, ".config", "opencode", "opencode.json"),
        os.path.join(home, "AppData", "Roaming", "opencode", "opencode.json"),
        os.path.join(home, ".opencode", "opencode.json"),
    ])
    return candidates


def read_json_file(path):
    if path is None or path == "" or not os.path.isfile(path):
        return None
    text = ""
    try:
        with fs.open(path, "r", "utf-8") as handle:
            text = handle.read()
    except Exception:
        return None
    if not isinstance(text, str) or text.strip() == "":
        return None
    try:
        data = json.loads(text)
    except Exception:
        return None
    if isinstance(data, dict):
        return data
    return None


def write_json_file(path, data):
    parent = os.path.dirname(path)
    if parent != "" and not os.path.isdir(parent):
        os.makedirs(parent)
    text = json.dumps(data)
    if not isinstance(text, str):
        return False
    try:
        with fs.open(path, "w", "utf-8") as handle:
            handle.write(text)
        return True
    except Exception:
        return False


def _as_int(value, fallback):
    try:
        if isinstance(value, bool):
            return fallback
        parsed = int(value)
        if parsed > 0:
            return parsed
    except Exception:
        return fallback
    return fallback


def _as_text(value, fallback):
    if value is None:
        return fallback
    return str(value)


def _model_name(raw, model_id):
    name = _as_text(raw.get("name", ""), "")
    if name.strip() == "":
        name = model_id
    return name


def normalize_model(raw, model_id):
    if not isinstance(raw, dict):
        raw = {}
    limit = raw.get("limit", None)
    if not isinstance(limit, dict):
        limit = {}
    context = _as_int(limit.get("context", raw.get("context", 0)),
                      DEFAULT_CONTEXT)
    output = _as_int(limit.get("output", raw.get("output", 0)),
                     DEFAULT_OUTPUT)
    model = {
        "id": model_id,
        "name": _model_name(raw, model_id),
        "context": context,
        "output": output,
    }
    levels = normalize_reasoning_levels(raw.get("reasoning_levels", None))
    if len(levels) > 0:
        model["reasoning_levels"] = levels
    return model


def normalize_provider(raw, provider_id):
    if not isinstance(raw, dict):
        raw = {}
    options = raw.get("options", None)
    if not isinstance(options, dict):
        options = {}
    base_url = options.get("baseURL", None)
    if not isinstance(base_url, str) or base_url.strip() == "":
        base_url = options.get("base_url", None)
    if not isinstance(base_url, str) or base_url.strip() == "":
        base_url = raw.get("base_url", raw.get("baseURL", ""))
    api_key = options.get("apiKey", None)
    if not isinstance(api_key, str) or api_key == "":
        api_key = options.get("api_key", None)
    if not isinstance(api_key, str):
        api_key = raw.get("api_key", "")
    name = raw.get("name", "")
    if not isinstance(name, str) or name.strip() == "":
        name = provider_id
    wire_api = raw.get("wire_api", "responses")
    if wire_api != "responses" and wire_api != "chat":
        wire_api = "responses"

    models = []
    raw_models = raw.get("models", None)
    if isinstance(raw_models, dict):
        for model_id in raw_models:
            models.append(normalize_model(raw_models[model_id], str(model_id)))
    elif isinstance(raw_models, list):
        for item in raw_models:
            if not isinstance(item, dict):
                continue
            model_id = _as_text(item.get("id", ""), "").strip()
            if model_id == "":
                continue
            models.append(normalize_model(item, model_id))

    return {
        "id": str(provider_id),
        "name": name,
        "base_url": str(base_url),
        "api_key": str(api_key),
        "wire_api": wire_api,
        "models": models,
    }


def find_provider(store, provider_id):
    providers = store.get("providers", [])
    for i in range(len(providers)):
        if providers[i].get("id", "") == provider_id:
            return i
    return -1


def find_model(provider, model_id):
    models = provider.get("models", [])
    for i in range(len(models)):
        if models[i].get("id", "") == model_id:
            return i
    return -1


def normalize_store(data):
    if not isinstance(data, dict):
        data = {}
    providers = []
    seen = {}
    raw_providers = data.get("providers", [])
    if isinstance(raw_providers, dict):
        converted = []
        for pid in raw_providers:
            converted.append(normalize_provider(raw_providers[pid], str(pid)))
        raw_providers = converted
    if not isinstance(raw_providers, list):
        raw_providers = []
    for raw in raw_providers:
        if not isinstance(raw, dict):
            continue
        pid = _as_text(raw.get("id", ""), "").strip()
        if pid == "" or seen.get(pid, False):
            continue
        seen[pid] = True
        providers.append(normalize_provider(raw, pid))

    store = {
        "current_provider": _as_text(data.get("current_provider", ""), ""),
        "current_model": _as_text(data.get("current_model", ""), ""),
        "codex_sync": _as_text(data.get("codex_sync", ""), ""),
        "providers": providers,
    }
    ensure_current(store)
    return store


def ensure_current(store):
    providers = store.get("providers", [])
    cpid = store.get("current_provider", "")
    cmid = store.get("current_model", "")
    pi = find_provider(store, cpid)
    if pi >= 0:
        provider = providers[pi]
        if cmid != "" and find_model(provider, cmid) >= 0:
            return
        models = provider.get("models", [])
        if len(models) > 0:
            store["current_model"] = models[0].get("id", "")
            return
    store["current_provider"] = ""
    store["current_model"] = ""


def load_opencode(path):
    data = read_json_file(path)
    if data is None:
        return None
    raw = data.get("provider", None)
    if not isinstance(raw, dict):
        return None
    result = []
    for pid in raw:
        result.append(normalize_provider(raw[pid], str(pid)))
    return result


def first_opencode_path():
    candidates = opencode_candidates()
    for path in candidates:
        if os.path.isfile(path):
            return path
    return ""


def merge_providers(store, imported):
    if not isinstance(imported, list):
        return 0
    added = 0
    for provider in imported:
        pid = provider.get("id", "")
        if pid == "":
            continue
        index = find_provider(store, pid)
        if index < 0:
            store["providers"].append(provider)
            added = added + 1
            continue
        target = store["providers"][index]
        target["name"] = provider.get("name", target.get("name", pid))
        if provider.get("base_url", "") != "":
            target["base_url"] = provider.get("base_url", "")
        if provider.get("api_key", "") != "":
            target["api_key"] = provider.get("api_key", "")
        if provider.get("wire_api", "") != "":
            target["wire_api"] = provider.get("wire_api", "responses")
        for model in provider.get("models", []):
            mi = find_model(target, model.get("id", ""))
            if mi < 0:
                target["models"].append(model)
            else:
                old = target["models"][mi]
                old["name"] = model.get("name", old.get("name", ""))
                old["context"] = model.get("context", old.get("context", DEFAULT_CONTEXT))
                old["output"] = model.get("output", old.get("output", DEFAULT_OUTPUT))
                levels = normalize_reasoning_levels(
                    model.get("reasoning_levels", None))
                if len(levels) > 0:
                    old["reasoning_levels"] = levels
    ensure_current(store)
    return added


def import_opencode(store, path=""):
    chosen = path
    if chosen is None or chosen == "":
        chosen = first_opencode_path()
    if chosen == "" or not os.path.isfile(chosen):
        return {"ok": False, "message": "未找到本机 opencode 配置", "path": "",
                "added": 0}
    imported = load_opencode(chosen)
    if imported is None:
        return {"ok": False, "message": "opencode 配置格式无效", "path": chosen,
                "added": 0}
    added = merge_providers(store, imported)
    save_store(store)
    return {"ok": True, "message": "已导入 " + str(len(imported)) + " 个 Provider",
            "path": chosen, "added": added}


def load_store():
    data = read_json_file(models_path())
    if data is not None:
        return normalize_store(data)
    store = normalize_store({})
    path = first_opencode_path()
    if path != "":
        imported = load_opencode(path)
        if imported is not None and len(imported) > 0:
            merge_providers(store, imported)
            store["current_provider"] = ""
            store["current_model"] = ""
            save_store(store)
    return store


def save_store(store):
    return write_json_file(models_path(), normalize_store(store))


def codex_config_path():
    override = os.getenv("CODEV_CODEX_HOME", "")
    if override.strip() == "":
        override = os.getenv("AGENTCLIENT_CODEX_HOME", "")
    if override.strip() != "":
        root = os.path.abspath(os.path.expanduser(override.strip()))
    else:
        root = os.path.join(os.path.expanduser("~"), ".codex")
    return os.path.join(root, "config.toml")


def _toml_unquote_key(text):
    value = str(text).strip()
    if len(value) >= 2:
        first = value[0]
        last = value[len(value) - 1]
        if (first == '"' and last == '"') or (first == "'" and last == "'"):
            value = value[1:len(value) - 1]
    return value


def _toml_scalar(text):
    value = str(text).strip()
    if value == "":
        return ""
    quote = value[0]
    if quote == '"' or quote == "'":
        i = 1
        while i < len(value):
            ch = value[i]
            if quote == '"' and ch == "\\":
                i = i + 2
                continue
            if ch == quote:
                token = value[:i + 1]
                if quote == '"':
                    try:
                        decoded = json.loads(token)
                        if isinstance(decoded, str):
                            return decoded
                    except Exception:
                        pass
                return token[1:len(token) - 1]
            i = i + 1
        return value[1:]
    cut = value.find("#")
    if cut >= 0:
        value = value[:cut]
    return value.strip()


def _toml_quote(value):
    return json.dumps(str(value))


def _toml_key_segment(value):
    text = str(value)
    if text == "":
        return '""'
    for ch in text:
        code = ord(ch)
        ok = ((code >= 48 and code <= 57) or
              (code >= 65 and code <= 90) or
              (code >= 97 and code <= 122) or ch == "_" or ch == "-")
        if not ok:
            return json.dumps(text)
    return text


def _toml_section_header(line):
    text = str(line or "").strip()
    if not text.startswith("[") or text.startswith("[["):
        return ""
    end = text.find("]")
    if end <= 1:
        return ""
    return text[1:end].strip()


def _toml_line_key(line):
    text = str(line or "").strip()
    if text == "" or text.startswith("#"):
        return ""
    eq = text.find("=")
    if eq <= 0:
        return ""
    return _toml_unquote_key(text[:eq])


def _provider_section_id(header):
    prefix = "model_providers."
    if not header.startswith(prefix):
        return ""
    return _toml_unquote_key(header[len(prefix):])


def _toml_sections(items):
    found = []
    for i in range(len(items)):
        header = _toml_section_header(items[i])
        if header != "":
            found.append([i, header])
    return found


def _update_codex_config_text(text, provider_id, top_pairs, provider_pairs,
                              include_token):
    """只更新模型选择与目标 Provider 字段，保留文件中的其他配置与注释。"""
    raw = str(text or "")
    newline = "\r\n" if "\r\n" in raw else "\n"
    normalized = raw.replace("\r\n", "\n").replace("\r", "\n")
    lines = []
    if normalized != "":
        lines = normalized.split("\n")
        if normalized.endswith("\n") and lines:
            lines.pop()

    # 1. 顶层 model / model_provider：写在第一个 [section] 之前。
    sections = _toml_sections(lines)
    top_end = sections[0][0] if len(sections) > 0 else len(lines)
    seen_top = {}
    top_map = {}
    for pair in top_pairs:
        top_map[pair[0]] = pair[1]
    i = 0
    while i < top_end:
        key = _toml_line_key(lines[i])
        if key in top_map:
            if seen_top.get(key, False):
                lines[i] = ""
            else:
                lines[i] = key + " = " + top_map[key]
                seen_top[key] = True
        i = i + 1
    insert_at = top_end
    while insert_at > 0 and lines[insert_at - 1].strip() == "":
        insert_at = insert_at - 1
    missing_top = []
    for pair in top_pairs:
        if not seen_top.get(pair[0], False):
            missing_top.append(pair[0] + " = " + pair[1])
    if len(missing_top) > 0:
        for offset in range(len(missing_top)):
            lines.insert(insert_at + offset, missing_top[offset])

    # 2. 目标 Provider 段：不存在时追加，存在时只更新关心的键。
    sections = _toml_sections(lines)
    target = -1
    for item in sections:
        if _provider_section_id(item[1]) == provider_id:
            target = item[0]
            break
    section_name = "model_providers." + _toml_key_segment(provider_id)
    if target < 0:
        if len(lines) > 0 and lines[len(lines) - 1].strip() != "":
            lines.append("")
        lines.append("[" + section_name + "]")
        for pair in provider_pairs:
            lines.append(pair[0] + " = " + pair[1])
    else:
        end = len(lines)
        for item in sections:
            if item[0] > target:
                end = item[0]
                break
        body = lines[target + 1:end]
        seen = {}
        provider_map = {}
        for pair in provider_pairs:
            provider_map[pair[0]] = pair[1]
        new_body = []
        i = 0
        while i < len(body):
            line = body[i]
            key = _toml_line_key(line)
            handled = False
            if key in provider_map:
                if not seen.get(key, False):
                    new_body.append(key + " = " + provider_map[key])
                    seen[key] = True
                handled = True
            elif key == "experimental_bearer_token" and not include_token:
                handled = True
            if not handled:
                new_body.append(line)
            i = i + 1
        missing = []
        for pair in provider_pairs:
            if not seen.get(pair[0], False):
                missing.append(pair[0] + " = " + pair[1])
        insert_at = len(new_body)
        while insert_at > 0 and new_body[insert_at - 1].strip() == "":
            insert_at = insert_at - 1
        if len(missing) > 0:
            for offset in range(len(missing)):
                new_body.insert(insert_at + offset, missing[offset])
        lines[target + 1:end] = new_body

    # 清理重复/移除键后留下的连续空行，保持原文件的其余布局基本不变。
    cleaned = []
    for line in lines:
        if line == "" and (len(cleaned) == 0 or cleaned[len(cleaned) - 1] == ""):
            continue
        cleaned.append(line)
    while len(cleaned) > 0 and cleaned[len(cleaned) - 1] == "":
        cleaned.pop()
    if len(cleaned) == 0:
        return ""
    return newline.join(cleaned) + newline


def write_codex_config_text(path, text):
    parent = os.path.dirname(path)
    if parent != "" and not os.path.isdir(parent):
        os.makedirs(parent)
    try:
        with fs.open(path, "w", "utf-8") as handle:
            handle.write(text)
        return True
    except Exception:
        return False


def write_codex_selection(store):
    """把 Codev 当前模型/Provider 写入本机 Codex config.toml。

    只更新当前模型选择与目标 Provider 的配置字段，保留文件中的其他设置、
    其他 Provider 与注释；同时更新 codex_sync 签名，避免下次启动被误判为
    外部修改。
    """
    if not isinstance(store, dict):
        return False
    choice = current_choice(store)
    if choice is None:
        return False
    provider = choice.get("provider", None)
    model = choice.get("model", None)
    provider_id = str(choice.get("provider_id", ""))
    model_id = str(choice.get("model_id", ""))
    if (not isinstance(provider, dict) or not isinstance(model, dict) or
            provider_id == "" or model_id == ""):
        return False
    path = codex_config_path()
    text = ""
    if os.path.isfile(path):
        try:
            with fs.open(path, "r", "utf-8") as handle:
                text = handle.read()
        except Exception:
            return False
        if not isinstance(text, str):
            text = ""
    base_url = str(provider.get("base_url", "") or "").strip()
    name = str(provider.get("name", "") or "").strip()
    if name == "":
        name = provider_id
    wire_api = str(provider.get("wire_api", "responses") or "")
    if wire_api != "responses" and wire_api != "chat":
        wire_api = "responses"
    api_key = str(provider.get("api_key", "") or "")
    top_pairs = [
        ["model", _toml_quote(model_id)],
        ["model_provider", _toml_quote(provider_id)],
    ]
    provider_pairs = [
        ["name", _toml_quote(name)],
        ["base_url", _toml_quote(base_url)],
        ["wire_api", _toml_quote(wire_api)],
        ["requires_openai_auth", "false"],
    ]
    if api_key != "":
        provider_pairs.append(["experimental_bearer_token", _toml_quote(api_key)])
    updated = _update_codex_config_text(
        text, provider_id, top_pairs, provider_pairs, api_key != "")
    if not write_codex_config_text(path, updated):
        return False
    store["codex_sync"] = provider_id + "|" + base_url + "|" + model_id
    save_store(store)
    return True


def parse_codex_config(text):
    result = {"model": "", "model_provider": "", "providers": {}}
    section = ""
    for raw in str(text).split("\n"):
        line = raw.strip()
        if line == "" or line.startswith("#"):
            continue
        if line.startswith("["):
            end = line.find("]")
            if end > 0:
                section = line[1:end].strip()
            continue
        eq = line.find("=")
        if eq <= 0:
            continue
        key = _toml_unquote_key(line[:eq])
        value = _toml_scalar(line[eq + 1:])
        if section == "":
            if key == "model":
                result["model"] = value
            elif key == "model_provider":
                result["model_provider"] = value
        elif section.startswith("model_providers."):
            pid = _toml_unquote_key(section[len("model_providers."):])
            providers = result["providers"]
            if pid not in providers:
                providers[pid] = {}
            providers[pid][key] = value
    return result


def read_codex_selection():
    path = codex_config_path()
    if not os.path.isfile(path):
        return None
    text = ""
    try:
        with fs.open(path, "r", "utf-8") as handle:
            text = handle.read()
    except Exception:
        return None
    if not isinstance(text, str) or text.strip() == "":
        return None
    config = parse_codex_config(text)
    model = str(config.get("model", "")).strip()
    if model == "":
        return None
    provider_id = str(config.get("model_provider", "")).strip()
    base_url = ""
    if provider_id != "":
        provider = config["providers"].get(provider_id, None)
        if isinstance(provider, dict):
            base_url = str(provider.get("base_url", "")).strip()
    signature = provider_id + "|" + base_url + "|" + model
    return {"provider": provider_id, "model": model,
            "base_url": base_url, "signature": signature}


def _normalize_url(url):
    text = str(url or "").strip().lower()
    while text.endswith("/"):
        text = text[:len(text) - 1]
    return text


def find_codex_choice(store, selection):
    providers = store.get("providers", [])
    model_id = str(selection.get("model", ""))
    base_url = _normalize_url(selection.get("base_url", ""))
    provider_id = str(selection.get("provider", ""))
    if base_url != "":
        for provider in providers:
            if _normalize_url(provider.get("base_url", "")) != base_url:
                continue
            if find_model(provider, model_id) >= 0:
                return [provider.get("id", ""), model_id]
    if provider_id != "":
        for provider in providers:
            if provider.get("id", "") != provider_id:
                continue
            if find_model(provider, model_id) >= 0:
                return [provider_id, model_id]
    for provider in providers:
        if find_model(provider, model_id) >= 0:
            return [provider.get("id", ""), model_id]
    return None


def sync_codex_selection(store):
    """把 Codex config.toml 中选定的模型同步为 Codev 当前模型。

    只在 config.toml 的模型选择发生变化时同步一次；用户在 Codev 内切换模型后
    会持久化到 models.json，后续启动不会被旧配置反复覆盖。
    """
    if not isinstance(store, dict):
        return False
    selection = read_codex_selection()
    if selection is None:
        return False
    signature = selection["signature"]
    if str(store.get("codex_sync", "")) == signature:
        return False
    found = find_codex_choice(store, selection)
    if found is None:
        return False
    store["current_provider"] = str(found[0])
    store["current_model"] = str(found[1])
    store["codex_sync"] = signature
    save_store(store)
    return True


def slugify_provider(name):
    text = str(name).strip().lower()
    result = ""
    for ch in text:
        if (ch >= "a" and ch <= "z") or (ch >= "0" and ch <= "9"):
            result = result + ch
        elif ch == "-" or ch == "_":
            result = result + ch
        elif result != "" and not result.endswith("-"):
            result = result + "-"
    while result.endswith("-"):
        result = result[0:len(result) - 1]
    if result == "":
        result = "provider"
    return result


def make_unique_provider_id(store, name):
    base = slugify_provider(name)
    result = base
    suffix = 2
    while find_provider(store, result) >= 0:
        result = base + "-" + str(suffix)
        suffix = suffix + 1
    return result


def upsert_provider(store, provider_id, name, base_url, api_key):
    providers = store.get("providers", [])
    pid = str(provider_id).strip()
    if pid == "":
        pid = make_unique_provider_id(store, name)
    index = find_provider(store, pid)
    if index < 0:
        providers.append({
            "id": pid,
            "name": str(name),
            "base_url": str(base_url).strip(),
            "api_key": str(api_key),
            "wire_api": "responses",
            "models": [],
        })
    else:
        target = providers[index]
        target["name"] = str(name)
        target["base_url"] = str(base_url).strip()
        if api_key is not None and str(api_key) != "":
            target["api_key"] = str(api_key)
    ensure_current(store)
    save_store(store)
    return pid


def delete_provider(store, provider_id):
    index = find_provider(store, provider_id)
    if index < 0:
        return False
    store["providers"].pop(index)
    ensure_current(store)
    save_store(store)
    return True


def upsert_model(store, provider_id, model_id, name, context, output):
    index = find_provider(store, provider_id)
    if index < 0:
        return False
    provider = store["providers"][index]
    mid = str(model_id).strip()
    if mid == "":
        return False
    mi = find_model(provider, mid)
    item = {
        "id": mid,
        "name": str(name).strip() if str(name).strip() != "" else mid,
        "context": _as_int(context, DEFAULT_CONTEXT),
        "output": _as_int(output, DEFAULT_OUTPUT),
    }
    if mi >= 0:
        levels = normalize_reasoning_levels(
            provider["models"][mi].get("reasoning_levels", None))
        if len(levels) > 0:
            item["reasoning_levels"] = levels
    if mi < 0:
        provider["models"].append(item)
    else:
        provider["models"][mi] = item
    if store.get("current_provider", "") == "":
        store["current_provider"] = provider_id
        store["current_model"] = mid
    ensure_current(store)
    save_store(store)
    return True


def update_model(store, provider_id, old_model_id, new_model_id, name):
    index = find_provider(store, provider_id)
    if index < 0:
        return False
    provider = store["providers"][index]
    old_mid = str(old_model_id).strip()
    new_mid = str(new_model_id).strip()
    if old_mid == "" or new_mid == "":
        return False
    old_index = find_model(provider, old_mid)
    if old_index < 0:
        return False
    if new_mid != old_mid and find_model(provider, new_mid) >= 0:
        return False
    model = provider["models"][old_index]
    model["id"] = new_mid
    model["name"] = str(name).strip() if str(name).strip() != "" else new_mid
    if (store.get("current_provider", "") == provider_id and
            store.get("current_model", "") == old_mid):
        store["current_model"] = new_mid
    ensure_current(store)
    save_store(store)
    return True


def delete_model(store, provider_id, model_id):
    index = find_provider(store, provider_id)
    if index < 0:
        return False
    provider = store["providers"][index]
    mi = find_model(provider, model_id)
    if mi < 0:
        return False
    provider["models"].pop(mi)
    ensure_current(store)
    save_store(store)
    return True


def parse_models_payload(text):
    """解析 OpenAI 风格的 /models 响应，返回规范化模型列表。"""
    if not isinstance(text, str) or text.strip() == "":
        return []
    try:
        data = json.loads(text)
    except Exception:
        return []
    items = []
    if isinstance(data, list):
        items = data
    elif isinstance(data, dict):
        raw = data.get("data", None)
        if not isinstance(raw, list):
            raw = data.get("models", None)
        if isinstance(raw, list):
            items = raw
    models = []
    seen = {}
    for item in items:
        if isinstance(item, str):
            mid = item.strip()
            raw_model = {}
        elif isinstance(item, dict):
            mid = _as_text(item.get("id", item.get("name", "")), "").strip()
            raw_model = item
        else:
            continue
        if mid == "" or seen.get(mid, False):
            continue
        seen[mid] = True
        models.append(normalize_model(raw_model, mid))
        if len(models) >= 1000:
            break
    return models


def model_pick_candidates(existing_models, fetched_models):
    """合并已配置模型与接口返回模型，返回 [候选列表, 勾选状态列表]。"""
    existing = []
    existing_by_id = {}
    if isinstance(existing_models, list):
        for model in existing_models:
            if not isinstance(model, dict):
                continue
            model_id = str(model.get("id", ""))
            if model_id == "" or model_id in existing_by_id:
                continue
            existing_by_id[model_id] = model
            existing.append(model)
    models = []
    checked = []
    seen = {}
    if isinstance(fetched_models, list):
        for item in fetched_models:
            if not isinstance(item, dict):
                continue
            model_id = str(item.get("id", ""))
            if model_id == "" or seen.get(model_id, False):
                continue
            seen[model_id] = True
            if model_id in existing_by_id:
                models.append(existing_by_id[model_id])
                checked.append(True)
            else:
                models.append(item)
                checked.append(len(existing) == 0)
    for model in existing:
        model_id = str(model.get("id", ""))
        if seen.get(model_id, False):
            continue
        seen[model_id] = True
        models.append(model)
        checked.append(True)
    return [models, checked]


def models_url_candidates(base_url):
    base = str(base_url).strip()
    while base.endswith("/"):
        base = base[:-1]
    if base == "":
        return []
    for suffix in ["/chat/completions", "/responses"]:
        if base.endswith(suffix):
            base = base[:len(base) - len(suffix)]
    if base.endswith("/models"):
        return [base]
    if base.endswith("/v1"):
        return [base + "/models"]
    return [base + "/v1/models", base + "/models"]


def replace_models(store, provider_id, models):
    index = find_provider(store, provider_id)
    if index < 0:
        return 0
    provider = store["providers"][index]
    provider["models"] = models
    if store.get("current_provider", "") == "" and len(models) > 0:
        store["current_provider"] = provider_id
        store["current_model"] = models[0].get("id", "")
    ensure_current(store)
    save_store(store)
    return len(models)


def set_current(store, provider_id, model_id):
    index = find_provider(store, provider_id)
    if index < 0:
        return False
    provider = store["providers"][index]
    if find_model(provider, model_id) < 0:
        return False
    store["current_provider"] = provider_id
    store["current_model"] = model_id
    save_store(store)
    return True


def current_choice(store):
    if not isinstance(store, dict):
        return None
    provider_id = store.get("current_provider", "")
    model_id = store.get("current_model", "")
    index = find_provider(store, provider_id)
    if index < 0:
        return None
    provider = store["providers"][index]
    mi = find_model(provider, model_id)
    if mi < 0:
        return None
    return {
        "provider": provider,
        "model": provider["models"][mi],
        "provider_id": provider_id,
        "model_id": model_id,
    }


def mask_api_key(api_key):
    if api_key is None or str(api_key) == "":
        return "未设置"
    return "已保存（••••••••）"


def current_label(store):
    choice = current_choice(store)
    if choice is None:
        return "未设置模型"
    model = choice["model"]
    return str(model.get("name", model.get("id", "")))


def sanitize_text(text, store):
    value = str(text)
    if not isinstance(store, dict):
        return value
    for provider in store.get("providers", []):
        secret = provider.get("api_key", "")
        if isinstance(secret, str) and len(secret) >= 4:
            value = value.replace(secret, "••••••••")
    return value


def first_selection(store):
    providers = store.get("providers", [])
    if len(providers) == 0:
        return [-1, -1]
    cpid = store.get("current_provider", "")
    cmid = store.get("current_model", "")
    pi = find_provider(store, cpid)
    if pi >= 0:
        mi = find_model(providers[pi], cmid)
        if mi >= 0:
            return [pi, mi]
    for i in range(len(providers)):
        if len(providers[i].get("models", [])) > 0:
            return [i, 0]
    return [0, -1]
