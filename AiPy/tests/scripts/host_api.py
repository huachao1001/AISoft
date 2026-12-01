# `host::Env` 的被测脚本：C++ 反向调用要拿它当靶子。
#
# ── 这份脚本自己先算一遍答案 ──
#
# 每个用例都比「C++ 调出来的」与「脚本里自己调出来的」，所以脚本里必须
# 把脚本侧的结果存进全局变量。只验「C++ 能调通」是不够的——参数顺序反了
# 但恰好还能跑的实现也能通过。
#
# ── 为什么要一个 `Strict` 类 ──
#
# 反向调用最容易静默出错的地方是「构造失败被咽掉」：`__init__` 抛了异常，
# 但 C++ 拿到一个半成品实例，然后在别处以「属性是 None」的形式爆出来。
# 所以这里有一个故意会抛异常的构造函数。


class Point:
    def __init__(self, x, y):
        self.x = x
        self.y = y

    def norm(self):
        return self.x * self.x + self.y * self.y

    def scaled(self, factor):
        return self.norm() * factor

    def report(self):
        # 被当成回调存起来、稍后再调的那种方法：它不能有返回值依赖，
        # 只把「真的跑过」写进全局。
        global report_calls
        report_calls = report_calls + 1

    @classmethod
    def origin(cls):
        # classmethod：C++ 侧 `callMethod(类, "origin")` 时绑的必须是类本身，
        # 而不是某个实例。造出来的实例的 `total` 用来验证那条。
        made = cls(0, 0)
        made.total = "from classmethod"
        return made


class Strict:
    def __init__(self, value):
        if value <= 0:
            raise ValueError("必须为正")
        self.value = value


# ── 脚本继承一个「C++ 定义的类」──
#
# `HostBase` 是脚本里声明的一个**占位类**，C++ 侧在跑完程序后把它的成员
# 表改建出来（`makeNativeFunction` 造原生方法，写进这个类的成员表）。
#
# ── 为什么是「改建占位类」而不是「替换全局槽」 ──
#
# `class HostChild(HostBase)` 在**模块级执行时**求值基类，那一刻拿到的是谁，
# 子类的 `bases` 就永远是谁。C++ 要到 `run` 返回之后才能动全局槽，那时
# 继承关系已经定死——把槽换成一个新类，子类的基类仍指向旧的那个空类，
# 于是 `child.describe()` 报「没有这个属性」。
#
# 改建成员表就没有这个问题：基类对象的身份不变，子类的 MRO 自然看见新
# 加进去的方法。这也是宿主注入能力最自然的形式——不是「换一个类」，而是
# 「把这个类的实现补上」。
class HostBase:
    pass


class HostChild(HostBase):
    def greet(self):
        return "child"


def make_hostchild():
    child = HostChild()
    # greet 由脚本执行（覆写），describe 来自 C++ 注入的成员。
    return child.greet() + "|" + child.describe()


def hostchild_is_base():
    # 继承链在脚本侧也要对：C++ 注入方法不该把 `HostBase` 变成另一个类。
    return isinstance(HostChild(), HostBase)


# ── 脚本侧算一遍答案 ──
p = Point(3, 4)
script_norm = p.norm()

# 容器的引用语义：C++ 往这个列表里 append，脚本这边应当看得见。
bag = ["first"]
word = "aipy"

# 回调被调用了几次（C++ 侧调 report 之后应当变成 1）。
report_calls = 0

# 让 C++ 能写它、再读回来。
script_marker = "before"
