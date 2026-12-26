"""AiPic 主窗口：装配、交互、翻页。

── 界面结构对齐原版（AiPic_bak）──
左：208px 缩略图侧栏（可收起，开关在状态栏最左）；右：看图区 + 下面独立
一条 52px 工具栏；底部 36px 状态栏横跨整窗。这不是「差不多就行」——用户
从原版换过来时，按钮位置、状态栏内容、快捷键都要对得上。

── 看图区是原生控件（ui.photo）──
早先它是一段 Python `on_paint`：每帧自己算几何、再发上千次跨语言绘制调用。
滚轮缩放在那种写法下是肉眼可见的卡。现在绘制、动画、像素网格、坐标反解全
在 C++ 的 `PhotoView` 里，脚本只做三件事：把图片字节交给它、把工具栏按钮
接到它的方法、把它的状态读出来写进状态栏。

── 为什么状态都在 `self` 上 ──
`ui` 的回调是脚本方法，每次调用都是同一个对象上的方法。没有「这个窗口的
全局变量」可依赖——脚本可能被打包成 exe 反复运行，而模块级变量在两次
`App()` 之间是共享的。所以「当前路径」「同目录列表」只能是实例字段。
"""

import os.path

import ui

import image

import src.core.siblings as siblings

# 原版窗口尺寸（`AiPic_bak/src/app/main.cpp` 的 kDefW/kDefH）。
DEFAULT_WIDTH = 1180
DEFAULT_HEIGHT = 760
MIN_WIDTH = 520
MIN_HEIGHT = 360


