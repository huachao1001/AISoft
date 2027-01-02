"""Codev 的通用常量、绘制适配和几何辅助。"""



DESIGN_W = 783

DESIGN_H = 556

WINDOW_W = 1360

WINDOW_H = 920

CHAT_CONTENT_MAX_WIDTH = 736

CHAT_STATUS_HEIGHT = 34

UI_SCALE = 1.0

def _px(value):
    return int(value * UI_SCALE + 0.5)

class _ScaledPainter:
    """把逻辑坐标按 UI_SCALE 换算成 AiPy 设计值后再交给画布。"""

    def __init__(self, painter):
        self._p = painter

    def width(self):
        return int(self._p.width / UI_SCALE + 0.5)

    def height(self):
        return int(self._p.height / UI_SCALE + 0.5)

    def _span(self, start, length):
        a = _px(start)
        b = _px(start + length)
        return a, b - a

    def fill_rect(self, x, y, w, h, color):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.fill_rect(sx, sy, sw, sh, color)

    def fill_round_rect(self, x, y, w, h, radius, color):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.fill_round_rect(sx, sy, sw, sh, _px(radius), color)

    def ellipse(self, x, y, w, h, color):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.ellipse(sx, sy, sw, sh, color)

    def stroke_round_rect(self, x, y, w, h, radius, width, color):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.stroke_round_rect(sx, sy, sw, sh, _px(radius),
                                  max(1, _px(width)), color)

    def text(self, value, x, y, w, h, size, color, align):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.text(value, sx, sy, sw, sh, _px(size), color, align)

    def push_clip(self, x, y, w, h):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.push_clip(sx, sy, sw, sh)

    def pop_clip(self):
        self._p.pop_clip()

    def draw_image(self, icon, x, y, w, h, turns):
        sx, sw = self._span(x, w)
        sy, sh = self._span(y, h)
        self._p.draw_image(icon, sx, sy, sw, sh, turns)

CHROME_BG = "#8CFBF8F8"

LIST_BG = "#E6E6E8"

CHAT_BG = "#FAFAFA"

PANEL_BG = "#FFFFFF"

PRIMARY = "#2E7CF6"

PRIMARY_DARK = "#2468D8"

PRIMARY_HOVER = "#2670E8"

CHAT_USER_BG = "#F1F2F3"

CHAT_TEXT = "#202124"

CHAT_HINT = "#898F94"

CARD_BG = "#EEEEF0"

TEXT_DARK = "#19191A"

TEXT_BODY = "#161616"

TEXT_MUTED = "#9F9FA6"

DIVIDER = "#DDDDDF"

SELECTED_BG = "#DCE9FF"

SELECTED_TITLE = "#173B66"

SELECTED_SUB = "#567292"

SELECTION_BG = "#662E7CF6"

HOVER_BG = "#33A6A6A6"

NAV_ACTIVE = PRIMARY

NAV_ACTIVE_HOVER = "#4A8DF8"

NAV_INACTIVE = "#34363A"

NAV_INACTIVE_HOVER = PRIMARY

