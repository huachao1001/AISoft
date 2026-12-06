#!/usr/bin/env python3
"""`src/libs/os_registry` 的基础测试：读写往返 + 失败约定 + 只读不造键 + 按需。

── 这个库没有 CPython 对应物 ──

`winreg` 是 CPython 的扩展模块，AiPy 没有。判据因此只能是「行为是否自洽、
副作用是否干净」：

1. **写 → 读 → 删 → 不存在**，一整条往返。
2. **`exists` 不造键**：只读就是只读。用 `RegCreateKeyExW` 实现只读时，
   一次「查一下装过没」会把刚删掉的键重新建出来（空壳），症状是「卸载了但
   注册表里永远留着垃圾」。
3. **`read_text` 对不存在的键返回空串、不建键**——同一条理由。
4. **`delete_tree` 连子键一起删**，且删不存在的键不算失败（卸载要幂等）。
5. **失败返回可读原因**，不抛异常：安装器据此区分「要提权」与「清单写错」。
6. **函数级按需**：只调 `exists` 的产物里不该有写与删的代码。

测试只碰 `HKCU\Software\AiPy\__registry_test_*`，跑完删干净。

用法：check_os_registry.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest

# 测试用的一条键。名字刻意取得不可能与真实程序撞车，且在 `AiPy` 这一层
# 之下——删除时不会碰到别的测试留下的东西。
KEY = r'Software\AiPy\__registry_test'
OTHER = r'Software\AiPy\__registry_test_other'

ROUNDTRIP = '''import os.registry

KEY = r"%s"

# 先清干净，重复运行不积累。
os.registry.delete_tree("HKCU", KEY)
print("exists_before:" + str(os.registry.exists("HKCU", KEY)))

print("write:" + repr(os.registry.write_text("HKCU", KEY, "DisplayName", "测试应用")))
print("exists_after:" + str(os.registry.exists("HKCU", KEY)))
print("read:" + repr(os.registry.read_text("HKCU", KEY, "DisplayName")))

# 空串也是合法的值，与「值不存在」必须能分开：两者 read_text 都是空串。
print("write_empty:" + repr(os.registry.write_text("HKCU", KEY, "Empty", "")))
print("read_empty:" + repr(os.registry.read_text("HKCU", KEY, "Empty")))
print("read_missing_value:" + repr(os.registry.read_text("HKCU", KEY, "NoSuchValue")))

# 覆盖写：同一个值名不该出现两条。
print("overwrite:" + repr(os.registry.write_text("HKCU", KEY, "DisplayName", "改过")))
print("read_after:" + repr(os.registry.read_text("HKCU", KEY, "DisplayName")))

# 中文与反斜杠要原样回来（注册表值是 Unicode，转换错的话这里是乱码）。
# 这里不用 `repr` 比：AiPy 的 `repr` 不对反斜杠做转义，与 CPython 不同，
# 而那条差异与本库无关。判据改成「读回来与写进去逐字符相等」。
PATH_VALUE = r"C:\程序 文件\a.exe"
print("unicode:" + repr(os.registry.write_text("HKCU", KEY, "Path", PATH_VALUE)))
BACK = os.registry.read_text("HKCU", KEY, "Path")
print("read_unicode_same:" + str(BACK == PATH_VALUE))
print("read_unicode_len:" + str(len(BACK)))

print("delete:" + repr(os.registry.delete_tree("HKCU", KEY)))
print("exists_after_delete:" + str(os.registry.exists("HKCU", KEY)))
# 幂等：卸载时那条键可能已经被用户手动删了，第二次删不算失败。
print("delete_again:" + repr(os.registry.delete_tree("HKCU", KEY)))
''' % KEY

ROUNDTRIP_EXPECTED = '''exists_before:False
write:''
exists_after:True
read:'测试应用'
write_empty:''
read_empty:''
read_missing_value:''
overwrite:''
read_after:'改过'
unicode:''
read_unicode_same:True
read_unicode_len:13
delete:''
exists_after_delete:False
delete_again:''
'''

# 子键要一起删：卸载项那种键下面可能还有一层。
NESTED = '''import os.registry

KEY = r"%s"

os.registry.delete_tree("HKCU", KEY)
os.registry.write_text("HKCU", KEY, "Top", "1")
os.registry.write_text("HKCU", KEY + r"\\Child", "Inner", "2")
print("child_exists:" + str(os.registry.exists("HKCU", KEY + r"\\Child")))
print("read_child:" + repr(os.registry.read_text("HKCU", KEY + r"\\Child", "Inner")))
print("delete:" + repr(os.registry.delete_tree("HKCU", KEY)))
print("top_gone:" + str(os.registry.exists("HKCU", KEY)))
print("child_gone:" + str(os.registry.exists("HKCU", KEY + r"\\Child")))
''' % KEY

NESTED_EXPECTED = '''child_exists:True
read_child:'2'
delete:''
top_gone:False
child_gone:False
'''

# 只读不造键。这条是最容易实现错的：RegCreateKeyExW 拿到不存在的路径一定
# 创建，KEY_READ 权限掩码并不阻止它。
READ_ONLY = '''import os.registry

KEY = r"%s"

os.registry.delete_tree("HKCU", KEY)
print("exists:" + str(os.registry.exists("HKCU", KEY)))
print("read:" + repr(os.registry.read_text("HKCU", KEY, "Any")))
# 两次只读之后那条键必须仍然不存在。
print("exists_after_read:" + str(os.registry.exists("HKCU", KEY)))
''' % OTHER

READ_ONLY_EXPECTED = '''exists:False
read:''
exists_after_read:False
'''

# 认不出的根键要报出来，而不是静默写到别处。
BAD_ROOT = '''import os.registry

print("exists:" + str(os.registry.exists("HKXX", "Software")))
print("write_empty:" + str(os.registry.write_text("HKXX", "Software", "a", "b") == ""))
print("read:" + repr(os.registry.read_text("HKXX", "Software", "a")))
'''

BAD_ROOT_EXPECTED = '''exists:False
write_empty:False
read:''
'''


def cleanup():
    """把测试用的两条键删掉。测试脚本自己也会删，这里兜底崩溃的情形。"""
    import subprocess
    for key in (KEY, OTHER):
        subprocess.run(['reg', 'delete', r'HKCU\%s' % key, '/f'],
                       capture_output=True)


def main(argv):
    parsed = libtest.parse_args(argv, 'check_os_registry.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    scratch = tempfile.mkdtemp(prefix='aipy_registry_')
    try:
        print('── 读写往返 ──')
        cleanup()
        libtest.check_case(pcc, scratch, '写 / 读 / 覆盖 / 删', 'roundtrip',
                           ROUNDTRIP, ROUNDTRIP_EXPECTED, build_dir, lib_dir)
        cleanup()

        print()
        print('── 删整棵子树 ──')
        libtest.check_case(pcc, scratch, 'delete_tree 连子键一起删', 'nested',
                           NESTED, NESTED_EXPECTED, build_dir, lib_dir)
        cleanup()

        print()
        print('── 只读不造键 ──')
        libtest.check_case(pcc, scratch, 'exists / read_text 不留空壳',
                           'read_only', READ_ONLY, READ_ONLY_EXPECTED,
                           build_dir, lib_dir)
        cleanup()

        print()
        print('── 认不出的根键 ──')
        libtest.check_case(pcc, scratch, '不明根键返回失败而不是写别处',
                           'bad_root', BAD_ROOT, BAD_ROOT_EXPECTED,
                           build_dir, lib_dir)
        cleanup()

        print()
        print('── 函数级按需 ──')
        probes = [
            ('exists', 'import os.registry\n'
                       'print(os.registry.exists("HKCU", r"Software\\\\AiPy"))\n'),
            ('read_text', 'import os.registry\n'
                          'print(repr(os.registry.read_text("HKCU", r"Software\\\\AiPy", "x")))\n'),
            ('delete_tree', 'import os.registry\n'
                            'print(repr(os.registry.delete_tree("HKCU", r"Software\\\\AiPy\\\\__never")))\n'),
        ]
        for name, source in probes:
            script = libtest.write_script(scratch, 'only_' + name, source)
            probe = os.path.join(scratch, 'only_%s.exe' % name)
            built = libtest.build_exe(pcc, script, probe, build_dir, lib_dir)
            if built.returncode != 0:
                libtest.check('只调 %s 的探针打包' % name, False,
                              built.stderr.strip() or built.stdout.strip())
                continue
            libtest.check_linked(pcc, '只调 %s' % name, probe,
                                 [('os.registry', name)])
    finally:
        cleanup()
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('os.registry 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