class AiPicApp:
    def __init__(self):
        self.win = ui.window("爱图")
        self.win.width = DEFAULT_WIDTH
        self.win.height = DEFAULT_HEIGHT
        self.win.min_width = MIN_WIDTH
        self.win.min_height = MIN_HEIGHT
        self.win.center_on_screen = True
        # 标题栏自己画：原版就是自绘的（左侧图标 + 文件名，右侧「编辑」按钮
        # 与三个系统按钮）。系统标题栏画不出那个按钮，配色也不跟 themes.xml。
        # 这条只让出标题栏那一条，边框、投影、贴边吸附、八向缩放都还在。
        self.win.system_frame = False

        # 任务栏 / Alt+Tab 的图标用原版那份 `logo.png`。
        app_icon = ui.icon("logo.png")
        if app_icon is not None:
            self.win.icon = app_icon

        self.root = ui.load("layouts/main")
        self.win.set_content(self.root)

        self.home_pane = self.root.find("homePane")
        self.side_panel = self.root.find("sidePanel")
        self.thumbs = self.root.find("thumbs")
        self.thumbs_host = self.root.find("thumbsHost")
        self.panel_toggle = self.root.find("panelToggle")
        self.status_bar = self.root.find("status")
        self.tool_bar = self.root.find("toolBar")
        self.btn_home_open = self.root.find("btnHomeOpen")
        self.btn_zoom_in = self.root.find("btnZoomIn")
        self.btn_zoom_out = self.root.find("btnZoomOut")
        self.btn_fit = self.root.find("btnFit")
        self.btn_actual = self.root.find("btnActual")
        self.btn_rotate = self.root.find("btnRotate")
        self.btn_present = self.root.find("btnPresent")
        self.btn_save_as = self.root.find("btnSaveAs")

        # ── 标题栏 ──
        self.title_text = self.root.find("titleText")
        self.btn_edit = self.root.find("btnEdit")

        # 看图区。布局里那个占位 `View` 换成原生看图控件：它自带滚轮缩放、
        # 拖动、双击、像素网格与旋转动画。
        self.stage = self.root.find("stage")
        self.placeholder = self.root.find("photo")
        self.photo_view = ui.photo()
        self.photo_view.width = "match"
        self.photo_view.height = "match"
        self.stage.add(self.photo_view)
        if self.placeholder is not None:
            # 占位那块只用来在 XML 里标位置，真正的绘制交给 photo_view。
            self.placeholder.visible = False

        # 当前图的元信息（路径、原始尺寸）。像素本身在 photo_view 里。
        self.current_path = ""
        self.image_width = 0
        self.image_height = 0
        self.image_alpha = False
        # 同目录列表与当前下标（翻页用）。
        self.nav_paths = []
        self.nav_index = -1
        # 侧栏是否收起。原版默认展开。
        self.panel_collapsed = False
        # 侧栏展开时的宽度（布局里给的那个值）。
        self.panel_width = 208
        # 缩略图卡片视图（图片打开后按需建）。
        self.thumb_views = []
        # 解码后的缩略图位图，按路径缓存（翻页时同目录反复重建，不必重复解码）。
        self.thumb_cache = {}

        self.wire()

    # ── 有没有图 ──

    def has_image(self):
        return self.photo_view.has_image

    # ── 接线 ──

    def wire(self):
        # 看图控件自己处理滚轮、拖动、双击；脚本只需要它的「状态变了」通知，
        # 用来刷新状态栏。不再有 on_paint / on_mouse_move / on_wheel 那一套
        # 坐标换算——那些正是卡顿的来源。
        self.photo_view.on_change = self.on_photo_changed

        self.btn_home_open.on_click = self.on_open
        self.btn_zoom_in.on_click = self.on_zoom_in
        self.btn_zoom_out.on_click = self.on_zoom_out
        self.btn_fit.on_click = self.on_fit
        self.btn_actual.on_click = self.on_actual
        self.btn_rotate.on_click = self.on_rotate
        self.btn_present.on_click = self.on_present
        if self.btn_edit is not None:
            self.btn_edit.on_click = self.on_edit
        # 另存为还没实现：按钮置灰（refresh_toolbar 会按有没有图控制）
        self.panel_toggle.on_click = self.on_toggle_panel

        self.win.key = self.on_key
        self.win.drop = self.on_drop
        self.win.resize = self.on_resize

    # ── 状态 ──

    def refresh_stage(self):
        """有图/无图决定谁显示，以及侧栏该不该出现。

        侧栏只在**有图**时才有意义：空状态页要独占整块宽度。开关按钮跟着一起
        隐——侧栏都不在，按钮点了也没有可见结果。
        """
        has = self.has_image()
        self.home_pane.visible = not has
        self.photo_view.visible = has
        self.side_panel.visible = has
        self.panel_toggle.visible = has
        self.refresh_toolbar()
        self.refresh_status()
        self.win.invalidate()

    def refresh_toolbar(self):
        """没有图时工具栏按钮全部置灰。

        原版就是这么做的：一个「放大」按钮在空状态页上按下去没有任何结果，
        而灰掉本身就说明了「先打开一张图」。
        """
        has = self.has_image()
        for button in (self.btn_zoom_in, self.btn_zoom_out, self.btn_fit,
                       self.btn_actual, self.btn_rotate, self.btn_present,
                       self.btn_save_as):
            if button is not None:
                button.enabled = has

    def refresh_status(self):
        """状态栏：左侧路径 + 胶囊（格式/分辨率/大小/第几张），右侧倍数与坐标。

        版式与原版 `StatusBar` 一致——胶囊先占位、路径只拿剩下的宽度并从左侧
        裁。所以这里只负责**算出内容**，排布交给控件。
        """
        status = self.status_bar
        if status is None:
            return

        if not self.has_image():
            status.left = "没有打开图片"
            status.tag = ""
            status.badges = []
            status.right = "拖入图片或用 Ctrl+O 打开"
            return

        status.left = self.current_path
        # 格式标签单独一个胶囊：它是「这是什么文件」，与规格不是一类。
        status.tag = _format_label(self.current_path)

        # 分辨率、文件大小、第几张：三样都是「关于这张图」的规格。
        badges = []
        badges.append(str(self.image_width) + "×" + str(self.image_height))

        # 文件大小：读不到就不给这个胶囊，比显示 0 B 诚实。
        size = 0
        try:
            size = os.path.getsize(self.current_path)
        except Exception:
            size = 0
        if size is not None and size > 0:
            badges.append(_format_bytes(size))

        # 第几张 / 共几张：只在同目录有多张时才有意义。
        count = len(self.nav_paths)
        if count > 1 and self.nav_index >= 0:
            badges.append(str(self.nav_index + 1) + "/" + str(count))
        status.badges = badges

        # 右侧：缩放、坐标、旋转。分隔符用原版那个「  ·  」。
        right = _format_zoom(self.photo_view.zoom)
        pixel = self.pixel_readout()
        if pixel != "":
            right += "  ·  " + pixel
        angle = self.photo_view.rotation
        if angle != 0:
            right += "  ·  旋转 " + str(angle) + "°"
        status.right = right

    def _status_error(self, message):
        """打开失败时在状态栏报一句。

        走字段形态而不是塞进某个子 Label：状态栏现在只有一套渲染路径，
        两个地方各写一份「错误怎么显示」必然漂移。
        """
        status = self.status_bar
        if status is None:
            return
        status.left = message
        status.tag = ""
        status.badges = []
        status.right = ""

    def pixel_readout(self):
        """状态栏的像素坐标。

        放大到像素级时用户要能报出「我看的是哪个点」。优先用指针下的像素；
        指针在图外（或还没进过看图区）才退回视图中心——那时中心那个数是
        唯一有意义的「当前看着哪儿」。这两条都在控件里算：它才知道当前的
        旋转、平移与取整基准。
        """
        if not self.has_image():
            return ""
        point = self.photo_view.mouse_pixel()
        if point is None:
            point = self.photo_view.center_pixel()
        if point is None:
            return ""
        return str(point[0]) + "," + str(point[1])

    def refresh_title(self):
        # 原版标题只放文件名（分辨率、序号都在状态栏），无图时是应用名。
        name = "爱图"
        if self.has_image():
            name = _base_name(self.current_path)
        # 两处都要写：`win.title` 是任务栏与 Alt+Tab 显示的那个，
        # 自绘标题栏里的 `titleText` 是窗口里看得见的那个。
        self.win.title = name
        if self.title_text is not None:
            self.title_text.text = name

    def refresh_thumbs(self):
        """重建缩略图列表。

        ── 结构与原版 ThumbnailStrip 对齐 ──
        原版每张是一个**卡片**：白底、圆角、四周留白、图区高 92（设计值）、
        图下面一行文件名。卡片之间间距 8，外面再留 10 的边距。

        这里用 `LinearLayout` 套 `ImageView` + `TextView` 拼同一个形状。

        ── 宽度为什么在脚本里算死 ──
        `width="match"` 在 `ScrollView` 里量出来的是「父给的可用宽度」，不是
        侧栏那 208。于是缩略图会横跨到看图区上（实测 1207 宽）。所以宽度必须
        按侧栏宽减去边距算出来给死。
        """
        for view in self.thumb_views:
            self.thumbs_host.remove(view)
        self.thumb_views = []

        count = len(self.nav_paths)
        if count == 0:
            return

        # 与 AiUI `ThumbnailStyle` 的默认值同源（96 DPI 设计值）。
        #
        # `item_gap` 是 16 而不是 8：原版那个默认值注释里写明了理由——
        # 「必须大于阴影两侧扩散之和，否则相邻卡片的阴影会连成一片」。
        # 阴影扩散 4、上下各 4，两张卡片的阴影刚好相接；挤到 8 就会叠成一团。
        side_margin = 10
        item_gap = 16
        card_pad = 8
        thumb_h = 92
        label_h = 18
        label_gap = 6
        # 滚动条浮层压住卡片右下角会很难看，所以卡片的右边界要让出它。
        # 原版 `itemRect` 里是 `right - scrollBarReserve()`，那条滚动条
        # 13 设计值宽；AiPy 的 `ScrollView` 滚动条也是浮层（不占布局），
        # 所以这一让必须由这里补——否则卡片会顶到滚动条底下。
        scroll_bar = 13

        card_w = self.panel_width - side_margin * 2 - scroll_bar
        if card_w < 60:
            card_w = 60
        img_w = card_w - card_pad * 2
        if img_w < 40:
            img_w = 40
        card_h = card_pad * 2 + thumb_h + label_gap + label_h

        self.thumbs_host.padding = side_margin
        self.thumbs_host.gap = item_gap

        for i in range(count):
            pic = self._thumb_picture(i)
            if pic is None:
                continue
            selected = (i == self.nav_index)
            card = ui.group()
            card.orientation = "vertical"
            card.width = card_w
            card.height = card_h
            # 这张卡片代表第几项：点击回调靠它反查（见 on_thumb_click）。
            card.value = i
            # 回调绑在**卡片**上，而不只是里面的图片与文字。
            #
            # 卡片有 `card_pad` 的内边距，那圈空白不属于图片也不属于文字；
            # 只绑子视图时点在空隙上没有视图接住，症状是「点卡片边缘没反应」。
            # 绑在卡片上就覆盖整块矩形——`view_at` 也是按整块算的。
            card.on_click = self.on_thumb_click
            # ── 选中不染整张卡片 ──
            #
            # 原版 `ThumbnailStrip::onPaint` 里写明了理由：「卡片始终是白的，
            # 只靠描边和名称颜色区分，否则缩略图会被蓝底透过来的色带干扰」。
            # 早先这里是整张卡片染成 #DCE7F7，浅色内容的图会透出蓝调。
            card.background = "#FFFFFF"
            card.border_radius = 8
            if selected:
                card.border_color = "#2563EB"
                card.border_width = 2
            card.padding = card_pad
            card.gap = label_gap

            # 图区衬底：图片按 contain 装进去，留白处不该是纯白——
            # 白底图上会看不出边界。原版用的是 blend(pane, ink, 0.09)，
            # 浅色主题下就是 #EDEDED。
            thumb = ui.image()
            thumb.width = img_w
            thumb.height = thumb_h
            thumb.fit = "contain"
            thumb.icon = pic
            thumb.background = "#EDEDED"
            thumb.border_radius = 4
            thumb.on_click = self.on_thumb_click
            card.add(thumb)

            name = ui.label(_base_name(self.nav_paths[i]))
            name.width = img_w
            name.height = label_h
            name.font_size = 12
            # 选中时名称用正文色，未选中用弱一档的灰（原版 t.text / t.textMuted）
            name.foreground = "#202020" if selected else "#666666"
            name.text_align = "center"
            name.ellipsis = True
            name.on_click = self.on_thumb_click
            card.add(name)

            self.thumbs_host.add(card)
            self.thumb_views.append(card)

        # ── 卡片阴影 ──
        #
        # 原版 `ThumbnailStrip::paintShadow` 用 6 层叠画：越外层扩得越多、
        # 浓度越低（alpha 按 (1-t)² 衰减，浓度集中在贴近卡片的一小圈）。
        # 一次一刀切的阴影会在边缘留下硬边，看着像描了一圈灰。
        #
        # 画在 `thumbsHost` 的 `on_paint` 里：它在子视图之前执行，所以阴影
        # 压在卡片底下。坐标是 host 局部坐标，滚动时随之平移，不必另算。
        self.thumb_shadow_card = (card_w, card_h)
        self.thumbs_host.on_paint = self.paint_thumb_shadows

    def paint_thumb_shadows(self, painter):
        """在缩略图卡片底下画一层柔和阴影。

        逐项照抄原版 `ThumbnailStrip::paintShadow`：6 层、扩边递增、浓度按
        `(1-t)²` 衰减。层数固定是有理由的——按扩散像素决定层数会让 1px 屏
        把全部浓度压在一条线上，反而发黑。

        ── 全部用设计值 ──
        `painter.fill_round_rect` 的参数是设计值（96 DPI），后端会自己按
        DPI 换算。这里再乘一次 `painter.scale / 96` 就是换算两遍，150% 屏上
        阴影会跑到卡片外面一大截。
        """
        if len(self.thumb_views) == 0:
            return
        spread = 4
        offset_y = 1
        radius = 8
        pad = 10
        gap = 16
        cw = self.thumb_shadow_card[0]
        ch = self.thumb_shadow_card[1]

        layers = 6
        view_h = painter.height
        for i in range(len(self.thumb_views)):
            top = pad + i * (ch + gap)
            if top > view_h + spread * 4:
                break
            if top + ch < -spread * 4:
                continue
            for layer in range(1, layers + 1):
                grow = int((spread * layer + layers - 1) / layers)
                t = float(layer) / float(layers)
                alpha = int(11.0 * (1.0 - t) * (1.0 - t) + 0.5)
                if alpha <= 0:
                    continue
                # `#AARRGGBB`：`parseColor` 认 8 位，alpha 在前。
                painter.fill_round_rect(
                    pad - grow, top - grow + offset_y,
                    cw + grow * 2, ch + grow * 2,
                    radius + grow,
                    "#" + _hex2(alpha) + "1A2230")

    def on_thumb_click(self, ev):
        """点缩略图 = 翻到那一张。

        ── 为什么不用坐标反算下标 ──
        `ev` 是**窗口坐标**，而 `view.bounds` 是**父容器局部坐标**。早先这里
        用 `ev[1] - bounds[1]` 算相对位置，缺了父容器在窗口里的原点，结果
        永远落在第一张卡片上；而第一张通常就是当前图 → 「点哪张都没反应」。

        现在问控件「这个坐标命中了谁」（`view_at`），卡片自己带着项号
        （`card.value = i`），图片与文字都挂在卡片下，往上找就能拿到。
        """
        host = self.thumbs_host
        if host is None:
            return
        index = host.view_at(ev[0], ev[1])
        if index is None:
            return
        if index < 0 or index >= len(self.nav_paths):
            return
        if index == self.nav_index:
            return
        self.open_path(self.nav_paths[index])

    def _thumb_picture(self, index):
        """缩略图用的位图（解码一次，按路径缓存）。

        ── 为什么缓存 ──
        侧栏每次重建都会重新 `ui.picture(data)`——一次 WIC 解码加一次位图
        拷贝。翻页时整列会重建，同一批文件被反复解码，那是纯粹的浪费。

        这里缓存的是**解码结果**，不是缩小后的副本：`Icon` 本身在绘制时按
        目标框缩，而缩小后的副本会让「点开大图」与缩略图看起来不一致（同一
        张图两份像素）。真正的性能问题在绘制，不在这一层。
        """
        if index < 0 or index >= len(self.nav_paths):
            return None
        path = self.nav_paths[index]
        cached = self.thumb_cache.get(path)
        if cached is not None:
            return cached
        data = _read_bytes(path)
        if data is None:
            return None
        picture = ui.picture(data)
        if picture is None:
            return None
        self.thumb_cache[path] = picture
        return picture

    # ── 打开 ──

    def open_path(self, path):
        """打开一张图。失败时保持现状——用户点错一个文件不该把当前图弄丢。"""
        data = _read_bytes(path)
        if data is None:
            self._status_error("打不开：" + _base_name(path))
            return False
        info = image.info(data)
        if info is None:
            self._status_error("不是能识别的图片：" + _base_name(path))
            return False

        # 解码与像素都在控件里：给它字节，它自己按文件头判断格式与 alpha。
        # 先设属性再加进树之前也可以，但这里是运行期换图——属性一设就会
        # 重新布局（紧跟 `fit = True`），所以顺序是「换字节 → 适应窗口」。
        self.photo_view.image = data
        if not self.photo_view.has_image:
            self._status_error("解码失败：" + _base_name(path))
            return False

        self.current_path = os.path.abspath(path)
        self.image_width = info["width"]
        self.image_height = info["height"]
        self.image_alpha = info["has_alpha"]

        # 换图意味着换内容：适应窗口、方向归零。控件在 loadBytes 里已经
        # 归零了方向并适应过一次；这里再显式 fit 一次是为了「窗口刚排好版」。
        self.photo_view.fit = True

        new_paths, new_index = siblings.siblings(self.current_path)
        # 同目录翻页不清缓存——那是缓存的意义。换了目录才清，否则还贴着
        # 上一个目录的缩略图。
        if len(new_paths) != len(self.nav_paths):
            self.thumb_cache = {}
        else:
            same = True
            for i in range(len(new_paths)):
                if new_paths[i] != self.nav_paths[i]:
                    same = False
                    break
            if not same:
                self.thumb_cache = {}
        self.nav_paths = new_paths
        self.nav_index = new_index
        self.refresh_stage()
        self.refresh_thumbs()
        self.refresh_title()
        return True

    def pick_and_open(self):
        path = ui_dialog_open()
        if path is None:
            return
        self.open_path(path)

    def step_image(self, delta):
        if len(self.nav_paths) == 0 or delta == 0:
            return False
        target = self.nav_index + delta
        if target < 0 or target >= len(self.nav_paths):
            return False
        return self.open_path(self.nav_paths[target])

    # ── 回调：按钮 ──

    def on_open(self, ev):
        self.pick_and_open()

    def on_zoom_in(self, ev):
        if self.has_image():
            self.photo_view.zoom_by(1.25)

    def on_zoom_out(self, ev):
        if self.has_image():
            self.photo_view.zoom_by(1.0 / 1.25)

    def on_fit(self, ev):
        if self.has_image():
            self.photo_view.fit = True

    def on_actual(self, ev):
        if self.has_image():
            self.photo_view.zoom = 1.0

    def on_rotate(self, ev):
        if self.has_image():
            self.photo_view.rotation = self._next_rotation()

    def on_edit(self, ev):
        """用编辑器打开当前图。

        编辑器是**同目录下的另一个 exe**：把文件名换掉即可，不猜安装位置。
        参数要加引号——路径里带空格时不然会被拆成两段。
        """
        if not self.has_image():
            return
        import os
        import os.path
        self_exe = self._executable_path()
        if self_exe == "":
            return
        folder = os.path.dirname(self_exe)
        editor = os.path.join(folder, "AiPicEditor.exe")
        if not os.path.exists(editor):
            return
        os.launch(editor, "\"" + self.current_path + "\"", folder)

    def _executable_path(self):
        """当前 exe 的路径。`sys.executable()` 在 AiPy 里是宿主进程的映像。"""
        import sys
        return sys.executable()

    def _next_rotation(self):
        """下一次「右转」该落到哪个绝对角度（0/90/180/270）。

        控件收的是绝对值而不是「再转几格」，所以这里按当前角度加 90 取模。
        """
        angle = self.photo_view.rotation + 90
        if angle >= 360:
            angle -= 360
        return angle

    def on_present(self, ev):
        """全屏演示。原版是 F5 切换、Esc 退出。

        `ui` 还没有独立的全屏开关（无边框 + 铺满屏幕要另做一套进入/退出与
        光标管理），这里先不做。按钮保持可见但点了没有结果，与另存为同一条
        说明——不假装做了。
        """
        return

    def on_toggle_panel(self, ev):
        """收起/展开侧栏。

        原版是宽度动画；这里直接改宽度（收起归零）。宽度变化会让看图区变大，
        而「适应窗口」的图会在下一次布局时自己重算——用户手动调过的倍数不受
        影响。
        """
        self.panel_collapsed = not self.panel_collapsed
        if self.panel_collapsed:
            self.side_panel.width = 0
            self.side_panel.visible = False
            self.panel_toggle.icon = ui.icon("chevron-right")
        else:
            self.side_panel.width = self.panel_width
            self.side_panel.visible = True
            self.panel_toggle.icon = ui.icon("chevron-left")
        self.win.layout()
        self.win.invalidate()

    def on_photo_changed(self, ev):
        """控件状态变了（缩放、平移、旋转、指针移动）：刷新状态栏。

        这个回调可能每帧来一次（缩放动画），所以里面只做「读值写文本」，
        不触碰布局。
        """
        self.refresh_status()

    # ── 回调：窗口 ──

    def on_key(self, ev):
        """快捷键对齐原版。

        原版：←↑PageUp 上一张、→↓PageDown 下一张、F5 演示、Esc 退演示、
        0 适应窗口、1 原大、Ctrl+O 打开、Ctrl+S 另存为。
        """
        key = ev[0]
        if key == "Ctrl+O":
            self.pick_and_open()
            return
        if not self.has_image():
            return
        if key == "Left" or key == "Up" or key == "PageUp":
            self.step_image(-1)
        elif key == "Right" or key == "Down" or key == "PageDown":
            self.step_image(1)
        elif key == "0":
            self.on_fit(None)
        elif key == "1":
            self.on_actual(None)

    def on_drop(self, ev):
        # 拖放给的是一次的全部路径。只开第一张：看图是单图工具，
        # 多张一起拖进来时用户想知道的是「哪一张被我拖进来了」。
        paths = ev
        if len(paths) == 0:
            return
        self.open_path(paths[0])

    def on_resize(self, ev):
        # 窗口尺寸变了：「适应窗口」的图由控件自己在 layout 里重算倍数，
        # 这里只需刷新状态栏（倍数可能变了）。
        self.refresh_status()

    def close_image(self):
        self.photo_view.image = None
        self.current_path = ""
        self.image_width = 0
        self.image_height = 0
        self.nav_paths = []
        self.nav_index = -1
        self.refresh_thumbs()
        self.refresh_stage()
        self.refresh_title()

    # ── 启动 ──

    def run(self):
        self.refresh_stage()
        self.win.layout()
        # 布局之后 bounds 才是真的（之前是 0 或旧值）。有图时按真实尺寸
        # 重算一次「适应窗口」，否则会按错的尺寸定倍数。
        self.refit_after_layout()
        # 证据打在 show() 之前：show 阻塞在消息循环里，而那正是测试要读
        # 这些行的时刻。
        self.print_evidence()
        self.win.show()

    def refit_after_layout(self):
        """布局完成后再定一次倍数。

        `open_path` 可能发生在窗口还没排过版的时候——那时尺寸是 0，
        算出来的「适应窗口」倍数会是 1.0，图就贴在左上角。这一步在
        `layout()` 之后、`show()` 之前补一次。
        """
        if not self.has_image():
            return
        self.photo_view.fit = True

    def print_evidence(self):
        print("window:" + self.win.title)
        print("home_visible:" + str(self.home_pane.visible))
        print("stage:" + str(self.photo_view.bounds[2] - self.photo_view.bounds[0])
              + "x" + str(self.photo_view.bounds[3] - self.photo_view.bounds[1]))
        print("tool_visible:" + str(self.tool_bar.visible))
        print("panel_visible:" + str(self.side_panel.visible))
        print("status:" + self.status_bar.left)
        print("status_badges:" + "|".join(self.status_bar.badges))
        print("status_right:" + self.status_bar.right)
        # 缩略图：条数 + 第一条的框。点击翻页靠 `view_at` 反查，坏了在
        # 这里能看见（`check_aipic.py` 断言这两行）。
        if len(self.thumb_views) > 0:
            box = self.thumb_views[0].bounds
            print("thumb_box:" + str(box[0]) + "," + str(box[1]) + ","
                  + str(box[2]) + "," + str(box[3]))
            print("thumb_count:" + str(len(self.thumb_views)))


