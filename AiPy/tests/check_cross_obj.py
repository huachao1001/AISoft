#!/usr/bin/env python3
"""系统库的跨 `.obj` 调用必须是「有意为之」，不能是「碰巧长大」。

── 为什么需要这条 ──

本项目关 `/GL`（铁律四：分发出的库不能在链接期要 `c2.dll`），这意味着
**跨 `.obj` 调用无法内联**。一个函数放在哪个 `.cpp` 里，因此直接决定产物
大小，而这一点在代码里完全看不出来。

实测踩过的两次（都是写完才发现）：

1. `aipy::fsutil::toNativeUtf8` 在 `os.listdir` 的目录项循环里，每文件调一次。
   从库内联改成跨 obj 调用后，`os/directories.exe` 从 626,862 B 涨到
   627,886 B（+1024 B）。
2. `os.tray` 需要 `toNativePath`，但共用层的 `paths.cpp` 里还装着 `reasonOf`
   的七条中文文案（`/OPT:REF` 丢不掉同一 obj 里的其他函数），产物 +512 B。

两次都是「按需链接的粒度是 `.obj`」这条事实的直接后果。写代码时看不见它，
只有量产物才知道——所以必须有静态检查守着。

── 判据是什么 ──

不断言「不许跨 obj 调用」（那不可能：共用层本来就是跨 obj 的）。断言的是
**每一个跨 obj 的调用点都被明确分类过**：

  * `HOT`：在循环里、或每次迭代都调 → 必须 `inline` 在头文件里
  * `SHARED`：被 ≥2 个编译单元调用 → 跨 obj 是对的（否则就有 N 份副本）
  * `LOCAL`：只被 1 个编译单元调用，且不在循环里 → 可以跨，但应当记录

`LOCAL` 这一类最容易出问题：既然只有一个使用者，把它挪进使用者的 `.cpp`
就能内联，而且省掉一份跨 obj 调用。留着它必须有理由（见 LOCAL_OK 表）。

── 为什么要人工分类表 ──

「在不在循环里」静态分析不准。所以这里把**事实**（被几个单元调用、是不是
inline）交给脚本算，把**判断**（热不热、该不该合并）写成表。表里每一条都
要写理由——理由写不出来，就说明那个函数只是碰巧在那里。

用法：check_cross_obj.py [仓库根]
"""

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..'))

