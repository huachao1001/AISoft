"""工具栏图标必须与原版 AiZip 一一对应。

── 为什么值得单独一条 ──
图标错了不会报错、也不会让功能失效：按钮文字是对的，点了也确实执行。唯一
的症状是「看起来不一样」，而那句话没法直接翻译成 bug。我实际踩到过两次，
两次都是**码点**错了（`extract` 与 `extract-all` 写反），而不是名字错了
——数字看着都像，翻一眼源码很难发现。

所以判据钉在**码点**上，对着原版 `AiUI/src/os/windows/icon_windows.cpp`
的 `glyphFor` 表。改这张表或原版那张表时两边要一起改，这条测试就会红，
提示「你动的是对齐关系」。

除此之外还验两件「看起来像对齐、其实不是」的事：
  · 图标尺寸与内边距（原版 `makeButtonSpec`：iconSize=18、padX=12）
  · 「添加文件夹」不能是彩色位图（原版是单色字形）
"""

import ui

import src.main as main_module


# 原版 `AiUI::IconId` → 码点（摘自 AiUI/src/os/windows/icon_windows.cpp）。
# 键是 AiZip 工具栏上那个按钮的 id，值是 (图标名, 期望码点)。
EXPECTED = (
    ("btnRefresh", "refresh", 0xE72C),      # kRefresh
    ("btnExtractSel", "extract", 0xE8DE),   # kExtract
    ("btnExtractAll", "extract-all", 0xE896),  # kExtractAll
    ("btnAdd", "add", 0xE710),              # kAdd
    ("btnAddFolder", "folder-outline", 0xE8B7),  # kFolder
    ("btnDelete", "delete", 0xE74D),        # kTrash
    ("btnExport", "save", 0xE74E),          # kSave
)


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def codepoint_of(name):
    """图标名 → 系统字形码点；走矢量（码点 0）时返回 0。"""
    return ui.icon(name).codepoint


def main():
    app = main_module.AiZipApp()

    print("── 图标码点与原版一致 ──")
    for button_id, icon_name, want in EXPECTED:
        got = codepoint_of(icon_name)
        check(button_id + " (" + icon_name + ")", got, want)

    print("── 「添加文件夹」必须是字形，不是彩色位图 ──")
    # `folder` 会向 shell 要多色黄色位图（列表行里对），而工具栏在原版里是
    # 单色的。判据看 source：`glyph` 是字形，`bitmap` 就是那张彩色图标。
    check("folder-outline source", ui.icon("folder-outline").source, "glyph")
    check("folder source", ui.icon("folder").source, "bitmap")

    print("── 按钮的内边距与图标尺寸 ──")
    # 原版 `makeButtonSpec`：iconSize=18、padX=12。内边距小一档时按钮看着
    # 「挤」，而它与文字的对齐感是一条整体印象，逐项看很难指出来。
    for button_id, _icon, _code in EXPECTED:
        button = app.root.find(button_id)
        if button is None:
            check(button_id + " exists", False, True)
            continue
        check(button_id + " icon_size", button.icon_size, 18)
        check(button_id + " paddingLeft", button.padding_left, 12)
        check(button_id + " paddingRight", button.padding_right, 12)

    app.shutdown()
    print("done")


main()
