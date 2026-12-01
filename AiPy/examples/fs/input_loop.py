# fs 示例 2：`input()`——与 open 同构的另一个裸名。
#
# 这一份也只 import 了 `fs` 之外的零个库：`input` 由 fs.pylib 用
# AIPY_PYLIB_BUILTIN 注册成裸名，脚本里不用 import 就能用。
#
#   dist\pcc.exe --exe examples\fs\input_loop.py ask.exe ^
#       --build-dir build --lib-dir build
#
# 打包之后双击：提示语停在窗口里、光标等键盘输入，敲完回车才继续。这正是
# 「打包出来的 exe 能不能是真正的小工具」的答案。
#
# ── 与 CPython 的差异 ──
#
#   1. 提示语不换行、返回值剥掉行尾的 `\r`/`\n` —— 与 CPython 完全一致，
#      `tests/libs/check_input.py` 逐字节对拍守着这条。
#   2. stdin 到底时同样抛 EOFError（文案也一致）。
#
# ── 为什么这里值得一个类 ──
#
# 这份脚本只有两件事：**取一个输入** 与 **按输入分派到三种结果**（没输入 /
# 不是数字 / 换算成功）。原先它们挤在一个 if/else 阶梯里，`ok` 那个布尔变量
# 从一个分支流到另一个分支——那种写法在加第三种失败原因时会失控。
#
# 现在「一次输入」是一个 `Reading` 对象：它自己判断是空、是不是数字，并且
# 只把能算的部分交出去。分派因此变成「问对象一个问题」，而不是在脚本里
# 维护一个标记。

FEET_PER_METER = 3.28084
POUNDS_PER_KILO = 2.20462


class Reading:
    """一次输入。

    `raw` 是原样的字符串，`value` 只在能解析成数字时有效——所以它配一个
    `is_number()` 判断，而不是让调用方去看 `value` 是不是 None。
    """

    def __init__(self, raw):
        self.raw = raw
        self.value = 0.0
        self.parsed = False
        # 输入永远是字符串，要算数得自己转。转换失败抛 ValueError，与
        # CPython 写法完全一致，用 try/except 兜住。
        try:
            self.value = float(raw)
            self.parsed = True
        except ValueError:
            self.parsed = False

    def is_empty(self):
        return len(self.raw) == 0

    def is_number(self):
        return self.parsed

    def report(self):
        print(self.raw + " 米 = " + str(round(self.value * FEET_PER_METER, 2)) +
              " 英尺")
        print(self.raw + " 公斤 = " + str(round(self.value * POUNDS_PER_KILO, 2)) +
              " 磅")


class Converter:
    def run(self):
        print("=== 单位换算 ===")

        # input 的提示语不带换行，光标紧跟在冒号后面。
        reading = Reading(input("输入一个数字（直接回车结束）: "))

        # 空输入时立刻结束：这样自动化测试喂一个空行就能跑完，不必等 EOF。
        if reading.is_empty():
            print("没有输入，结束")
        elif not reading.is_number():
            print("不是一个数字: " + reading.raw)
        else:
            reading.report()

        print("（结束）")


Converter().run()
