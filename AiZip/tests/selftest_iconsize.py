"""验证图标「取大的、缩小用」，而不是「取小的、放大用」。

── 为什么这条判据必须是尺寸而不是外观 ──
发虚在脚本层看不见（没有截图能力）。但它的**直接成因**是可测的：图标的
原生尺寸小于绘制尺寸时，GDI+ 只能插值放大，那就是糊的来源。

所以判据是：`icon.width`（原生像素）>= 控件要画的尺寸。满足它，绘制
路径就只剩下缩小或 1:1，两种都不会糊。

── 两处必须都成立 ──
1. `folder`（shell 位图）：早先固定取 32px，首页要画 96px → 放大三倍。
2. `aizip.ico`（多尺寸 ico）：早先取第 0 帧（16px，最小的那个），
   窗口图标要 32/48px → 放大。
"""
import ui

HOME_ICON_SIZE = 96
ROW_ICON_SIZE = 20
WINDOW_ICON_SIZE = 32


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def at_least(label, got, minimum):
    if got >= minimum:
        print("  ok  " + label + " = " + str(got) + " (>= " + str(minimum) + ")")
    else:
        print("  FAIL " + label + " got " + str(got) + " want >= " + str(minimum))


def main():
    print("── shell 文件夹图标 ──")
    folder = ui.icon("folder")
    check("loaded", folder is not None, True)
    if folder is not None:
        check("source", folder.source, "bitmap")
        print("     native size: " + str(folder.width) + "x" + str(folder.height))
        # 首页要画 96：原生尺寸必须够大，否则就是放大出来的糊图。
        at_least("width >= home size", folder.width, HOME_ICON_SIZE)
        # 行图标 18px 只需要缩小，天然满足；这一条守的是「别又改回取
        # 16/32 那一档」。
        at_least("width >= row size", folder.width, ROW_ICON_SIZE)

    print("── 多尺寸 ico（窗口图标）──")
    app_icon = ui.icon("aizip.ico")
    check("loaded", app_icon is not None, True)
    if app_icon is not None:
        check("source", app_icon.source, "bitmap")
        print("     native size: " + str(app_icon.width) + "x" +
              str(app_icon.height))
        # ico 里最大的那张是 256×256。取第 0 帧（16px）时这一条会红。
        at_least("width >= window icon", app_icon.width, WINDOW_ICON_SIZE)
        # 真正的判据：它必须是「大图」，不是最小的那一帧。
        at_least("width >= 48", app_icon.width, 48)

    print("── 文件图标（按扩展名）──")
    text_icon = ui.icon("file:.txt")
    check("loaded", text_icon is not None, True)
    if text_icon is not None:
        check("source", text_icon.source, "bitmap")
        print("     native size: " + str(text_icon.width) + "x" +
              str(text_icon.height))
        at_least("width >= row size", text_icon.width, ROW_ICON_SIZE)

    print("done")


main()