# ── 被 ≥2 个编译单元调用的：跨 obj 是正确的，只有一份实现 ──
#
# 这些不列清单，脚本算出来即可。这里放的是**允许只被 1 个单元调用**的，
# 以及理由——没有理由的就是待合并的候选。
#
# 键是「文件::函数」，值是为什么它可以只被一个单元调用。
LOCAL_OK = {
    # fs：四个打开函数里只有两个被 readAll/writeAll 用，另两个给 fn_open 用。
    # 它们不是热路径（每次 open 调一次，不是每行数据调一次）。
    'src/libs/fs/src/io.cpp::openForRead': 'readAll 内部调，每次 open 一次',
    'src/libs/fs/src/io.cpp::openForWrite': 'writeAll 内部调，每次 open 一次',
    'src/libs/fs/src/io.cpp::readRange': 'fs.read_range 每次调用读一段，不在逐行循环里',
    'src/libs/fs/src/io.cpp::openExclusive': 'x 模式专用，每次 open 一次',
    'src/libs/fs/src/io.cpp::readAll': '只有 fs.open 的加载路径用',
    'src/libs/fs/src/io.cpp::writeAll': '只有 fs.open 的三种写入模式用',
    # json：解析与序列化天然分处两个入口，各自只被一个 fn_* 调。
    'src/libs/json/src/codec.cpp::parse': '只有 json.loads 用',
    'src/libs/json/src/codec.cpp::serialize': '只有 json.dumps 用',
    # archive：压缩与解压各自只被一个 fn_* 调，且都是「一次调用一整块」——
    # 不在循环里，也不逐字节跨 obj。`available` 是启动时问一次的能力探测。
    # 三者放在 codec.cpp 是因为它们共用一对 compressapi 句柄的 RAII 与那段
    # 「上界调用故意失败」的绕法；拆开会让那条绕法出现三份。
    'src/libs/archive/src/codec.cpp::compressBuffer':
        'archive.compress 的实现，每次调用压一整块',
    'src/libs/archive/src/codec.cpp::decompressBuffer':
        'archive.decompress 的实现，每次调用解一整块',
    'src/libs/archive/src/codec.cpp::available':
        'archive.available 的实现，启动时探测一次',
    # os_fileassoc：注册表操作全部每次调用一次，不在循环里。
    'src/libs/os_fileassoc/src/assoc_paths.cpp::executablePath':
        'query 与 register 各调一次（取当前 exe 路径）',
    'src/libs/os_fileassoc/src/assoc_paths.cpp::normalizeExtension':
        '每个导出函数调一次（规范化扩展名）',
    'src/libs/os_fileassoc/src/assoc_keys.cpp::writeString': '只有写入路径用',
    'src/libs/os_fileassoc/src/assoc_keys.cpp::readString': '读取路径共用',
    'src/libs/os_fileassoc/src/assoc_keys.cpp::deleteKey': '只有撤销用',
    'src/libs/os_fileassoc/src/assoc_keys.cpp::systemErrorText':
        '注册表调用失败时一次',
    # 每个导出函数各有一个实现函数，一个 fn_*.cpp 调它一次。
    # 这是「注册与实现分离」的必然结果：注册项必须单独一个 obj
    # （否则按需链接会连带实现），所以实现在另一个 obj 里。
    'src/libs/os_fileassoc/src/assoc_query.cpp::isOwnedByThisExe':
        'os.fileassoc.owned 的实现，每次调用一次',
    'src/libs/os_fileassoc/src/assoc_query.cpp::queryExtension':
        'os.fileassoc.query 的实现，每次调用一次',
    'src/libs/os_fileassoc/src/assoc_write.cpp::registerExtension':
        'os.fileassoc.register 的实现，每次调用一次',
    'src/libs/os_fileassoc/src/assoc_write.cpp::unregisterExtension':
        'os.fileassoc.unregister 的实现，每次调用一次',
    'src/libs/os_fileassoc/src/assoc_write.cpp::setIcon':
        'os.fileassoc.icon 的实现，每次调用一次',
    # threading：都是导出函数各自的入口，一次调用。
    'src/libs/threading/src/pool.cpp::currentThreadName': '每个查询一次',
    'src/libs/threading/src/pool.cpp::pending': '每个查询一次',
    'src/libs/threading/src/pool.cpp::poll': '每个查询一次',
    'src/libs/threading/src/pool.cpp::runningCount': '每个查询一次',
    'src/libs/threading/src/pool.cpp::waitAll': '每个查询一次',
    'src/libs/threading/src/pool.cpp::submitNamed': '每次 start/Thread 一次',
    'src/libs/threading/src/pool.cpp::submit':
        'threading.start 的实现；池内提交一次',
    # os_tray：消息循环里调用的只有 findHandler，见 LOCAL_OK 下一条；其余入口一次。
    'src/libs/os_tray/src/tray_state.cpp::findHandler':
        '每次菜单点击一次（不在逐项循环里）',
    'src/libs/os_tray/src/tray_state.cpp::state':
        '被 5 处调用，见 SHARED；这里列出是因为它返回引用、不是热路径',
    'src/libs/os_tray/src/tray_loop.cpp::run':
        'os.tray.run 的实现，脚本调一次（它自己就是消息循环）',
    'src/libs/os_tray/src/tray_loop.cpp::quit':
        'os.tray.quit 的实现，每次调用一次',
    'src/libs/os_tray/src/tray_loop.cpp::notify':
        'os.tray.notify 的实现，每次调用一次',
    # os.shellmenu：每个导出函数各有一个实现函数，一个 fn_*.cpp 调它一次。
    # 与 os.fileassoc 那组同一条理由——注册项必须单独一个 obj（否则按需
    # 链接会连带实现），所以实现在另一个 obj 里。
    'src/libs/os_shellmenu/src/shellmenu_add.cpp::addEntry':
        'os.shellmenu.add 的实现，每次调用一次',
    'src/libs/os_shellmenu/src/shellmenu_remove.cpp::removeEntry':
        'os.shellmenu.remove 的实现，每次调用一次',
    'src/libs/os_shellmenu/src/shellmenu_query.cpp::hasEntry':
        'os.shellmenu.has 的实现；labelOf 也走同一个只读路径',
    'src/libs/os_shellmenu/src/shellmenu_query.cpp::labelOf':
        'os.shellmenu.label 的实现，每次调用一次',
    'src/libs/os_shellmenu/src/shellmenu_query.cpp::appliesToOf':
        'os.shellmenu.applies_to 的实现，每次调用一次',
    'src/libs/os_shellmenu/src/shellmenu_query.cpp::commandOf':
        'os.shellmenu.command 的实现，每次调用一次',
    'src/libs/os_shellmenu/src/shellmenu_query.cpp::entriesOf':
        'os.shellmenu.entries 的实现，每次调用一次',
    'src/libs/os_shellmenu/src/shellmenu_query.cpp::iconOf':
        'os.shellmenu.icon 的实现，每次调用一次',
    # 动态菜单组件：注册/撤销/查询各一个入口，每次调用一次。它们与 add/
    # remove 分处不同 obj，否则「只用静态动词」的产物也会拖进 COM 注册代码。
    'src/libs/os_shellmenu/src/shellmenu_component.cpp::registerComponent':
        'os.shellmenu.register_component 的实现，每次调用一次',
    'src/libs/os_shellmenu/src/shellmenu_component.cpp::unregisterComponent':
        'os.shellmenu.unregister_component 的实现，每次调用一次',
    'src/libs/os_shellmenu/src/shellmenu_component.cpp::componentReady':
        'os.shellmenu.component 的实现，每次启动一次',
    'src/libs/os_shellmenu/src/shellmenu_component.cpp::componentDllName':
        '组件文件名常量，三个入口各取一次',
    # fs.open 的三种写入模式共用 writeAll，readAll 只有加载路径用。
    # 见 fs 那组：它们都在 io.cpp 里，被 fn_open.cpp 跨 obj 调用。
    'src/libs/fs/src/io.cpp::readAll': '只有 fs.open 的加载路径用',
    'src/libs/fs/src/io.cpp::writeAll': '只有 fs.open 的三种写入模式用',
    # 共用层：见 HEADER_INLINE / 下面的说明
    'src/fsutil.cpp::reasonOf': '只在打开失败时调一次',
    'src/fsutil.cpp::exceptionTypeOf': '只在打开失败时调一次',
    'src/fsutil.cpp::toPlatformNewlines': '每次整体写入一次，不是每行',
    'src/fsutil.cpp::normalizeNewlines': '每次整体读取一次，不是每行',
    # ── ui ──
    #
    # 成员函数（`View::add`、`Window::show`）不在这张表里：判据是「一个类
    # 定义在一个编译单元里」，见 qualified_definition。这里只登记自由函数
    # ——它们是这个库的内部接口边界，也就是「要不要合并回调用方」的真正候选。
    #
    # 注意 `hitName` 与 `parseColor`：前者给脚本一个可打印的字符串，后者是
    # 属性赋值的颜色解析。两者都只在绑定层调一次，且都不是逐像素路径。
    'src/libs/ui/src/script/objects.cpp::unwrapView': '每个接收 view 的方法调一次',
    'src/libs/ui/src/script/objects.cpp::unwrapWindow': '每个接收 window 的方法调一次',
    'src/libs/ui/src/script/objects.cpp::wrapView': '每次造控件/查找返回一次',
    'src/libs/ui/src/script/objects.cpp::wrapWindow': 'ui.window 调一次（一个进程一个窗口）',
    'src/libs/ui/src/script/objects.cpp::wrapPainter': '每次 on_paint 一次',
    'src/libs/ui/src/painting/color.cpp::parseColor': '每个颜色属性赋值一次',
    'src/libs/ui/src/painting/color.cpp::formatColor': '每个颜色属性读取一次',
    'src/libs/ui/src/core/view.cpp::hitName': 'win.hit_test 一次（把 Hit 翻成脚本名字）',
    # 布局资源这条链：每一环都是「一次加载调一次」，没有逐节点循环
    # （`parseCompiledLayout` 的递归读在同一个编译单元里，不是跨 obj 的循环）。
    'src/libs/ui/src/layout/resource.cpp::loadResourceLayout':
        'ui.load 调一次（整个布局只读一次，结果被脚本持有）',
    'src/libs/ui/src/layout/resource.cpp::layoutResourceNames':
        '报错时列「有哪些资源」，只在失败那一刻调一次',
    'src/libs/ui/src/layout/parse.cpp::isCompiledLayout':
        'ui.load 入口判一次格式；读端内部也用它报「不是编译后的布局」',
    'src/libs/ui/src/layout/parse.cpp::parseCompiledLayout':
        'ui.load 调一次（整份布局只读一次，结果被脚本持有）',
    'src/libs/ui/src/platform/native_win32.cpp::readSelfImage':
        '进程一次（`resource.cpp` 里缓存住整个映像）',
    'src/libs/ui/src/platform/native_win32.cpp::gitFileDiff':
        '仅打开或刷新 Git 对比时调用，封装平台进程与文件读取，不在绘制或滚动路径内',
    'src/libs/ui/src/platform/native_win32.cpp::gitStatus':
        'ui.git_status 每次后台刷新项目时调用一次，复用平台层的 Git 进程与管道，不在文件树逐行绑定中调用',
    'src/libs/ui/src/platform/native_win32.cpp::readTextFile':
        'load_language 调一次（读一份语言配置 JSON）',
    'src/libs/ui/src/platform/native_win32.cpp::ensureRuntime': '每进程一次（幂等，后续是读一个 bool）',
    'src/libs/ui/src/platform/native_win32.cpp::runLoop': '每次 show() 一次',
    'src/libs/ui/src/platform/native_win32.cpp::closeWindow': '每次 close() 一次',
    'src/libs/ui/src/platform/native_win32.cpp::setTitle': '标题属性变化时一次',
    'src/libs/ui/src/platform/native_win32.cpp::monotonicMillis':
        '每帧几次（动画、网格淡入、浮层淡入），但每次都只是一次 '
        'QueryPerformanceCounter，跨 obj 的调用开销与它同量级',
    'src/libs/ui/src/platform/native_win32.cpp::setEnabled': '启用/禁用窗口时一次（不随控件数变化）',
    'src/libs/ui/src/platform/native_win32.cpp::setTimer': '每次 after() 一次',
    'src/libs/ui/src/platform/native_win32.cpp::killTimer': '每个定时器到点/取消一次',
    'src/libs/ui/src/platform/native_win32.cpp::toggleMaximize': '每次点最大化一次',
    'src/libs/ui/src/platform/native_win32.cpp::minimize': '每次点最小化一次',
    'src/libs/ui/src/platform/native_win32.cpp::measureText': '每个文本控件量一次（布局阶段）',
    # ── 绘制后端（native_gdiplus.cpp）──
    #
    # 这些是「窗口层与绘制层」拆开之后必然出现的单调用点：`native_win32.cpp`
    # 是唯一知道自己有一帧要重画的地方，所以离屏目标与图标句柄的四个入口都
    # 只有它一个调用者。**拆开的价值不在调用次数**，而在「换绘制后端不用动
    # 窗口层」——合并回窗口层等于把那条边界重新抹掉。
    'src/libs/ui/src/platform/native_gdiplus.cpp::createOffscreen':
        '窗口层建窗口时一次（绘制层的生命周期入口）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::destroyOffscreen':
        '窗口层销毁时一次（与 createOffscreen 成对）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::resizeOffscreen':
        '每次 WM_SIZE 一次（不是逐个控件）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::presentOffscreen':
        '每次重画一次（只画脏区那一块，见 Window::invalidateRect）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::measureText':
        '每个文本控件量一次（布局阶段）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::lineHeight':
        '每次文本布局一次（不是每个字）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::imageSize':
        '造图标时一次（取位图内在尺寸）',
    # 外壳图标（`folder` / `file:<ext>`）只在 `Icon::create` 里被问一次，而
    # 那张位图随 Icon 一起缓存——不是逐行调用。留在绘制层是刻意的：它要用
    # `SHGetFileInfoW` + `Gdiplus::Bitmap`，而图标层不允许认识图形 API。
    'src/libs/ui/src/platform/native_gdiplus.cpp::loadShellIcon':
        'ui.icon("folder") 造一次（结果随 Icon 缓存，不是逐行）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::imageFromIcon':
        'loadShellIcon 内部一次（HICON → 位图）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::platformIcon':
        '设置窗口图标时一次（换图标时）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::rasterizeIcon':
        '设置窗口图标时一次（矢量图标渲成 HICON）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::destroyPlatformIcon':
        '换图标/销毁窗口时一次（与 platformIcon 成对）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::ensureRuntime':
        '每进程一次（幂等，后续是读一个 bool）',
    # 图标：内置几何与资源加载是两个编译单元，各自只有一个上游。
    'src/libs/ui/src/icons/icon.cpp::iconSourceName':
        '属性读取时一次（把 Source 翻成脚本名字）',
    'src/libs/ui/src/icons/icon_resource.cpp::loadIconResource':
        'ui.icon 调一次（`icon.cpp` 的两条造图标路径共用）',
    'src/libs/ui/src/icons/icon_resource.cpp::parseSvgIcon':
        '每个 SVG 图标解析一次（结果缓存在 Icon 里）',
    'src/libs/ui/src/icons/icon.cpp::decodeImage':
        'ui.picture 调一次（把一段字节解成位图，之后由 Icon 持有）',
    # image：旋转只服务另存，编码与解码各被两个入口共用。
    'src/libs/image/src/transform.cpp::rotate':
        'image.rotate 调一次（另存时才重排像素，绘制层不走这里）',
    # 主题：两套调色板只在启动时各造一份，之后的读取都走引用。
    'src/libs/ui/src/core/theme.cpp::defaultTheme':
        'View::theme 兜底时一次（返回静态实例的引用，不是每次造一份）',
    'src/libs/ui/src/core/theme.cpp::themeByName':
        '设置主题属性时一次（结果存进 View 的指针，绘制不再查名字）',
    # 编辑类文本的度量：每次插入点重排一次（不是每个码点一次）。
    'src/libs/ui/src/platform/native_gdiplus.cpp::advanceText':
        '每次文本框重排一次（整串推进量，不是逐字）',
    'src/libs/ui/src/platform/native_gdiplus.cpp::runOffsets':
        '每次文本/字号变化时一次（结果缓存在 Input 里）',
    # 剪贴板：每次 Ctrl+C/X/V（或脚本调 copy/paste）一次，不在循环里。
    'src/libs/ui/src/platform/native_win32.cpp::clipboardText':
        '每次粘贴一次（Ctrl+V 或 paste()）',
    'src/libs/ui/src/platform/native_win32.cpp::setClipboardText':
        '每次复制/剪切一次（Ctrl+C/X 或 copy()/cut()）',
    # 指针形状：每次 `WM_SETCURSOR` 一次。看起来像热路径，但那条消息只在
    # 鼠标移动且命中区变化时来，而且它本身就是「回答这一次用什么光标」。
    'src/libs/ui/src/platform/native_win32.cpp::setCursor':
        '每次 WM_SETCURSOR 一次（系统问「这里用什么光标」，必须现答）',
    # os.dll：与 os.shellmenu 同一条理由——实现与注册项分处两个 obj，
    # 否则按需链接会连带把实现拉进只调了别名的产物。每个函数都只在
    # 「脚本发起一次原生调用」时执行一次，不在任何循环里。
    'src/libs/os_dll/src/dll_load.cpp::LoadLibraryFile': 'os.dll.load 的实现，每次加载一次',
    'src/libs/os_dll/src/dll_load.cpp::CloseLibrary': 'os.dll.close 的实现，每次卸载一次',
    'src/libs/os_dll/src/dll_load.cpp::FindSymbol': 'os.dll.symbol 的实现，每次取符号一次',
    'src/libs/os_dll/src/dll_call.cpp::Call': 'os.dll.call 的实现，每次脚本调用一次',
    'src/libs/os_dll/src/dll_box.cpp::NewBox': 'os.dll.new_box 的实现，每次分配一次',
    'src/libs/os_dll/src/dll_box.cpp::BoxStorage': '只有 fn_call 用（把编号换成存储地址）',
    'src/libs/os_dll/src/dll_box.cpp::BoxInt': 'os.dll.box_int 的实现，每次读回一次',
    'src/libs/os_dll/src/dll_box.cpp::FreeBox': 'os.dll.free_box 的实现，每次释放一次',
    'src/libs/os_dll/src/dll_state.cpp::LastError': 'os.dll.error 的实现，每次取一次',
    'src/libs/os_dll/src/dll_mutex.cpp::AcquireMutex': 'os.dll.mutex 的实现，每次启动一次',
    'src/libs/os_dll/src/dll_mutex.cpp::ReleaseMutex': 'os.dll.mutex_release 的实现，每次收集结束一次',
    # archive7z 的包装层：三张方法表各由一种句柄用一次；两个工具函数一个
    # 是「从 Value 取句柄」（每个方法调一次），一个是「推进一轮并把
    # 出参搬成 Value」（每个 step 调一次）。都不在循环里。
    'src/libs/archive7z/src/methods.cpp::archiveMethods':
        'open 造包句柄时一次（方法表是句柄的属性，只建一份）',
    'src/libs/archive7z/src/methods.cpp::extractMethods':
        'pack.extract 建会话时一次',
    'src/libs/archive7z/src/methods.cpp::compressMethods':
        'begin_compress 建会话时一次',
    'src/libs/archive7z/src/support.cpp::handleOf':
        '每个方法调一次（把 Value 的 host 取出来）',
    'src/libs/archive7z/src/support.cpp::stepOnce':
        '每个 step 调一次（推进一轮，把出参搬成 Value）',
}

