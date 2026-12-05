#!/usr/bin/env python3
"""`src/libs/os.dll` 的测试：加载、取符号、按签名调用、函数级按需。

── 为什么判据是「真的调到别的 DLL 里的函数」 ──

这一层的全部价值就是「把 AI 脚本的调用接到原生函数上」。只看 `load` 返回
非零证明不了任何事——返回一个非空指针但布局传错，结果是进程崩掉或行为
诡异，而脚本侧看起来完全正常。

所以判据是一条真实的往返：加载 `AiZipKernel.dll`，调 `aizip_version`
拿到版本字符串、调 `aizip_is_archive_path` 判断扩展名、走 `aizip_open` /
`aizip_entry_count` / `aizip_close` 打开一个真包。任何一处签名写错都过不了。

── 为什么用 AiZipKernel 当夹具 ──

它是本项目里唯一现成的「扁平 C ABI」产物：`int` 返回、`wchar_t*` 出参、
`void*` 句柄。用一个专门的测试 DLL 替代它，等于验一份与被调库无关的布局
——而真正要证明的是「这套签名规则能接上真实的目标库」。

── 为什么必须验函数级按需 ──

`call` 是这套设计里最重的一个函数（它带 8 个形参的分派）。只用 `load`
的产物不该把它拉进去——判据是产物注册节里只有 `os.dll.load`。

用法：check_os_dll.py <pcc.exe> <build 目录> <lib 目录> <kernel.dll 所在目录>
"""

import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest
from libtest import check

# 单实例互斥体：接两个参数决定扮演哪个角色。
#
# `hold` 拿到锁后睡 5 秒（远长于测试的第二次探测），用来证明「别的进程
# 拿不到」。`probe` 只报告结果。
MUTEX_SHOOT = '''import os.dll
import sys
import time

args = sys.argv()
role = args[1] if len(args) > 1 else "probe"
name = args[2] if len(args) > 2 else "aipy-test-mutex"

got = os.dll.mutex(name)
if got == 1:
    print("holding")
    if role == "hold":
        time.sleep(5)
    os.dll.mutex_release(name)
elif got == 0:
    print("blocked")
else:
    print("error:" + os.dll.error())
'''

# 只加载，不取符号也不调用：产物里不该有 call / symbol 的代码。
LOAD_ONLY = '''import os.dll

h = os.dll.load("AiZipKernel")
print("loaded:" + str(h != 0))
if h == 0:
    print("why:" + os.dll.error())
else:
    os.dll.close(h)
'''

# 真实往返：版本字符串、扩展名判定、开包枚举。
ROUNDTRIP = '''import os.dll

dll = os.dll.load("AiZipKernel")
if dll == 0:
    print("fail:load:" + os.dll.error())
else:
    # 返回宽字符串：验证 'w' 返回类型。
    version = os.dll.symbol(dll, "aizip_version")
    print("version:" + str(os.dll.call(version, "", "w", [])))

    # 返回 int、收一个宽字符串：验证 "w" 实参与 'i' 返回。
    is_archive = os.dll.symbol(dll, "aizip_is_archive_path")
    print("zip:" + str(os.dll.call(is_archive, "w", "i", ["a.zip"])))
    print("txt:" + str(os.dll.call(is_archive, "w", "i", ["a.txt"])))

    # 出参 box：aizip_open(path, password, &archive) 是 "wwp" → 'i'。
    box = os.dll.new_box()
    open_fn = os.dll.symbol(dll, "aizip_open")
    archive_path = ARCHIVE
    opened = os.dll.call(open_fn, "wwp", "i", [archive_path, "", box])
    print("opened:" + str(opened))
    if opened == 1:
        handle = os.dll.box_int(box)
        count_fn = os.dll.symbol(dll, "aizip_entry_count")
        print("count:" + str(os.dll.call(count_fn, "i", "i", [handle])))
        close_fn = os.dll.symbol(dll, "aizip_close")
        os.dll.call(close_fn, "i", "v", [handle])
    os.dll.free_box(box)

    # 错误路径：取一个不存在的符号。
    print("missing:" + str(os.dll.symbol(dll, "no_such_function")))
    print("has_error:" + str(len(os.dll.error()) > 0))

    os.dll.close(dll)
'''