def _read_bytes(path):
    handle = open(path, "rb")
    if handle is None:
        return None
    data = handle.read()
    handle.close()
    return data


def _base_name(path):
    """取文件名。`os.path.basename` 已经认两种分隔符，这里直接用。"""
    return os.path.basename(path)


def _extension(path):
    """小写扩展名（含点）。没扩展名时返回空串。

    ── 为什么不用 `rfind` ──
    AiPy 的字符串没有这个方法。`split` 之后取最后一段与 `rfind` 等价，
    而「最后一个点」正是我们要的：`a.tar.gz` 得 `.gz`。
    """
    parts = _base_name(path).split(".")
    if len(parts) < 2:
        return ""
    # `.gitignore` 这类「点开头」没有扩展名：`split` 会给出一个空首段。
    if parts[0] == "" and len(parts) == 2:
        return ""
    return "." + parts[len(parts) - 1].lower()


def _format_label(path):
    """格式标签：状态栏第一个胶囊。逐项照抄原版 `util::FormatLabel`。

    没有专门文案时退回去掉点的大写后缀——用户至少能认出自己存的是什么。
    """
    ext = _extension(path)
    if ext == ".png":
        return "PNG"
    if ext == ".jpg" or ext == ".jpeg" or ext == ".jpe":
        return "JPEG"
    if ext == ".bmp":
        return "BMP"
    if ext == ".gif":
        return "GIF"
    if ext == ".tif" or ext == ".tiff":
        return "TIFF"
    if ext == ".ico":
        return "ICO"
    if ext == ".webp":
        return "WEBP"
    if ext == "":
        return ""
    return ext[1:].upper()


