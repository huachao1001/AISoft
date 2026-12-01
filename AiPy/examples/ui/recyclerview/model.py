# 回收视图三份示例共用的「数据 + 适配器」。
#
# ── 为什么单独一个文件 ──
#
# 列表、树、网格三份示例演示的是三种**形态**，而它们要接的是一模一样的一份
# 数据。数据留在这里，三份示例就各自只剩「怎么显示」那一段——照着其中一份改
# 的人不会连带把另外两份也改掉。
#
# ── 适配器的五个方法与 Android 一一对应 ──
#
#   get_count     → getItemCount()
#   get_item      → getItem(position)
#   create_view   → onCreateViewHolder(...)
#   bind_view     → onBindViewHolder(holder, position)
#   recycle_view  → onViewRecycled(holder)
#   notify()      → notifyDataSetChanged()
#
# ── 为什么继承 `ui.adapter()`，而不是逐个属性赋函数 ──
#
# 五条赋值看起来像适配器，实际是五根独立的线：少写一条不会有任何报错，症状
# 是「列表空白」或「项视图永远不回收」，而两个症状都不指向「漏了第四行」。
# `ui.adapter()` 把那五根线收进一个类，写不写由这里的方法体盯着；没覆写的
# 方法走基类默认实现（零条数据 / 一个 Label / 写文本 / 什么也不做），所以
# 只覆写前两个也能跑。
#
# 两个计数（`factory_calls` / `recycle_calls`）证明「按需」与「真的回收」
# ——两者在画面上完全看不出来，只在脚本里可见。
import ui


class RecordStore:
    # 头像底色按行轮换：颜色属于「这一行长什么样」，所以由适配器的绑定方法给。
    AVATAR = ["#DBEAFE", "#DCFCE7", "#FEF3C7", "#FCE7F3", "#E0E7FF"]

    def __init__(self, total):
        self.titles = []
        self.subtitles = []
        for i in range(total):
            self.append_one(i)

    def append_one(self, index):
        self.titles.append("第 " + str(index) + " 条记录")
        self.subtitles.append("编号 " + str(index * 7 % 1000) +
                              " · 分组 " + str(index % 12))

    # ── 适配器问的三个问题 ──

    def count(self):
        return len(self.titles)

    def title(self, index):
        return self.titles[index]

    def subtitle(self, index):
        return self.subtitles[index]

    def avatar(self, index):
        return self.AVATAR[index % len(self.AVATAR)]

    # ── 改数据 ──
    #
    # 不用 `self.n = self.n + 1` 这类写法暴露字段：本语言不支持属性增强赋值，
    # 所以「改数据」只有这两个一次改一件事的入口。

    def grow(self, extra):
        for _ in range(extra):
            self.append_one(len(self.titles))

    def shrink(self, keep):
        # 用切片重建而不是 `del titles[50:]`：本语言的删除语句只支持单个下标，
        # 而这里要表达的只是「换成一个更短的表」。
        self.titles = self.titles[:keep]
        self.subtitles = self.subtitles[:keep]


class RecordAdapter(ui.adapter()):
    def __init__(self, store):
        self.store = store
        self.factory_calls = 0
        self.recycle_calls = 0

    def get_count(self):
        return self.store.count()

    def get_item(self, index):
        return self.store.title(index)

    def create_view(self, index):
        self.factory_calls = self.factory_calls + 1
        return ui.load("row")

    def bind_view(self, view, index, text):
        view.find("title").text = text
        view.find("subtitle").text = self.store.subtitle(index)
        view.find("badge").text = "#" + str(index)
        view.find("avatar").background = self.store.avatar(index)

    def recycle_view(self, view, index):
        self.recycle_calls = self.recycle_calls + 1
