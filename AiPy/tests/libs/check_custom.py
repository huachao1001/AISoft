#!/usr/bin/env python3
"""`examples/custom/` 的自定义 pylib 示例：真的编译、打包、按需、运行。

── 这个测试守的是什么 ──

「第三方能加自己的 pylib」是设计理念第二条的一半。它退化时不会报错：

* 示例里的 C++ 编译不过（改了一个头文件路径、漏了一个宏）——示例就变成
  一篇读起来像代码的散文；
* 注册宏变了但示例没跟，脚本 `import custom` 打包失败；
* 按需链接退化成整库，只调 `greet` 的产物里也装进了 `shout`。

三条都只能靠真的编译 + 真的打包 + 读注册节来验。所以这个测试故意不复用
`libtest.check_examples`：那个函数假设示例是纯 `.py`，而这里的示例自带
C++ 源码（铁律八对这一个目录的豁免，判据就是本文件）。

── 为什么断言的是「恰好」而不是「包含」 ──

只调 `greet` 时产物里必须**恰好**是 `custom.greet`。断言「包含 greet」在
整库链接时也成立——而那正是要防的退化。

用法：check_custom.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest


# 两个函数都用到。
USE_BOTH = '''import custom

print(custom.greet("AiPy"))
print(custom.shout("hello"))
'''

BOTH_EXPECTED = 'Hello, AiPy!\nHELLO!\n'

# 只调 greet：shout 的 obj 不该被抽出。
ONLY_GREET = '''import custom

print(custom.greet("solo"))
'''


def read_text(path):
    with open(path, encoding='utf-8', errors='replace') as handle:
        return handle.read()


def main(argv):
    parsed = libtest.parse_args(argv, 'check_custom.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    archive = libtest.check_module_available(pcc, 'custom', lib_dir)
    if archive is None:
        return 2

    scratch = tempfile.mkdtemp(prefix='aipy_custom_')
    try:
        print('── 自定义库：两个函数都能调 ──')
        exe = libtest.check_case(pcc, scratch, 'greet 与 shout', 'both',
                                 USE_BOTH, BOTH_EXPECTED, build_dir, lib_dir)
        if exe:
            libtest.check_linked(pcc, '两个函数都用到了', exe,
                                 [('custom', 'greet'), ('custom', 'shout')])

        print()
        print('── 函数级按需：只调 greet ──')
        #
        # 这一条是这个测试的核心。示例库与系统库同构，所以如果这里的
        # 按需坏了，用户照着示例写的库也会坏——而症状只是产物偏大。
        probe = libtest.check_case(pcc, scratch, '只调 greet', 'only_greet',
                                   ONLY_GREET, 'Hello, solo!\n',
                                   build_dir, lib_dir)
        if probe:
            libtest.check_linked(pcc, 'shout 没有进产物', probe,
                                 [('custom', 'greet')])

        print()
        print('── 参数不足不报错 ──')
        #
        # 库层用返回值表达失败。这条在示例里是「照着抄也抄对」的关键：
        # 用户第一次写库时最容易抛异常，而抛异常会中断整个脚本。
        libtest.check_case(
            pcc, scratch, '少传参数有默认值', 'missing_args',
            'import custom\n'
            'print(custom.greet())\n'
            'print(custom.shout())\n',
            'Hello, world!\n!\n', build_dir, lib_dir)

        print()
        print('── 示例本身 ──')
        source = os.path.join(libtest.EXAMPLES, 'custom', 'use_custom.py')
        if not os.path.isfile(source):
            libtest.check('examples/custom/use_custom.py 存在', False, source)
        else:
            out_dir = os.path.join(scratch, 'examples')
            os.makedirs(out_dir, exist_ok=True)
            app = os.path.join(out_dir, 'use_custom.exe')
            built = libtest.build_exe(pcc, source, app, build_dir, lib_dir)
            if built.returncode != 0:
                libtest.check('use_custom.py 打包', False,
                              built.stderr.strip() or built.stdout.strip())
            else:
                code, out, err = libtest.run_exe(app)
                expected_lines = [
                    'Hello, AiPy!',
                    'Hello, world!',
                    'Hello, world! / 长度 13',
                    'HELLO!',
                    '!',
                    '自检通过: 4 / 4',
                ]
                missing = [line for line in expected_lines if line not in out]
                libtest.check('use_custom.exe 的 %d 条关键输出'
                              % len(expected_lines),
                              code == 0 and not missing,
                              'rc=%d 未找到 %r 错误 %r'
                              % (code, missing, err.strip()))

        print()
        print('── C++ 源码就位（铁律八的豁免必须有实物） ──')
        #
        # 豁免不能只有一句注释：没有这些文件，这个目录就退回成「一个普通
        # 的 .py 示例」，而「怎么加自己的库」这件事就没有样板了。
        source_dir = os.path.join(libtest.EXAMPLES, 'custom', 'src')
        required = ['module.cpp', 'fn_greet.cpp', 'fn_shout.cpp']
        missing = [name for name in required
                   if not os.path.isfile(os.path.join(source_dir, name))]
        libtest.check('examples/custom/src/ 有三个源文件', not missing,
                      '缺 %r' % missing)

        # 每个导出函数必须单独一个编译单元：这是按需链接的前提，也是这套
        # 标准对库作者唯一的额外要求。写成「一个 .cpp 里两行宏」功能照样
        # 对，所以只能静态断言。
        sources = sorted(name for name in os.listdir(source_dir)
                         if name.startswith('fn_') and name.endswith('.cpp'))
        registrations = []
        for name in sources:
            registrations.extend(
                line.strip() for line in
                read_text(os.path.join(source_dir, name)).splitlines()
                if line.strip().startswith('AIPY_PYLIB_FUNCTION(custom,'))
        libtest.check('两个函数各占一个 .cpp（%d 个文件里 %d 条注册）'
                      % (len(sources), len(registrations)),
                      len(sources) == 2 and len(registrations) == 2,
                      '%r' % (registrations,))
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('自定义 pylib 示例测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
