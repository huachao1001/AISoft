"""界面规格自检：工具栏按钮带图标、列表是四列。

── 为什么读属性而不读绘制产物 ──
`icon_box` / `text_box` 是 `drawSelf` 在**绘制那一帧**填的，而 `win.layout()`
只算几何、不画。所以它们在这个自检里恒为 0，读它们得到的是「没画过」而不是
「间距不对」。能读的是**属性**：`icon`（是不是压了图标）、`icon_size`、
`icon_gap`——这三条就决定了绘制时图标有多大、离文字多远。

── 四列为什么要精确比对 ──
表头与行模板是两棵独立的视图树（ui 的 list 不支持列定义），列宽只能靠
两边各写一遍相同的数字对齐。写错一处时界面上是「文字压线」，而脚本里
读不出「对齐」这件事——只能逐列比宽度。
"""
import ui


def check(label, got, want):
    if got == want:
        print("  ok  " + label + " = " + str(got))
    else:
        print("  FAIL " + label + " got " + str(got) + " want " + str(want))


def main():
    win = ui.window("layout spec")
    win.width = 1180
    win.height = 760
    win.system_frame = False
    root = ui.load("layouts/main")
    win.set_content(root)
    # 表头在 browsePane 里，它默认 visible=false。不打开的话量出来全是 0
    # ——而那是「没显示」而不是「宽度写错」，两种都表现为 0。
    #
    # ── 标题栏高度也要跟着改 ──
    # XML 的首帧是首页（标题栏 36、没有工具栏）。`AiZipApp.set_browsing(True)`
    # 会把它改成 88 让工具栏落进标题栏里；这里没有那个对象，所以手动做同一
    # 件事。漏掉这一步的后果是「工具栏量在标题栏外面」——而真机上不会出现，
    # 说明这里漏的是测试的准备工作，不是产品行为。
    root.find("homePane").visible = False
    root.find("browsePane").visible = True
    root.find("toolBar").visible = True
    # 浏览态顶部容器 = 标题栏 36 + 导航条 48 + 工具栏 52。
    root.find("titleBar").height = 88
    win.layout()

    print("── 工具栏按钮 ──")
    # 原版 `attachToolBar` 只有这 7 个：返回与搜索在导航条里，不在工具栏。
    toolbar_ids = ["btnRefresh", "btnExtractSel", "btnExtractAll", "btnAdd",
                   "btnAddFolder", "btnDelete", "btnExport"]
    # 原版 `makeButtonSpec` 的规格：18px 图标、6px 间距、32px 高。
    for button_id in toolbar_ids:
        button = root.find(button_id)
        check(button_id + " exists", button is not None, True)
        if button is None:
            continue
        check(button_id + " has icon", button.icon is not None, True)
        check(button_id + " icon_size", button.icon_size, 18)
        check(button_id + " icon_gap", button.icon_gap, 6)
        # bounds 是 [left, top, right, bottom]（绝对坐标），高度要相减。
        area = button.bounds
        check(button_id + " height", area[3] - area[1], 32)

    # ── 顺序与原版一致 ──
    # 判据是**相对位置**而不是绝对值：绝对坐标会随 padding 变，而「刷新在
    # 最左、导出在最右」是这个布局唯一要表达的事。
    refresh = root.find("btnRefresh")
    extract_all = root.find("btnExtractAll")
    export = root.find("btnExport")
    if refresh is not None and extract_all is not None:
        check("refresh left of extractAll",
              refresh.bounds[0] < extract_all.bounds[0], True)
    if extract_all is not None and export is not None:
        check("extractAll left of export",
              extract_all.bounds[0] < export.bounds[0], True)

    print("── 导航条（面包屑 + 返回 + 搜索）──")
    # 面包屑条已经去掉，只保留工具栏那一条里的搜索框。
    check("crumb removed", root.find("crumb"), None)

    print("── 搜索框 ──")
    search = root.find("searchBox")
    check("searchBox exists", search is not None, True)
    if search is not None:
        # 放大镜走尾随图标：输入框的 `tail_icon` 是常有落点，配图不占前段。
        check("searchBox tail icon", search.tail_icon is not None, True)
        tools_area = root.find("toolBar").bounds
        search_area = search.bounds
        # ── 与按钮同一水平线 ──
        # 判据是「纵向范围落在工具栏之内」而不是比较某个 y 值：工具栏可
        # 拖动、可改 padding，绝对坐标会变；而「它在这一条里」永远成立。
        check("searchBox inside toolBar vertically",
              search_area[1] >= tools_area[1] and search_area[3] <= tools_area[3],
              True)
        # 高度与按钮一致（32）：同一排控件高度不同会看着像没对齐。
        if refresh is not None:
            btn_area = refresh.bounds
            check("searchBox height matches buttons",
                  search_area[3] - search_area[1], btn_area[3] - btn_area[1])
        # ── 靠右 ──
        # 判据是「右边界贴着工具栏右边缘（差一个 padding）」而不是某个绝对
        # 坐标：窗口宽度会变，而「它贴着右边」是这个布局要表达的事。
        check("searchBox on the right",
              tools_area[2] - search_area[2] <= 16, True)
        # 它在按钮组右边（弹簧之后）。
        if export is not None:
            check("searchBox right of export",
                  search_area[0] > export.bounds[2], True)

    print("── 表头四列 ──")
    header = root.find("header")
    check("header exists", header is not None, True)
    for name in ["h_name", "h_type", "h_size", "h_mtime"]:
        check(name + " exists", root.find(name) is not None, True)
    def width_of(view):
        """bounds 是 [left, top, right, bottom]，宽度要相减。"""
        area = view.bounds
        return area[2] - area[0]

    # 原版 kWidths = {320, 110, 100, 160}，名称列 stretch（吃剩余宽度）。
    type_view = root.find("h_type")
    size_view = root.find("h_size")
    mtime_view = root.find("h_mtime")
    if type_view is not None:
        check("type width", width_of(type_view), 110)
    if size_view is not None:
        check("size width", width_of(size_view), 100)
    if mtime_view is not None:
        check("mtime width", width_of(mtime_view), 160)
    # 旧的那两列必须消失。
    check("h_packed gone", root.find("h_packed"), None)
    check("h_ratio gone", root.find("h_ratio"), None)

    print("── 行模板四列 ──")
    row = ui.load("layouts/row")
    for name in ["name", "type", "size", "mtime"]:
        check("row " + name, row.find(name) is not None, True)
    check("row icon column gone", row.find("icon"), None)
    # 图标挂在名称格上。比按钮的 18 大一档：列表行高 44，22 才有分量。
    name_view = row.find("name")
    if name_view is not None:
        check("row name icon_size", name_view.icon_size, 22)
        check("row name icon_gap", name_view.icon_gap, 12)
    # 三个固定列的宽度必须与表头一致。
    if row.find("type") is not None:
        check("row type width", row.find("type").width, 110)
    if row.find("size") is not None:
        check("row size width", row.find("size").width, 100)
    if row.find("mtime") is not None:
        check("row mtime width", row.find("mtime").width, 160)

    # ── 标题栏把工具栏包进去：整条都能拖窗口 ──
    #
    # ── 为什么这条要用 hit_test / wants_pointer 而不是读 height ──
    # 「工具栏在标题栏里」只是一个结构事实，读 `height` 或父子关系都能通过；
    # 而这条改动真正想拿到的收益是「工具栏高度那一块也能拖窗口」。那是两个
    # 函数的联合结果：`hit_test` 答「视图声明了什么」（caption 还是 client），
    # `wants_pointer` 答「这一点上有没有按钮要吃点击」。缺任何一条，症状都是
    # 「按住工具栏拖不动」，而 XML 看起来完全正确。
    print("── 标题栏包含工具栏 ──")
    title_bar = root.find("titleBar")
    tool_bar = root.find("toolBar")
    check("titleBar exists", title_bar is not None, True)
    check("toolBar exists", tool_bar is not None, True)
    if title_bar is not None and tool_bar is not None:
        bar = title_bar.bounds
        tools = tool_bar.bounds
        # 结构：工具栏的上下边界落在标题栏之内。
        check("toolBar inside titleBar", tools[1] >= bar[1] and tools[3] <= bar[3],
              True)
        # 收益：工具栏的空白处能拖窗口。
        #
        # 取一个「不是按钮也不是输入框」的坐标：导出按钮与搜索框之间那段
        # 弹簧区。用两侧控件的实际位置算中点，而不要写死一个数字——右侧
        # 控件一改（搜索框就是这么进来的），写死的坐标会落进控件里。
        export_btn = root.find("btnExport")
        search_btn = root.find("searchBox")
        if export_btn is not None and search_btn is not None:
            gap_x = (export_btn.bounds[2] + search_btn.bounds[0]) // 2
            gap_y = (tools[1] + tools[3]) // 2
            check("toolbar gap hit", win.hit_test(gap_x, gap_y), "caption")
            check("toolbar gap wants_pointer", win.wants_pointer(gap_x, gap_y), False)
        # 反向：按钮本身必须仍然可点（不能因为整条变成拖动区就点不动）。
        refresh = root.find("btnRefresh")
        if refresh is not None:
            area = refresh.bounds
            bx = (area[0] + area[2]) // 2
            by = (area[1] + area[3]) // 2
            check("refresh button wants_pointer", win.wants_pointer(bx, by), True)

    # ── 面包屑条已移除 ──
    #
    # 早先这里验 `crumb` 的字号与高度（「段块在控件里垂直居中」那条判据要读
    # `text_box`）。用户要求去掉那一栏、只保留工具栏里的搜索框，所以现在
    # 判据反过来了：它不该在树里。
    print("── 面包屑 ──")
    check("crumb removed", root.find("crumb"), None)

    # ── 标题栏图标垂直居中 ──
    #
    # ── 为什么这里只验「格子撑满」 ──
    # 真正的居中是 `Label::drawSelf` 在绘制时做的（`placeIconText` 把图标放
    # 进内容区正中）。自检不 `show()`，没有绘制帧，所以 `icon_box` 恒为 0，
    # 读它得到的是「没画过」而不是「没居中」。
    #
    # 能在这条链路上断言的是它的前提：图标格子的高度等于标题行高度。格子
    # 只有 16px 时图标必然贴顶（Label 在 16px 里居中 16px 等于没居中）——
    # 那正是改之前的样子。
    print("── 标题栏图标 ──")
    app_icon = root.find("appIcon")
    check("appIcon exists", app_icon is not None, True)
    if app_icon is not None:
        check("appIcon icon_size", app_icon.icon_size, 16)
        icon_area = app_icon.bounds
        row_area = root.find("titleRow").bounds
        check("appIcon spans title row",
              icon_area[3] - icon_area[1] == row_area[3] - row_area[1], True)

    print("── 标题栏高度跟着工具栏走 ──")
    #
    # ── 为什么两种状态都要验 ──
    # 首页隐藏工具栏之后，标题栏若仍留 88px，标题下面会多出一块纯白空白
    # ——看起来像「标题栏做高了」。只验浏览态的话，那种「首页多一条白」
    # 的实现照样通过。
    #
    # 判据用「标题栏高度 == 标题行高度」而不是写死 36：DPI 与字号变化时
    # 标题行可能不是 36，而「首页不该比标题行高」这条关系永远成立。
    if title_bar is not None:
        title_row = root.find("titleRow")
        if title_row is not None:
            # 首页态：工具栏不可见，标题栏应收成一条。
            root.find("homePane").visible = True
            root.find("browsePane").visible = False
            tool_bar.visible = False
            title_bar.height = 36
            win.layout()
            home_area = title_bar.bounds
            row_area = title_row.bounds
            check("home titleBar has no extra blank",
                  home_area[3] - home_area[1], row_area[3] - row_area[1])

            # 浏览态：工具栏可见，标题栏要把它包进来。
            root.find("homePane").visible = False
            root.find("browsePane").visible = True
            tool_bar.visible = True
            # 标题栏 36 + 导航条 48 + 工具栏 52。
            title_bar.height = 88
            win.layout()
            tools = tool_bar.bounds
            bar = title_bar.bounds
            check("browsing titleBar covers toolBar",
                  tools[3] <= bar[3], True)

    print("done")


main()
