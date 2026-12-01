# 示例 1：基础语法。
#
# 覆盖：变量、算术、字符串、条件、while/for、函数、列表、字典、切片。
# 这份脚本也能被 CPython 直接执行（`python 01_basics.py`），两边的输出应当
# 一致——它是「AiPy 实现的是 Python 子集」这句话的最小证据。
#
# ── 为什么这些小段各自包成了一个方法 ──
#
# 每一段原本是模块级的一串语句。现在收进 `BasicsDemo` 的若干方法里，好处
# 是**「这段演示什么」有了名字**：`arithmetic()` / `functions()` /
# `containers()`。读者不必靠注释猜某几行属于哪个话题，报错时也直接指到
# 「哪一个演示坏了」。
#
# 演示内容本身一行没改：它要展示的仍然是语言语法，不是类的语法。所以方法
# 体里没有 `self.` 前缀——这些方法没有共享状态，`self` 只是把它们拴在一起。


class BasicsDemo:
    def greeting(self):
        name = "AiPy"
        version = 1
        text = name + " v" + str(version)
        print(text)

    def arithmetic(self):
        # Python 的整数除法是向下取整，负数也一样：-7 // 2 == -4 而不是 -3。
        print("7 / 2 =", 7 / 2)
        print("7 // 2 =", 7 // 2)
        print("-7 // 2 =", -7 // 2)
        print("-7 % 2 =", -7 % 2)
        print("2 ** 10 =", 2 ** 10)

    def conditions(self):
        score = 83
        if score >= 90:
            grade = "A"
        elif score >= 80:
            grade = "B"
        else:
            grade = "C"
        print("score", score, "->", grade)

    def loops(self):
        total = 0
        counter = 1
        while counter <= 100:
            total = total + counter
            counter += 1
        print("1..100 累加 =", total)

    def fib(self, n):
        # 递归是自己调用自己。函数在 AiPy 里也可以是一等值，但这里只用
        # 最朴素的写法——这份示例讲的是控制流，不是函数值。
        if n < 2:
            return n
        return self.fib(n - 1) + self.fib(n - 2)

    def functions(self):
        print("fib(10) =", self.fib(10))

    def containers(self):
        numbers = [5, 3, 8, 1, 9, 2]
        numbers.sort()
        print("排序后 =", numbers)
        print("前三个 =", numbers[0:3])
        print("倒序 =", numbers[::-1])
        print("最大值 =", max(numbers), "最小值 =", min(numbers),
              "和 =", sum(numbers))

    def dictionaries(self):
        ages = {"alice": 30, "bob": 25}
        ages["carol"] = 35
        print("carol 的年龄 =", ages["carol"])
        print("dave 的年龄 =", ages.get("dave", -1))
        # 注意这里没有直接 print(ages.keys())：
        # CPython 得到 `dict_keys([...])` 视图对象，而 AiPy 的 keys() 返回普通列表。
        # 这是容器语义的已知差异（SUPPORT.md B6「容器没有 dict 之外的变体」）。
        # 示例只展示两边一致的部分：要键列表就显式收集。
        key_list = []
        for key in ages:
            key_list.append(key)
        print("键 =", key_list)

        count = 0
        for key in ages:
            count = count + 1
        print("字典有", count, "个键")

    def strings(self):
        text = "  Hello, AiPy!  "
        print("strip = [" + text.strip() + "]")
        print("upper =", text.strip().upper())
        print("split =", "a,b,c".split(","))
        print("join =", "-".join(["x", "y", "z"]))
        print("replace =", "abcabc".replace("ab", "X"))
        print("find =", "abcdef".find("cd"))

    def unicode_text(self):
        chinese = "你好世界"
        print("字符数 =", len(chinese))
        print("前两个字 =", chinese[0:2])
        for ch in chinese:
            print("  字:", ch)

    def run(self):
        self.greeting()
        self.arithmetic()
        self.conditions()
        self.loops()
        self.functions()
        self.containers()
        self.dictionaries()
        self.strings()
        self.unicode_text()


BasicsDemo().run()