# ── 必须在循环里、每次迭代都调的：必须 inline 在头文件 ──
#
# 判据是「每次迭代一次」。这一类的失败方式是产物变大而不报错，只能靠这条
# 静态检查 + 体积对拍兜住。
HOT = {
    'include/aipy/fsutil.h::toNativeUtf8(const wchar_t*)':
        'os.listdir 的目录项循环里，每个文件一次',
}

# `aipy/fsutil.h` 里哪些是 inline、哪些在 .cpp。inline 的必须列进 HOT 或给出理由，
# 因为每个使用者 obj 都会生成一份副本——全 inline 会让多个库各涨 1 KB。
HEADER_INLINE = {
    'include/aipy/fsutil.h::toNativeUtf8(const wchar_t*)': '见 HOT',
}

# ── 整段搬来的子系统：按文件豁免，不逐函数登记 ──
#
# 判据是「这些文件里的函数之间是一个**固定的流水线**，不是一组可复用的
# 工具」。它们在原实现（`AiZipKernel.dll`）里就是一个 DLL 的内部布局，搬到
# 这里时只换了命名空间、没有重新划分编译单元——所以「每个函数只有一个
# 调用者」是那份设计的形状，不是本次引入的问题。
#
# 逐函数登记在这里会是 60 行「XX 的实现，调用一次」，而那条判据存在的理由
# 是「找出碰巧长在那里的函数」。流水线内部没有这种候选：它们本来就不该被
# 别处复用。真正需要这条判据的是**对外的包装层**（`support.cpp` 与各个
# `fn_*.cpp`），那些仍然逐条登记。
WHOLE_SUBSYSTEM = {
    'src/libs/archive7z/src/aizip_kernel.cpp':
        '7-Zip 会话/进度/取消的实现，原 AiZipKernel.dll 的主体，'
        '线性流水线（open → 枚举 → 解压/压缩），内部调用天然各一处',
    'src/libs/archive7z/src/kstreams.cpp':
        '7-Zip 的流包装（打开输入/输出、收集分卷），只在会话内部用',
    'src/libs/archive7z/src/kutil.cpp':
        '路径/时间/来源收集工具，只被 aizip_kernel.cpp 的会话代码用',
    'src/libs/archive7z/src/z7api.cpp':
        '格式表与 handler 创建，只被会话入口用',
}