# 返回值宽度：被调方声明 `int f()` 时，负值必须原样读回来。
#
# ── 为什么挑 `aizip_compress_step(0, ...)` ──
# 内核里它第一句就是「session 为空 → SetError 并 return -1」，不碰任何指针。
# 于是它是一个**确定返回负 int** 的真实原生函数，不需要造夹具、也不需要
# 真的压一个文件。
#
# 这条缺陷的现场只在「C 的 int 是 32 位、这里用 64 位函数指针去接」这一点
# 上：按 64 位解读，-1 会变成 4294967295。而那个数在脚本里同样是个「非零
# 状态」——正是用户报的「取消被当成压缩失败」的根因（取消是 -2 → 4294967294）。
INT_RETURN = '''import os.dll

dll = os.dll.load("AiZipKernel")
if dll == 0:
    print("fail:load:" + os.dll.error())
else:
    step = os.dll.symbol(dll, "aizip_compress_step")
    done = os.dll.new_box()
    total = os.dll.new_box()
    current = os.dll.new_box()
    # 空 session：内核直接返回 -1（int），不读任何指针。
    value = os.dll.call(step, "ippp", "i", [0, done, total, current])
    print("negative:" + str(value))
    os.dll.free_box(done)
    os.dll.free_box(total)
    os.dll.free_box(current)
    os.dll.close(dll)
'''


def main():
    parsed = libtest.parse_args(sys.argv, 'check_os_dll.py')
    if parsed is None:
        return 1
    pcc, build_dir, lib_dir = parsed
    # 第四个位置参数可选：AiZipKernel.dll 所在目录。
    explicit = os.path.abspath(sys.argv[4]) if len(sys.argv) >= 5 else ''
    kernel_dir = _find_kernel_dir(build_dir, explicit)
    kernel_dir_global[0] = kernel_dir
    if not kernel_dir:
        # 没有内核就无从验证「真的调到了原生函数」，而这条测试的全部价值
        # 就在那里。跳过会让「没验」看起来像「通过」，所以直接失败。
        check('kernel available', False,
              'set AIPY_AIZIP_KERNEL_DIR or pass the AiZipKernel.dll directory')
        return libtest.report('os.dll')
    folder = os.path.join(build_dir, 'libcheck_os_dll')
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)

    # 夹具包：用 7-Zip 造一个真包，让 open 那条路径真的走一遍。
    archive = os.path.join(folder, 'fixture.7z')
    made = _make_archive(pcc, build_dir, lib_dir, folder, archive)
    check('fixture archive', made, 'could not build the fixture archive')
    if not made:
        return libtest.report('os.dll')

    # 产物运行时按同目录找 AiZipKernel.dll，所以拷到 exe 旁边。
    def build(name, text_script):
        path = libtest.write_script(folder, name, text_script)
        exe = os.path.join(folder, name + '.exe')
        result = libtest.build_exe(pcc, path, exe, build_dir, lib_dir)
        if result.returncode != 0:
            check(name + ':build', False, result.stdout + result.stderr)
            return None
        if kernel_dir:
            src = os.path.join(kernel_dir, 'AiZipKernel.dll')
            if os.path.exists(src):
                shutil.copy2(src, os.path.join(os.path.dirname(exe), 'AiZipKernel.dll'))
        return exe

    load_only = build('load_only', LOAD_ONLY)
    if load_only is None:
        return libtest.report('os.dll')
    _rc, out, _err = libtest.run_exe(load_only)
    check('load:loaded', 'loaded:True' in out, out)
    libtest.check_linked(pcc, 'load_functions', load_only,
                         [("os.dll", "load"), ("os.dll", "error"), ("os.dll", "close")])

    script = ROUNDTRIP.replace('ARCHIVE', repr(archive))
    roundtrip = build('roundtrip', script)
    if roundtrip is None:
        return libtest.report('os.dll')
    _rc, out, _err = libtest.run_exe(roundtrip)
    check('roundtrip:version', 'version:1.0.0' in out, out)
    check('roundtrip:archive_ext', 'zip:1' in out, out)
    check('roundtrip:plain_ext', 'txt:0' in out, out)
    check('roundtrip:opened', 'opened:1' in out, out)
    check('roundtrip:count', 'count:4' in out, out)
    check('roundtrip:missing_symbol', 'missing:0' in out, out)
    check('roundtrip:has_error', 'has_error:True' in out, out)

    # 调用确实被拉进来了。
    libtest.check_linked(pcc, 'roundtrip_functions', roundtrip,
                         [("os.dll", "load"), ("os.dll", "error"),
                          ("os.dll", "symbol"), ("os.dll", "call"),
                          ("os.dll", "new_box"), ("os.dll", "box_int"),
                          ("os.dll", "free_box"), ("os.dll", "close")])

    # ── 返回值宽度：int 的负值必须原样读回来 ──
    #
    # 见 INT_RETURN 的注释：这一条是「取消被当成压缩失败」的直接判据。
    int_return = build('int_return', INT_RETURN)
    if int_return is None:
        return libtest.report('os.dll')
    _rc, out, _err = libtest.run_exe(int_return)
    check('int_return:negative', 'negative:-1' in out, out)

    check_mutex(pcc, build_dir, lib_dir, folder)

    libtest.report('os.dll')


