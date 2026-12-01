"""金额格式化的独立模块。

── 为什么单独一个模块 ──

「保留两位小数、缺位补零」这件事在结算单里出现四次（单价、小计、运费、
税额），而它的实现有一个真实陷阱：不能直接用字符串切片，因为 `round()`
可能给出 `1029.0`、`-102.9`、`3` 三种形态。

把它放进 `money.py` 而不是留在主脚本里，是为了让主脚本只剩「结算规则」。
这也是本地模块 import 的第一个用法示范：**一个文件一件事**。

── 与 CPython 的对应关系 ──

CPython 里写成 `f"{value:.2f}"` 一行就够。这里手写是因为示例要能同时跑在
两边（`examples/*.py` 是与 CPython 逐字节对拍的对象），而 f-string 的格式
说明符在 AiPy 子集里不可用。
"""


def format_amount(value):
    """把一个数字格式化成两位小数的字符串。

    四舍五入用 `round`，然后按小数位数补零。`round` 是「银行家舍入」，
    与 CPython 一致——结算单里因此可能出现 `-102.9` 这种只有一位小数的
    中间值，补齐到两位是这一层的职责。
    """
    rounded = round(value, 2)
    text = str(rounded)
    if "." not in text:
        return text + ".00"
    decimals = len(text) - text.find(".") - 1
    while decimals < 2:
        text = text + "0"
        decimals = decimals + 1
    return text


def format_with_unit(value, unit):
    """金额后面跟一个单位，中间空一格。"""
    return format_amount(value) + " " + unit
