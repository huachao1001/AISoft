# archive7z 示例：建包、列条目、解压，三件事各一段。
#
# 演示 `src/libs/archive7z`。它把完整的 7-Zip 内核静态链进产物，所以
# 支持 ZIP / 7Z / TAR / GZ / TAR.GZ / RAR / CAB / ISO … 的解压，以及
# ZIP / 7Z / TAR / GZ / TAR.GZ 的打包。
#
#   dist\pcc.exe --exe examples\archive7z\roundtrip.py demo.exe ^
#       --build-dir build --lib-dir build
#
# ── 为什么每件事都显式 end/close ──
#
# 会话与包都持有系统资源（文件句柄、7-Zip 的 handler）。脚本忘了 close 时
# 句柄对象被回收会兜底释放一次，但那是「兜底」——它发生在垃圾回收那一刻，
# 而 Windows 的共享模式会让「删掉这个包」「再打开一次」在那之前都失败。
import archive7z
import os
import os.path


def prepare(dir_path):
    if not os.path.isdir(dir_path):
        os.makedirs(dir_path)
    handle = open(dir_path + "\\a.txt", "w")
    handle.write("first file\n")
    handle.close()
    handle = open(dir_path + "\\b.txt", "w")
    handle.write("second file\n")
    handle.close()


def compress_one(sources, target, format_name):
    """建一个包，把进度打完。返回 True / False。

    ── 为什么只在「进度变了」时打印 ──
    step 的粒度是「推进一步」，小文件会连着几十轮返回同一个 done。每轮都
    打印会把示例输出刷成上千行，而人要看的是「它确实在动」。这个循环同时
    是界面刷新点：真实产品在这里 update 进度框，而不是 print。
    """
    session = archive7z.begin_compress(sources, target)
    if session == None:
        print("无法开始压缩: " + archive7z.error())
        return False
    session.set_format(format_name)
    session.set_level(5)
    shown = -1
    while True:
        progress = session.step()
        if progress["status"] != "running":
            break
        if progress["done"] != shown:
            shown = progress["done"]
            print("  压缩中 " + str(progress["done"]) + "/" + str(progress["total"]))
    print("压缩结果: " + progress["status"])
    session.end()
    return progress["status"] == "done"


def list_entries(path):
    """打开一个包，把条目列出来。"""
    pack = archive7z.open(path)
    if pack == None:
        print("打不开: " + archive7z.error())
        return False
    print("格式: " + pack.format_name)
    print("条目数: " + str(pack.count()))
    # 公共顶层目录：整包都在一个目录下时就是那个名字，否则空串。
    print("顶层目录: " + pack.single_top_dir)
    total = 0
    for item in pack.entries():
        # 路径里的分隔符已经统一成 `/`——那是包内路径，不是磁盘路径。
        print("  " + item["path"] + "  " + str(item["size"]) + " bytes")
        total = total + item["size"]
    print("合计: " + str(total))
    pack.close()
    return True


def extract_all(path, target):
    """解到一个目录，逐轮打进度。"""
    pack = archive7z.open(path)
    if pack == None:
        print("打不开: " + archive7z.error())
        return False
    session = pack.extract(target, None)
    if session == None:
        print("无法开始解压: " + archive7z.error())
        pack.close()
        return False
    while True:
        progress = session.step()
        if progress["status"] != "running":
            break
    print("解压结果: " + progress["status"])
    print("跳过: " + str(session.skipped))
    print("密码错误: " + str(session.wrong_password))
    session.end()
    pack.close()
    return progress["status"] == "done"


def run():
    print("内核版本: " + archive7z.version())
    # 扩展名判据在打开之前就能回答——界面用它决定值不值得尝试打开。
    print("是压缩包(.zip): " + str(archive7z.is_archive_path("x.zip")))
    print("是压缩包(.txt): " + str(archive7z.is_archive_path("x.txt")))

    base = os.path.join(os.path.getcwd(), "archive7z_demo")
    prepare(base + "\\src")

    sources = [base + "\\src\\a.txt", base + "\\src\\b.txt"]

    zip_path = base + "\\demo.zip"
    if not compress_one(sources, zip_path, "zip"):
        return
    print("zip 大小 > 0: " + str(os.path.getsize(zip_path) > 0))

    list_entries(zip_path)

    if not extract_all(zip_path, base + "\\out"):
        return
    handle = open(base + "\\out\\a.txt", "r")
    print("解出的第一行: " + handle.readline().strip())
    handle.close()


run()