def _format_zoom(zoom):
    """缩放百分比。低于 100% 时保留一位小数：50% 与 52% 对用户是两回事。"""
    percent = int(zoom * 100.0 + 0.5)
    if percent < 100:
        tenth = int(zoom * 1000.0 + 0.5) % 10
        return str(percent) + "." + str(tenth) + "%"
    return str(percent) + "%"


def _format_bytes(count):
    """文件大小。1024 进制，与资源管理器和系统属性里的数字一致。

    小于 10 时留一位小数，否则 1.9KB 与 2KB 分不出来。
    """
    if count < 1024:
        return str(count) + " B"
    kb = count / 1024.0
    if kb < 1024.0:
        if kb < 10.0:
            return _one_decimal(kb) + " KB"
        return str(int(kb + 0.5)) + " KB"
    mb = kb / 1024.0
    if mb < 1024.0:
        if mb < 10.0:
            return _one_decimal(mb) + " MB"
        return str(int(mb + 0.5)) + " MB"
    gb = mb / 1024.0
    return _one_decimal(gb) + " GB"


def _one_decimal(value):
    """一位小数，四舍五入。写成两个整数是为了不引入浮点格式化。"""
    scaled = int(value * 10.0 + 0.5)
    return str(scaled // 10) + "." + str(scaled % 10)


def _hex2(value):
    """0..255 → 两位大写十六进制。AiPy 没有 `%02X`，手写查表最省。"""
    digits = "0123456789ABCDEF"
    v = value
    if v < 0:
        v = 0
    if v > 255:
        v = 255
    return digits[v // 16] + digits[v % 16]


def ui_dialog_open():
    """弹系统文件对话框。单独一个函数是为了让「没有 filedialog 库时」只有
    一处需要改——现在是硬依赖，直接导入。
    """
    import os.filedialog
    filters = ["图片 (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.ico;*.webp)",
               "*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.ico;*.webp",
               "所有文件 (*.*)", "*.*"]
    return os.filedialog.open("打开图片", filters, "", False)


def main():
    """入口：把命令行里带的图片路径打开，然后进消息循环。

    ── 为什么先 open 再 show ──
    `open_path` 里要量看图区尺寸来算「适应窗口」，而那个尺寸只有布局之后
    才有。所以顺序是「建树 → 布局 → 打开 → 显示」，打开时窗口还没出现，
    用户看不到缩放跳一下。
    """
    import sys

    app = AiPicApp()
    app.win.layout()

    args = sys.argv()

    # ── 自检：不开窗口，只跑几何判据 ──
    #
    # 放在建窗口之后（`ui` 的运行时在那时才初始化好图片解码器），但在
    # `show()` 之前返回——自检是一个命令行动作，不该弹一个窗口出来。
    if len(args) > 2 and args[1] == "--selftest":
        import src.core.selftest as selftest
        return selftest.selftest(args[2], app)

    if len(args) > 1:
        app.open_path(args[1])

    # 有图/无图决定谁显示；没图时首页与工具栏的状态就定在这里。
    app.refresh_stage()
    app.win.layout()
    # 布局之后 bounds 才是真的：有图时按真实尺寸重算一次「适应窗口」，
    # 否则会按布局前的错误尺寸定倍数。
    app.refit_after_layout()
    app.print_evidence()
    app.win.show()
