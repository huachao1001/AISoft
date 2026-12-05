"""验证 `ui.icon()` 读回来的像素与图标文件里的原始像素逐通道一致。

── 为什么必须验像素 ──
`icon.source == "bitmap"` 与 `icon.transparent` 在红蓝对调时**全部成立**：
宽度对、alpha 对、透明区对，只有颜色错。所以它们证明不了这件事，而颜色
恰恰是用户唯一会看见的东西。

── 真值从哪来 ──
本语言解不了 ico / png，所以真值由 `run_tests.py`（CPython）解出来写成
`fixture_pixel.txt`，格式是一行 `x,y,R,G,B,A`。这里只负责读它、再问
`ui.icon()` 要同一个点，逐通道比。

── 为什么用 `aizip.ico` 而不是某张测试图 ──
它本来就要打包进产物（`assets/aizip.ico` 是这个应用的图标），所以这条
自检不需要额外资源，也不会为了测试多打一份文件进 exe。

一个 WIC PRGBA ⇄ GDI+ PARGB 错配的实现会让 R 与 B 互换——这正是这次要
钉住的那个缺陷。
"""
import os
import os.path
import ui

ICON_NAME = "aizip.ico"
FIXTURE = "fixture_pixel.txt"


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def read_fixture():
    here = os.path.dirname(os.path.abspath(__file__))
    path = os.path.join(here, FIXTURE)
    if not os.path.isfile(path):
        return None
    handle = open(path, "r")
    text = handle.read()
    handle.close()
    parts = text.strip().split(",")
    if len(parts) != 6:
        return None
    return (int(parts[0]), int(parts[1]), int(parts[2]), int(parts[3]),
            int(parts[4]), int(parts[5]))


def main():
    expected = read_fixture()
    if expected is None:
        print("  FAIL missing " + FIXTURE + " (run_tests.py should create it)")
        return

    icon = ui.icon(ICON_NAME)
    check("loaded", icon is not None, True)
    if icon is None:
        return
    check("source", icon.source, "bitmap")

    x = expected[0]
    y = expected[1]
    pixel = icon.pixel(x, y)
    check("pixel readable", pixel is not None, True)
    if pixel is None:
        return

    red = (pixel >> 16) & 0xFF
    green = (pixel >> 8) & 0xFF
    blue = pixel & 0xFF
    alpha = (pixel >> 24) & 0xFF
    print("     icon.pixel(" + str(x) + "," + str(y) + ") = " + str(red) +
          "," + str(green) + "," + str(blue) + "," + str(alpha))
    print("     icon file says      = " + str(expected[2]) + "," +
          str(expected[3]) + "," + str(expected[4]) + "," + str(expected[5]))
    check("R", red, expected[2])
    check("G", green, expected[3])
    check("B", blue, expected[4])
    check("A", alpha, expected[5])
    print("done")


main()
