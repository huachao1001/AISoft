# 三种「非赋值语句的绑定」在函数内必须是局部量。
#
# ── 这份脚本为什么存在 ──
#
# 函数里的名字靠预扫描占局部槽（见 tools/pcc/src/codegen/scope.cpp）。早先
# 预扫描只认 `x = ...` 这一类，于是下面三种绑定被当成模块级变量、写进全局槽：
#
#   for  x  in ...   → 循环变量
#   with ... as  f   → __enter__ 的返回值
#   except E as err  → 异常对象
#
# 单线程、只用一个函数时完全看不出来。两个函数各用一个同名变量就开始互相
# 踩：`outer` 打印出内层最后一个值。所以每种绑定都让两个函数各用同一个名字，
# 并让其中一个调用另一个——「共享一个槽」因此必然改变结果。
#
# 判据是**逐变量与 CPython 相同**：这一份会被 check_vm_semantics 与 CPython
# 对拍，数字对不上就直接红。

# ── for ──
def sum_all(values):
    total = 0
    for item in values:
        total = total + item
    return total


def outer_loop():
    seen = []
    for item in [1, 2]:
        # 内层循环用同一个名字 `item`，但必须是内层的局部量。
        seen.append(sum_all([100, 200]))
        seen.append(item)
    return seen


for_result = outer_loop()

# ── with ... as ──
class Marker:
    def __init__(self, text):
        self.text = text

    def __enter__(self):
        return self.text

    def __exit__(self, *args):
        return False


def read_marker():
    with Marker("inner") as handle:
        return handle


def outer_with():
    with Marker("outer") as handle:
        first = handle
    # 退出 with 后重新赋一个不同的值：它必须是本函数的局部量，不该改到
    # read_marker 里的同名变量。
    handle = "local"
    return first + "|" + handle


with_result = outer_with() + "|" + read_marker()

# ── except ... as ──
def grab_error(text):
    try:
        raise ValueError(text)
    except ValueError as problem:
        return str(problem)


def outer_except():
    try:
        raise ValueError("outer")
    except ValueError as problem:
        first = str(problem)
    # CPython 3 会在 except 块结束时删掉这个变量，所以先取值再用同名新变量。
    problem = "local"
    return first + "|" + problem


except_result = outer_except() + "|" + grab_error("inner")

# ── 三者叠在同一个函数里 ──
def mixed():
    out = []
    for step in [1, 2]:
        try:
            with Marker("w" + str(step)) as label:
                if step == 2:
                    raise ValueError("e" + str(step))
                out.append(label)
        except ValueError as problem:
            out.append(str(problem))
    return out


mixed_result = mixed()

# ── 结果放全局，交给 check_vm_semantics 逐变量与 CPython 对拍 ──
#
# 那个测试比的是**全局变量**，不是 stdout。所以除了 print（人读），还要把
# 结果存进名字里——只打印的话这份脚本会被它的「全局名对不上」判据跳过，
# 变成一份永远绿的死测试。
has_for = for_result == [300, 1, 300, 2]
has_with = with_result == "outer|local|inner"
has_except = except_result == "outer|local|inner"
has_mixed = mixed_result == ["w1", "e2"]

print("for:" + str(for_result))
print("with:" + with_result)
print("except:" + except_result)
print("mixed:" + str(mixed_result))