ICON_FILES = [
    "app_icon.png",
    "nav_glow.png",
    "icon_file.svg",
    "icon_html.svg",
    "icon_folder.svg",
    "icon_voice.svg",
    "selector_model.png",
    "selector_access.png",
    "activity_image.svg",
    "nav_chat.svg",
    "nav_chat_fill.svg",
    "nav_file_fill.svg",
    "nav_model.svg",
    "nav_model_fill.svg",
    "nav_git.svg",
    "nav_git_fill.svg",
    "nav_remote.svg",
    "nav_remote_fill.svg",
    "device_windows.svg",
    "device_apple.svg",
    "device_linux.svg",
    "device_android.svg",
    "device_web.svg",
    "nav_settings.svg",
    "nav_settings_fill.svg",
    "icon_refresh.svg",
    "activity_down.svg",
    "activity_right.svg",
    "view_source.svg",
    "view_preview.svg",
    "view_split.svg",
    "view_head.svg",
    "view_diff.svg",
    "view_photo.svg",
    "view_audio.svg",
    "view_video.svg",
    "audio_play.svg",
    "audio_pause.svg",
    "fileicon_audio.svg",
    "fileicon_c-sharp.svg",
    "fileicon_c.svg",
    "fileicon_config.svg",
    "fileicon_cpp.svg",
    "fileicon_file.svg",
    "fileicon_git.svg",
    "fileicon_go2.svg",
    "fileicon_html.svg",
    "fileicon_image.svg",
    "fileicon_info.svg",
    "fileicon_java.svg",
    "fileicon_json.svg",
    "fileicon_kotlin.svg",
    "fileicon_less.svg",
    "fileicon_license.svg",
    "fileicon_lock.svg",
    "fileicon_lua.svg",
    "fileicon_makefile.svg",
    "fileicon_markdown.svg",
    "fileicon_notebook.svg",
    "fileicon_pdf.svg",
    "fileicon_php.svg",
    "fileicon_powershell.svg",
    "fileicon_python.svg",
    "fileicon_r.svg",
    "fileicon_react.svg",
    "fileicon_ruby.svg",
    "fileicon_rust.svg",
    "fileicon_sass.svg",
    "fileicon_scala.svg",
    "fileicon_shell.svg",
    "fileicon_svelte.svg",
    "fileicon_svg.svg",
    "fileicon_swift.svg",
    "fileicon_tex.svg",
    "fileicon_time_cop.svg",
    "fileicon_todo.svg",
    "fileicon_video.svg",
    "fileicon_vue.svg",
    "fileicon_xml.svg",
    "fileicon_zip.svg",
]

STAMP_SIZES = {
    "app_icon.png": (36, 36),
}

MAX_TEXT_PREVIEW = 8 * 1024 * 1024

MAX_HEX_PREVIEW = 64 * 1024

MAX_MARKDOWN_PREVIEW = 1024 * 1024

IMAGE_EXTS = ["png", "jpg", "jpeg", "gif", "bmp", "webp", "ico", "svg"]

AUDIO_EXTS = ["mp3", "wav", "pcm", "flac", "m4a", "aac", "ogg", "wma"]

VIDEO_EXTS = ["mp4", "webm", "mov", "avi", "mkv", "m4v", "wmv", "flv", "mpeg", "mpg", "3gp", "ts"]

