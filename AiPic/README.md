# AiPic

看图工具。**纯 Python**（AiPy），界面用 AiPy 的 `ui` 库，图片解码/编码用
`image` 库。C++ 版（`AiUI`）保留在旁边的 `AiPic_bak/`，两者功能对齐、实现
路线不同，便于对照。

## 功能

- **打开**：双击进首页；命令行带路径直接显示 `AiPic.exe <图片>`；也能把
  图片拖进窗口
- **缩放**：滚轮按 1.15 倍步进、以鼠标位置为不动点；工具栏有放大 / 缩小 /
  适应窗口 / 1:1；双击在「整图」与「原始大小」之间切换。放大到 3 倍以上
  自动改用最近邻采样，凑近看到的是像素格而不是插值糊块
- **平移**：按住左键拖动；图比窗口小的方向锁在居中，不会被拖出屏幕
- **旋转**：工具栏的 `↻` 顺时针 90°。只做绘制变换、不重采样，来回转不掉画质
- **像素网格**：放大到 1000% 以上叠一层网格，每格显示该像素的 R / G / B
  三个数值；格子里数字随格子变大淡入
- **缩放浮层**：缩放进行中在画面中央显示当前倍数，停下就淡出
- **状态栏**：报文件名与原始尺寸、指针下的像素坐标、当前缩放比与旋转角
- **翻页**：`←` / `→` 在同目录图片间切换，顺序与资源管理器一致
  （`2.png` 在 `10.png` 前）
- 快捷键：`0` 适应窗口、`1` 原大、`←`/`→` 翻页、`Ctrl+O` 打开

支持格式：PNG / JPEG / BMP / GIF / TIFF / ICO / WEBP（解码走系统图像库）。

## 目录

```
aipic.py              入口（必须在根：pcc 的资源根是入口同级的 assets/）
assets/layouts/       界面布局（构建期编译成二进制，运行期没有 XML）
src/main.py           窗口装配、交互、翻页
src/core/siblings.py  同目录列表与自然排序
src/core/selftest.py  几何自检（`--selftest`）
tests/check_aipic.py 验收：打包、自检、窗口存活、翻页顺序
build_dist.py         打 dist/AiPic.exe
```

## 看图区是原生控件：`ui.photo`

早先它是一段 Python `on_paint`：每帧自己算几何，再发出成百上千次跨语言
绘制调用（`p.fill_rect` / `p.draw_image`）。几何本身不难，**难在次数**——
一屏像素网格是几百到几千格，每次都是一次跨语言调用。实测滚轮缩放在那种
写法下是肉眼可见的卡。

现在绘制、动画、像素网格、坐标反解全在 C++ 的 `PhotoView` 里
（`AiPy/src/libs/ui/src/widgets/photoview.cpp`），脚本只做三件事：

```python
pv = ui.photo()
pv.image = open(path, "rb").read()   # 一段字节，控件自己解码
pv.fit = True                        # 适应窗口
pv.zoom                              # 读当前倍数（状态栏用）
pv.rotation = 90                     # 转 90°（带动画）
pv.mouse_pixel()                     # 指针下的像素坐标
```

这是本库「自定义绘制只有 `on_paint` 一条路」的**唯一例外**，理由是可量测的
性能差异，不是「用 C++ 更舒服」。例外只开一个控件，且它的全部几何与动画
公式与原版逐行一致（见下面「动画」一节）。

## 与 C++ 版的对应关系

| 原版（AiUI） | 这一版（AiPy） |
|---|---|
| `AiUI::PhotoView` | `ui.photo()`（`PhotoView`，移植过来的同一个实现） |
| `Platform::loadImagePixels` | `image.info(bytes)`（尺寸与透明区） |
| `Platform::saveImagePixels` | `image.save(bytes, 格式)` / `image.rotate(bytes, 圈数, 格式)` |
| 位图解码给绘制用 | 控件内部 `native::loadImage`，不经脚本 |
| 像素网格 + RGB 三行数值 | 控件内部 `native::imagePixels` 一次读可见区域 |
| `setZoomBadgeVisible` | 控件内部的缩放浮层 |
| `AppStepImage` + `AppSiblingImages` | `src/core/siblings.py` + `step_image` |

原版把「像素矩阵」和「绘制位图」分成两份存（平台没有「从位图取像素」的
入口）。这里控件自己持有解码后的位图，网格读数直接问它——少一份数据，
也少一次「两份不同步」的可能。

## 动画：跟随与定点两条路

滚动缩放与按钮缩放不是同一种输入，所以走两条不同的路：

| 输入 | 模型 | 为什么 |
|---|---|---|
| 滚轮 | 逐帧跟随：`alpha = 1 - exp(-dt/τ)`，在对数倍数上收敛 | 连续输入时目标不断前移，剩余量变大、速度自动跟着变大；手一停按同一条指数曲线收尾。用固定时长时每格都要重启，速度每格归零再拉起，就是「一顿一顿」的来源 |
| 按钮 / 双击 / 旋转 / 适应窗口 | 固定时长 + smoothstep | 一次性动作要的正是「两端收住、不生硬」，与连续输入相反 |

四个配套细节缺一个都会退化成「不顺」：对数空间收敛（放大缩小快慢一致）、
真实帧间隔并夹在 1..64ms（定时器抖动不被放大）、新输入只推目标不重开
（重开就是把速度清零）、收尾时用锚定公式重算（连续滚动后旧目标已过时）。