def read(path):
    with open(path, 'r', encoding='utf-8', errors='replace') as handle:
        return handle.read()


def strip_comments(text):
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    return re.sub(r'//[^\n]*', '', text)


def lib_dirs():
    base = os.path.join(ROOT, 'src', 'libs')
    if not os.path.isdir(base):
        return []
    return [os.path.join(base, name) for name in sorted(os.listdir(base))
            if os.path.isdir(os.path.join(base, name))]


def sources_in(directory):
    out = []
    for base, dirs, files in os.walk(directory):
        # `third_party/` 是冻结的上游源码树（7-Zip）。它的 .cpp 不是本项目的
        # 编译单元，不该进「跨 obj 调用」的判据——它们既不参与本项目的
        # /Gy 内联策略，也不该被要求登记 LOCAL_OK。
        dirs[:] = [d for d in dirs if d != 'third_party']
        for name in files:
            if name.endswith(('.cpp', '.cc')):
                out.append(os.path.join(base, name))
    return out


def headers_in(directory):
    out = []
    for base, dirs, files in os.walk(directory):
        dirs[:] = [d for d in dirs if d != 'third_party']
        for name in files:
            if name.endswith(('.h', '.hpp')):
                out.append(os.path.join(base, name))
    return out


# 头文件里声明的函数名（跳过 inline 的：它们定义在头里，天然可内联）
DECL_RE = re.compile(
    r'^\s*(?!inline\b|static\b|using\b|namespace\b|//|#|\}|template\b|'
    r'constexpr\b|return\b|if\b|for\b|while\b|switch\b|class\b|struct\b|'
    r'enum\b|extern\b)'
    r'([A-Za-z_][\w:<>\*&,\s]*?)\s+(\w+)\s*\(', re.M)