_FILE_TYPE_ICONS = {
    "py": ["fileicon_python.svg", "#498BA7"],
    "pyw": ["fileicon_python.svg", "#498BA7"],
    "cpp": ["fileicon_cpp.svg", "#498BA7"],
    "cc": ["fileicon_cpp.svg", "#498BA7"],
    "cxx": ["fileicon_cpp.svg", "#498BA7"],
    "h": ["fileicon_c.svg", "#9068B0"],
    "hh": ["fileicon_cpp.svg", "#9068B0"],
    "hpp": ["fileicon_cpp.svg", "#9068B0"],
    "hxx": ["fileicon_cpp.svg", "#9068B0"],
    "c": ["fileicon_c.svg", "#498BA7"],
    "cs": ["fileicon_c-sharp.svg", "#498BA7"],
    "java": ["fileicon_java.svg", "#B8383D"],
    "js": ["fileicon_file.svg", "#B7B73B"],
    "mjs": ["fileicon_file.svg", "#B7B73B"],
    "cjs": ["fileicon_file.svg", "#B7B73B"],
    "jsx": ["fileicon_react.svg", "#498BA7"],
    "tsx": ["fileicon_react.svg", "#498BA7"],
    "ts": ["fileicon_file.svg", "#498BA7"],
    "mts": ["fileicon_file.svg", "#498BA7"],
    "cts": ["fileicon_file.svg", "#498BA7"],
    "vue": ["fileicon_vue.svg", "#7FAE42"],
    "svelte": ["fileicon_svelte.svg", "#B8383D"],
    "go": ["fileicon_go2.svg", "#498BA7"],
    "rs": ["fileicon_rust.svg", "#627379"],
    "php": ["fileicon_php.svg", "#9068B0"],
    "phtml": ["fileicon_php.svg", "#9068B0"],
    "rb": ["fileicon_ruby.svg", "#B8383D"],
    "rake": ["fileicon_ruby.svg", "#B8383D"],
    "gemspec": ["fileicon_ruby.svg", "#B8383D"],
    "swift": ["fileicon_swift.svg", "#CC6D2E"],
    "kt": ["fileicon_kotlin.svg", "#CC6D2E"],
    "kts": ["fileicon_kotlin.svg", "#CC6D2E"],
    "scala": ["fileicon_scala.svg", "#B8383D"],
    "sc": ["fileicon_scala.svg", "#B8383D"],
    "lua": ["fileicon_lua.svg", "#498BA7"],
    "sh": ["fileicon_shell.svg", "#7FAE42"],
    "bash": ["fileicon_shell.svg", "#7FAE42"],
    "zsh": ["fileicon_shell.svg", "#7FAE42"],
    "fish": ["fileicon_shell.svg", "#7FAE42"],
    "ps1": ["fileicon_powershell.svg", "#498BA7"],
    "psm1": ["fileicon_powershell.svg", "#498BA7"],
    "psd1": ["fileicon_powershell.svg", "#498BA7"],
    "html": ["fileicon_html.svg", "#498BA7"],
    "htm": ["fileicon_html.svg", "#498BA7"],
    "xhtml": ["fileicon_html.svg", "#498BA7"],
    "css": ["fileicon_file.svg", "#498BA7"],
    "scss": ["fileicon_sass.svg", "#DD4B78"],
    "sass": ["fileicon_sass.svg", "#DD4B78"],
    "less": ["fileicon_less.svg", "#498BA7"],
    "json": ["fileicon_json.svg", "#B7B73B"],
    "jsonc": ["fileicon_json.svg", "#B7B73B"],
    "md": ["fileicon_markdown.svg", "#498BA7"],
    "markdown": ["fileicon_markdown.svg", "#498BA7"],
    "rst": ["fileicon_markdown.svg", "#498BA7"],
    "adoc": ["fileicon_markdown.svg", "#498BA7"],
    "xml": ["fileicon_xml.svg", "#CC6D2E"],
    "xaml": ["fileicon_xml.svg", "#CC6D2E"],
    "xsl": ["fileicon_xml.svg", "#CC6D2E"],
    "xslt": ["fileicon_xml.svg", "#CC6D2E"],
    "plist": ["fileicon_xml.svg", "#CC6D2E"],
    "csproj": ["fileicon_xml.svg", "#CC6D2E"],
    "props": ["fileicon_xml.svg", "#CC6D2E"],
    "targets": ["fileicon_xml.svg", "#CC6D2E"],
    "svg": ["fileicon_svg.svg", "#9068B0"],
    "yml": ["fileicon_file.svg", "#9068B0"],
    "yaml": ["fileicon_file.svg", "#9068B0"],
    "ini": ["fileicon_config.svg", "#627379"],
    "cfg": ["fileicon_config.svg", "#627379"],
    "conf": ["fileicon_config.svg", "#627379"],
    "properties": ["fileicon_config.svg", "#627379"],
    "env": ["fileicon_config.svg", "#627379"],
    "editorconfig": ["fileicon_config.svg", "#627379"],
    "toml": ["fileicon_config.svg", "#627379"],
    "mk": ["fileicon_makefile.svg", "#CC6D2E"],
    "cmake": ["fileicon_makefile.svg", "#CC6D2E"],
    "png": ["fileicon_image.svg", "#9068B0"],
    "jpg": ["fileicon_image.svg", "#9068B0"],
    "jpeg": ["fileicon_image.svg", "#9068B0"],
    "gif": ["fileicon_image.svg", "#9068B0"],
    "bmp": ["fileicon_image.svg", "#9068B0"],
    "webp": ["fileicon_image.svg", "#9068B0"],
    "ico": ["fileicon_image.svg", "#9068B0"],
    "mp3": ["fileicon_audio.svg", "#9068B0"],
    "wav": ["fileicon_audio.svg", "#9068B0"],
    "pcm": ["fileicon_audio.svg", "#9068B0"],
    "ogg": ["fileicon_audio.svg", "#9068B0"],
    "flac": ["fileicon_audio.svg", "#9068B0"],
    "m4a": ["fileicon_audio.svg", "#9068B0"],
    "aac": ["fileicon_audio.svg", "#9068B0"],
    "wma": ["fileicon_audio.svg", "#9068B0"],
    "mp4": ["fileicon_video.svg", "#DD4B78"],
    "webm": ["fileicon_video.svg", "#DD4B78"],
    "mov": ["fileicon_video.svg", "#DD4B78"],
    "avi": ["fileicon_video.svg", "#DD4B78"],
    "mkv": ["fileicon_video.svg", "#DD4B78"],
    "m4v": ["fileicon_video.svg", "#DD4B78"],
    "wmv": ["fileicon_video.svg", "#DD4B78"],
    "flv": ["fileicon_video.svg", "#DD4B78"],
    "mpeg": ["fileicon_video.svg", "#DD4B78"],
    "mpg": ["fileicon_video.svg", "#DD4B78"],
    "3gp": ["fileicon_video.svg", "#DD4B78"],
    "pdf": ["fileicon_pdf.svg", "#B8383D"],
    "zip": ["fileicon_zip.svg", "#B8383D"],
    "jar": ["fileicon_zip.svg", "#B8383D"],
    "7z": ["fileicon_zip.svg", "#B8383D"],
    "rar": ["fileicon_zip.svg", "#B8383D"],
    "tar": ["fileicon_zip.svg", "#B8383D"],
    "gz": ["fileicon_zip.svg", "#B8383D"],
    "ipynb": ["fileicon_notebook.svg", "#498BA7"],
    "txt": ["fileicon_file.svg", "#6D8086"],
    "log": ["fileicon_file.svg", "#6D8086"],
    "lock": ["fileicon_lock.svg", "#7FAE42"],
    "r": ["fileicon_r.svg", "#498BA7"],
    "rmd": ["fileicon_r.svg", "#498BA7"],
    "tex": ["fileicon_tex.svg", "#498BA7"],
    "latex": ["fileicon_tex.svg", "#498BA7"],
}