**收尾判据与上限都是可配置的，而不是各自写死的数：**

- `animation_ms`（默认 180）：按钮 / 双击 / 旋转的固定时长。
- `max_zoom`（默认 256，即「放到最大」）：上限。收紧它之后 `zoom`、
  滚轮、`zoom_by` 全部受它约束，当前倍数超限时会立刻收进界内。
- 跟随动画的落位阈值 0.0005（对数差，即 0.05%）与原版一致。早先写成
  0.005 时手一停还要多跑十来帧，「滚完了还自己动一下」就是它。

**动画期间不逐帧回调脚本。** `tickFollow` 每帧只 `invalidateSelf()`，
不 `notifyChanged()`：后者会跑一遍脚本的状态栏刷新（读十几个属性、拼字符
串、写三个 Label），实测比绘制本身还贵。状态栏在起手与落位各刷新一次，
中间不跳数字——原版的 `PhotoView` 也是这个节奏。

帧间隔来自 `QueryPerformanceCounter`（`native::monotonicMillis`），不是
`GetTickCount64`——后者的 15.6ms 精度量出来的 dt 会在 0 与 31 之间跳，
指数衰减因此忽快忽慢。

## 为什么网格要一次读一块像素

`imagePixel` 每读一个像素就要锁一次位图。一屏网格可能是几百到几千格，逐点
调用实测会掉到个位数帧率。所以 `native::imagePixels(x, y, w, h)` 一次锁住
可见区域、按行拷出来。

返回的行数按**裁剪后**的实际高度算：传进去的框常超出图边界半格，库会裁到
图内。所以实际高度是 `像素数 / 请求宽度`，不能直接按请求高度当下标——那样
会越界读到下一行，症状是「一部分格子有数字、一部分没有」。

## 为看图补进 `ui` 的三条通用原语

都不是「为 AiPic 定做」——任何自绘视图都可能要：

| 入口 | 形状 | 为什么需要 |
|---|---|---|
| `Canvas::drawImageRegion` | 源子矩形 + 任意角度 + alpha | 旋转动画中途角度不是 90° 的倍数；放大到 1000% 时屏幕只覆盖几十个源像素，按子矩形画才不会让后端处理一块几百万像素的 dst |
| `Canvas::fillCheckerboard` | 一块矩形 + 两色 + 格子边长 | 半透明图的衬底。逐格 `fillRect` 一屏是上万次调用，后端一次纹理铺完 |
| `native::monotonicMillis` | 单调毫秒 | 动画与跟随都按真实帧间隔推进；系统时钟被改时不会让动画跳掉 |

另外 `View.on_wheel`（带指针坐标）、`View.on_double_click`、
`Icon.pixels(x, y, w, h)` 是上一版补的，仍在用。

## 为什么新增 `image` 库，而不是让 `ui` 自己读磁盘

`ui` 的图片只能「画出来给人看」：解码到平台位图就停在那，脚本拿不到尺寸、
也存不回文件。而看图要的三件事——量尺寸、按角度重排像素、另存——全是
「像素 / 编码」问题，与窗口无关。放进 `ui` 会让每个只画图标的程序都带上
解码器与编码器。

边界只有一句：**`image` 不 include 任何 `ui/*` 头，`ui` 不 include 任何
`image/*` 头**，两者靠 `bytes` 对接。`tests/libs/check_image.py` 静态扫
源码守这一条。

## 构建

```bat
:: 先构建 AiPy（产出 pcc.exe 与 *.pylib）
cmake -S ..\AiPy -B ..\AiPy\build\demo -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ..\AiPy\build\demo

:: 再打本工程
python build_dist.py
```

**前提：AiPy 必须检出在本工程的同级目录。** 需要 `image.pylib`（新库）与
`system.pylib`（`ui` 在里面）。缺库时 `pcc` 会明确报缺哪个文件。

产物是单个 `dist/AiPic.exe`，CRT 已静态链接，目标机无需装 VC++ 运行库，
也不需要 Python。

## 验证

```bat
:: 库层：image 的像素、旋转、编码、函数级按需
python ..\AiPy\tests\libs\check_image.py ..\AiPy\build\demo\pcc.exe ..\AiPy\build\demo ..\AiPy\build\demo

:: 应用层：打包、几何自检、窗口存活、翻页顺序、真实帧循环
python tests\check_aipic.py ..\AiPy\build\demo\pcc.exe ..\AiPy\build\demo
```

几何自检也可以单独跑：

```bat
AiPic.exe --selftest <某张图>
```

它把缩放夹取、锚点缩放、旋转宽高互换、网格阈值这些**可算**的行为打成一行行
`ok / FAIL`。窗口程序截不到图，「这一帧画成什么样」在脚本层本来无法验证，
但这个应用的核心恰好是几何——于是它有一条不依赖肉眼的规格。

**自检跑的是控件本身，不是另写一份几何。** 它建真实窗口、把图加载进去、
用 `win.mouse_move` / `win.wheel` 真喂事件，再读控件的只读属性。早先几何在
Python 里，自检直接构造对象验它；那样写成 C++ 之后若还留在 Python 里，
就会是「验另一份实现」——控件完全坏了也可能全绿。

## 后续

还没做：另存为（`image.save` / `image.rotate` 已经就位，缺的只是保存对话框）、
全屏演示（要另做无边框 + 光标管理，`ui` 还没有独立的全屏开关）。