def declared_names(header):
    body = strip_comments(read(header))
    names = []
    for match in DECL_RE.finditer(body):
        name = match.group(2)
        if name in ('if', 'for', 'while', 'switch', 'return', 'sizeof'):
            continue
        names.append(name)
    return sorted(set(names))


def inline_names(header):
    """头文件里带 inline 的函数名。"""
    body = strip_comments(read(header))
    return set(re.findall(r'\binline\b[^;{]*?\b(\w+)\s*\(', body))


def find_definition(sources, name):
    """哪个 .cpp 里定义了这个函数（行首是返回类型，不以 ; 结尾）。"""
    pattern = re.compile(r'(?m)^[A-Za-z_][\w:<>\*&,\s]*?\b%s\s*\('
                         % re.escape(name))
    for source in sources:
        if pattern.search(strip_comments(read(source))):
            return source
    return None


def qualified_definition(sources, name):
    """这个名字是不是以 `类::名字` 的形式定义的（即某个类的成员函数）。

    ── 为什么这条区分是判据的一部分，而不是绕过检查 ──

    这条检查问的是「这个**自由函数**为什么单独占一个翻译单元」——它的成本
    只在于跨 `.obj` 调用无法内联（铁律四：本项目关 `/GL`）。一条自由函数
    如果在库的内部头里声明、又只被一处调用，那它多半该被合并回去。

    成员函数不是这个形状：`View::add` 与 `View::draw` 同处 `view.cpp`，因为
    「一个类定义在一个编译单元里」本身就是设计决定。把 `View::add` 也拉进
    `LOCAL_OK` 只会让这张表变成所有方法的清单——它就不再是「待合并候选」的
    记号，而是一份没有信息量的名册，人也会开始忽略它。

    判据是「定义处带 `::`」，不是「文件名叫什么」：自由函数一旦被误写成
    成员函数，它照样会被这条规则跳过，但那时它已经不是自由函数了。
    """
    # 可选返回类型：析构与构造函数没有返回类型，写法是 `Type::Type(` 与
    # `Type::~Type(`。少了这个分支，构造函数会被当成「只被 0 处调用的自由
    # 函数」——而它其实正是「一个类定义在一个编译单元里」的典型。
    pattern = re.compile(
        r'(?m)^\s*(?:[A-Za-z_][\w:<>\*&,\s]*?\s+)?(\w+)::~?%s\s*\('
        % re.escape(name))
    for source in sources:
        if pattern.search(strip_comments(read(source))):
            return True
    return False


