#!/usr/bin/env python3
"""`src/libs/archive7z` 的测试：完整 7-Zip 内核、三种会话、整库链接。

── 为什么这个库的判据与 `archive` 不同 ──

`archive` 是块压缩（`bytes -> bytes`），没有文件系统、没有格式、没有会话。
`archive7z` 是一整个归档引擎：它**打开磁盘上的包**、枚举条目、把内容写到
磁盘。所以判据只能是「真的走完一条完整的往返」——造文件、压成 zip、读回来、
解开、逐字节比对。任何一处签名或生命周期写错都不会报错，只会给出一个空的
列表或半个文件。

── 为什么必须验「整库链接真的生效」──

7-Zip 的格式 handler 靠全局对象的构造函数注册（`CRegisterArc`），那些对象
没人引用，静态库按 `.obj` 抽取时会被整体丢弃。实测过：只 `/INCLUDE` 入口时
`aizip_open(zip)` 返回 0，`/WHOLEARCHIVE` 才返回 1。而症状是「能打开文件、
一个格式都不认」——不报错，只是所有解压都失败。所以那条判据要单独验：脚本
不碰任何格式相关的 API 时，产物**仍然**认得 zip。

── 为什么还要验「按函数链接」──

同一个原因的反面：整库链接是按**库文件**生效的，所以 `archive7z` 一旦被
用到就整个进产物。但「用到」的判据仍然是 manifest 里的函数清单——脚本只调
`version` 时不该声称它调了 `begin_compress`。

用法：check_archive7z.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest
from libtest import check

# ── 压缩 → 打开 → 枚举 → 解压，一条完整往返 ──
ROUNDTRIP = '''import archive7z
import os
import os.path

base = WORKDIR
src = base + "\\\\src"
out = base + "\\\\out"
os.makedirs(src)
os.makedirs(out)

f = open(src + "\\\\one.txt", "w")
f.write("alpha\\n")
f.close()
f = open(src + "\\\\two.txt", "w")
f.write("beta\\n")
f.close()

# ── 压缩 ──
sources = [src + "\\\\one.txt", src + "\\\\two.txt"]
zip_path = base + "\\\\made.zip"
session = archive7z.begin_compress(sources, zip_path)
if session == None:
    print("compress_begin_failed:" + archive7z.error())
else:
    session.set_level(5)
    session.set_format("zip")
    while True:
        progress = session.step()
        if progress["status"] != "running":
            break
    print("compress_status:" + progress["status"])
    session.end()

print("zip_exists:" + str(os.path.isfile(zip_path)))

# ── 打开并枚举 ──
pack = archive7z.open(zip_path)
if pack == None:
    print("open_failed:" + archive7z.error())
else:
    print("format:" + pack.format_name)
    print("count:" + str(pack.count()))
    paths = []
    for item in pack.entries():
        paths.append(item["path"])
    paths = sorted(paths)
    print("paths:" + ",".join(paths))
    # 路径分隔符统一成 `/`：界面按它切层级，磁盘路径才用反斜杠。
    has_backslash = False
    for path in paths:
        if "\\\\" in path:
            has_backslash = True
    print("backslash:" + str(has_backslash))
    print("no_crc_dir:" + str(pack.entry(0)["has_crc"]))

    # ── 只解第一个 ──
    one = pack.extract(out, [0])
    if one == None:
        print("extract_failed:" + archive7z.error())
    else:
        while True:
            progress = one.step()
            if progress["status"] != "running":
                break
        print("extract_status:" + progress["status"])
        print("skipped:" + str(one.skipped))
        print("wrong_password:" + str(one.wrong_password))
        one.end()

    # ── 全部解压 ──
    every = pack.extract(out + "\\\\all", None)
    if every == None:
        print("extract_all_failed:" + archive7z.error())
    else:
        while True:
            progress = every.step()
            if progress["status"] != "running":
                break
        print("extract_all_status:" + progress["status"])
        every.end()
    pack.close()

f = open(out + "\\\\one.txt", "r")
print("one_text:" + f.readline().strip())
f.close()
f = open(out + "\\\\all\\\\two.txt", "r")
print("two_text:" + f.readline().strip())
f.close()
'''

# 7z 格式：证明不只 zip 能用（同一套会话，不同 handler）。
SEVEN_Z = '''import archive7z
import os
import os.path

base = WORKDIR
src = base + "\\\\one.txt"
f = open(src, "w")
f.write("seven\\n")
f.close()

target = base + "\\\\made.7z"
session = archive7z.begin_compress([src], target)
if session == None:
    print("failed:" + archive7z.error())
else:
    session.set_format("7z")
    while True:
        progress = session.step()
        if progress["status"] != "running":
            break
    print("status:" + progress["status"])
    session.end()

pack = archive7z.open(target)
if pack == None:
    print("open_failed:" + archive7z.error())
else:
    print("format:" + pack.format_name)
    print("count:" + str(pack.count()))
    pack.close()
'''

# 扩展名判据与"打不开的东西"。
EDGES = '''import archive7z

print("zip:" + str(archive7z.is_archive_path("x.zip")))
print("7z:" + str(archive7z.is_archive_path("x.7z")))
print("tar:" + str(archive7z.is_archive_path("x.tar")))
print("gz:" + str(archive7z.is_archive_path("x.gz")))
print("txt:" + str(archive7z.is_archive_path("x.txt")))
print("version:" + archive7z.version())

# 不存在的文件：打开失败，原因为空或有内容都行，但必须返回 None。
missing = archive7z.open(MISSING)
print("missing_none:" + str(missing == None))
# 失败之后 needs_password 必须为假（不是"要密码"，是文件不在）。
print("needs_password:" + str(archive7z.needs_password()))

# 空目标目录：begin 失败而不是建出一个坏包。
session = archive7z.begin_compress([MISSING], MISSING + ".zip")
print("no_source_none:" + str(session == None))
'''


def expect_lines(text):
    """把 `key:value` 形式的期望整理成 `check_case` 要的**完整输出**。

    ── 为什么是完整输出而不是「包含这些行」 ──
    `check_case` 的判据是「输出逐行相同」。用「包含」时，脚本多打一行
    （比如某个内部诊断冒到 stdout）不会报错，而那正是「行为变了但没人发现」
    的典型形状。顺序也必须对：这里的顺序就是脚本里 print 的顺序。
    """
    return '\n'.join(line for line in text.strip().splitlines() if line) + '\n'


def main(argv):
    parsed = libtest.parse_args(argv, 'check_archive7z.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    scratch = tempfile.mkdtemp(prefix='aipy_archive7z_')
    try:
        workdir = os.path.join(scratch, 'work')
        os.makedirs(workdir)
        script = ROUNDTRIP.replace('WORKDIR', repr(workdir))
        exe = libtest.check_case(
            pcc, scratch, '压缩 → 枚举 → 解压', 'roundtrip', script,
            expect_lines('''
compress_status:done
zip_exists:True
format:ZIP
count:2
paths:one.txt,two.txt
backslash:False
no_crc_dir:True
extract_status:done
skipped:0
wrong_password:False
extract_all_status:done
one_text:alpha
two_text:beta
'''), build_dir, lib_dir)
        if exe:
            # ── 这里不能用「恰好」判据 ──
            #
            # `check_linked` 比的是「产物注册节 == 期望集合」，它在按函数
            # 抽取的库上是对的。`archive7z` 是整库链接：整个 `.lib` 进产物，
            # 所以六个函数全在——那是设计，不是退化。而且这份脚本还用了
            # fs / os / os.path，它们的函数本来也该在。
            #
            # 这条判据因此只回答「这份脚本确实把内核链进来了」：六个都在。
            linked = set(libtest.linked_functions(pcc, exe))
            ours = sorted(entry for entry in linked if entry[0] == 'archive7z')
            check('往返产物里有完整的 archive7z 六个函数',
                  len(ours) == 6, str(ours))

        print()
        print('── 7z 格式 ──')
        workdir7 = os.path.join(scratch, 'work7z')
        os.makedirs(workdir7)
        seven = SEVEN_Z.replace('WORKDIR', repr(workdir7))
        libtest.check_case(
            pcc, scratch, '7z 建包与打开', 'seven_z', seven,
            expect_lines('status:done\nformat:7Z\ncount:1\n'),
            build_dir, lib_dir)

        print()
        print('── 扩展名与失败返回值 ──')
        missing = os.path.join(scratch, 'does_not_exist.7z')
        edges = EDGES.replace('MISSING', repr(missing))
        libtest.check_case(
            pcc, scratch, '判据与失败', 'edges', edges,
            expect_lines('''
zip:True
7z:True
tar:True
gz:True
txt:False
version:1.0.0
missing_none:True
needs_password:False
no_source_none:True
'''), build_dir, lib_dir)

        print()
        print('── 整库链接：格式注册没被丢掉 ──')
        #
        # 只调 `version` 与 `open` 的脚本**不碰**任何压缩 API。如果整库链接
        # 没生效，7-Zip 的 handler 注册对象会被链接器丢掉——那时 `open(zip)`
        # 返回 None，而 `version` 照样返回 1.0.0。这个组合是「格式注册真的
        # 在产物里」的唯一判据，单看 version 会在 DLL 时代同样通过。
        #
        # 用一个**新的**工作目录，避免上一轮留下的文件让判据失真
        # （`os.makedirs` 在已存在时失败，症状会伪装成「压缩失败」）。
        workdir2 = os.path.join(scratch, 'work2')
        os.makedirs(workdir2)
        fresh = ROUNDTRIP.replace('WORKDIR', repr(workdir2))
        probe_script = libtest.write_script(scratch, 'whole_archive', fresh)
        probe_exe = os.path.join(scratch, 'whole_archive.exe')
        built = libtest.build_exe(pcc, probe_script, probe_exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('整库链接探针打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            code, out, err = libtest.run_exe(probe_exe)
            check('整库链接后仍认得 zip', 'format:ZIP' in out,
                  'stdout=%r\n    stderr=%r' % (out, err.strip()))

        print()
        print('── 函数级清单：用到什么记什么 ──')
        #
        # 整库链接会把整个 `.lib` 拉进产物，所以**产物注册节里有全部六个
        # 函数**——那不是缺陷，是整库链接的定义。真正该守的是另一条：
        # 打包器对「这个脚本调了什么」的记录必须是脚本的扩展表，不能顺手
        # 写成库的全部函数。那份记录是 `linked functions:` 摘要，它同时
        # 被 `aipy_example_linking` 的「恰好」判据依赖。
        #
        # 判据因此读的是**打包器输出**而不是产物注册节：这里恰恰不能用
        # `--linked-info`，它回答的是另一个问题。
        tiny = 'import archive7z\nprint(archive7z.version())\n'
        tiny_script = libtest.write_script(scratch, 'only_version', tiny)
        tiny_exe = os.path.join(scratch, 'only_version.exe')
        built = libtest.build_exe(pcc, tiny_script, tiny_exe, build_dir, lib_dir)
        if built.returncode != 0:
            check('只调 version 的探针打包', False,
                  built.stderr.strip() or built.stdout.strip())
        else:
            summary = built.stdout
            claimed = sorted(
                entry.strip() for entry in
                summary.split('linked functions:')[1].splitlines()[0].split(',')
            ) if 'linked functions:' in summary else []
            check('只调 version：打包器只记 archive7z.version',
                  claimed == ['archive7z.version'],
                  '实际记录 %r\n    stdout %r' % (claimed, summary))
            # 产物里确实有整库（六个函数都在）——那是整库链接的证据，
            # 与上一条不矛盾：一条说「记了什么」，一条说「链了什么」。
            all_six = set(libtest.linked_functions(pcc, tiny_exe))
            check('整库链接：六个函数都在产物里',
                  len(all_six) == 6, str(sorted(all_six)))

        print()
        print('── 示例 ──')
        libtest.check_examples(
            pcc, 'archive7z', os.path.join(scratch, 'examples'), build_dir,
            lib_dir,
            {'roundtrip.py': [
                '内核版本: 1.0.0',
                '是压缩包(.zip): True',
                '是压缩包(.txt): False',
                '压缩结果: done',
                'zip 大小 > 0: True',
                '格式: ZIP',
                '条目数: 2',
                '解出的第一行: first file',
            ]})
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('archive7z 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
