"""包内条目名的代码页解码：GBK 包不能变 U+FFFD，UTF-8 包也不能被改坏。

── 这条自检在防什么 ──

ZIP 只在名字确实是 UTF-8 时才置 flag 0x800。没置标志的名字由 7-Zip 按
`CP_OEMCP` 解释。Windows 一旦打开「Beta: 使用 Unicode UTF-8 提供全球语言
支持」，`CP_OEMCP` 就变成 65001，于是**GBK 名字被当成 UTF-8 解**，非法字节
全部退化成 `U+FFFD`——用户看到的就是一片乱码。

两种包必须同时正确，这才是这条自检的全部意义：

| 夹具 | 字节 | flag 0x800 | 谁产生的 |
|---|---|---|---|
| `gbk.zip` | GBK | 无 | WinRAR / 旧工具 / 老系统 |
| `utf8_nomark.zip` | UTF-8 | 无 | 开了 UTF-8 Beta 的 Windows 资源管理器 |

**只修前者、或者只修后者的方案都是错的。** 例如「一律按 936 解」能让 gbk
通过，却会让 utf8_nomark 变成乱码。内核的做法是「先按默认解，出现 U+FFFD
才用 locale 原生代码页重解，取坏字符更少的那次」，两份夹具因此都过。

── 为什么真值写在夹具文件里 ──

本语言没有 struct / zlib，手工拼 zip 的结构不现实。所以由 `run_tests.py`
用 CPython 造这两份包，并把期望名字另存一份 `want.txt`，这里读它来比。
"""

import os.path

from src.core.kernelapi import Kernel

# (夹具名, 说明)
FIXTURES = (
    ("gbk.zip", "GBK 编码、无 UTF-8 标志"),
    ("utf8_nomark.zip", "UTF-8 编码、无 UTF-8 标志"),
)

EXPECTED = (
    "中文文件名.txt",
    "测试目录/内部文件.txt",
)

REPLACEMENT = "\ufffd"


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def main():
    root = os.path.join(os.path.getcwd(), "fixture_codepage")
    if not os.path.isdir(root):
        os.makedirs(root)

    kernel = Kernel("")
    if not kernel.loaded:
        print("  FAIL 内核没加载: " + kernel.error())
        return

    failed = 0
    try:
        for name, note in FIXTURES:
            path = os.path.join(root, name)
            if not os.path.exists(path):
                print("  FAIL 缺少夹具 " + name)
                failed = failed + 1
                continue
            print("── " + name + "（" + note + "）──")
            archive = kernel.open(path, "")
            if archive is None:
                print("  FAIL 打不开: " + kernel.error())
                failed = failed + 1
                continue
            try:
                paths = []
                for entry in archive.entries():
                    paths.append(entry["path"])
                check(name + " 条目数", len(paths), len(EXPECTED))
                for want in EXPECTED:
                    hit = paths.count(want)
                    check(name + " 含 " + want, hit, 1)
                # 逐字符找替换符：哪怕名字「差不多对」，混进一个 U+FFFD
                # 也是解码错了，界面上一眼就能看出来。
                bad = 0
                for text in paths:
                    for ch in text:
                        if ch == REPLACEMENT:
                            bad = bad + 1
                check(name + " 无替换符", bad, 0)
                if len(paths) != len(EXPECTED) or bad != 0:
                    failed = failed + 1
            finally:
                archive.close()
    finally:
        kernel.close()

    print("")
    print("失败 " + str(failed))
    if failed != 0:
        print("FAIL")


main()
