# `ui` 的完整示例：界面在 `assets/dashboard.xml`，行为在脚本里。
#
# ── 这个文件要证明的五件事 ──
#
# 1. **布局来自资源**：`ui.load("dashboard")` 从产物里取出编译后的二进制布局
#    建出 View 树。改布局不需要碰 C++。
# 2. **XML 只管结构与外观**：回调在这一侧按 id 找回控件再赋值（`on_click`）。
#    XML 里塞不进函数，硬加「事件名 → 函数名」的映射等于发明一门只有半截
#    能力的语言。
# 3. **重量级外观可以交给脚本**：`chip` 那块由 `on_paint` 自己画，XML 只给
#    尺寸与位置。
# 4. **每一种控件都出现过**：XML 里 23 个控件类各摆一份，这一侧逐页选中、
#    逐个读出它们的实际尺寸并打印。任何一个是 0×0 就说明它没被排出来。
# 5. **分类展示**：四个页签（输入 / 展示 / 列表 / 绘制）由 `TabView` 承载，
#    切页、页签文字、页的尺寸由脚本断言。
#
# ── 标题栏用系统的 ──
#
# 这份示例**不**自拼标题栏，所以窗口顶部就是 Windows 自己的 caption：最大化
# 按钮悬停弹贴靠浮层、双击标题栏最大化、右键弹系统菜单，全部由系统提供。
#
# 想看自绘标题栏：同目录的 `titlebar.py` + `assets/titlebar.xml`。那份配
# `win.system_frame = False`，把 caption 那一条让出来自己画。
#
# 两者不能并存，原因是贴靠浮层：它要求**客户区顶边就是窗口顶边**。留着系统
# caption 时，自绘按钮所在的客户区在它下面，Windows 不会为客户区里的
# `HTMAXBUTTON` 开浮层。实测过 `DwmExtendFrameIntoClientArea`、伪造
# `WM_GETTITLEBARINFOEX`、把按钮挪到客户区不同高度，全部无效；只有让 caption
# 带消失才行（详见 AGENTS.md）。
#
# ── 这个窗口会一直开着 ──
#
# 它不自己关。`show()` 阻塞在消息循环里，直到用户点 × 或 Alt+F4——这才是
# 「一个窗口」该有的行为。曾经为了能让自动化测试跑完，这里写过
# `win.after(2000, ...)` 自己关窗，结果是手工双击时窗口闪一下就没了。
# 测试改用「跑一会儿仍在运行」来判断，见 `tests/libs/test_util.py` 的
# `run_briefly`。
#
# ── 为什么整份脚本是一个类 ──
#
# 这份示例有三条彼此独立的长链：**布局证据**（逐页量尺寸）、**几何判据**
# （三栏横排、滚动条浮层）、**属性读写**（XML 设进去的值读得回、脚本改得动）。
# 原先它们顺序排下来，中间用注释分隔；任何一段报错时，你只知道「脚本文本第
# 几百行出了事」。
#
# 现在每一段是一个方法，名字就是它要证明的那件事（`tabs` / `measure` /
# `container_page` / `values` / `roundtrip`）。而且**控件只找一次**
# ——原先 19 行 `ref("...")` 在模块顶层，任何一行拼错都要通读文件才能发现；
# 现在它们在 `wire()` 里，一张表列完。
#
# 回调仍然得是方法：`on_action` 要改 `status` 与 `heading`，那正是
# 「这个窗口的一部分」——`self` 把它们拴在一起，不必再靠模块级变量。
import time
import ui

# 逐页量的那张表：页签序号、页的 id、这一页里的控件。
#
# 放在模块级而不是方法里，是因为它是**数据**：加一个控件就该在这里加一行，
# 与「怎么量」无关。
PAGES = [
    (0, "page_input", ["text_box", "field", "secret", "pick_box", "remember",
                       "radios", "r1", "r2", "level", "mode"]),
    (1, "page_show", ["tag_ok", "tag_sync", "tag_new", "card_box", "card_fix",
                      "card_drop", "logo", "panel", "statusbar"]),
    (2, "page_container", ["scroll_y", "scroll_x"]),
    (3, "page_paint", ["progress", "busy", "legend", "chip"]),
]

# 不属于某一页、但同样必须排出来的容器。
CONTAINERS = ["body", "actions", "action"]

# 一条色带走完一圈要多久（秒）。能看出在动，又不至于闪。
PERIOD = 1.2