def _file_type_icon(name):
    """按 VS Code 风格返回 [图标资源名, 颜色]。"""
    base = str(name).replace("\\", "/").split("/")[-1].lower()
    if base in ["readme", "readme.md", "readme.txt", "readme.rst"]:
        return ["fileicon_info.svg", "#498BA7"]
    if base in ["license", "licence", "license.txt", "licence.txt",
                "license.md", "licence.md", "copying"]:
        return ["fileicon_license.svg", "#B7B73B"]
    if base in ["todo", "todo.txt", "todo.md"]:
        return ["fileicon_todo.svg", "#388A34"]
    if base == "cmakelists.txt":
        return ["fileicon_makefile.svg", "#498BA7"]
    if base in ["makefile", "gnumakefile"]:
        return ["fileicon_makefile.svg", "#CC6D2E"]
    if base == "dockerfile" or base.startswith("dockerfile."):
        return ["fileicon_file.svg", "#1D63ED"]
    if base in [".gitignore", ".gitattributes", ".gitmodules", ".gitkeep"]:
        return ["fileicon_git.svg", "#3B4B52"]
    parts = base.split(".")
    ext = parts[-1] if len(parts) > 1 else ""
    found = _FILE_TYPE_ICONS.get(ext, None)
    if found is not None:
        return found
    return ["fileicon_file.svg", "#6D8086"]

def _truncate_text(text, limit):
    value = str(text)
    if limit <= 0 or len(value) <= limit:
        return value
    if limit <= 3:
        return value[:limit]
    return value[:limit - 3] + "..."

def _clamp(value, low, high):
    if value < low:
        return low
    if value > high:
        return high
    return value

def _char_width(ch, size):
    code = ord(ch)
    if code >= 0x2E80:
        return float(size)
    if ch == " ":
        return size * 0.32
    if ch in "ilI.,:;'|!":
        return size * 0.30
    if ch in "mwMW@#":
        return size * 0.86
    if code >= 65 and code <= 90:
        return size * 0.64
    return size * 0.56

def _fit_text_px(text, size, max_width):
    """按估算像素宽度截断文本并追加省略号。"""
    value = str(text)
    if max_width <= 0:
        return ""
    if _text_width(value, size) <= max_width:
        return value
    suffix = "..."
    limit = max_width - _text_width(suffix, size)
    out = ""
    for ch in value:
        if _text_width(out + ch, size) > limit:
            break
        out = out + ch
    return out + suffix

