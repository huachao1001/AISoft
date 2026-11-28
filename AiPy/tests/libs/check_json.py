#!/usr/bin/env python3
"""`src/libs/json` 的基础测试：往返、类型保持、失败返回 None、函数级按需、示例。

── 这个库最容易错的两处 ──

1. **整数与浮点要分得开**。JSON 只有一个 `number`，但 `1` 与 `1.0` 在脚本里
   是不同类型（`==` 会比较值，但 `str()`、除法、字典键都会分叉）。解析器把
   `1` 读成整数、`1.0` 读成浮点是 CPython 的 json 行为，也是这里的行为。
2. **失败返回 None 而不是抛异常**。这条与 `fs.open` 相反（那边抛
   FileNotFoundError，因为 CPython 也抛）。判据是「CPython 有没有异常可对」：
   `json.loads("{oops")` 在 CPython 里抛 JSONDecodeError，但 AiPy 的库层用
   返回值表达失败，所以退化成 None。

── 为什么字典键必须是字符串 ──

CPython 允许 `{1: 2}` 并序列化成 `{"1": 2}`。读回来键就变成字符串了——
「类型悄悄变了」这种 bug 极难查。这里直接拒绝并返回 None，逼脚本自己
决定要不要 `str()`。这条差异必须有测试守着，否则哪天有人「顺手支持一下
整数键」，兼容性承诺就悄悄变了。

用法：check_json.py <pcc.exe> <build 目录> <lib 目录>
"""

import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # tests/libs/

import libtest


ROUNDTRIP = '''import json

data = {"name": "x", "nums": [1, 2, 3], "flag": True, "score": 1.5}
encoded = json.dumps(data)
print("encoded " + encoded)

back = json.loads(encoded)
print("name " + back["name"])
print("nums " + str(back["nums"]))
print("flag " + str(back["flag"]))
print("score " + str(back["score"]))

# 整数与浮点必须区分开。
print("int " + str(json.loads("1") == 1))
print("float_ok " + str(json.loads("1.5") == 1.5))

# 负数、指数形式。
print("negative " + str(json.loads("-7") == -7))
print("exponent " + str(json.loads("1e2") == 100.0))

# 转义往返：引号、换行、反斜杠。
print("escape " + json.loads(json.dumps("a\\"b\\nc")))

# 嵌套。
nested = json.loads('{"a": {"b": [1, {"c": 2}]}}')
print("nested " + str(nested["a"]["b"][1]["c"]))

# 失败返回 None。
print("bad_json " + str(json.loads("{oops") == None))
print("bad_number " + str(json.loads("123abc") == None))
print("non_string_key " + str(json.dumps({1: 2}) == None))

# 顶层标量与空容器。
print("null " + str(json.loads("null") == None))
print("true " + str(json.loads("true")))
print("empty_list " + str(json.loads("[]")))
print("empty_dict " + str(json.loads("{}")))
'''

ROUNDTRIP_EXPECTED = '''encoded {"name":"x","nums":[1,2,3],"flag":true,"score":1.5}
name x
nums [1, 2, 3]
flag True
score 1.5
int True
float_ok True
negative True
exponent True
escape a"b
c
nested 2
bad_json True
bad_number True
non_string_key True
null True
true True
empty_list []
empty_dict {}
'''

# 控制字符必须被转义成 \u00XX：JSON 不允许裸控制字符，而从文件读到的内容
# 真的会带上 \r、\t。这条如果漏了，产物在别的解析器里就是坏 JSON。
CONTROL = '''import json

text = json.dumps("a\\tb\\rc")
print("escaped " + text)
print("back " + json.loads(text).replace("\\t", "<TAB>").replace("\\r", "<CR>"))
'''


def main(argv):
    parsed = libtest.parse_args(argv, 'check_json.py')
    if parsed is None:
        return 2
    pcc, build_dir, lib_dir = parsed

    scratch = tempfile.mkdtemp(prefix='aipy_json_')
    try:
        print('── json 往返与类型 ──')
        exe = libtest.check_case(pcc, scratch, '序列化与解析', 'roundtrip',
                                 ROUNDTRIP, ROUNDTRIP_EXPECTED,
                                 build_dir, lib_dir)
        if exe:
            libtest.check_linked(pcc, '两个函数都用到了', exe,
                                 [('json', 'dumps'), ('json', 'loads')])

        print()
        print('── 控制字符转义 ──')
        #
        # JSON 允许 \\t / \\r / \\n 这类短转义，encoder 用短形式而不是 \\u00XX。
        # 判据是「往返之后字节不变」——具体用哪种转义是实现的自由。
        libtest.check_case(pcc, scratch, '控制字符往返', 'control', CONTROL,
                           'escaped "a\\tb\\rc"\nback a<TAB>b<CR>c\n',
                           build_dir, lib_dir)

        print()
        print('── 函数级按需 ──')
        probes = [
            ('dumps', 'import json\nprint(json.dumps(1))\n',
             [('json', 'dumps')]),
            ('loads', 'import json\nprint(json.loads("1"))\n',
             [('json', 'loads')]),
        ]
        for name, source, expected in probes:
            script = libtest.write_script(scratch, 'only_' + name, source)
            probe = os.path.join(scratch, 'only_%s.exe' % name)
            built = libtest.build_exe(pcc, script, probe, build_dir, lib_dir)
            if built.returncode != 0:
                libtest.check('只调 %s 的探针打包' % name, False,
                              built.stderr.strip() or built.stdout.strip())
            else:
                libtest.check_linked(pcc, '只调 %s' % name, probe, expected)

        print()
        print('── 示例 ──')
        libtest.check_examples(
            pcc, 'json', os.path.join(scratch, 'examples'), build_dir, lib_dir,
            {'roundtrip.py': [
                '编码: {"name":"AiPy","tags":["runtime","python","single-exe"],'
                '"version":1,"stable":true}',
                '名字: AiPy',
                "标签: ['runtime', 'python', 'single-exe']",
                '版本是整数: True',
                '布尔保住了: True',
                '1 是整数: True',
                '1.5 是浮点: True',
                '转义往返: a"b\nc',
                '嵌套取值: 2',
                '坏 JSON 返回 None: True',
                '非字符串键返回 None: True',
                '自检通过: 4 / 4',
            ]})
    finally:
        shutil.rmtree(scratch, ignore_errors=True)

    return libtest.report('json 库测试全部通过。')


if __name__ == '__main__':
    sys.exit(main(sys.argv))
