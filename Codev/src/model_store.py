"""LLM Provider / Model 配置存储与 opencode 导入。

配置保存在 ``~/.config/codev/models.json``。首次没有配置文件时，
会自动尝试导入本机 opencode 配置，方便直接用现有供应商测试 Codex CLI。
API Key 只写入本地配置文件和 Codex 临时 profile，界面只显示掩码，不写日志。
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