def _text_width(text, size):
    total = 0.0
    for ch in text:
        total += _char_width(ch, size)
    return total

def _in_rect(x, y, rx, ry, rw, rh):
    return x >= rx and x < rx + rw and y >= ry and y < ry + rh

def _input_top(height):
    # 输入框底部留出一行用于显示与切换当前模型。
    return height - 192

def _input_width(width, content_x=317):
    iw = width - content_x - 19
    if iw < 200:
        iw = 200
    return iw

def _send_x(width, content_x=317):
    return content_x + 7 + _input_width(width, content_x) - 60

def _nav_items():
    # 连续的 48×48 菜单热区，图标上下相邻且没有空行。
    return [
        ("nav_file", 6, 40, 48, 48),
        ("nav_chat", 6, 96, 48, 48),
        ("nav_git", 6, 152, 48, 48),
        ("nav_remote", 6, 208, 48, 48),
    ]

def _nav_hit(x, y):
    items = _nav_items()
    for item in items:
        if _in_rect(x, y, item[1], item[2], item[3], item[4]):
            return item[0]
    return ""

def _tool_items(input_top, send_x, content_x=317):
    ix = content_x + 7
    iy = input_top
    return [
        ("attach", send_x - 65, iy + 113, 32, 34),
        ("mic", send_x - 34, iy + 113, 32, 34),
    ]

def _tool_hit(x, y, input_top, send_x, content_x=317):
    items = _tool_items(input_top, send_x, content_x)
    for item in items:
        if _in_rect(x, y, item[1], item[2], item[3], item[4]):
            return item[0]
    return ""

def _reasoning_rect(input_top, box_x, box_width, model_width=0):
    if model_width > 0:
        x = box_x + 14 + model_width
    else:
        x = box_x + 20
    return [x, input_top + 115, 62, 28]

def _access_rect(input_top, box_x, box_width, model_width=0):
    r = _reasoning_rect(input_top, box_x, box_width, model_width)
    return [r[0] + r[2], input_top + 115, 82, 28]

def _elapsed_text(ms):
    if ms < 1000:
        return "不到 1 秒"
    seconds = ms // 1000
    minutes = seconds // 60
    if minutes == 0:
        return str(seconds) + " 秒"
    result = str(minutes) + " 分"
    if seconds % 60 != 0:
        result += " " + str(seconds % 60) + " 秒"
    return result

class _AgentClientGeometry:
    """窗口坐标换算与可调整侧栏的基础行为。

    单独放在轻量基类中，避免 AiPy 旧版编译器对单个类的成员数量限制。
    """

    def design_client_px(self):
        size = self.win.client_size()
        dpi = self.win.dpi()
        if dpi <= 0:
            dpi = 96
        if size is not None and size[0] > 0 and size[1] > 0:
            return [int(size[0] * 96.0 / dpi + 0.5),
                    int(size[1] * 96.0 / dpi + 0.5)]
        return [_px(WINDOW_W), _px(WINDOW_H)]

    def design_client_size(self):
        dw, dh = self.design_client_px()
        return [int(dw / UI_SCALE + 0.5), int(dh / UI_SCALE + 0.5)]

    def design_pos(self, ev):
        dpi = self.win.dpi()
        if dpi <= 0:
            dpi = 96
        x = int(ev[0] * 96.0 / dpi / UI_SCALE + 0.5)
        y = int(ev[1] * 96.0 / dpi / UI_SCALE + 0.5)
        return [x, y]

    def _content_x(self):
        return 61 + self._sidebar_value()

    def _splitter_x(self):
        return 60 + self._sidebar_value()

    def _sidebar_value(self):
        try:
            return self.sidebar_width
        except Exception:
            return 256

    def _model_area_x(self):
        # 模型配置现在是设置页的一项，左侧用于设置分类，内容从右侧面板开始。
        return self._content_x()

    def _splitter_hit(self, x, y, width, height):
        if self.nav_mode == "model":
            return False
        return _in_rect(x, y, self._splitter_x() - 5, 32, 11,
                        max(1, height - 36))
