"""util 模块的自检：格式化与包内路径折叠。"""

import src.util as util


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


print("── format_size ──")
check("0", util.format_size(0), "0 B")
check("1023", util.format_size(1023), "1023 B")
check("1024", util.format_size(1024), "1 KB")
check("1536", util.format_size(1536), "1.5 KB")
check("10240", util.format_size(10240), "10 KB")
check("1048576", util.format_size(1048576), "1 MB")
check("1500000", util.format_size(1500000), "1.43 MB")
check("gig", util.format_size(2 * 1024 * 1024 * 1024), "2 GB")

print("── format_ratio ──")
check("zero", util.format_ratio(0, 0), "")
check("half", util.format_ratio(50, 100), "50%")
check("all", util.format_ratio(100, 100), "100%")

print("── format_time ──")
check("epoch", util.format_time(0), "")
check("1970", util.format_time(1), "1970-01-01 00:00")
# 2026-12-02 00:00 UTC
check("2026", util.format_time(1796169600000), "2026-12-02 00:00")
# 闰日：2024-02-29 00:00 UTC
check("leap", util.format_time(1709164800000), "2024-02-29 00:00")
# 2000-03-01（世纪闰年之后的边界）
check("century", util.format_time(951868800000), "2000-03-01 00:00")

print("── civil_from_days ──")
check("day0", util.civil_from_days(0), (1970, 1, 1))
check("day1", util.civil_from_days(1), (1970, 1, 2))
check("neg", util.civil_from_days(-1), (1969, 12, 31))
check("leapday", util.civil_from_days(59), (1970, 3, 1))
check("y2024", util.civil_from_days(19723), (2024, 1, 1))

print("── archive paths ──")
check("parent root", util.archive_parent("a.txt"), "")
check("parent nested", util.archive_parent("a/b/c.txt"), "a/b")
check("name root", util.archive_name("a.txt"), "a.txt")
check("name nested", util.archive_name("a/b/c.txt"), "c.txt")
check("join root", util.archive_join_dir("", "x"), "x")
check("join nested", util.archive_join_dir("a", "x"), "a/x")

print("── strip_top_dir ──")
entries = [
    {"path": "foo/", "is_dir": True, "size": 0},
    {"path": "foo/a.txt", "is_dir": False, "size": 5},
    {"path": "foo/b.txt", "is_dir": False, "size": 6},
]
top, stripped = util.strip_top_dir(entries)
check("top name", top, "foo")
check("stripped count", len(stripped), 2)
check("stripped path", stripped[0]["path"], "a.txt")

flat = [
    {"path": "a.txt", "is_dir": False, "size": 5},
    {"path": "b.txt", "is_dir": False, "size": 6},
]
top2, stripped2 = util.strip_top_dir(flat)
check("flat top", top2, "")
check("flat count", len(stripped2), 2)

mixed = [
    {"path": "foo/a.txt", "is_dir": False, "size": 5},
    {"path": "bar/b.txt", "is_dir": False, "size": 6},
]
top3, _ = util.strip_top_dir(mixed)
check("mixed top", top3, "")

print("── children_of ──")
tree = [
    {"path": "docs/", "is_dir": True, "size": 0, "pack_size": 0,
     "encrypted": False, "mtime": 0, "crc": 0, "has_crc": False, "method": ""},
    {"path": "docs/a.txt", "is_dir": False, "size": 5, "pack_size": 3,
     "encrypted": False, "mtime": 0, "crc": 0, "has_crc": False, "method": ""},
    {"path": "docs/deep/b.txt", "is_dir": False, "size": 6, "pack_size": 4,
     "encrypted": False, "mtime": 0, "crc": 0, "has_crc": False, "method": ""},
    {"path": "top.txt", "is_dir": False, "size": 7, "pack_size": 5,
     "encrypted": False, "mtime": 0, "crc": 0, "has_crc": False, "method": ""},
]
root = util.children_of(tree, "")
check("root count", len(root), 2)
check("root dir first", root[0]["path"], "docs")
check("root dir is_dir", root[0]["is_dir"], True)
check("root file", root[1]["path"], "top.txt")

docs = util.children_of(tree, "docs")
check("docs count", len(docs), 2)
check("docs a", docs[0]["path"], "a.txt")
# deep/ 没有目录条目，必须从 docs/deep/b.txt 推断出来。
check("docs deep inferred", docs[1]["path"], "deep")
check("docs deep is_dir", docs[1]["is_dir"], True)

print("── all_directories ──")
# ── 为什么这一条单独验 ──
#
# 真实压缩包通常**不写目录条目**：`a/b/c.txt` 只是一条文件记录，`a/` 与
# `a/b/` 一个条目都没有。左侧树早先只筛 `is_dir`，于是这种包里树里只剩
# 根节点——而右边列表点进去明明有子目录，两处对不上。
#
# 判据是「只有文件条目时也能推全每一级」，所以这份输入里一条目录都没有。
files_only = [
    {"path": "a/b/c.txt", "is_dir": False, "size": 1, "pack_size": 1,
     "encrypted": False, "mtime": 0, "crc": 0, "has_crc": False, "method": ""},
    {"path": "a/top.txt", "is_dir": False, "size": 1, "pack_size": 1,
     "encrypted": False, "mtime": 0, "crc": 0, "has_crc": False, "method": ""},
    {"path": "x/y/z.txt", "is_dir": False, "size": 1, "pack_size": 1,
     "encrypted": False, "mtime": 0, "crc": 0, "has_crc": False, "method": ""},
    {"path": "root.txt", "is_dir": False, "size": 1, "pack_size": 1,
     "encrypted": False, "mtime": 0, "crc": 0, "has_crc": False, "method": ""},
]
dirs = util.all_directories(files_only)
check("dirs from files only", dirs, ["a", "a/b", "x", "x/y"])
# 一条目录都没有时也不能返回空——那正是「树只有根」的样子。
check("dirs non empty", len(dirs) > 0, True)

# 空目录条目本身也必须在（否则它会从树里消失）。
with_empty = files_only + [
    {"path": "empty/", "is_dir": True, "size": 0, "pack_size": 0,
     "encrypted": False, "mtime": 0, "crc": 0, "has_crc": False, "method": ""},
]
check("empty dir kept", "empty" in util.all_directories(with_empty), True)

print("── node_depth ──")
check("depth root", util.node_depth(""), 0)
check("depth one", util.node_depth("a"), 1)
check("depth three", util.node_depth("a/b/c"), 3)

print("done")