def callers_of(sources, name, definer):
    """调用点所在的 .cpp（排除定义处）。

    ── 为什么「取地址」也算一次调用 ──

    本项目里确实有函数从不被直接调用、只把地址交给另一层去调：会话推进
    就是那样（`stepOnce(&aizip_extract_step, ...)`），因为「把脚本函数传进
    C++」在本语言里做不到，只能反过来传 C++ 函数进去。只认 `name(` 时这些
    函数会被算成「0 个调用者」，而它们恰恰是跨 obj 传过去的——判据漏掉的
    正是它该抓的那一半。

    症状不是报错，而是催人去把这些函数标进 LOCAL_OK，于是表里多出一条
    「从没被调用」的假记录。
    """
    out = []
    # 两种写法都算一次引用：`name(...)` 与 `&name`（取地址交给别人调）。
    pattern = re.compile(r'(?:(?<![\w&])%s\s*\(|&\s*%s\b)'
                         % (re.escape(name), re.escape(name)))
    for source in sources:
        body = strip_comments(read(source))
        if not pattern.search(body):
            continue
        # 把定义本身去掉，剩下的才算调用点
        body_without_def = re.sub(
            r'(?m)^[A-Za-z_][\w:<>\*&,\s]*?\b%s\s*\(' % re.escape(name),
            '', body)
        if pattern.search(body_without_def) or source != definer:
            if source != definer or pattern.search(body_without_def):
                out.append(source)
    return out