class Dashboard:
    def __init__(self, title):
        self.win = None
        self.root = None
        # id → 控件。只填 `wire()` 里那张表列到的那些。
        self.views = {}
        # 动画用的上一帧时刻。`start_animation()` 会重置它。
        self.last_tick = 0.0

    def build(self):
        self.win = ui.window("控件总览")
        self.win.width = 960
        self.win.height = 720
        self.root = ui.load("dashboard")

    def v(self, name):
        """按 id 取控件，取过一次就记住。

        先查「事件表里登记过的那批」，没有再问一次 `root.find`——因为
        `PAGES` 里那张表列的控件比需要绑事件的控件多得多（`r1` / `tag_ok`
        这类只读不绑）。**不能只认登记过的那批**：漏登记一个名字的症状是
        KeyError，而它在这条链路上会被静默吞掉（UI 线程没有脚本栈），表现为
        「输出停在中途、stderr 一片空白」。

        拼错名字的判据因此是「拿到 None 之后访问属性时当场报错」，与
        `root.find` 的原语义一致。
        """
        if name in self.views:
            return self.views[name]
        found = self.root.find(name)
        self.views[name] = found
        return found

    def wire(self):
        # ── 按 id 找回控件 ──
        #
        # 深度优先，找不到返回 None。XML 里塞不进函数，所以「哪个控件配哪个
        # 回调」只能在这一侧写。
        #
        # 这张表就是「这份脚本用到哪些控件」的唯一答案：加一个控件、绑一个
        # 事件，都在这里。
        for name in ("status", "heading", "field", "action", "cancel", "crumb",
                     "level", "progress", "busy", "mode",
                     "scroll_y", "scroll_x", "pages", "remember", "radios",
                     "panel", "card_fix", "chip", "body", "actions", "secret",
                     "logo", "page_input", "page_show", "page_container",
                     "page_paint"):
            self.views[name] = self.root.find(name)

        # ── 事件：每个控件都有自己的回调属性 ──
        #
        # 名字是统一的五组：on_change（值变了）/ on_select（选了一项）/
        # on_activate（确认了某项）/ on_input（文本被编辑）/ on_submit（回车）。
        # 底下统一走 `setViewHandler`，控件类型不对时当场报「ui: slider 没有
        # 事件 …」，而不是静默挂上一个永不触发的槽。
        self.v("action").on_click = self.on_action
        self.v("cancel").on_click = self.on_cancel
        self.v("crumb").on_select = self.on_crumb
        self.v("level").on_change = self.on_level
        self.v("mode").on_change = self.on_mode
        self.v("pages").on_change = self.on_page
        self.v("remember").on_change = self.on_remember
        self.v("radios").on_change = self.on_radio
        self.v("card_fix").on_change = self.on_card

        # ── 自定义绘制：不写 C++ 也能有新外观 ──
        self.v("chip").on_paint = self.paint_chip

    # ── 回调 ──
    #
    # 全部是方法：它们都只改这个窗口里的控件，`self` 是那件事最自然的表达。

    def on_action(self, ev):
        self.v("heading").text = "你输入的是：" + self.v("field").text
        self.v("status").text = ("点击位置 " + str(ev[0]) + ", " +
                                 str(ev[1]))

    def on_cancel(self, ev):
        self.v("status").text = "已取消"

    def on_crumb(self, index):
        crumb = self.v("crumb")
        self.v("status").text = ("面包屑第 " + str(index) + " 段：" +
                                 crumb.segments[index])

    def on_level(self, v):
        self.v("progress").value = v
        self.v("status").text = "滑块 " + str(v)

    def on_mode(self, index):
        # 下拉框的回调参数是新的下标；文字要自己从 `text`（当前选中项）拿。
        self.v("status").text = ("下拉第 " + str(index) + " 项：" +
                                 self.v("mode").text)

    def on_page(self, index):
        self.v("status").text = ("切到第 " + str(index) + " 页：" +
                                 self.v("pages").tabs[index])

    def on_remember(self, v):
        self.v("status").text = "记住我 " + str(v)

    def on_radio(self, v):
        self.v("status").text = ("单选第 " +
                                 str(self.v("radios").checked_index) + " 项")

    def on_card(self, v):
        self.v("status").text = ("卡片 " + self.v("card_fix").text + " " +
                                 str(v))

    def paint_chip(self, p):
        # `p.width` / `p.height` 是「正在画的这块有多大」，坐标原点在本视图
        # 左上角。不要用 `v.bounds` 再相减：那要靠一个全局变量记住「当前画的
        # 是谁」，而它在回调之外就过期了。
        #
        # 颜色取主题里的当前项配色（AiZip 的 `currentBg` / `accent`），不要
        # 另造一支蓝：示例里出现第三种蓝，读者会以为库的主题本来就长这样。
        p.fill_round_rect(0, 0, p.width, p.height, 8, "#EFF6FF")
        p.ellipse(12, 12, 16, 16, "#2563EB")
        p.text("这段是 on_paint 画的", 40, 0, p.width - 48, p.height, 14,
               "#2563EB")

    # ── 证据 ──
    #
    # 全部打在 show() **之前**——show() 阻塞在消息循环里，窗口开着时它不
    # 返回，而测试正是要在那个时刻读到这些行。

    def loaded(self):
        print("loaded:" + self.root.kind)
        print("field:" + self.v("field").text)
        # 这份示例用系统标题栏：`system_frame` 保持默认的 True。
        print("system_frame:" + str(self.win.system_frame))

        # 必须先 layout() 一次，否则 bounds 全是 0（没有排布过）。
        self.win.layout()
        body = self.v("body")
        print("body_width:" + str(body.bounds[2] - body.bounds[0]))
        print("body_kind:" + body.kind)

    def tabs(self):
        # ── 页签：分类展示的骨架 ──
        #
        # 页签文字来自每个页自己的 `text`（见 dashboard.xml 里 `text="输入"`
        # 那几行）。读 `tabs` 就是「页签条上真的写了什么」，与切页是不是真的
        # 生效合起来才算「分类展示」成立。
        pages = self.v("pages")
        print("tabs:" + "/".join(pages.tabs))
        print("pages_kind:" + pages.kind)
        print("page_selected:" + str(pages.selected))
        print("page_box:" + str(pages.tab_box[3] - pages.tab_box[1]))
        print("page1_kind:" + self.v("page_input").kind)

    def measure(self):
        # ── 每种控件都真的排出来了 ──
        #
        # 「示例里看不见某个控件」有两种原因：它没进 XML，或者它进了但尺寸
        # 是 0。这一条把后者也判掉——逐个读宽高，全是正数才算「展示到了」。
        #
        # 分页签之后多一条约束：没选中的页被排成空矩形（那是 `TabView` 的
        # 语义），所以必须**逐页选中再看**。那条循环本身也是「切页真的会
        # 重排」的判据。
        #
        # 为什么不打印每个控件的绝对坐标：那会随字体、DPI、窗口尺寸变化，
        # 写死就成了「记住上一次的输出」。宽高为正是与渲染环境无关的那部分
        # 事实。
        pages = self.v("pages")
        sizes = []
        drawn = 0
        total = 0
        for index, page_id, names in PAGES:
            pages.selected = index
            self.win.layout()
            page = self.v(page_id)
            box = page.bounds
            sizes.append(page_id + ":" + str(box[2] - box[0]) + "x" +
                         str(box[3] - box[1]))
            total += 1
            if box[2] - box[0] > 0 and box[3] - box[1] > 0:
                drawn += 1
            for name in names:
                view = self.v(name)
                box = view.bounds
                sizes.append(name + ":" + str(box[2] - box[0]) + "x" +
                             str(box[3] - box[1]))
                total += 1
                if box[2] - box[0] > 0 and box[3] - box[1] > 0:
                    drawn += 1

        # 容器类的三样单独算：它们不属于某一页，但同样必须排出来。
        for name in CONTAINERS:
            box = self.v(name).bounds
            sizes.append(name + ":" + str(box[2] - box[0]) + "x" +
                         str(box[3] - box[1]))
            total += 1
            if box[2] - box[0] > 0 and box[3] - box[1] > 0:
                drawn += 1

        print("sizes:" + " ".join(sizes))

        # 一个汇总判据。写死的总数是有意的——XML 里少一个控件时这条会红，
        # 而「少了一个」正是这次改动要防的那种退化。
        print("drawn:" + str(drawn) + "/" + str(total))

    def container_page(self):
        # ── 容器页：两个方向各演一次 ──
        #
        # 没选中的页被排成空矩形（`TabView` 的语义），所以先切到第 2 页再读
        # 几何。
        pages = self.v("pages")
        pages.selected = 2
        self.win.layout()

        scroll_y = self.v("scroll_y")
        scroll_x = self.v("scroll_x")

        # 判据是「这一份只在它那一轴上溢出」——不是「内容高 > 视口高」那么
        # 笼统。两份都是 `ScrollView`，如果纵向那份也横向溢出（或反过来），
        # 说明内容量错了方向，而画面上看不出区别。
        yview = scroll_y.bounds[3] - scroll_y.bounds[1]
        ywide = scroll_x.bounds[2] - scroll_x.bounds[0]
        print("scroll_y:" + str(scroll_y.scrollable) + "|" +
              str(scroll_y.content_height > yview) + "|" +
              str(scroll_y.scrollable_x))
        print("scroll_x:" + str(scroll_x.scrollable_x) + "|" +
              str(scroll_x.content_width > ywide) + "|" +
              str(scroll_x.scrollable))

        # 滚动条是浮层：指针进去了才显示，移出就收起。两个方向各一根，分开
        # 断言——合成一个布尔值时「纵向条浮出来了」会让横向那条假通过。
        #
        # 横向那份只横向溢出，所以进去之后应当只有横向条。
        b = scroll_x.bounds
        self.win.mouse_move(b[0] + 20, b[1] + 20)
        print("xbar:" + str(scroll_x.hscrollbar_visible) + "|" +
              str(scroll_x.scrollbar_visible))
        tb = self.v("actions").bounds
        self.win.mouse_move(tb[0] + 4, tb[1] + 4)
        print("xbar_left:" + str(scroll_x.hscrollbar_visible) + "|" +
              str(scroll_x.scrollbar_visible))

        # 两个方向各走各的：纵向那份设 `scroll` 不该动 `scroll_x`，横向那份
        # 反过来。
        #
        # ── 为什么不能只在一个容器上验 ──
        #
        # 纵向那份没有横向溢出，`scroll_x = 30` 会被夹回 0（正确行为），所以
        # 「设了没生效」在那里看不出是 bug 还是预期。跨两个容器验才问得清：
        # 纵向那份的 `scroll` 变了、`scroll_x` 还是 0，横向那份的 `scroll_x`
        # 变了、`scroll` 还是 0——两个方向确实互不干扰。
        scroll_y.scroll = 40
        print("y_axis:" + str(scroll_y.scroll) + "|" + str(scroll_y.scroll_x))
        scroll_x.scroll_x = 60
        print("x_axis:" + str(scroll_x.scroll_x) + "|" + str(scroll_x.scroll))
        scroll_x.scroll_x = 0
        scroll_y.scroll = 0

        # ── 两栏横排 ──
        #
        # 判据只能是几何：顶部对齐、互不重叠、不越出页。只验「都排出来了」
        # 不够——竖排时它们也全都 > 0，而症状恰恰是那种排法。
        ybox = scroll_y.bounds
        xbox = scroll_x.bounds
        page = self.v("page_container").bounds
        same_top = ybox[1] == xbox[1]
        apart = ybox[2] <= xbox[0]
        inside = xbox[2] <= page[2]
        print("container_row:" + str(same_top) + "|" + str(apart) + "|" +
              str(inside))
        # 两栏都该吃掉整页高度的大半，而不是各分到一条。
        tall = (ybox[3] - ybox[1] >= (page[3] - page[1]) // 2 and
                xbox[3] - xbox[1] >= (page[3] - page[1]) // 2)
        print("container_tall:" + str(tall))

        # 回到第一页，让窗口开起来时停在「输入」那一页（与 XML 里的顺序一致）。
        pages.selected = 0
        self.win.layout()

    def values(self):
        # ── 控件真的能改：改一处，读一处 ──
        #
        # 光「画出来了」不够。这一串钉住的是「XML 里设的值真的进了控件字段」
        # ——属性别名（textSize / borderRadius / checked 之类的转换）错一位
        # 就会在这里露。
        crumb = self.v("crumb")
        radios = self.v("radios")
        remember = self.v("remember")
        mode = self.v("mode")
        level = self.v("level")
        progress = self.v("progress")
        panel = self.v("panel")
        card_fix = self.v("card_fix")
        busy = self.v("busy")

        print("crumb_segments:" + "/".join(crumb.segments))
        print("radios_checked:" + str(radios.checked_index))
        print("remember_checked:" + str(remember.checked))
        print("mode_items:" + str(len(mode.items)) + "|" + mode.text)
        print("level_value:" + str(level.value))
        print("progress_value:" + str(progress.value))
        print("panel_collapsed:" + str(panel.collapsed) + "|" +
              str(panel.expanded_width))
        print("card_detail:" + card_fix.detail + "|" + str(card_fix.checked))
        print("secret_password:" + str(self.v("secret").password))
        print("logo_fit:" + self.v("logo").fit)
        # 不定态进度条：`indeterminate` 与 `phase` 都可读——只写不读的话脚本
        # 没法写 `p.phase = (p.phase + 0.04) % 1`，那条色带就会永远贴在左边
        # 不动。
        print("busy:" + str(busy.indeterminate) + "|" + str(busy.phase))

    def roundtrip(self):
        # ── 属性赋值走的是同一条路 ──
        #
        # 上面读的是 XML 设进去的值；这里证明脚本侧能改、且改完读得回。拼错
        # 的属性名会当场报「ui: xxx 没有属性 'yyy'」，不会静默无效。
        remember = self.v("remember")
        level = self.v("level")
        progress = self.v("progress")
        panel = self.v("panel")

        remember.checked = False
        level.value = 0.5
        panel.collapsed = True
        print("after_set:" + str(remember.checked) + "|" + str(level.value) +
              "|" + str(panel.collapsed))

        # 改回 XML 里那份样子，让窗口开起来时与布局一致。
        #
        # `progress.value` 也要显式改回来：`level.value = ...` 会触发
        # `on_level`，而那个回调把进度条设成了同一个值。早先只复原了滑块，
        # 结果窗口里那条进度条停在 35%，而 XML 写的是 60%——**示例自己演示了
        # 自己不一致**。
        remember.checked = True
        level.value = 0.35
        progress.value = 0.6
        panel.collapsed = False

    # ── 不定态进度条：库不开定时器，动画归脚本 ──
    #
    # `after` 是一次性的，所以回调里再排一次自己——「重复定时」由脚本决定
    # 重复，库只给「到点叫一次」。
    #
    # 为什么这里改成不定态值得：确定态的进度条是一张静态图，`indeterminate`
    # 才是唯一一个「不动就看不出它在工作」的形态。相位 `phase` 是可读可写的
    # 属性，库只负责按它画那条色带。
    #
    # ── 相位要按真实时间推进，不能按固定步长 ──
    #
    # 早先这里是 `phase = phase + 0.04`，每帧加一个固定量。那等于假设「每帧
    # 恰好 30ms」，而 `SetTimer` 给出的实际间隔总有抖动（系统时钟粒度、消息
    # 循环里其它活儿）。固定步长把间隔抖动原样转成速度抖动——用户看到的就是
    # 「进度条动画一卡一卡的」。
    #
    # 现在按 `time.monotonic()` 的真实间隔推进：色带走过同样的距离，慢帧就
    # 走得多、快帧走得少，观感是匀速的。dt 要夹住（1..64ms）：窗口被拖动/
    # 最小化时消息循环会憋很久，一帧吃下 2 秒会让色带瞬移。
    #
    # `last_tick` 是字段而不是模块级变量：原先它靠 `global last_tick` 才能
    # 在回调里改，而漏写 `global` 的症状是「动画不动、也不报错」——赋值悄悄
    # 变成了局部变量。

    def animate(self, _):
        now = time.monotonic()
        dt = now - self.last_tick
        self.last_tick = now
        if dt < 0.001:
            dt = 0.001
        if dt > 0.064:
            dt = 0.064
        busy = self.v("busy")
        busy.phase = busy.phase + dt / PERIOD
        self.win.after(16, self.animate)

    def start_animation(self):
        self.last_tick = time.monotonic()
        # 16ms 一帧：`SetTimer` 在有短周期定时器时会把系统时钟粒度提到 1ms
        # （见 `native_win32.cpp` 的 `setTimer`），否则 16ms 会被拉成 31ms
        # （32fps）。
        self.win.after(16, self.animate)

    def run(self):
        self.build()
        self.wire()
        self.win.set_content(self.root)

        self.loaded()
        self.tabs()
        self.measure()
        self.container_page()
        self.values()
        self.roundtrip()
        self.start_animation()

        # 最后一句进消息循环。返回时用户已经把窗口关掉了。
        print("show:" + str(self.win.show()))
        print("closed")


Dashboard("控件总览").run()
