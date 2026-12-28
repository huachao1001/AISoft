"""launch 模块自检：动作解析与目标名计算。

── 为什么这些值得单独验 ──
它们是右键菜单与命令行之间的**全部契约**。一个「a.tar.gz → a.tar」的主名
错误会让解压目录多一层，而画面上一切正常；一个扩展名漏进表会让「解压到
此处」对某个常见格式不出现，用户只会觉得「这个程序有时不认我的文件」。
"""

import src.core.launch as launch


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def main():
    print("── extension ──")
    check("zip", launch.extension("C:\\a\\b.zip"), ".zip")
    check("upper", launch.extension("a.7Z"), ".7z")
    check("tar.gz", launch.extension("a.tar.gz"), ".gz")
    check("none", launch.extension("readme"), "")
    check("dotfile", launch.extension(".hidden"), "")

    print("── is_archive ──")
    check("zip", launch.is_archive("a.zip"), True)
    check("7z upper", launch.is_archive("A.7Z"), True)
    check("tar.gz", launch.is_archive("x.tar.gz"), True)
    check("txt", launch.is_archive("a.txt"), False)
    check("noext", launch.is_archive("archive"), False)

    print("── file_stem ──")
    check("plain", launch.file_stem("C:\\d\\a.7z"), "a")
    check("tar.gz", launch.file_stem("a.tar.gz"), "a")
    check("tar.bz2", launch.file_stem("a.tar.bz2"), "a")
    check("nested dots", launch.file_stem("a.b.txt"), "a.b")
    check("no ext", launch.file_stem("readme"), "readme")

    print("── base_name / parent_dir ──")
    check("base", launch.base_name("C:\\d\\e\\f.txt"), "f.txt")
    check("base trailing", launch.base_name("C:\\d\\e\\"), "e")
    check("parent", launch.parent_dir("C:/d/e/f.txt"), "C:/d/e")
    check("parent root", launch.parent_dir("f.txt"), "")

    print("── compress_target_name ──")
    check("single file", launch.compress_target_name(["C:\\d\\a.txt"]), "a")
    check("single dir", launch.compress_target_name(["C:\\d\\photos"]), "photos")
    # 多选取父目录名：用第一个文件名会让用户以为只压了那一个。
    check("multi", launch.compress_target_name(
        ["C:\\work\\a.txt", "C:\\work\\b.txt"]), "work")
    check("empty", launch.compress_target_name([]), "archive")

    print("── extract_folder_name ──")
    check("7z", launch.extract_folder_name("C:\\d\\pkg.7z"), "pkg")
    check("tar.gz", launch.extract_folder_name("C:\\d\\pkg.tar.gz"), "pkg")

    print("── parse_args ──")
    result = launch.parse_args(["aizip.exe", "-extract-here", "C:\\a.7z"])
    check("here action", result[0], "-extract-here")
    check("here paths", result[1], ["C:\\a.7z"])
    check("here explicit", result[2], True)

    result = launch.parse_args(["aizip.exe", "-compress", "a.txt", "b.txt"])
    check("compress action", result[0], "-compress")
    check("compress count", len(result[1]), 2)
    check("compress explicit", result[2], True)

    # 没开关时按后缀推断：资源管理器双击就是这样传的。
    #
    # ── 为什么这条要同时验 explicit ──
    # 推断出来的 `-extract` 语义是「打开看看」，不是「现在解压」。只验
    # `result[0]` 的话，一个把两者混成一件事的实现照样通过，而它的症状是
    # 「双击压缩包反而弹出解压对话框」——那是用户第一眼就会遇到的问题。
    result = launch.parse_args(["aizip.exe", "C:\\x.zip"])
    check("inferred extract", result[0], "-extract")
    check("inferred not explicit", result[2], False)
    result = launch.parse_args(["aizip.exe", "C:\\x.txt"])
    check("inferred none", result[0], "")
    check("none not explicit", result[2], False)

    # 多个开关：取第一个（与原版一致，可预测）。
    result = launch.parse_args(["aizip.exe", "-compress", "-extract", "a.txt"])
    check("first wins", result[0], "-compress")

    # 大写开关也认。
    result = launch.parse_args(["aizip.exe", "-EXTRACT", "a.7z"])
    check("case insensitive", result[0], "-extract")
    check("case explicit", result[2], True)

    print("done")


main()
