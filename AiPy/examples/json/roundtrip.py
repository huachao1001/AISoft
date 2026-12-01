# json 示例：把结构存成文本，再读回来。
#
# 演示 `src/libs/json`。两个函数，与 CPython 的 `json` 同名同义：
#
#   json.dumps(value)   结构 → JSON 文本
#   json.loads(text)    JSON 文本 → 结构
#
#   dist\pcc.exe --exe examples\json\roundtrip.py demo.exe ^
#       --build-dir build --lib-dir build
#
# ── 三处与 CPython 的差异（都是刻意的） ──
#
#   1. 字典键必须是字符串。CPython 允许 `{1: 2}` 并序列化成 `{"1": 2}`，
#      但读回来键就变成字符串了——那种「类型悄悄变了」的 bug 很难查，
#      所以这里直接返回 None 并报错，逼脚本自己决定要不要 str()。
#   2. 失败返回 None，不抛异常。失败原因走诊断输出（stderr）。
#   3. 数字只有整数与浮点两种，`1` 读回来是整数、`1.5` 是浮点，与 CPython
#      的 json 一致。
#
# ── 为什么按「话题」拆方法 ──
#
# 往返测试的每一步都在验一件不同的事：类型保住没有、整数与浮点分不分得开、
# 转义对不对、嵌套深不深、失败怎么表达。原先它们是顺序排下来的 print，
# 现在每题一个方法——读者不必数「第几行验的是浮点」。
from json import dumps, loads


class RoundTrip:
    def __init__(self):
        self.payload = {
            "name": "AiPy",
            "tags": ["runtime", "python", "single-exe"],
            "version": 1,
            "stable": True,
        }
        self.decoded = None

    def encode(self):
        encoded = dumps(self.payload)
        print("编码: " + encoded)
        return encoded

    def types_kept(self, encoded):
        # 读回来：类型要保住
        self.decoded = loads(encoded)
        print("名字: " + self.decoded["name"])
        print("标签: " + str(self.decoded["tags"]))
        print("版本是整数: " + str(self.decoded["version"] == 1))
        print("布尔保住了: " + str(self.decoded["stable"]))

    def number_kinds(self):
        # 整数与浮点要区分开
        print("1 是整数: " + str(loads("1") == 1))
        print("1.5 是浮点: " + str(loads("1.5") == 1.5))

    def escapes(self):
        # 转义往返：引号与换行
        tricky = "a\"b\nc"
        print("转义往返: " + loads(dumps(tricky)))

    def nesting(self):
        # 嵌套到第三层
        nested = loads('{"a": {"b": [1, {"c": 2}]}}')
        print("嵌套取值: " + str(nested["a"]["b"][1]["c"]))

    def failures(self):
        # 失败返回 None
        print("坏 JSON 返回 None: " + str(loads("{oops") == None))
        print("非字符串键返回 None: " + str(dumps({1: 2}) == None))

    def self_check(self):
        checks = []
        checks.append(self.decoded["version"] == 1)
        checks.append(self.decoded["stable"] == True)
        checks.append(loads("1.5") == 1.5)
        checks.append(loads("{oops") == None)
        passed = 0
        for ok in checks:
            if ok:
                passed = passed + 1
        print("自检通过: " + str(passed) + " / " + str(len(checks)))

    def run(self):
        encoded = self.encode()
        self.types_kept(encoded)
        self.number_kinds()
        self.escapes()
        self.nesting()
        self.failures()
        self.self_check()


RoundTrip().run()