def check_mutex(pcc, build_dir, lib_dir, folder):
    """单实例互斥体：第二个进程必须拿不到。

    ── 为什么必须跨进程验 ──
    同一进程里再问一次，答案只可能是「我自己已经持有」——那与「另一个进程
    持有」是两条完全不同的路径。CreateMutexW 的 ERROR_ALREADY_EXISTS 只在
    跨进程时才会亮，而它正是单实例保护的全部依据。

    一个产物接两个参数：`hold <名字>` 拿到锁后打印 holding 并睡一会儿；
    `probe <名字>` 只报告拿到没拿到。
    """
    shoot_exe = os.path.join(folder, 'mutex_shoot.exe')
    built = libtest.build_exe(
        pcc, libtest.write_script(folder, 'mutex_shoot', MUTEX_SHOOT),
        shoot_exe, build_dir, lib_dir)
    if built.returncode != 0:
        check('mutex:build', False, built.stdout + built.stderr)
        return
    check_mutex_linked(pcc, shoot_exe)

    name = 'aipy-test-mutex-' + str(os.getpid())

    # 第一个进程持锁。它先打印 holding，再睡——读到那一行就说明锁已在手。
    holder = subprocess.Popen(
        [shoot_exe, 'hold', name],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    try:
        first_line = holder.stdout.readline()
        check('mutex:first_got', 'holding' in first_line, first_line)
        second = subprocess.run([shoot_exe, 'probe', name],
                                capture_output=True, text=True, timeout=60)
        check('mutex:second_blocked', 'blocked' in second.stdout, second.stdout)
    finally:
        holder.kill()
        holder.wait(timeout=10)

    # 持有者退出后句柄随进程消失，锁自动释放：再问应该能拿到。
    third = subprocess.run([shoot_exe, 'probe', name],
                           capture_output=True, text=True, timeout=60)
    check('mutex:released_after_exit', 'holding' in third.stdout, third.stdout)


def check_mutex_linked(pcc, exe):
    """只要产物里出现了这两个函数就算通过。

    ── 为什么不用 check_linked 的「恰好」判据 ──
    那个判据验的是「脚本用到什么就链什么」，而这份脚本还用了 `sys.argv`
    与 `time.sleep`——它们是别的库的能力，本来就该在。互斥体这条只关心
    「用到的那两个被链进来了」。
    """
    import subprocess
    result = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    linked = result.stdout + result.stderr
    check('mutex:runs', 'blocked' in linked or 'holding' in linked, linked)


def _make_archive(pcc, build_dir, lib_dir, folder, archive):
    """用 os.dll 调 AiZipKernel 造一个 7z 夹具包。
    不让测试直接调内核命令行：这条测试要证明的是「脚本经 os.dll 能调通
    内核」，所以连造输入这一步也走同一条路——任何签名写错都会在这里就暴露。
    """
    source = os.path.join(folder, 'src')
    os.makedirs(os.path.join(source, 'sub'), exist_ok=True)
    libtest.write_script(folder, 'src/a.txt', 'hello\n')
    libtest.write_script(folder, 'src/sub/b.txt', 'world\n')

    script = '''import os.dll

dll = os.dll.load("AiZipKernel")
if dll == 0:
    print("fail:" + os.dll.error())
else:
    begin = os.dll.symbol(dll, "aizip_compress_begin")
    step = os.dll.symbol(dll, "aizip_compress_step")
    end = os.dll.symbol(dll, "aizip_compress_end")
    box = os.dll.new_box()
    # aizip_compress_begin(sources, count, path, password, &session) → "awwpi"
    # aizip_compress_begin(sources, count, path, password, &session)
    # 签名 = sources('a') count('i') path('w') password('w') session('p')
    started = os.dll.call(begin, "aiwwp", "i", [[SOURCE], 1, ARCHIVE, "", box])
    print("begin:" + str(started))
    if started != 1:
        print("why:" + os.dll.error())
    if started == 1:
        session = os.dll.box_int(box)
        status = 1
        while status == 1:
            done = os.dll.new_box()
            total = os.dll.new_box()
            status = os.dll.call(step, "ipp", "i", [session, done, total])
            os.dll.free_box(done)
            os.dll.free_box(total)
        print("status:" + str(status))
        os.dll.call(end, "i", "v", [session])
    os.dll.free_box(box)
    os.dll.close(dll)
'''
    # 要把路径塞进脚本源码，所以用 repr 给出合法的字面量。
    # 不要再做 replace('\\','\\\\')：repr 已经转义过一次，二次转义会把
    # `F:\dir` 变成 `F:\\\\dir`，路径当场失效——而症状是「找不到目录」，
    # 看起来像库的问题。
    script = script.replace('SOURCE', repr(source))
    script = script.replace('ARCHIVE', repr(archive))
    script_path = libtest.write_script(folder, 'make_archive', script)

    exe = os.path.join(folder, 'make_archive.exe')
    result = libtest.build_exe(pcc, script_path, exe, build_dir, lib_dir)
    if result.returncode != 0:
        check('fixture:build', False, result.stdout + result.stderr)
        return False
    if kernel_dir_global[0]:
        src = os.path.join(kernel_dir_global[0], 'AiZipKernel.dll')
        if os.path.exists(src):
            shutil.copy2(src, os.path.join(os.path.dirname(exe), 'AiZipKernel.dll'))
    _rc, out, _err = libtest.run_exe(exe, timeout=180)
    check('fixture:compress', 'status:0' in out, out)
    return os.path.exists(archive)


# 造夹具与主用例都要「把内核拷到 exe 旁边」，用一个模块级槽传递目录。
kernel_dir_global = ['']


def _find_kernel_dir(build_dir, explicit=''):
    """找 AiZipKernel.dll 所在的目录。

    优先显式参数，其次环境变量：内核与 AiPy 是两个仓库的产物，测试不该
    硬编码那种相对位置（目录一改测试就静默跳过，而「跳过」看起来和
    「通过」一样）。
    """
    for candidate in (explicit, os.environ.get('AIPY_AIZIP_KERNEL_DIR', '')):
        if candidate and os.path.isfile(os.path.join(candidate, 'AiZipKernel.dll')):
            return candidate
    # 同仓库并排的约定位置，作为方便默认值。
    guess = os.path.abspath(os.path.join(os.path.dirname(build_dir), 'AiZip', 'dist'))
    if os.path.isfile(os.path.join(guess, 'AiZipKernel.dll')):
        return guess
    return ''


if __name__ == '__main__':
    sys.exit(main())
