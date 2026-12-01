# 示例 2：一个能真正干活的小工具——文本词频统计。
#
# 这份脚本用到的都是「写脚本时真的会需要」的东西：读一行输入的模拟数据、
# 切分、字典累加、排序输出。它同时演示了 AiPy 支持的字符串与字典方法。
#
# 为什么不用 f-string：语言子集里没有（见 docs/SUPPORT.md 的 C 类）。
# 拼接用 `+` 和 `str()`，这样同一份脚本在 CPython 里也能跑。
#
# ── 为什么拆成三个类 ──
#
# 这份工具天然分三段：**切词**、**统计**、**出报告**。原先它们是一条直线
# 上的四段代码，中间靠几个模块级变量（`normalized` / `words` / `counts`）
# 传递。拆开之后每段的输入输出都写在构造参数上：
#
#   Tokenizer   文本 → 词列表        （怎么切）
#   WordStats   词列表 → 计数与分组  （算什么）
#   ReportView  WordStats → 文本      （怎么印）
#
# 改「什么样的词才算一个词」只动第一段，改「柱状图怎么画」只动第三段。
# 三段之间没有共享的可变状态，所以任何一段出错都不会被另一段掩盖。


class Tokenizer:
    """把一段文本切成词。

    ── 为什么不用 split() 直接切 ──

    `split()` 在 Python 里不带参数表示「按任意空白切」，但 AiPy 的 split
    需要显式分隔符（语言子集边界）。所以先手动把换行与连续空格规范化成
    单个空格，再按空格切。
    """

    def __init__(self, text):
        self.text = text

    def normalize(self):
        normalized = self.text.replace("\n", " ")
        while "  " in normalized:
            normalized = normalized.replace("  ", " ")
        return normalized.strip()

    def words(self):
        normalized = self.normalize()
        if len(normalized) == 0:
            return []
        return normalized.split(" ")


class WordStats:
    """词频与分组。

    ── 为什么找最高频用「打擂台」而不是排序 ──

    字典遍历顺序在 CPython 3.7+ 是插入序，但用「打擂台」找最大值不依赖
    任何顺序保证，行为更稳。
    """

    def __init__(self, words):
        self.words = words
        self.counts = {}
        for word in words:
            if word in self.counts:
                self.counts[word] = self.counts[word] + 1
            else:
                self.counts[word] = 1

    def distinct(self):
        return len(self.counts.keys())

    def best(self):
        best_word = ""
        best_count = 0
        for word in self.counts:
            if self.counts[word] > best_count:
                best_count = self.counts[word]
                best_word = word
        return best_word, best_count

    def by_length(self):
        grouped = {}
        for word in self.counts.keys():
            size = len(word)
            if size not in grouped:
                grouped[size] = []
            grouped[size].append(word)
        return grouped


class ReportView:
    """把统计结果印成报告。"""

    def __init__(self, stats):
        self.stats = stats

    def repeat(self, text, times):
        result = ""
        for i in range(times):
            result = result + text
        return result

    def render(self):
        stats = self.stats
        print("总词数:", len(stats.words))
        print("不同词:", stats.distinct())

        best_word, best_count = stats.best()
        print("最高频:", best_word, "出现", best_count, "次")

        print("按长度分组:")
        grouped = stats.by_length()
        for size in grouped:
            print("  ", size, "个字母:", grouped[size])

        print("")
        print("频率柱状图:")
        for word in stats.counts:
            bar = self.repeat("*", stats.counts[word])
            print("  " + word + " " + bar)


CORPUS = """\
the quick brown fox jumps over the lazy dog
the dog barks and the fox runs
a quick brown dog outpaces a quick fox
"""

words = Tokenizer(CORPUS).words()
ReportView(WordStats(words)).render()
