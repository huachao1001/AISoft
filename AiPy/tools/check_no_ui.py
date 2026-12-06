#!/usr/bin/env python3
"""AiPy 自检：本项目不认识界面。

为什么这一段必须留在 AiPy 自己身上：它的立身之本就是「单独拿走也能用」。
如果这条边界只由消费方（PyUI）检查，那么有人把 AiPy 整个目录复制到另一个
仓库时就失去了保护——而那正是最需要它的场景。

检查两件事：

1. `include/`、`src/` 下不许出现界面符号。允许 `Host`（`void*`），因为那是
   宿主对象的不透明句柄，AiPy 不解引用它。
2. `Host` 必须是 `void*`。如果哪天变成某个具体类型，就说明这条边界被
   悄悄换成了「认识一种特定宿主」。
"""

import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# 界面符号。只匹配真正的标识符，注释里的说明文字不算。
UI_SYMBOL_RE = re.compile(
    r'\b(?:'
    r'View|Window|Widget|Painter|Surface|Renderer|Layout'
    r'|HWND|HDC|HBITMAP|HBRUSH|COLORREF'
    r'|Theme|Color|Rect|Point'
    r')\b')

COMMENT_RE = re.compile(r'^\s*//')
BLOCK_COMMENT_START = re.compile(r'^\s*/\*')
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*["<]([^">]+)[">]')

# 这些头里出现 `Rect`/`Point` 之类是标准库或本项目自己的词，不误报：
# value.h 里的注释用词已排除，utf8.h 只有 size_t。
ALLOW_COMMENT_ONLY = True


def read(path):
    with open(path, 'r', encoding='utf-8') as handle:
        return handle.read()


def check_no_ui_symbols():
    failures = []
    for folder in ('include', 'src'):
        base = os.path.join(ROOT, folder)
        for dirpath, _, filenames in os.walk(base):
            # ── src/libs/ 是「能力」，不是「语言」 ──
            #
            # 铁律一约束的是**核心**：`src/` 与 `include/` 下的语言层不许
            # 认识界面。系统库（托盘、文件关联）本来就该调 Win32——它们
            # 正是「能力挡在 VM 外面」那条设计的产物。
            #
            # 但这条豁免不能宽到「src/libs/ 随便写」：托盘库里出现
            # `HWND` 是对的（它就是通知区域图标），而出现某个具体 GUI
            # 框架的类型（`View` / `Painter` / `Theme`）仍然是越界——那会
            # 让 AiPy 绑死在一个界面上，与「能力可插拔」矛盾。
            #
            # 所以这里不是放行，是**换一套判据**：见 check_library_boundary。
            rel_dir = os.path.relpath(dirpath, ROOT).replace('\\', '/')
            if rel_dir == 'src/libs' or rel_dir.startswith('src/libs/'):
                continue
            for name in sorted(filenames):
                if not name.endswith(('.h', '.cpp')):
                    continue
                path = os.path.join(dirpath, name)
                rel = os.path.relpath(path, ROOT).replace('\\', '/')
                in_block = False
                for number, line in enumerate(read(path).splitlines(), 1):
                    stripped = line.strip()
                    if in_block:
                        if '*/' in stripped:
                            in_block = False
                        continue
                    if BLOCK_COMMENT_START.match(line):
                        in_block = '*/' not in stripped
                        continue
                    # 行尾注释之前的部分才参与符号扫描
                    code = stripped.split('//')[0]
                    if not code:
                        continue
                    match = UI_SYMBOL_RE.search(code)
                    if match:
                        failures.append('%s:%d: 出现界面符号 %r -> %s'
                                        % (rel, number, match.group(0), code))
    return failures


# 系统库里允许出现的界面/外壳类型：它们就是 Win32 外壳 API 本身。
#
# `HWND` 是窗口句柄，`CreateWindowExW` 建的那个东西是**消息循环的载体**，
# 不是界面框架。托盘库需要它，因为 `Shell_NotifyIcon` 的回调必须挂在
# 一个窗口上——这是 Windows 的机制，不是我们选了某个 GUI 框架。
LIBRARY_ALLOWED_SYMBOLS = {
    'HWND', 'HDC', 'HBITMAP', 'HBRUSH', 'COLORREF', 'Point', 'Rect', 'Color',
}

# 系统库里仍然禁止的：具体 GUI 框架的概念。出现它们说明有人把某个框架
# 拖进了 AiPy，而那条边界（能力可插拔）正是铁律一要保的东西。
LIBRARY_FORBIDDEN_SYMBOLS = {'View', 'Window', 'Widget', 'Painter', 'Surface',
                             'Renderer', 'Layout', 'Theme'}

# ── `ui` 是唯一一处刻意的例外，判据不是「哪个目录」而是「谁定义这套名字」 ──
#
# 上面那条禁止的是「把**别人的**框架拖进 AiPy」：`#include "AiUI/ui.h"` 或者
# 照抄一个 `View` 类，都会让 AiPy 跟着那个框架的版本走。
#
# `src/libs/ui/` 不共享任何外部代码——它自己定义 View/Window/Painter，就像
# `src/libs/json/` 自己定义 JSON 值一样。它是**能力**，身份与 fs / os / threading
# 相同：不 import 就不进产物，核心 `include/` 与 `src/` 顶层一行都没变。
#
# 所以这里不是放宽检查，而是把判据换成**方向性**的：库可以自己定义界面类型，
# 但不许 include 任何外部界面框架的头。后者由 check_no_pyui_include 与下面
# 的 FORBIDDEN_FRAMEWORK_INCLUDE 一起守。
SELF_DEFINED_UI_LIBRARY = 'src/libs/ui'

# 任何系统库（含 ui）都不许 include 这些：它们是「别人的框架」。
FORBIDDEN_FRAMEWORK_INCLUDES = (
    'AiUI/', 'pyui/', 'PyUI/', 'Qt', 'wx/', 'gtk', 'gtkmm', 'imgui',
)


def check_library_boundary():
    """`src/libs/` 可以用 Win32 外壳 API，但不许绑死某个 GUI 框架。

    `src/libs/ui/` 例外：它自己**定义**界面类型（那是这个库的全部内容），
    但仍然不许 include 外部框架的头——判据见 SELF_DEFINED_UI_LIBRARY。
    """
    failures = []
    base = os.path.join(ROOT, 'src', 'libs')
    if not os.path.isdir(base):
        return failures
    for dirpath, dirs, filenames in os.walk(base):
        # `third_party/` 是冻结的上游源码树（目前只有 7-Zip）。它不属于
        # 本项目，扫描它只会把上游的 `Window` / `Registry` 之类误报成本项目
        # 越界——那会让「升级 7-Zip」变成「先改上游代码」。
        dirs[:] = [d for d in dirs if d != 'third_party']
        rel_dir = os.path.relpath(dirpath, ROOT).replace('\\', '/')
        owns_ui_names = (rel_dir == SELF_DEFINED_UI_LIBRARY or
                         rel_dir.startswith(SELF_DEFINED_UI_LIBRARY + '/'))
        for name in sorted(filenames):
            if not name.endswith(('.h', '.cpp')):
                continue
            path = os.path.join(dirpath, name)
            rel = os.path.relpath(path, ROOT).replace('\\', '/')
            in_block = False
            for number, line in enumerate(read(path).splitlines(), 1):
                stripped = line.strip()
                if in_block:
                    if '*/' in stripped:
                        in_block = False
                    continue
                if BLOCK_COMMENT_START.match(line):
                    in_block = '*/' not in stripped
                    continue
                code = stripped.split('//')[0]
                if not code:
                    continue
                # 外部框架的 include 一律禁止——包括 ui 自己。
                include = INCLUDE_RE.match(code)
                if include:
                    for bad in FORBIDDEN_FRAMEWORK_INCLUDES:
                        if include.group(1).startswith(bad):
                            failures.append(
                                '%s:%d: 系统库 include 了外部界面框架 %r -> %s'
                                % (rel, number, include.group(1), code))
                if owns_ui_names:
                    continue
                for token in LIBRARY_FORBIDDEN_SYMBOLS:
                    if re.search(r'\b%s\b' % token, code):
                        failures.append(
                            '%s:%d: 系统库出现 GUI 框架符号 %r -> %s'
                            % (rel, number, token, code))
    return failures


def check_host_is_opaque():
    path = os.path.join(ROOT, 'include', 'aipy', 'types.h')
    if not os.path.isfile(path):
        return ['include/aipy/types.h 不见了：Host 的定义没地方找了']
    text = read(path)
    if not re.search(r'using\s+Host\s*=\s*void\s*\*', text):
        return ['include/aipy/types.h: Host 不再是 void*，'
                'AiPy 开始「认识」某种具体宿主类型了']
    return []


def check_no_pyui_include():
    failures = []
    for folder in ('include', 'src', 'tests'):
        base = os.path.join(ROOT, folder)
        for dirpath, _, filenames in os.walk(base):
            for name in sorted(filenames):
                if not name.endswith(('.h', '.cpp')):
                    continue
                path = os.path.join(dirpath, name)
                rel = os.path.relpath(path, ROOT).replace('\\', '/')
                for name_included in INCLUDE_RE.findall(read(path)):
                    if name_included.startswith('pyui/'):
                        failures.append('%s: include 了 %s'
                                        % (rel, name_included))
    return failures

# ── 「每个控件都是自绘的」──
#
# `ui` 的全部价值在于外观可定制。一旦某个控件用系统原生控件（`BUTTON` /
# `EDIT` / `STATIC` 窗口类），它就会带上系统的配色、字体、高 DPI 缩放行为，
# 而且没法用 `on_paint` 改——一个这样的控件就足以让「统一外观」不成立。
#
# 判据是「`ui` 的源码里只出现一个窗口类，而且那个类名是本库自己的」。
# 这条不能用「跑起来看有没有原生控件」验：原生控件外观在不同 Windows 版本
# 上不同，测试里没法定量。静态判据在这里恰好更准。
#
# 为什么允许 `CreateWindowExW` 本身：那是**一个**顶层窗口，是消息循环的
# 载体（`native_win32.cpp` 的 `kWindowClass`）。禁的是用它去建系统控件。
def check_ui_is_self_drawn():
    base = os.path.join(ROOT, 'src', 'libs', 'ui')
    if not os.path.isdir(base):
        return []
    failures = []
    # 系统预定义的控件窗口类。值是「为什么禁」。
    native_classes = {
        'BUTTON': '按钮必须是自绘的（否则无法 on_paint）',
        'EDIT': '输入框必须是自绘的（否则无法 on_paint）',
        'STATIC': '文本必须是自绘的（否则无法 on_paint）',
        'COMBOBOX': '下拉框必须是自绘的',
        'LISTBOX': '列表必须是自绘的',
        'SCROLLBAR': '滚动条必须是自绘的',
        'PROGRESS': '进度条必须是自绘的',
        'TRACKBAR': '滑块必须是自绘的',
        'TAB': '标签页必须是自绘的',
        'TOOLBAR': '工具栏必须是自绘的',
        'REBAR': '工具条必须是自绘的',
        'MENU': '菜单必须是自绘的',
        'RICHEDIT': '富文本必须是自绘的',
        'HTML': '网页控件一律不许（它还会拖进 mshtml）',
    }
    class_re = re.compile(
        r'\bL?"(' + '|'.join(native_classes) + r')(?:CLASS|_CLASS)?[A-Za-z0-9_]*"')
    for dirpath, _, filenames in os.walk(base):
        for name in sorted(filenames):
            if not name.endswith(('.h', '.cpp')):
                continue
            path = os.path.join(dirpath, name)
            rel = os.path.relpath(path, ROOT).replace('\\', '/')
            for number, line in enumerate(read(path).splitlines(), 1):
                code = line.split('//')[0]
                if not code:
                    continue
                match = class_re.search(code)
                if not match:
                    continue
                failures.append(
                    '%s:%d: 用了系统原生控件类 %r —— %s'
                    % (rel, number, match.group(1),
                       native_classes[match.group(1)]))
    return failures


def main():
    failures = []
    for check in (check_no_ui_symbols, check_library_boundary,
                  check_host_is_opaque, check_no_pyui_include,
                  check_ui_is_self_drawn):
        failures.extend(check())
    if failures:
        for line in failures:
            print('aipy-layers: %s' % line, file=sys.stderr)
        print('aipy-layers: %d 处越界' % len(failures), file=sys.stderr)
        return 1
    print('aipy-layers OK: 核心无界面符号，系统库只用 Win32 外壳 API，'
          'Host 是不透明 void*，ui 的控件全部自绘')
    return 0


if __name__ == '__main__':
    sys.exit(main())