def main(argv):
    root = os.path.abspath(argv[1]) if len(argv) > 1 else ROOT
    failures = []
    notes = []

    def check(label, ok, detail=''):
        if ok:
            print('  ✓ %s' % label)
        else:
            failures.append('%s：%s' % (label, detail))
            print('  ✗ %s  %s' % (label, detail))

    print('── 系统库的跨 obj 调用 ──')
    print()

    # ── 1. 每个库内部头声明的函数，分类 ──
    unclassified = []
    for lib in lib_dirs():
        sources = sources_in(lib)
        for header in headers_in(lib):
            names = declared_names(header)
            for name in names:
                definer = find_definition(sources, name)
                if definer is None:
                    # 定义在头里（inline）或根本不是本库的函数
                    continue
                # 成员函数不受这条判据约束，理由见 qualified_definition。
                if qualified_definition(sources, name):
                    continue
                callers = callers_of(sources, name, definer)
                if len(callers) >= 2:
                    # SHARED：跨 obj 正确
                    continue
                key = '%s::%s' % (
                    os.path.relpath(definer, root).replace('\\', '/'), name)
                if key in LOCAL_OK:
                    notes.append((key, LOCAL_OK[key]))
                elif key.split('::', 1)[0] in WHOLE_SUBSYSTEM:
                    notes.append((key, WHOLE_SUBSYSTEM[key.split('::', 1)[0]]))
                else:
                    unclassified.append(
                        '%s 只被 %d 个编译单元调用，且不在 LOCAL_OK 表里'
                        % (key, len(callers)))

    check('每个「只被 1 处调用」的函数都登记了理由',
          not unclassified,
          '\n      '.join(unclassified) if unclassified else '')

    # ── 2. 共用层 ──
    print()
    print('── 共用层 include/aipy/fsutil.h ──')
    shared_header = os.path.join(root, 'include', 'aipy', 'fsutil.h')
    if os.path.isfile(shared_header):
        inlines = inline_names(shared_header)
        hot_expected = set()
        for key in HOT:
            if key.startswith('include/aipy/fsutil.h::'):
                hot_expected.add(key.split('::', 1)[1].split('(')[0])
        # HOT 里的函数必须在头里 inline
        missing = hot_expected - inlines
        check('热循环函数都是头文件 inline', not missing, str(sorted(missing)))

        # 反过来：头里 inline 但不在 HOT/HEADER_INLINE 的，会每个单元生成一份
        undocumented = inlines - hot_expected
        check('每个头文件 inline 都写明理由', not undocumented,
              '未登记：%s' % sorted(undocumented) if undocumented else '')
    else:
        check('include/aipy/fsutil.h 存在', False, shared_header)

    # ── 3. 重量级 STL 头 ──
    #
    # iostream / sstream / fstream / regex / locale 这几样一进产物就是几十 KB，
    # 而 pylib 只需要「几个字符串和一次 stat」。它们退化的症状是产物变大、
    # 功能全对——测试不会红，所以只能静态禁。
    print()
    print('── 重量级 STL 依赖 ──')
    HEAVY = ('iostream', 'sstream', 'fstream', 'regex', 'locale', 'codecvt',
             'iomanip', 'valarray', 'csignal', 'csetjmp')
    heavy_hits = []
    for base_name in ('src', 'include'):
        base = os.path.join(root, base_name)
        if not os.path.isdir(base):
            continue
        for directory, dirs, files in os.walk(base):
            # 上游源码树（7-Zip）用的是它自己的风格，不受本项目的体积约束。
            dirs[:] = [d for d in dirs if d != 'third_party']
            for name in files:
                if not name.endswith(('.cpp', '.h')):
                    continue
                path = os.path.join(directory, name)
                for header in HEAVY:
                    if re.search(r'#\s*include\s*[<"]%s[">]' % header,
                                 read(path)):
                        heavy_hits.append(
                            '%s include 了 <%s>'
                            % (os.path.relpath(path, root).replace('\\', '/'),
                               header))
    check('系统库没有拖进重量级 STL 头', not heavy_hits,
          '\n      '.join(heavy_hits) if heavy_hits else '')

    print()
    if notes:
        print('已分类的跨 obj 调用（只被 1 处调用，有理由）：')
        for key, reason in notes:
            print('  · %-56s %s' % (key, reason))
        print()

    if failures:
        print('%d 项失败：' % len(failures), file=sys.stderr)
        for item in failures:
            print('  - %s' % item, file=sys.stderr)
        return 1
    print('跨 obj 调用都有明确分类；热循环函数都在头里 inline。')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
