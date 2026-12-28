"""单实例与一键动作的端到端自检。

── 验的是什么 ──
1. 口令解析：`-extract-here a.7z` 这样的 argv 能被正确拆成动作 + 路径。
2. 一键压缩：真的压出一个 zip，内容与源一致。
3. 一键解压（到当前目录）：真的解出来。
4. 一键解压（到同名子目录）：目录名取主名。
5. 同名不覆盖：压第二次得到 `名字 (2).zip`。
6. 单实例互斥体：第二个进程拿不到。
"""

import os.path

import src.core.util as util
from src.core.kernelapi import Kernel

import src.main as main_module
import src.core.launch as launch
from src.system.startup import unique_path, drain_forwarded


def write_text(path, text):
    handle = open(path, "w", "utf-8")
    handle.write(text)
    handle.close()


def read_text(path):
    handle = open(path, "r", "utf-8")
    text = handle.read()
    handle.close()
    return text


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def build_source(root):
    src = os.path.join(root, "quickfiles")
    if not os.path.isdir(src):
        os.makedirs(src)
    write_text(os.path.join(src, "one.txt"), "one\n")
    write_text(os.path.join(src, "two.txt"), "two\n")
    return src


def main():
    root = os.path.join(os.path.getcwd(), "fixture_quick")
    if not os.path.isdir(root):
        os.makedirs(root)
    src = build_source(root)

    print("── unique_path ──")
    plain = os.path.join(root, "nothere.zip")
    check("free name", unique_path(plain), plain)
    taken = os.path.join(root, "exists.zip")
    write_text(taken, "x")
    second = unique_path(taken)
    print("     second:", second)
    check("suffixed", second.endswith("(2).zip"), True)

    app = main_module.AiZipApp()

    print("── 一键压缩（zip）──")
    app.quick_zip([src])
    produced = os.path.join(root, "quickfiles.zip")
    check("zip exists", os.path.exists(produced), True)
    check("zip opened", app.archive is not None, True)
    if app.archive is not None:
        check("format", app.archive.format_name(), "ZIP")
        names = []
        for row in app.rows:
            names.append(row["display"])
        print("     rows:", names)
        check("row count", len(app.rows), 2)

    print("── 再压一次：不覆盖 ──")
    app.quick_zip([src])
    again = os.path.join(root, "quickfiles (2).zip")
    check("second zip exists", os.path.exists(again), True)

    print("── 一键解压到当前目录 ──")
    here_dir = os.path.join(root, "here")
    if not os.path.isdir(here_dir):
        os.makedirs(here_dir)
    # 把包复制进一个干净目录，解压到「包所在目录」。
    target_zip = os.path.join(here_dir, "pkg.zip")
    copy_file(produced, target_zip)
    app.close_archive()
    app.extract_here(target_zip)
    # 包内有 quickfiles/ 顶层，所以解出来是 here/quickfiles/one.txt
    unpacked = os.path.join(here_dir, "quickfiles", "one.txt")
    check("extract_here file", os.path.exists(unpacked), True)
    if os.path.exists(unpacked):
        check("extract_here content", read_text(unpacked).strip(), "one")

    print("── 一键解压到同名子目录 ──")
    folder_dir = os.path.join(root, "folder")
    if not os.path.isdir(folder_dir):
        os.makedirs(folder_dir)
    target_zip2 = os.path.join(folder_dir, "mypkg.zip")
    copy_file(produced, target_zip2)
    app.close_archive()
    app.extract_to_folder(target_zip2)
    # 目录名取主名 mypkg，里面是包内结构 quickfiles/
    nested = os.path.join(folder_dir, "mypkg", "quickfiles", "two.txt")
    check("extract_to_folder file", os.path.exists(nested), True)

    print("── 单实例互斥体 ──")
    import os.dll
    state1 = os.dll.mutex("aizip-selftest-mutex")
    check("first acquire", state1, 1)
    state2 = os.dll.mutex("aizip-selftest-mutex")
    check("same process again", state2, 0)
    released = os.dll.mutex_release("aizip-selftest-mutex")
    check("released", released, True)

    print("── 动作分发 ──")
    result = launch.parse_args(["aizip.exe", "-extract-to-folder", "C:\\a\\pkg.7z"])
    check("action", result[0], "-extract-to-folder")
    check("folder name", launch.extract_folder_name(result[1][0]), "pkg")

    # ── 主窗口开着时，转发来的请求必须被执行 ──
    #
    # 用户报的是「点了爱压压缩没反应」。右键每次都起一个新进程，第二个进程
    # 抢不到单实例锁，就把请求写进收件箱退出——而收件箱早先**只在启动阶段
    # 被读过一次**。所以主窗口开着时（最常见的情形）请求永远躺在那儿。
    #
    # 判据：写进收件箱 → 调一次 drain_forwarded → 磁盘上真的出现产物。
    print("── 转发请求被执行 ──")
    import src.system.instance as instance
    forwarded_root = os.path.join(root, "forwarded")
    if not os.path.isdir(forwarded_root):
        os.makedirs(forwarded_root)
    forward_src = os.path.join(forwarded_root, "fwd.txt")
    write_text(forward_src, "forwarded\n")
    # 先清掉可能残留的请求，免得别的用例干扰。
    instance.drain()
    forwarded = instance.forward(launch.ACTION_QUICK_ZIP, [forward_src], True)
    check("forward written", forwarded, True)
    drain_forwarded(app)
    forward_zip = os.path.join(forwarded_root, "fwd.zip")
    check("forwarded zip produced", os.path.exists(forward_zip), True)
    # 读过之后收件箱必须是空的（否则会反复执行同一个请求）。
    check("inbox drained", len(instance.drain()), 0)

    app.shutdown()
    print("done")


def copy_file(source, target):
    handle = open(source, "rb")
    data = handle.read()
    handle.close()
    out = open(target, "wb")
    out.write(data)
    out.close()


main()
