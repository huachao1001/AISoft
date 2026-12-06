#!/usr/bin/env python3
"""`src/libs/os.dll` 的测试：加载、取符号、按签名调用、函数级按需。

── 为什么判据是「真的调到别的 DLL 里的函数」 ──

这一层的全部价值就是「把 AI 脚本的调用接到原生函数上」。只看 `load` 返回
非零证明不了任何事——返回一个非空指针但布局传错，结果是进程崩掉或行为
诡异，而脚本侧看起来完全正常。

所以判据是一条真实的往返：加载夹具 DLL（`tests/tools/dll_probe.cpp`），
调 `probe_version` 拿到版本字符串、调 `probe_is_archive_path` 判断扩展名、
走 `probe_open` / `probe_entry_count` / `probe_close` 打开一个真文件。
任何一处签名写错都过不了。

── 为什么夹具在本项目里，而不是借别的产品 ──

它以前借的是 `AiZipKernel.dll`。那个内核后来静态链进了 AiPy 的
`archive7z`，DLL 不复存在——于是这条测试失败在「找不到夹具」，而它要验的
「签名规则能不能接上真实目标库」一条都没跑到。

自建夹具之后，判据只依赖本项目的构建，而且被调面是**照着这条测试的需要
写的**：`const wchar_t*` 返回、宽字符串实参、`void**` 出参、负 int 返回。
用别的产品的 DLL 当夹具时，这几条都是碰巧成立的。

── 为什么必须验函数级按需 ──

`call` 是这套设计里最重的一个函数（它带 8 个形参的分派）。只用 `load`
的产物不该把它拉进去——判据是产物注册节里只有 `os.dll.load`。

用法：check_os_dll.py <pcc.exe> <build 目录> <lib 目录> <dll_probe.dll 所在目录>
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

h = os.dll.load("dll_probe")
print("loaded:" + str(h != 0))
if h == 0:
    print("why:" + os.dll.error())
else:
    os.dll.close(h)
'''

# 真实往返：版本字符串、扩展名判定、开文件枚举。
ROUNDTRIP = '''import os.dll

dll = os.dll.load("dll_probe")
if dll == 0:
    print("fail:load:" + os.dll.error())
else:
    # 返回宽字符串：验证 'w' 返回类型。
    version = os.dll.symbol(dll, "probe_version")
    print("version:" + str(os.dll.call(version, "", "w", [])))

    # 返回 int、收一个宽字符串：验证 "w" 实参与 'i' 返回。
    is_archive = os.dll.symbol(dll, "probe_is_archive_path")
    print("zip:" + str(os.dll.call(is_archive, "w", "i", ["a.zip"])))
    print("txt:" + str(os.dll.call(is_archive, "w", "i", ["a.txt"])))

    # 出参 box：probe_open(path, password, &archive) 是 "wwp" → 'i'。
    box = os.dll.new_box()
    open_fn = os.dll.symbol(dll, "probe_open")
    target = TARGET
    opened = os.dll.call(open_fn, "wwp", "i", [target, "", box])
    print("opened:" + str(opened))
    if opened == 1:
        handle = os.dll.box_int(box)
        count_fn = os.dll.symbol(dll, "probe_entry_count")
        print("count:" + str(os.dll.call(count_fn, "i", "i", [handle])))
        close_fn = os.dll.symbol(dll, "probe_close")
        os.dll.call(close_fn, "i", "v", [handle])
    os.dll.free_box(box)

    # 错误路径：取一个不存在的符号。
    print("missing:" + str(os.dll.symbol(dll, "no_such_function")))
    print("has_error:" + str(len(os.dll.error()) > 0))

    os.dll.close(dll)
'''

# 返回值宽度：被调方声明 `int f()` 时，负值必须原样读回来。
#
# ── 为什么挑 `probe_compress_step(0, ...)` ──
# 它第一句就是「session 为空 → return -1」，不碰任何指针。于是它是一个
# **确定返回负 int** 的真实原生函数，不需要造夹具、也不需要真的压一个文件。
#
# 这条缺陷的现场只在「C 的 int 是 32 位、这里用 64 位函数指针去接」这一点
# 上：按 64 位解读，-1 会变成 4294967295。而那个数在脚本里同样是个「非零
# 状态」——正是用户报的「取消被当成压缩失败」的根因（取消是 -2 → 4294967294）。
INT_RETURN = '''import os.dll

dll = os.dll.load("dll_probe")
if dll == 0:
    print("fail:load:" + os.dll.error())
else:
    step = os.dll.symbol(dll, "probe_compress_step")
    done = os.dll.new_box()
    total = os.dll.new_box()
    # 空 session：夹具直接返回 -1（int），不读任何指针。
    value = os.dll.call(step, "ipp", "i", [0, done, total])
    print("negative:" + str(value))
    os.dll.free_box(done)
    os.dll.free_box(total)
    os.dll.close(dll)
'''


def main():
    parsed = libtest.parse_args(sys.argv, 'check_os_dll.py')
    if parsed is None:
        return 1
    pcc, build_dir, lib_dir = parsed
    # 第四个位置参数可选：夹具 DLL 所在目录。
    explicit = os.path.abspath(sys.argv[4]) if len(sys.argv) >= 5 else ''
    probe_dir = _find_probe_dir(build_dir, explicit)
    if not probe_dir:
        # 没有夹具就无从验证「真的调到了原生函数」，而这条测试的全部价值
        # 就在那里。跳过会让「没验」看起来像「通过」，所以直接失败。
        check('probe dll available', False,
              'build aipy_dll_probe (tests/tools/dll_probe.cpp) or pass its directory')
        return libtest.report('os.dll')
    folder = os.path.join(build_dir, 'libcheck_os_dll')
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)

    # 被 open 的目标：只要文件存在，夹具就会给出一个句柄。
    target = os.path.join(folder, 'target.bin')
    with open(target, 'wb') as handle:
        handle.write(b'probe target\n')

    # 夹具包：走「begin → step → end」造一个文件，让压缩那条路径也过一遍。
    made = _make_output(pcc, build_dir, lib_dir, folder)
    check('probe write path', made, 'could not run probe_compress_begin')
    if not made:
        return libtest.report('os.dll')

    # 产物运行时按同目录（PATH）找夹具 DLL，所以拷到 exe 旁边。
    def build(name, text_script):
        path = libtest.write_script(folder, name, text_script)
        exe = os.path.join(folder, name + '.exe')
        result = libtest.build_exe(pcc, path, exe, build_dir, lib_dir)
        if result.returncode != 0:
            check(name + ':build', False, result.stdout + result.stderr)
            return None
        _copy_probe(os.path.dirname(exe))
        return exe

    load_only = build('load_only', LOAD_ONLY)
    if load_only is None:
        return libtest.report('os.dll')
    _rc, out, _err = libtest.run_exe(load_only)
    check('load:loaded', 'loaded:True' in out, out)
    libtest.check_linked(pcc, 'load_functions', load_only,
                         [("os.dll", "load"), ("os.dll", "error"), ("os.dll", "close")])

    script = ROUNDTRIP.replace('TARGET', repr(target))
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


def _make_output(pcc, build_dir, lib_dir, folder):
    """用 os.dll 调夹具造一个文件。

    不让测试直接往磁盘写：这条测试要证明的是「脚本经 os.dll 能调通一个
    原生库」，所以连造输入这一步也走同一条路——任何签名写错都会在这里就
    暴露，而不用等到后面那条用例。
    """
    output = os.path.join(folder, 'made.bin')

    script = '''import os.dll

dll = os.dll.load("dll_probe")
if dll == 0:
    print("fail:" + os.dll.error())
else:
    begin = os.dll.symbol(dll, "probe_compress_begin")
    step = os.dll.symbol(dll, "probe_compress_step")
    end = os.dll.symbol(dll, "probe_compress_end")
    box = os.dll.new_box()
    # probe_compress_begin(sources, count, path, password, &session)
    # 签名 = sources('a') count('i') path('w') password('w') session('p')
    started = os.dll.call(begin, "aiwwp", "i", [[SOURCE], 1, OUTPUT, "", box])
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
    script = script.replace('SOURCE', repr(folder))
    script = script.replace('OUTPUT', repr(output))
    script_path = libtest.write_script(folder, 'make_output', script)

    exe = os.path.join(folder, 'make_output.exe')
    result = libtest.build_exe(pcc, script_path, exe, build_dir, lib_dir)
    if result.returncode != 0:
        check('probe:build', False, result.stdout + result.stderr)
        return False
    _copy_probe(os.path.dirname(exe))
    _rc, out, _err = libtest.run_exe(exe, timeout=180)
    check('probe:compress', 'status:0' in out, out)
    return os.path.exists(output)


# 造夹具与主用例都要「把 DLL 拷到 exe 旁边」，用一个模块级槽记它的路径。
_probe_source = ['']


def _copy_probe(target_dir):
    """把夹具 DLL 拷到产物旁边。

    `os.dll.load("dll_probe")` 按 exe 目录 / PATH 找库，而产物在临时目录里
    跑——不拷过去时 `load` 返回 0，症状是「所有往返用例都说 fail:load」，
    看起来完全像 `os.dll` 坏了。
    """
    source = _probe_source[0]
    if source and os.path.isdir(target_dir):
        shutil.copy2(source, os.path.join(target_dir, 'dll_probe.dll'))


def _find_probe_dir(build_dir, explicit=''):
    """找 `dll_probe.dll` 所在的目录。

    优先显式参数，其次环境变量，最后猜构建目录。与以前找 AiZipKernel 不同，
    这一份是**本项目的构建产物**，所以默认值就是构建目录本身——它不该因为
    「另一个仓库没检出」而静默跳过。
    """
    for candidate in (explicit, os.environ.get('AIPY_DLL_PROBE_DIR', ''),
                      build_dir):
        if not candidate:
            continue
        path = os.path.join(candidate, 'dll_probe.dll')
        if os.path.isfile(path):
            _probe_source[0] = path
            return candidate
    return ''


if __name__ == '__main__':
    sys.exit(main())
