# AiPy 开发约定

Python 语义的 C++ 运行时。开头是设计理念（为什么是这个形态），后面是
**必须遵守的铁律**（具体怎么守）。

## 设计理念

两句话说明 AiPy 是什么。后面所有铁律都是从这两条推出来的。

**一、核心虚拟机只支持 Python 语法。**

`src/` 里的 VM 不认识任何具体能力——没有界面、没有文件、没有网络、没有
数据库。它只做三件事：读字节码、按 Python 语义执行、管理值。问它「怎么画
按钮」「怎么读文件」，它一律不知道，也不该知道。

这不是为了架构好看，是它唯一能长期活下去的形态：具体能力会过时（GUI 框架
会换、协议会换），而 Python 语义不会。能力挡在 VM 外面，VM 就不用跟着它们
一起改。

**二、第三方能力以 `pylib` 进来，与 VM 一起打包成 exe。**

C++ 已经编译好的静态库（内置的、第三方提供的）统称 `pylib`——不用 `par`
这个叫法。交付时把「VM + 用到的 pylib + Python 字节码」链成一个 exe：

```
应用 exe = VM + 用到的 pylib(.lib) + 脚本字节码(.bc) + 尾部索引
```

**按需，不全打包——而且精确到函数。** 只做字符串处理的应用不该把整套 GUI
拖进去。打包时按脚本的**扩展表**（真的调用到的「模块.函数」，不是 import
列表）决定链什么：库没用到就不进产物；库用到了，也只把**真的调用到的
函数**拉进来。

函数级能做到，是因为静态库的抽取粒度是 **`.obj`**：pylib 侧每个对外函数
独立成一个编译单元（`src/libs/threading/src/fn_*.cpp`），打包时用
`/INCLUDE:<符号>` 逐个点名。脚本只用 `threading.pending`，`Thread`/
`start`/`waitAll` 的 obj 连抽都不会被抽出——实测：不点名时注册表里函数全查
不到，只点名 `pending` 时只有 `pending` 能被查到。

**边界：`cl.exe` 在作者那边，`link.exe` 在用户这边。**

| 阶段 | 谁做 | 用什么 |
|---|---|---|
| 写 `pylib` | pylib 作者，一次性 | `cl.exe` 编成 `.lib` |
| 打包应用 | 终端用户 | `link.exe` 链 `.lib` + 追加字节码 |

「不编译 C++」指的是**不把 `.cpp` 编成 `.o`**。`.lib` 是拿来的成品，链接
它不算编译。用户机器上没有 `cl.exe` 也不需要，只要有链接器（约 15 MB 的
kit）。这两句话看起来矛盾，其实是同一件事的两面，见铁律九。

**现状**：这条已经跑通了。`pcc --exe` 检测到脚本用到扩展时，会读
CMake 的构建配方、用 `link.exe` 把 launcher 的 obj + 选中的 pylib 重新链
一遍，再追加字节码。机制与验证见下节。

### pylib 怎么注册到 VM

静态库有个天然麻烦：链接器只把「被引用到的」obj 从 `.lib` 里抽出来，而
注册项没人显式引用，会被整体丢弃。这里用节合并解决，两段节各管一层：

```
.aipyreg$a 哨兵（aipy.lib 提供）      .aipyfn$a 哨兵
.aipyreg$k 各模块（AIPY_PYLIB_MODULE）  .aipyfn$k 各函数（AIPY_PYLIB_FUNCTION）
.aipyreg$z 哨兵                        .aipyfn$z 哨兵
```

链接器把同名节按 `$` 后的字母序合并，主程序运行时扫描这两段连续内存，就
发现所有**被链接进来的**模块与函数。不需要初始化函数、不依赖静态构造
顺序、打包期也不生成任何 C++ 胶水代码。

两个坑（都实测踩过，写进了 `include/aipy/pylib.h` 的注释）：

- **注册对象不能是 `const`**。`const Module x` 是内部链接，`/O2` 看见
  没人引用就整体消除，连节一起没了——编译链接零警告，运行时扫到 0 个。
- **注册项所在的 obj 必须被拉进来**。模块级用 `/WHOLEARCHIVE`，函数级用
  `/INCLUDE:<符号>`；两者都不做，产物里一个模块都扫不到。

### 函数级注册：一套宏，所有库共用

`src/libs/threading`（系统库）、`tests/pylib/`（按需链接测试夹具）与
`examples/custom/`（第三方库的完整样板）用的是**完全相同**的两条宏，没有
各库私有的 `registry.h`：

```
AIPY_PYLIB_MODULE(threading)                   → 模块级：这个库参不参与
AIPY_PYLIB_FUNCTION(threading, start, impl)    → 函数级：哪个函数进产物
```

对标 pybind11：`AIPY_PYLIB_MODULE` 对应 `PYBIND11_MODULE`，
`AIPY_PYLIB_FUNCTION` 对应 `m.def()`。唯一差别是**每个函数必须单独一个
`.cpp`**——pybind11 把 `m.def()` 写在模块块里没事（整个模块一个 `.so`），
而静态库的抽取粒度是 `.obj`，几行写在一个 obj 里就一起被拉进来，函数级
按需失效。

模块级只解决「这个库参不参与」；函数级解决「库里的哪个函数进产物」。
两层都要：缺模块级，加载器报「扩展函数 threading.start 没有链接进来」；缺
函数级，模块在但函数查不到。

`aipy_standard` 测试守着这条：两个库的注册行必须同形、不许有私有 registry。

PyUI 将来就是这样一个 `pylib`：它自带 `pyui_core`/`pyui_script`，被 AiPy
当作外部能力消费；反过来说，AiPy 永远不认识界面。

### `src/libs/` 放什么

`src/libs/` 下每个目录是一个独立 pylib，**不进 `aipy.lib`**。判断标准很简单：
**它是 Python 语义，还是具体能力？** 语义留在 `src/` 顶层；能力进
`src/libs/`。线程、文件、时间、JSON、网络、界面全属于后者。

现有十七个：

| 目录 | 模块名 | 能力 |
|---|---|---|
| `src/libs/threading` | `threading` | 线程 |
| `src/libs/fs` | `fs` | 文件对象、`open` / `input`（裸名） |
| `src/libs/os` | `os` | 目录与文件系统操作；安装/部署所需的系统动作（进程、提权、收尾、选盘、消息框） |
| `src/libs/os_path` | `os.path` | 路径查询 |
| `src/libs/os_registry` | `os.registry` | 注册表：读写字符串值、删整棵子树、判存在 |
| `src/libs/time` | `time` | 时间与格式化 |
| `src/libs/json` | `json` | 数据交换 |
| `src/libs/archive` | `archive` | 块压缩（XPRESS_HUFF）、`bytes` 的小端定长整数 |
| `src/libs/archive7z` | `archive7z` | 完整 7-Zip：建包、枚举、解压（**整库链接**） |
| `src/libs/sys` | `sys` | `argv()` / `executable()` |
| `src/libs/os_dll` | `os.dll` | 按函数表调用本机共享库 |
| `src/libs/os_tray` | `os.tray` | 托盘图标、右键菜单、左键回调 |
| `src/libs/os_fileassoc` | `os.fileassoc` | 扩展名关联、图标 |
| `src/libs/os_shellmenu` | `os.shellmenu` | 资源管理器右键菜单加项 |
| `src/libs/os_filedialog` | `os.filedialog` | 系统文件对话框、资源管理器定位 |
| `src/libs/ui` | `ui` | 属性驱动的自绘界面（View 树 + 原生窗口） |
| `src/libs/image` | `image` | 图片的像素与编码（尺寸、90° 重排、PNG/JPEG/BMP），**不认识界面** |

**`os.registry` 为什么存在**：`os.fileassoc` 与 `os.shellmenu` 各自只要几个固定
的键路径，而通用的「按任意路径读写注册表」不属于它们中的任何一个。安装器是这类
调用方的第一个：它要按清单写的显示名建卸载项、要判断某个条目落在 HKLM 还是
HKCU。放在 `os.` 下而不是新开一个顶层名字，判据与托盘、文件关联同一条——它操作的
是操作系统，不是语言能力。

**它与 `src/winreg.cpp` 不是一回事**：那个是 `HKCU\Software\Classes` 下的专用
工具（`os.fileassoc` 与 `os.shellmenu` 共用），只认那几个键路径。`os.registry`
是通用的 `RegCreateKeyExW` / `RegSetValueExW` / `RegDeleteTreeW` 包装，根键由调用
方给。

**`os` 里那批安装/部署动作**（`remove_force` / `move_on_reboot` /
`cleanup_script` / `relaunch_elevated` / `default_install_dir` / `message` /
`exit` / `run` / `launch` / `elevated` / `rmdir`）是同一个判据：它们都是「碰
Win32 的通用动作」，不含任何安装器的业务知识。安装器脚本只按顺序调用它们；
换成别的部署工具（更新器、绿色版解压器）同样能用。

**路径/换行/错误描述的共用层不在这个目录里**，它在 `src/fsutil.cpp` +
`include/aipy/fsutil.h`。判据就是上面那一行：`src/libs/` 下每个目录都是一个
pylib（有 `module.cpp`、用 `AIPY_PYLIB_MODULE` 声明模块、导出 `模块.函数`）。
`fsutil` 三样都没有——它不导出任何脚本可见的名字，只是几个 C++ 工具函数。
放进 `libs/` 会让它看起来像一个能 `import` 的库，而那正是「目录名在说谎」。

**唯一的例外是 `src/libs/archive/third_party/7z/`：那是 7-Zip 的完整源码树，
不是本项目的代码。** 它跟着 `archive` 走，因为它是这个库的源码依赖（pcc 用它
的 deflate 解码器读 `.pylib`，`archive7z` 用它的完整内核）。它不含
`module.cpp`、不用任何宏、也从不被 `import`——判据是「它测的是一份上游代码的
边界」。所以 `check_standard` / `check_cross_obj` / `tools/check_no_ui.py`
都把 `third_party/` 子目录当成**冻结的上游树**跳过：那些目录里的 `Window` /
`Registry` / 违反本项目风格的头都属于 7-Zip，不是我们要改的东西。扫描它们
不会发现本项目的缺陷，只会让「升级 7-Zip」变成「先修上游代码」。

### `image`：为什么要单独一个包，而不是并进 `system.pylib`

它链的是 WIC（`windowscodecs.lib`）。并进 `system.pylib` 之后，任何
`import image` 的产物都会把 WIC 那一串解码器拖进来——而绝大多数用 `ui` 的
程序只需要画图标，从不解码磁盘上的图片。分开之后整库链接的作用范围停在
`image.lib` 身上。

**它不认识界面，这是边界不是巧合。** 只 include `<wincodec.h>` 与自己的头，
不 include 任何 `ui/*`。两边靠 `bytes` 对接：

```
image:  bytes → 尺寸 / 像素矩阵 / 旋转 / 重新编码成 bytes
ui:     像素 → 屏幕（ui.picture(bytes) + Painter.draw_image）
```

`check_image.py` 静态扫源码守这条。反方向也不该通：`ui` 不 include
`aipy/image/*`，所以「加一个图片格式」不会拖着界面库重编译。

**为什么它是库而不是应用里的一段 Python。** 解码要 WIC、编码要 WIC、
90° 重排要碰原始像素——三件都是平台能力，而应用侧全是 Python。

### `archive7z`：唯一的整库链接库，因此自成一份 `.pylib`
**7-Zip 的格式与编解码器 handler 靠全局对象的构造函数注册自己**
（`CRegisterArc g_RegisterArc;`），那些对象没有任何外部引用。静态库按 `.obj`
抽取时它们会被整体丢弃——实测过：只 `/INCLUDE` 入口时 `aizip_open(zip)` 返回
0，加 `/WHOLEARCHIVE` 才返回 1。而症状是「能打开文件、一个格式都不认」，不
报错，只是所有解压都失败。

所以这个需求是**库自己的属性**，不是链接器临时决定的：`pack_pylib.py` 把它写
进 manifest 的 `wholeArchive` 字段（`--whole-archive`），`pcc` 据此给那个
`.lib` 加 `/WHOLEARCHIVE:`。

**为什么它不能并进 `system.pylib`**：`/WHOLEARCHIVE` 按**库文件**生效，不能只
作用于其中几个 `.obj`。并进 `system` 之后，任何 `import archive7z` 的产物都会
把整个 `system_pylib.lib`（fs / os / ui / tray 全部）整库拉进来——按需链接就
废了。分开之后，整库链接的作用范围停在 `archive7z.lib` 身上。

**代价是明确的**：用到它的产物多约 1.56 MB 代码（`.text` 178,701 →
1,564,749）。不用它的产物一个字节都不多。

**`archive7z` 的 manifest 函数清单仍然只记脚本真的调到的那些。** 产物里会有
全部六个函数（整库链接的定义），但「这个脚本调了什么」那份记录必须是脚本的
扩展表——`aipy_example_linking` 的「恰好」判据读的是它。所以那条测试要**先问
manifest 的 `wholeArchive`**，对这类库把期望集合换成全部函数，其余库仍按
「恰好」比。不然它会对着正确的产物报失败，然后人就会把判据改成「包含」——
那会让整库链接之外每个库都失去保护。

**MASM 汇编必须编，不能省。** `Asm/x86/*.asm` 提供 `AesCbc_Encode_HW`、
`Sha256_UpdateBlocks_HW`、`CrcUpdateT12` 这些硬件加速符号，而 C 源在
`#ifdef` 里引用它们——不编汇编链接不过。踩过两个坑：

* `enable_language(ASM_MASM)` 必须在使用 `Z7_ASM_SOURCES` **之前**，否则报
  `Missing variable is: CMAKE_C_COMPILE_OBJECT`，那句话完全指不出根因。
* **全局的 `/Zc:__cplusplus` 不能被汇编规则继承。** ml64 把它当 `/Z` 的参数，
  然后**静默不产出 `.obj`**：编译报告成功、退出码 0，归档时才发现文件不存在
  （`LNK1181`）。所以 `add_compile_options` 里的 C/C++ 开关都按
  `COMPILE_LANGUAGE:C,CXX` 收窄。`/permissive-`、`/utf-8` 只会产生 A4018
  警告，但那几个 `/Z*` 会被拆成合法的单字母选项——统一挡住最省事。

**为什么叫 `fsutil` 而不叫 `io`**：`io` 在 Python 里是一个**能 `import` 的
标准库**。这一层却完全不导出脚本可见的名字，叫 `io` 会让人以为
`include/aipy/io.h` 就是将来 `io.pylib` 的起点——真要加 `io.open`，那应该是
一个全新的 `src/libs/io/`，与本文件没有继承关系。`fsutil` 把边界写进名字：
只服务文件系统类的那几个库。

**为什么在 `src/` 下却不属于语言**：放 `src/` 是「这是本项目的代码」，
不是「这是语言的一部分」。那条边界由 `aipy_layers` 的
`check_library_boundary` 守着——系统库可以调 Win32 外壳 API（托盘、文件
关联本来就是），但不许出现**别人的** GUI 框架类型（`AiUI/`、`Qt`、`wx`…），
否则 AiPy 就绑死在一个界面上了。

`src/libs/ui` 是这条规则唯一的例外，判据不是「哪个目录」而是**谁定义这套
名字**：`ui` 自己定义 `View` / `Window` / `Painter`（那是它的全部内容），
一行都没有 include 外部框架的头。它因此与 `json` 自己定义 JSON 值是同一
性质。检查里那条例外写成 `SELF_DEFINED_UI_LIBRARY`，同时把「任何系统库
（含 ui）都不许 include 外部框架的头」变成无条件规则——放宽的是符号名，
收紧的是依赖方向。

**十三个能力模块打包成一个 `system.pylib`。** 抽取粒度是 `.obj`，与「一个
库里装几个模块」无关：`/INCLUDE` 点一个 `fn_*.obj` 仍然只抽一个。实测合并
前后「只调 open」的产物 615,105 B → 615,105 B（+0）、「不用扩展」
568,493 B → 568,493 B（+0），注册节仍是 `[('fs','open')]`。

合并唯一真实的代价是**属性必须下移到模块级**：十几个模块共享一份原生库，
但函数清单不同、裸名只有 `fs` 有、子系统只有 `os.tray` 要 `gui`。所以
manifest 多了 `modules` 表，每个模块记自己的 `functions` / `bare_names` /
`subsystem` / `symbolPrefix`。字段留在归档级就只能挑一个值代表所有模块。

**`threading` 不并进去。** 它的存在意义是证明「一个第三方库能独立打包、
独立按需链接」；并进 `system` 之后这条能力就只剩代码里的一句注释。

**查找顺序：先 `<module>.pylib`，后 `system.pylib` 的模块表。** 这条顺序是
「用户能替换系统实现」的全部依据，也是第三方库路径与合并前**一字不差**的
保证（见 `findPylibForModule`）。放一份自己的 `fs.pylib` 进 lib 目录就覆盖
掉内置的 fs；代价只是多一个「包内部有几个模块」的分支。

`aipy_merged_pylib` 守着它，且不靠「构建目录里恰好有一份分库包」：那种写法
在合并之后必然静默跳过，而跳过看起来和通过一样。它现场打一个函数清单为空的
覆盖包，断言打包必须失败、删掉后必须恢复。

它们与用户自定义库用的是**同一套** `AIPY_PYLIB_MODULE` /
`AIPY_PYLIB_FUNCTION`，没有私有注册代码——加一个新库只需要新目录 + 两条宏。

**点分模块名**（`os.path` / `os.tray` / `os.fileassoc`）用 `_NAMED` 变体：
符号前缀是下划线版本（`os_tray`），注册项里记带点的真名。规则只有一条——
符号前缀 = 模块名把点换成下划线，打包器与链接器用同一条。

**托盘与文件关联为什么挂在 `os.` 下**：它们操作的是操作系统外壳（通知区域、
shell 关联），不是语言能力。脚本写 `os.tray.icon(...)` 与
`os.path.exists(...)` 是同一类操作，不必记一个额外的顶层名字。

`fs.open` 刻意对齐 CPython 的文件对象（`read/readline/readlines/write/
writelines/seek/tell/flush/close` + `for line in f`），因为文件对象是脚本
最常用的东西，接口形状不一致的迁移成本最高。两处差异由语言决定：属性变
方法（`f.closed()`）、失败返回 `None` 而非抛异常。文本模式的 `tell()` 数值
与 CPython 不同（这里是字符下标），由 `aipy_fs_open` 钉住。

线程刻意只提供**按名字跑脚本函数**：AiPy 里函数不是值（`Value` 没有
函数类型，`g = f` 编译不过），所以没有 `Thread(target=worker)` 这种写法
可选，只能写 `Thread("worker", 参数...)`。这是语言事实，不是 API 取舍。

### 本地模块：编译期拼接，运行期没有模块对象

```python
from shop.model import Money      # shop/model.py
import shop.util                  # shop/util.py，之后写 shop.util.money(1)
```

**这不是 `import` 了 pylib，而是 `import` 了旁边的源文件。** 判据是「脚本
旁边有没有同名 `.py`」：`pkg/mod.py` 存在就是本地模块，不存在才当作 pylib
模块名。所以 `import os` 照旧找 `os` 那个库；在脚本旁边放一份 `os.py` 也会
覆盖它——与 Python 的行为、与 pylib 的查找顺序都是同一条规则，不需要白名单。

**解析发生在编译期，产物里没有「模块」这个概念。** `pcc` 递归读这些文件、
按依赖顺序把它们的模块级代码**首尾相接**编进同一份字节码，然后才编主脚本。
所以：

* 没有 `.py` 随产物分发，没有运行期文件查找——交付形态就是一个 exe；
* `import` 语句本身**不产生任何字节码**（与改动之前一样，它只回答
  「这是不是本地模块」）；名字绑定在编译期就折成了全局槽下标；
* **不需要改字节码格式、不需要加操作码、不需要改 VM**。整条链路只动了
  `pcc`。这是这次能落地的前提：改 VM 意味着所有既有 `.pylib` 与 `.bc`
  都要跟着升版本。

**为什么必须共享一次编译。** 所有模块共用同一份全局槽表（VM 的 globals 是
进程级的）。分开编再合并就要引入一层「槽号重定位」，而那一层正是最难验证
的地方。所以依赖模块与主模块由**同一个 `CodeGen`** 分配槽号与常量池：
`shop.model.total` 是个带点的全局名，主脚本里读它就是同一下标。

**前缀化是唯一防止串扰的手段。** 两个模块都有 `count = 0` 时，不带前缀会
落进同一个槽——症状是「`import` 之后主脚本的计数器被依赖模块悄悄改了」。
函数表同理（两个模块各有 `helper`）：表名是 `<模块名>.<函数名>`。代价是
`globalNames` 里出现带点的名字，脚本看不到（只有热加载与调试看得到）。
主模块的前缀是空串，所以**单文件脚本的槽号与名字表一字不变**——
`tests/libs/check_import.py` 有一条用例断言「没有 import 的产物与 CPython
输出逐字节一致」，`check_compiler_parity` 则守住整份字节码不变。

**类与函数是两条编法，别指望靠查表推断。** `from m import X` 之后 `X(...)`
在 X 是类时走 `LOAD_GLOBAL + INSTANTIATE`，是函数时走 `CALL + 函数号`。
靠「函数表里查得到吗」来猜会把类错编成扩展调用，症状是运行期报
「扩展函数 X 没有链接进来」——那条错误会把排查引向按需链接。所以模块声明
里 `exports` 与 `classes` 是两份清单。

**环直接拒。** Python 的循环 import 能「碰巧工作」是因为它在执行到 import
那一刻才去找模块，部分初始化的模块对象是可见的；这里是静态拼接，没有半
初始化状态可言。支持它就得引入一个真正别扭的模型，所以报错并给出环上的
路径（`cyc.a -> cyc.b -> cyc.a`）。

**不支持 `__init__.py` 目录包。** 一个文件就是一个模块，点分名直接对应
目录层级（`pkg.mod` → `pkg/mod.py`）。加上包级初始化就得回答「包对象是什么
时候、由谁执行的」，而它在这套模型里没有对应物。

### 绑定方法就是函数值：`obj.method` 可以直接当回调

```python
self.tree.on_bind = self.bind_row      # 不用套 lambda 转发
win.after(16, self.animate)            # 定时器同理
```

**方法访问的结果本身就是一个可调用值**（函数号 + 接收者，`isBoundMethod`），
`Machine::callValue` → `callCallable` 会先把接收者塞进位置参数再绑参。所以
CPython 里 `f = obj.method; f()` 能跑，这里也能跑。

**库层判断「是不是函数」必须用 `isCallable`，不是 `isFunction`。**
`isFunction` 只看「脚本函数值」这一种表指针，绑定方法是另一种表。`ui` 早先
写的正是 `isFunction(fn) || isBuiltinFunction(fn)`，于是：

* `view.on_click = self.on_action` → `ui: on_click 需要一个函数`，**所有回调
  静默不触发**；
* `win.after(16, self.animate)` → `ui: after 的第二个参数不是函数`，动画不动。

两条都没有崩、没有异常，只是不执行——排查时那句话会把人引向「你给的不是
函数」，而实际原因是判定漏了一种可调用值。所以 `ui` 里凡是收回调的地方
（`wrapHandler`、`AIPY_UI_HANDLER_PROP`、`windowAfter`、几个数据源包装）
现在共用同一个 `isCallable`，加一种可调用类型只改它一处。

`lambda` 转发仍然能用，但已经不需要：它只是把参数原样转回去，而多出来的
一层让「这个回调是谁」要读两行。

### 线程入口必须是模块级函数，不能是方法

```python
threading.Thread("worker", 0, 25)          # ✓ worker 是模块级函数
threading.Thread("Worker.chunk", 0, 25)    # ✗ 参数个数对不上，start() 返回 False
```

`threading` 在子线程里按**名字**从函数表找人，然后只传脚本给的那几个参数。
类方法在表里叫 `类.方法`、第一个参数是 `self`，而这里没有实例可传——`submitNamed`
的参数个数校验通不过，任务不跑。

**失败不报错**（返回值约定：失败给 `False` / `0`），所以症状是「程序跑完了、
数字是 0」。想把逻辑收进类，就把类实例放模块级、再用一个薄的模块级函数转调：

```python
WORKER = Worker()
def run_chunk(start, count):
    return WORKER.add_chunk(start, count)
threading.Thread("run_chunk", 0, 25)
```

`threading.start(...)`（AiPy 独有的「丢出去、收结果」）同一条约束。


### 带方法的对象（`kObject`）

`threading.Lock()` 必须能调 `acquire()`/`release()`，而 `kHost` 只是「原样存、
原样带回去」的哑指针。所以 `Value` 多了一种类型 `kObject`：一堆堆载荷
（`ObjectData`）带一个 `host`、一张方法表、一个析构回调。

**VM 仍然不认识任何具体能力**：它只会「按方法名查表转发」，表由 pylib 提供。
加一种新对象（文件句柄、网络连接）不需要改 `src/` 一行。

`with` 就是建立在这上面的：`with lock:` 调的是表的 `__enter__`/`__exit__`。
语言里没有可实例化的类（只有 `class X(Activity)`），所以 manager 只能来自
pylib——这不是限制，是「一切皆是第三方库」的直接推论。

`__enter__` 返回的是**接收者 Value 本身**（`With lock as l:` 的 `l` 就是锁）。
方法签名收 `const Value& self` 而不是 `ObjectData*`：用 host 重新包一个 Value
会造出第二份堆载荷，两份各自 `delete` 同一个 host，结果是 double free。
这个坑踩过。

迭代同理：`for line in f` 走的还是 Python 的迭代协议——`iterate()` 在
`kObject` 上按名字找 `__iter__` 并调它，VM 依然不认识「文件」这个概念。
返回的仍然物化成列表（`kIterInit` 本来就是这么建栈的），所以文件对象
遍历到的是「剩余的全部行」，不是流式读取。

### 属性（`MethodTable::properties`）

`kObject` 的第二张表：`PropertyEntry{name, get, set}`，`get == nullptr` 表示
只写，`set == nullptr` 表示只读。宏与结构见 `include/aipy/value.h`。

为什么值得在语言层加这一层，而不是让每个库自己写 `get_x()` / `set_x()`：

**`view.dragable = True` 这种写法是这个项目里最自然的东西**，而它要求宿主
对象能拦属性赋值。没有这条通道时，`ui` 只能用 `view.set_dragable(True)`——
那不但啰嗦，还与「Python 语义」直接冲突：脚本作者会理所当然地写等号。

**不做静默存储。** `set` 不存在就报错，`get` 不存在也报错，名字不存在报
第三种错，名字其实是个方法再加一句「调用要写成 `name()`」。四种文案分开是
刻意设计：脚本拼错属性名时的现象是「设了没生效」，那是最难定位的一类 bug，
而一句笼统的 `AttributeError` 帮不上任何忙。`tests/test_property.cpp` 与
`tests/libs/check_ui.py` 分别钉住表本身与 VM 说的话。

VM 依然不认识任何具体能力：它只会「按名字查表转发」，表由 pylib 提供。

### `ui`：属性驱动的界面

`src/libs/ui` 的模型照 AiUI 走（View 树、单窗口、自绘），但**行为由属性
声明，不由控件类型**。这是它与 AiUI 最本质的差别，也是它存在的理由：

```python
bar.dragable = True      # 这块区域按标题栏处理：拖动、双击最大化
box.role = "maximize"    # 系统识别为最大化按钮：悬停弹贴靠浮层
edge.resize = "left"     # 这块区域交给系统缩放
```

AiUI 里「能拖窗口」是 `View::setDragWindow`、「最大化按钮」是硬编码的三个
按钮之一，所以想要一个长得不一样的标题栏就得写一个新的 C++ 类。这里一个
标题栏只是「一个 `dragable` 的容器里面放几个按钮」，用脚本拼出来即可。

**容器与控件不是两种类型。** `View` 是 Frame（子视图叠在各自 x/y），
`GroupView` 是 Linear（按主轴排队），两者的差别只有 `layoutChildren`。没有
`ViewGroup` ——「有没有子视图」是数据，不是类型。

### 自定义绘制：`on_paint` 拿到的是 Canvas，不是控件

「把一个自定义视图画出来」的常规路只有一条：绑 `on_paint`，在回调里用
`painter` 画。它是这一层的绘制入口，不是「控件不够用时的补充」——
一个波形图、一个进度环，全都这么写。

```python
def paint(p):
    p.fill_rect(0, 0, p.width, p.height, "#FFFFFF")
    p.draw_image(pic, x, y, w, h, turns, nearest)   # 90° 圈数 + 最近邻开关
    p.line(x1, y1, x2, y2, 1, "#101010")
    p.text("86", x, y, w, h, 12, "#121212", "center")

view.on_paint = paint
```

**它有一个例外：`ui.photo()`（`PhotoView`）。** 判据是可量测的性能差异，
不是「用 C++ 更舒服」：看图控件每帧要发成百上千次图元调用（像素网格一屏
几百到几千格），每次都是一次跨语言调用——实测在那种写法下滚轮缩放到不了
流畅帧率。移植进 C++ 之后一帧的全部工作是一次遍历。

例外只开这一个控件，而且它的几何与动画公式与 SKILL 里那份原版逐行一致。
**不要因为「这是个例外」就再开第二个**——下一个需要它的控件应当先问
「是次数问题，还是表达能力问题」：表达能力问题补 `on_paint` 的原语，
次数问题才考虑下沉。

**单位是设计值，不是物理像素。** `p.width` / `p.height` 是「这块按 96 DPI
算有多大」，与同一个回调里写的坐标、字号同一套。鼠标事件给的是**物理窗口
坐标**，两者差一个 DPI——这是同一块代码在 100% 屏上对、在 150% 屏上偏的
唯一原因，且脚本层完全看不出来（没有截图能力）。所以：

| 从哪来 | 单位 | 怎么对齐 |
|---|---|---|
| `p.width` / `p.height` / 所有图元参数 | 设计值 | 直接当比例算 |
| `view.bounds` | 物理像素 | 除 `p.scale / 96` |
| `on_mouse_*` / `on_wheel` / `on_double_click` 的坐标 | 物理像素 | 减 `bounds` 左上角，再除 `p.scale / 96` |

**几何计算要么全在设计值上，要么全在物理像素上。** 在 `on_paint` 里混用
两者时，150% 屏上整幅图会画到 2/3 处就停——而 100% 屏上一切正常。

`PhotoView` 内部**全部用设备像素**（画布坐标与鼠标事件同一套），不做设计值
换算：它的输入输出都在那一层，中间加一次换算只会让「锚点像素钉住」在
150% 屏上差半个像素。`dpi()` 在它里面只用在两处——笔画宽度、棋盘格边长。

### 三个为「自己画」补的通用原语

它们都不是为某个应用定做的，判据是「任何自绘视图都可能要」：

| 入口 | 形状 | 为什么需要 |
|---|---|---|
| `View.on_wheel` | `[delta, x, y]` | 锚点缩放要「滚轮那一刻指针在哪个像素上」。只给 delta 时脚本只能绕视图中心缩放——用户指向某个细节滚滚轮，那个细节会往边上跑 |
| `View.on_double_click` | `[x, y]` | 窗口类早就判好了双击（`CS_DBLCLKS`），但脚本层没有对应属性，于是「双击切换」只能写成 C++ 控件 |
| `Icon.pixels(x, y, w, h)` | `bytes`（每像素 4 字节，A/R/G/B） | 显示一整屏的像素值。逐点调 `pixel()` 每读一个就锁一次位图，一屏几千格会掉到个位数帧率 |

`pixels` 返回的字节数按**裁剪后**的实际尺寸算：传进去的框常超出图边界半格，
库会裁到图内。调用方不能按请求的宽度当下标（会越界读到下一行），实际宽度是
`len(data) // 4 // 实际行数`。

**`on_double_click` 必须排在「双击 = 再点一次」那条通用路径之前。** 绑了它
的视图对双击有自己的语义；降级成单击会让缩放先跳一格再切，看起来像两次误触。

### 滚轮的两半必须分开验

`win.wheel(x, y, delta)` 走的是「命中链 → `dispatchWheel`」，而真实滚轮还多
两环：平台消息与坐标换算。只测前者时「脚本能滚、鼠标滚不动」照样全绿。
`on_wheel` 的坐标同理——它来自 `dispatchWheel` 的参数，而那个参数是平台层
`ScreenToClient` 之后的客户区坐标，两者必须一致。

**平台切分是两组入口，不是一个文件**（`src/libs/ui/src/native.h`）：

| 层 | 入口 | 平台文件 |
|---|---|---|
| 窗口 | `createWindow` / `runLoop` / `setTitle` / `applyFrame` / `setWindowIcon` / `setTimer` / `frameInsets` / `hitTest` | `native_win32.cpp` |
| 绘制 | `Offscreen` / `Canvas` / `measureText` / `lineHeight` / `Image` / `platformIcon` / `rasterizeIcon` | `native_gdiplus.cpp` |

一个平台 = **两个文件**。为什么切开：这两层换的理由完全不同——从 GDI+ 换到
Cairo/Skia 只动绘制层，从 Win32 换到 X11 只动窗口层。合成一个文件时那条
边界只存在于注释里，实际改动永远会越界。

`Image` 声明在 `aipy::ui` 而不是 `aipy::ui::native`：它是 `Canvas::drawImage`
的参数类型，而 `Canvas` 是 `ui` 的**契约**——放在 namespace 里会让契约依赖
实现。`native::loadImage` 返回 `std::shared_ptr<Image>`：`Image` 在
`native.h` 里是不完整类型，删除器必须在定义它的那个编译单元生成。

`native_gdiplus.cpp` 是全库**唯一** include `<gdiplus.h>` 的文件。绘制后端
当前只有 GDI+（Windows 专有）——**「跨平台」与「基于 GDI+」不能同时成立**，
这是刻意的取舍：先把 Windows 上做到能用，接口留干净，将来需要 Linux 时再写
`native_cairo.cpp`，窗口层一行都不用动。

**「无标题栏」与「无边框」是两个开关。**

```python
win.system_frame = False   # 隐藏系统标题栏：那一条还给客户区
win.edgeless = True        # 真无边框：WS_POPUP，边框样式位全删
```

前者保留 `WS_CAPTION | WS_THICKFRAME`，只让 `WM_NCCALCSIZE` 把 `rc.top` 让出来
（先调 `DefWindowProcW` 算出默认客户区，再**只改 top**）。所以投影、圆角、
贴边吸附、八向缩放全部由系统提供，只需自绘那条标题栏。后者才是全屏/启动
画面要的东西——代价是上面那些全要自己重做。

这条踩过：一开始把 `system_frame = False` 实现成 `WS_POPUP`，用户当场报
「我说的无标题栏，不是无边框啊」。两个语义混在一个开关里，实现方会自然选
更"彻底"的那个，而那是错的。顶部那 8 像素缩放带因此要自补
（`topResizeWidth`）——标题栏让出去之后系统不再给那一带。

**`win.transparent = True` 只是「内容透明」，不改窗口样式。** 它不碰任何样式位
与非客户区，`system_frame` / `edgeless` 的边框、投影、缩放逻辑照旧；客户区用
逐像素 alpha 绘制，未绘制区域由 DWM Acrylic（`SetWindowCompositionAttribute`，
AccentState 4）呈现模糊背景。此时 `background` 是亚克力着色色，**透明度由它的
alpha 控制**，前提是 `AccentFlags = 0`：Windows 11 上 `flags = 2` 会忽略
`gradientColor` 的 alpha，把着色压成接近不透明的浅灰（深色背景实测 187），
表现为「改了 `background` 的 alpha 却看不出变化」。

**`win.frame_insets()` 才是「边框还在」的可验证形式**，不是 `hit_test`。
`hit_test` 只遍历 View 树，看不见原生边框——`system_frame = False` 之后边缘
坐标照样返回 `client`。`frame_insets()` 返回系统真的扣了多少（左/上/右/下）：
隐藏标题栏后上为 0，其余三条**必须仍然 > 0**。`aipy_lib_ui` 用它钉住这条。

**最大化按钮走 `HTMAXBUTTON`，但点击自己接住**：交给 `DefWindowProc` 会让
系统画一个丑的按下态、而且不会真的最大化。所以 `WM_NCLBUTTONDOWN/UP` 消费
`HTMAXBUTTON` 并调 `toggleMaximize()`——悬停的贴靠浮层要的只是那个命中码。

**贴靠浮层要求客户区顶部就是窗口顶部**，也就是必须 `system_frame = False`。
这条是实测出来的 Ground Truth，不是文档结论：用 ctypes 直接建两个窗口、
窗口过程逐字相同（客户区一块矩形返回 `HTMAXBUTTON`），只改 caption 带的有无——

| 窗口 | 客户区顶部 | 悬停结果 |
|---|---|---|
| `WS_OVERLAPPEDWINDOW`（caption 带 31px） | 在 caption 下面 | **无浮层**（像素差 0） |
| 同上去掉 caption 带（`WM_NCCALCSIZE` 把 top 抬到窗口顶） | 与窗口顶齐平 | **有浮层**（像素差约 90000） |

两者的 `WM_NCHITTEST` 都返回 9。所以「返回了 `HTMAXBUTTON` 却不弹浮层」不是
命中测试写错了——Windows 只在客户区顶边与窗口顶边重合时才为它开浮层，而
`system_frame = False` 做的恰好就是这件事（`WM_NCCALCSIZE` 里只抬 top）。

因此**拼标题栏的示例必须同时写 `win.system_frame = False`**。不写时窗口顶部
并排出现两条标题栏、两个最大化按钮，其中自绘的那个永远不弹浮层——用户看到
的就是「dashboard 没有贴靠浮层、titlebar 有」。那不是缺陷，是那一份示例忘了
关系统栏。

**两条标题栏并排、两者都弹浮层，在 Windows 上做不到。** 用户明确要求过这个
形态，四条路都试过、都失败：`DwmExtendFrameIntoClientArea(-1,-1,-1,-1)`（Chrome
/Electron 那条）、伪造 `WM_GETTITLEBARINFOEX` 里的最大化按钮矩形、把自绘按钮
挪到客户区任何高度、只把 caption 带抬一半。只要 caption 带真的存在，客户区里
的 `HTMAXBUTTON` 就不开浮层。

所以两份示例现在分工明确，不再重叠：

| 示例 | 标题栏 | 演示什么 |
|---|---|---|
| `dashboard` | 系统的（`system_frame` 默认 True） | 布局来自 XML、`weight`、输入框、`on_paint` |
| `titlebar` | 自己拼的（`system_frame = False`） | 三种图标来源、`role` 自带外观、悬停红底白叉、贴靠浮层 |

**口号是「先要正确」，但「每帧画两遍」不属于正确。** 整窗重画本身不慢
（900x620 在 DIB 段 + 字体缓存之后约 7ms），真正的问题在下一节：
`invalidate()` 挂的脏区与手动 `presentOffscreen` 并存时，同一帧会画两遍。
脏矩形（局部重绘）依然没有做——它写错的症状是「某个角落停在旧画面上」，
只在特定悬停路径出现，极难复现。已经做到的是**一帧一次**。

### 像素对齐：`PixelOffsetModeHalf` 与「半像素内收」必须成对

GDI+ 默认（`PixelOffsetModeDefault`）把坐标当像素的**左上角**。而
`strokeRoundRect` 为了让 1px 描边完整落进控件矩形里，把路径**内收半个线宽**
（这是 AiUI 的做法，也是必需的——不收的话半条线会画到矩形外，被裁掉一半）。

两者叠在一起就出问题：路径落在 X.5 上，1px 线跨在两行像素之间各占一半覆盖，
画面上是一条**两行宽的浅灰**而不是一行实色。实测同一圆角矩形、1px、#D0D5DD、
底色 #F7F7F7：

| PixelOffsetMode | 结果 |
|---|---|
| `Default` + 内收 0.5 | 两行都是 `E7EAEE`（各 ~46% 覆盖） |
| `Half` + 内收 0.5 | 一行 `208,213,221` = 原色（100% 覆盖） |

`Half` 把坐标当像素**中心**，正好抵消那半个线宽的内收。填充也一起变干净：
`fillRoundRect` 在整数坐标上不再多出半格抗锯齿边（`Default` 下会，实测边缘
多一行 `146,177,245`）。

所以 `presentOffscreen` 必须 `SetPixelOffsetMode(PixelOffsetModeHalf)`。
漏了它的症状就是用户报的「灰色边框线条看起来模糊」——线本身没错，是被劈成了
两行。`rasterizeIcon` 里不需要：那是独立的 32×32 位图，不经过这条路径。

### 强调色只能有一个：`inputFocus` 就是 `accent`

`Theme` 里 `inputFocus` 与 `accent` 曾经是两个值（`#60A5FA` vs `#2563EB`）。
单个控件看着都没问题，**一屏里就有两种蓝**——进度条、滑块、选中卡、主按钮
都是 `accent`，只有输入框聚焦、勾选框用浅的那个。用户的原话是「输入框边框的
蓝色要深一些，参考 AiZip 的配色」。

AiZip 的生成主题（`aiui_themes.cpp`）只覆盖 `controlBorder` / `accent` 那一组，
`inputFocus` 留在浅色默认值上，两条路就分叉了。修法是让 `inputFocus` 取同一个
值：**改 `accent` 时它跟着变**。判据是截图里出现的蓝要收敛成一个——按「突出
的蓝」统计时只剩 `#2563EB`（其余是 ClearType 的边缘色）。

示例也不能自己造色：主按钮写 `style="primary"` 而不是
`background="#1E88E5"`——写死一份十六进制就等于在示例里另造一种蓝，而旁边
每一个控件都用主题那个值。

### 按下态是外观，不是行为：`takesPress()`

按钮按住时底色要压深一档。早先 `View::dispatchMouseDown` 里那句
`takesPress = onMouseDown || onClick || takesFocus() || !role.empty()` 意味着
**没绑 `on_click` 的按钮连按下态都进不去**——回调照跑不误的按钮反而有反馈，
只用来展示的按钮按住毫无变化。「按钮点击没有反馈」有一部分就是这条。

所以 `takesPress()` 抽成虚函数，`Button` 覆写返回 `true`：按下态与「脚本有没有
绑事件」无关。判据在 `check_ui.py`：`press_down:True` / `press_up:False`，
并且**显式底色**的按钮同样要成立（`ownfill_hover` / `ownfill_down`）。

同一个缺陷还有另一半：`resolvePalette` 里是「先算三态，再无条件
`*fill = background`」，于是写了 `background` 的按钮三态同色。现在显式底色
只当**基准**，悬停/按下由它派生两档。

### 圆角块不能有 90° 直角：`borderRadius` 与自己的半径要同步

`ChoiceCard` 自己按 `cardRadius` 画圆角底色，而基类 `View::draw` 在
`background != kNoColor || backgroundRole != nullptr` 时**先铺一层底**——它只看
`borderRadius`，为 0 就 `fillRect`。于是下面多出一个直角矩形，四个角各留一个
90° 白角。看起来像圆角算错了，实际是底下多画了一个方形。

所以构造里 `borderRadius = cardRadius`，改 `card_radius` 时一起改。

同类还有 `GroupBox` 的标题底色：为了盖掉穿过文字的那段边框线，它铺一块底色，
早先用 `fillRect`（直角）压在圆角框上。必须用与边框相同的半径
（`fillRoundRect`）。

### 帧时钟：`SetTimer` 到不了 16ms，只有高精度可等待定时器可以

「进度条动画卡顿」被查了三轮，前两轮的结论都是错的。实测出来的地面真值
（dashboard 960x720，空闲、只跑动画）：

| 做法 | 帧间隔 |
|---|---|
| `SetTimer(16)` | **25.04ms**，max 46ms |
| `timeBeginPeriod(1)` + `SetTimer(16)` | 仍是 25ms |
| 可合并定时器（`SetCoalescableTimer`） | 仍是 25ms |
| `CreateWaitableTimerExW(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)` + 等待线程 | **16.25ms**，max 20ms |

`SetTimer` 的 16ms 请求会被系统向它自己的时钟粒度上取整成 25ms——这不是
`timeBeginPeriod` 能修的，那个开关影响的是睡眠与超时的精度，不是
`WM_TIMER` 的合并策略。`SetCoalescableTimer` 更差（合并是它的目的）。

所以帧时钟是一个**独立的等待线程**：`CreateWaitableTimerExW` 建一个高精度
可等待定时器，线程 `WaitForMultipleObjects`（定时器 + 一个退出事件），到点
`PostMessage(kFrameTickMessage)` 给窗口线程。消息里不带任何数据——真正的
「第几帧」由窗口线程按消息到达时刻算，所以线程抖动不会传进动画相位。

`kFrameTickMessage = WM_APP + 0x3FFF`：错误码区间的值只为了一眼看出来源，
脚本自己的定时器 id 从 1 开始，两者不会撞。`kFrameTickCeiling = 60` 是
「超过这个周期的定时器不值得为它拉高精度」的界。

**为什么要单独一个线程而不是 `WM_TIMER` + 忙等**：等待线程在
`WaitForMultipleObjects` 上阻塞，CPU 占用为零；忙等会吃掉一个核。

### 一帧只能画一次：`repaint` 末尾必须 `ValidateRect`

这一条是「鼠标在界面上移动时掉帧」的真正根因。

`invalidate()` 做的是 `InvalidateRect(hwnd, nullptr, FALSE)`——它挂一个待
重画区，等系统派发 `WM_PAINT` 才消费。而消息处理路径（定时器、按键、鼠标）
在 `invalidate()` 之后**直接**调 `presentOffscreen` 把画面推上去。于是：

```
1. 定时器到点 → invalidate() 挂脏区 → repaint() 画一遍
2. 消息处理返回 → 系统看见脏区 → WM_PAINT → repaint() 再画一遍
```

实测：61.5fps 的动画对应 **124 次/秒**的整窗绘制，正好是两倍。空闲时那多出来
的一遍只是白烧 CPU；鼠标移动时每一帧又带一轮重画，两股叠在一起，帧间隔从
16.2ms 涨到 22ms+、CPU 从 3.1% 涨到 33.6%。

修法是 `repaint()` 末尾 `ValidateRect(handle, nullptr)`：内容刚刚真的整窗画
过了，脏区确实不存在。安全性来自单线程——绘制期间不会有别的消息进来再挂
一个脏区。

实测（dashboard，鼠标在进度条上来回扫）：

| | 绘制/秒 | 压力下 CPU | `over20` |
|---|---|---|---|
| 修前 | 124 | 33.6% | 2~5 / 19 帧 |
| 修后 | 61 | 3.1% | 0~1 / 19 帧 |

**拖动滑块**那条路也是同一个病：每条 `WM_MOUSEMOVE` 改 `value` →
`invalidate()` → 整窗重画，鼠标消息的频率（125~250/s）远高于一帧能画完的
速度，重画把消息队列占满、动画定时器被挤后。现在每条移动仍然重画（正确性
要求的），但不再有第二遍，帧间隔回到 16.2ms。

`timeBeginPeriod` 因此**完全不需要**了：帧时钟不用 `WM_TIMER`，代码里已经
没有那个调用。

另一半原因在脚本侧：`phase` 必须按 `time.monotonic()` 的真实间隔推进，不能按
固定步长。dt 要夹住（1..64ms）——窗口被拖动或最小化时消息循环会憋很久，一帧
吃下两秒会让色带瞬移。

**离屏位图必须是 DIB 段，不是 DDB。** `CreateCompatibleBitmap` 拿到的是
设备相关位图，GDI+ 每次绘制都要过一遍转换：实测 `draw` 22.8ms →
`CreateDIBSection` 之后 14.5ms。

**`Font` 必须按（字体族、字号、粗体）缓存。** GDI+ 建 `Font` 对象是 195µs，
查缓存 47µs。控制台里看不出来，到逐字绘制文本（每个字一次 `DrawString`）时
就是几毫秒。

**不做异步绘制。** 瓶颈是同步 GDI+ 调用与定时器精度，不是「UI 线程太忙」；
搬到绘制线程会引入撕裂（合成与呈现不同步）与线程安全（`Window`、`View` 树、
GDI+ 对象全在主线程）。修完上面的双画之后，同步绘制已经能稳定 16ms。

### 拖拽要 `SetCapture`，而「移出窗口」不能指望 `WM_MOUSELEAVE`

`WM_LBUTTONDOWN` 里必须 `SetCapture`，否则指针一离开客户区就再也收不到
`WM_MOUSEMOVE`——选区停在半截、滑块卡在按下时的值，松手也没人知道。

但抓鼠标有个反效果：**抓着的期间系统会抑制 `WM_MOUSELEAVE`**。于是「鼠标
移出整个软件」这一步在库里完全不可见，`selecting_` / `dragging_` 继续为真，
用户把指针移回来一拖，选区还在继续长。

用户的要求是「鼠标移动出软件界面时，等价于鼠标移出当前控件」，所以这里不能
只靠消息，要按坐标自己判：`WM_MOUSEMOVE` 里若 `GetCapture() == handle` 而
这一点已经不在 `GetClientRect` 里，立刻当作出窗口处理。

出窗口要清的**不止 hover**：

```
content_->dispatchMouseLeave();   // 有 on_mouse_leave 的那一层
content_->cancelGestures();       // 各控件自己的手势（递归，清 pressed）
content_->clearHover();           // 全部悬停态
invalidate();
```

`cancelGesture()` 是虚函数，`Input` 清 `selecting_`、`Slider` 清 `dragging_`。
只清 `pressed` 是不够的：两个控件都有「已开始的手势」这个额外状态。

**`WM_LBUTTONUP` 里必须先 `mouseUp` 再 `ReleaseCapture`。** 顺序反了的话，
`ReleaseCapture` 会先发一条 `WM_CAPTURECHANGED`，那里面按「异常中断」清手势
——于是**每一次正常松手都被当成中断**，选区当场消失。这个 bug 不会报错，
只是「选不中字」。

`WM_CAPTURECHANGED` 里仍然要调 `mouseLeave()`：那是真的被别处抢走焦点的
路径（弹窗、Alt+Tab），该中断就得中断。

### 顶部缩放带：视图声明比窗口兜底更精确

`system_frame = False` 把系统标题栏那条非客户区还给了客户区，连同它提供的
顶部缩放带一起。所以顶部这 8px 必须自己补。

**判据必须排在 `kCaption` 的返回之前。** 这里踩过一次：缩放带那段写在
「视图声明的角色优先」之后，而标题栏容器本身就是 `dragable`，视图树对顶上
那一条回答 `caption`，于是 `HTCAPTION` 在更早的位置就返回了——缩放带代码
**一次都没执行过**。症状正是用户报的「鼠标移到顶部没有触发拉伸图标」，而且
改判据（`kClient` 改成 `kClient || kCaption`）修不好，因为问题在顺序上。

现在的顺序是：

1. 问视图树（`hitTest`）
2. 顶部 8px 缩放带（只在视图回答 `client` / `caption` 时生效）
3. 视图声明的角色（`kMaximizeButton` 直接交给系统、其余看 `wantsPointer`）
4. `HTCLIENT`

**视图层可以自己声明触发带**，这比窗口兜底精确：

```xml
<LinearLayout dragable="true" resize="top" resizePaddingTop="8">
```

`resizePaddingLeft` / `_Top` / `_Right` / `_Bottom` 各自独立，`resizePadding`
是四边同值的简写。**为什么是四边各一份而不是一个数**：顶部需要 8px（那是最
想抓的一条），左右下仍由系统在非客户区提供、不需要这么宽。一个数表达不了。

**单边声明要按窗口的角补成斜向。** 视图只知道「我这条边归缩放」，不知道自己
在窗口的哪个角落；于是标题栏写 `resize="top"` 之后左上角也回答 `top`，斜着
拖没法缩——而那是熟练用户第一件会做的事。所以窗口层按**客户区**的四个角把
单边升级成双边（`promoteCorner`）。用客户区的角而不是视图的角：一块在窗口
中间、声明 `resize="left"` 的竖条不该因为靠近自己那个角就变斜向。

角上那一段用 4px（AiUI 的 `borderResizeWidth`），上边用 8px
（`topResizeWidth`）——同一个 8 会让角上出现一块贴着屏幕边缘的巨大三角。

**按钮的上沿也在缩放带里，这是对的。** 系统标题栏的关闭按钮最上面 8px 也是
`HTTOP`，用户就是那么用的。`kMaximizeButton` 例外：它整块都必须是
`HTMAXBUTTON`（贴靠浮层唯一的前置条件），所以它在第 3 步就返回了，走不到
缩放带。

**`win.hit_test(x, y)` 是「属性真的接管了系统行为」的可验证形式。** 自动化
测试点不动鼠标，但它可以问「这个坐标现在归谁」：`dragable = True` 之后同一
坐标必须从 `"client"` 变成 `"caption"`。`aipy_lib_ui` 的核心用例就是这一条。

**每个控件都是自绘的，一个原生控件都没有。** 全库只调一次
`CreateWindowExW`，建的是那一个顶层窗口（`kWindowClass`）。按钮、输入框、
文本全部走 `drawSelf(Canvas&)`，所以 `on_paint` 能改任何控件的外观——一旦
某个控件是系统原生控件（`BUTTON` / `EDIT`），它就会带上系统配色、系统字体、
系统的 DPI 缩放行为，那一个控件就足以让「统一外观」不成立。

这条由 `aipy_layers` 静态守着（`check_ui_is_self_drawn`）：`ui` 源码里出现
`L"EDIT"` 之类的系统控件窗口类就报错并说明原因。为什么不跑起来看有几个
原生控件：那要看窗口树，而原生控件的外观在不同 Windows 版本上不同，测试里
没法定量；静态判据在这里恰好更准。

### 图标：三种来源，一个属性

```python
btn.icon = ui.icon("close")      # 系统图标字体里的码位
btn.icon = ui.icon("logo.png")   # 位图（WIC 解码）
btn.icon = ui.icon("logo.svg")   # 矢量（SVG 路径子集）
win.icon = ui.icon("logo.svg")   # 任务栏图标，同一套类型
```

**一个 `Icon` 类型装三种来源**（`kGlyph` / `kBitmap` / `kVector`），因为对
使用者来说它们没有区别：都是「一个可以画进矩形的东西」。分成三个类型会
逼脚本记住「这个属性接受哪种」——而 `icon="close"` 与 `icon="logo.svg"`
在同一次赋值里应该长得一样。

分流规则只有一条：**先按原名查，再按去后缀的名字查**。`logo.png` →
资源 `logo`；无后缀时看内容首字节 `<` 判 SVG，否则走位图解码。

**系统字形优先、内置矢量兜底**：`Canvas::drawGlyph` 返回 `bool`，用
Segoe MDL2 Assets（Win10 起改叫 Fluent Icons）渲染码位；字体缺失或字形
不存在时退回手搓几何（`Symbol::fallback`）。为什么不像常见做法那样只用手
搓：系统字体是矢量的、随 DPI 自动缩放、与系统其他应用的按钮视觉一致；但
它**不能是唯一路径**——Windows Server Core 与精简镜像里没有那个字体，
那时候图标会全变成空白方块。

`ui.icons()` 列的是全部内置名（`minimize` / `maximize` / `restore` /
`close` / `search` / `settings` …），`ui.icon(name).source` 返回
`"glyph"` / `"bitmap"` / `"vector"`——那是「分流真的发生了」的可验证形式。

**系统按钮不必自己画。** `role="minimize" / "maximize" / "close"` 除了声明
点击行为，还补齐外观：图标取自系统图标字体、只画图标、透明底、无内边距、
不占最小宽度。所以一个像原生的最小化按钮就是一行：

```xml
<Button role="minimize" width="46"/>
```

早先示例里写的是 `text="—"` / `text="□"` / `text="×"`——那等于让每个写
标题栏的人重画一遍系统图标，而 `role` 就只剩一半作用（声明了行为，却把
外观留给每个人自己拼）。

补的只是**用户没设过的**：`<Button role="close" icon="my.svg"/>` 画自己的
图，`<Button role="close" background="#E81123"/>` 保留自己的红底——两种
赋值顺序都成立。`Button` 用 `iconSet_` / `backgroundSet_` / `placementSet_`
记住「这项用户设过」，`applyRoleDefaults()` 据此决定补哪几项。

**`icon_size` 是图标墨迹的边长，不是「字号格」的边长。** 后端量出这个字形
的墨迹在字号里占多大比例，再把字号放大到「墨迹刚好填满 `icon_size`」。

早先是反过来的：固定 `字号 = 框 × 0.72`，再让 `DrawString` 按 `StringFormat`
居中进框。两处留白各算一次，于是**同一个 `icon_size` 下每个字形的视觉大小都
不一样**——齿轮的墨迹约 0.86 格、减号只有 0.10 格高。设 18 时减号缩成一条
几乎看不见的短线，而齿轮顶满框。「图标大小不一致」就是这条。

AiUI 的做法是 `icon_windows.cpp` 里的 `measureInk` + `drawIconGlyph`：用
`GraphicsPath::AddString` 取精确墨迹包围盒，按「墨迹最长边 = 框边长」反算
字号，再按包围盒把绘制原点挪到框中心。这里照做（`measureInk` / `drawGlyph`）。

**由此 `icon_size` 与 AiUI 的 `ButtonSpec::iconSize` 同义**，默认值也对齐：
普通按钮 18，标题栏系统按钮 11（`title_bar_windows.cpp` 的
`d.iconSize = 11`）。

这里还踩过一个两层错叠：`role` 给 `iconSize = 10`（以为那是墨迹），而
`placeIcon` 在 `iconPlacement == 0` 时又整个忽略它（拿控件高度当图标高度），
于是墨迹有 23px——三个按钮像三个大字，而「设了 iconSize 没生效」没人能看
出来。现在只有一个地方决定大小：`placeIconText` 拿到的 `icon_size` 就是画
出来那块墨迹的边长。

**图标与文字必须当成一个整体排，否则 `iconGap` 形同虚设。** 用户报的是
「带图标的按钮，图标跟文字间距太大了」，而 `icon_gap` 读回来一直是 6——因为
那段空白不是 gap，是居中留下的余量。

早先的做法是「图标钉在内容区左边，把剩下的整块交回去」，调用方再让文字在
那块里居中。控件恰好等于内容宽度时看不出问题，而按钮一旦更宽
（`width="match"`、或显式给了大宽度），居中余量就全落进了图标与文字之间：
图标贴左、文字居中，中间凭空多出一大段。

现在两者拼成一段 `icon + gap + text`，整段按 `text_align` 落位，间距因此恒
等于 `icon_gap`，与控件宽度无关。这也正是 AiUI 的结构
（`contentWidth = icon + gap + text`，然后整块居中）。

**判据只能是「这一帧真的落在哪」。** `icon_gap` 在两种实现里读回来都一样，
所以断言对着 `icon_box` / `text_box`——那是 `drawSelf` 在**这一帧**填的只读
矩形，`text_box[0] - icon_box[2]` 就是肉眼看到的那段缝。`check_ui.py` 用窄
（刚好容下）与宽（`width="match"`）两个按钮同时验，要求两者都是 6 且相等
——只验窄的那个，「贴左 + 居中」的写法也能通过。

**`icon_placement = "none"` 时文字整个不画，量宽也必须一致。** 早先是
`placeIcon` 返回空矩形、调用方再 `if (iconPlacement == 0) return;`，两处各
保证一半。现在 `placeIconText` 一处决定（`textW = placement == 0 ? 0 : ...`），
`measureSelf` 也跟着把宽度定成图标框本身——否则量出 100、画出来 14，父容器
里那块空白没有任何东西占着。

**透明底的按钮也有悬停反馈。** 早先 `drawSelf` 里是
`if (background != kNoColor)` 包住整段悬停逻辑，于是「透明底」等于「没有
任何反馈」：标题栏上那三个按钮鼠标划过去毫无变化。现在分两种透明：

| 情况 | 悬停时 |
|---|---|
| `role` 补出来的透明 | 按 role 选色：`close` 红 `#C42B1C` + 白图标，其余灰 `#E5E5E5` |
| 用户显式 `background = "transparent"` | 什么都不画（脚本说了算） |

**这个颜色不能「按明暗算」。** 中间试过统一叠一层半透明黑，结果是「关闭
按钮悬停变灰」——与系统里任何一个窗口都不一样，而它是用户第一眼就会看的
那个按钮。Windows 自己的规矩是两个颜色：品牌红与中性灰。所以
`applyRoleDefaults` 里补出透明底时设一个 `systemHover_` 标志，
`drawSelf` 见到它就直接按 role 取色。

**红色只在该出现的时候出现。** 不悬停时底色仍是 `kNoColor`（整块透明），
所以「鼠标不进去不会变红」是构造上成立的，不是靠一个额外条件。

**底色换了，前景也得跟着换。** 红底上必须有白叉：`foreground` 默认
`#202020`，压在 `#C42B1C` 上对比度只有 2.4:1，几乎看不见。这一条同样不能
「按底色算」——从红底反推「配白字」需要一组视觉规则，那不该藏在绘制代码
里。所以它是一个普通属性：

```xml
<Button role="close"/>                             <!-- role 补白叉 -->
<Button role="close" hoverForeground="#000000"/>   <!-- 用户说了算 -->
```

`role="close"` 补出红底时顺带补 `hoverForeground = #FFFFFF`；min/max 不补，
因为它们悬停是浅灰底，深色图标本来就够。用户显式设过的不会被盖回去
（`hoverForegroundSet_`）。

**`ink` 是只读属性，专门为了可断言。** 它是「这一帧真正会画出来的颜色」，
由 `effectiveForeground()` 算、`drawSelf` 直接采用（不是另算一遍）。为什么
需要它：悬停变色这件事脚本层验不了像素（没有截图能力），能断言的只有状态
位与算出来的颜色。`check_ui.py` 因此能钉住四条——close 悬停变白、移开恢复
深色、max 不变白（只验中间一条的话，一个「永远白」的实现也能通过）。

**最大化按钮的图标要跟着窗口状态变。** 点了最大化之后那个方框要变成
「叠层方框」（restore），否则图标与窗口真实状态矛盾。做法不是「点击时切
一次」——双击标题栏、拖到屏幕顶端、`Win+↑` 每一条都能改这个状态。所以
`View::syncWindowState()` 在**每次绘制前**跑一次，`Button` 覆写它：问
`window()->isMaximized()`（Windows 上是 `IsZoomed`，不是库里记的布尔），
变了才换 `icon`。两个图标各预造一份存着，换的时候只是换指针。

**非客户区的移动也要送到视图树。** 最大化按钮返回 `HTMAXBUTTON`（为了
系统的贴靠浮层），而 `WM_NCHITTEST` 一旦给出非客户区命中码，Windows 之后
发的是 `WM_NCMOUSEMOVE` 而不是 `WM_MOUSEMOVE`——那条消息不处理，悬停态
就永远不亮。`native_win32.cpp` 里因此同时处理 `WM_NCMOUSEMOVE` 与
`WM_NCMOUSELEAVE`，自己把屏幕坐标换成客户区坐标。

**`TrackMouseEvent` 要用 `TME_NONCLIENT`。** 这里踩过一次：那条消息里
照抄了客户区那段 `TrackMouseEvent({TME_LEAVE})`，而 `TME_LEAVE` 监听的是
「离开**客户区**」。最大化按钮在命中测试里是 `HTMAXBUTTON`（非客户区），
所以挂上它的下一条消息就是 `WM_MOUSELEAVE`——刚设上的 hover 立刻被清掉。
症状是「最小化与关闭按钮悬停正常，只有最大化按钮不变色」，因为前两个在
客户区里、走的是另一条消息。修法是加 `TME_NONCLIENT`，两个标志一起用。

`hovered` / `pressed` / `focused` 是**只读**属性（setter 为 `nullptr`）。
暴露它们的唯一理由是可断言：脚本层点不动真实鼠标（也没有截图能力），
`win.mouse_move(x, y)` 之后「这个控件算不算悬停」是唯一能验的东西。

**跨客户区 / 非客户区时，离开消息不能无条件清 hover。** 从最小化/关闭
（客户区）划到最大化（`HTMAXBUTTON`，非客户区）会补 `WM_MOUSELEAVE`，
反过来会补 `WM_NCMOUSELEAVE`；如果此时指针仍在窗口上，直接 `mouseLeave()`
会把刚设上的 hover 抹掉，症状是「按钮 A 直接划到按钮 B，B 不变色，要再
动一下鼠标才亮」。现在两条离开消息先用 `WindowFromPoint` 确认指针是否仍在
本窗口，在就按当前坐标重发 `mouseMove`，不在才清空。

透明标题栏上的系统按钮若觉得默认浅灰悬停底发白，可以给按钮指定
`hover_background`：它压过主题 / role 的悬停底色，支持 `#AARRGGBB` 半透明
色以便按窗体着色合成。用半透明中性灰（如 `#B3A6A6A6`，约 70% 灰）比固定
浅灰或纯黑叠层更稳：白底与黑底下都会呈现可见的灰色悬停块，又不会在深色
背景上发白或显得过黑。按下时自动再深一档；显式写 `transparent` 表示连
悬停底色也不铺。

### 标题栏：用户在 XML 里拼，库里没有这个控件

```xml
<LinearLayout id="bar" dragable="true" orientation="horizontal"
              width="match" height="32" paddingLeft="12" background="#FFFFFF">
  <TextView id="title" text="我的应用" width="match" bold="true"/>
  <Button id="min"   role="minimize" width="46" height="match"/>
  <Button id="max"   role="maximize" width="46" height="match"/>
  <Button id="close" role="close"    width="46" height="match"/>
</LinearLayout>
```

**没有 `TitleBar` 控件，也没有 `ui.title_bar()`。** 标题栏是「一个
`dragable` 的容器 + 几个带 `role` 的按钮」，如此而已——想改配色、换顺序、
把标题换成搜索框，全都只是改 XML。

这条和 AiUI 的分界线就在这里：AiUI 里「能拖窗口」是
`View::setDragWindow`、「最大化按钮」是标题栏类内部硬编码的三个按钮之一，
所以想要一个长得不一样的标题栏就得写一个新的 C++ 类。这里四个属性
（`dragable` / `role` / `resize` / 普通布局）就覆盖了全部行为。

**`width="match"` 要自己写。** 不写时容器按内容撑开，右边留一大片空、
三个按钮也不在右上角——症状是「这个窗口看着不像 Windows」，而没人会想到
是宽度没写。库不替用户设这个默认值，因为一个「横排容器」不该预设自己
要铺满。

早先这里有过一个 `TitleBar` 类 + `ui.title_bar()`（把高度、按钮宽、图标
尺寸填好）。删掉它的理由：**它让「现成」与「自己拼」变成两条路**，而后者
才是这个库存在的意义；同时它让 `View::setProperty` 变成 `virtual`、在
XML 里加了 `<TitleBar>` 标签、在属性表里加了七个只有它认的键——为一个
便捷构造函数付了四条穿透整层的代价。现在 `role` 补外观（见上一节），
那八行样板本身也不再需要背下来了。

### GDI+ 只启动、不关闭

`GdiplusStartup` 每进程一次；**不调 `GdiplusShutdown`**。

一开始用 `std::atexit` 收尾，结果产物退出时 `0xC0000005`：`atexit` 的处理
函数与静态析构按反序跑，GDI+ 收尾先跑，随后脚本持有的 `Icon`（内含
`Gdiplus::Bitmap`）析构进一个已经关掉的 GDI+。也不能挂在「最后一个窗口销毁
时」——窗口关掉之后脚本还要打印、写文件，那时任何一次文本度量都会崩。

GDI+ 的全局状态只有几十 KB，进程退出由系统回收。少一个收尾函数，换掉一整类
只在退出时出现的崩溃。

同一处还踩了一个：**WIC 是 COM 组件**，没有 `CoInitializeEx` 时
`CoCreateInstance` 返回 `CO_E_NOTINITIALIZED`，症状是「PNG 图标一造就崩，
没有任何错误消息」（异常在脚本层之外）。所以 `ensureRuntime` 里连 COM 一起
初始化，用 `RPC_E_CHANGED_MODE` 容忍脚本已经在 STA 里。

### XML 布局：构建期编译成二进制，运行期没有 XML

```python
root = ui.load("dashboard")   # assets/dashboard.xml 在打包时被编译进 exe
win.set_content(root)
```

**「解析发生在哪一侧」是这一节的全部内容。** AiUI / PyUI 在构建期把 XML 编成
C++（`layoutgen` / `layoutc` 生成 `new LinearLayout(...)` 再注册工厂），换来零
解析开销。AiPy 不能走那条路：铁律九明确打包不许调 `cl.exe`，用户机器上只有
`link.exe`。

但「不能生成 C++」不等于「运行期必须解析文本」。中间的第三条路是**构建期编成
二进制**：`pcc --exe` 遇到 `assets/*.xml` 就调用布局编译器（`tools/layoutc`，
与 `pcc` 静态链同一份代码）把它编成结构化的字节再嵌进资源区。运行期只做
「读一条记录、建一个控件、把属性设上去」，库里没有：

* XML 解析器
* 标签别名表（`TextView` → `label`）
* 属性别名表（`textSize` → `font_size`）
* 「这个字符串像不像数字」的猜测
* 「哪些属性名是布尔」的硬编码清单

那些全是编译期的决定。留在运行期的那一份必然与编译器那份漂移，而漂移的症状
是「同一份 XML 在两种打包方式下表现不同」。

**格式由类型标记承载，不是靠猜。** `View::setProperty` 的契约是「数值就是
数值」，而 XML 里一切都是字符串。早先运行期用 `looksNumeric()` 猜、用一张
硬编码的布尔属性名清单把 `"false"` 翻成 False（否则非空字符串在 `toBool()`
里是 True）。那张清单必然会漏——漏一个的症状是「`visible="false"` 的控件仍然
显示」。现在每条属性在产物里带一个 `u8` 类型标记（字符串 / 整数 / 浮点 /
布尔 / 列表 / 尺寸），运行期只是按标记读一个值。

**`width` / `height` 是「数字或关键字」的独立类型（`kSize`）。** 它们既能是
`"120"`（脚本写 `view.width + 1`，必须是数字），也能是 `"match"` / `"wrap"`
（必须保持字符串）。定成字符串的症状是 `width + 1` 得到 0——因为字符串没法
参与加法；定成整数则让 `"match"` 无处安放。

**`layoutc.exe` 单独发一份。** 它不在打包链路上（`pcc` 内置同一份代码），
存在的理由是让「XML 只存在于构建期」有可验证的形式：只想改一份布局时不必
打整个包，出错时能单独看到 `assets/dashboard.xml:12: 元素 <FrameLayout>
没有闭合`，产物还能用 `--dump` 摊开对照。

**运行期读到未编译的布局直接报错，不回退。** 没有「认不出来就当 XML 再试
一次」这条路：它会逼运行期永久保留整个 XML 解析器，而两条路径并存时「哪条
在生效」取决于资源内容——那是最难查的一类差异（同一个包在旧版本看着对、
新版本错了）。所以旧包会得到一句明确的「不是编译后的布局，请重新打包」。

**资源跟着脚本走，位置就是身份。** `pcc --exe app.py` 会去 `app.py` 旁边的
`assets/` 递归收集，资源名 = 相对路径去掉扩展名（`assets/pages/home.xml` →
`pages/home`）。所以没有 `--resource` 选项：多一个就等于允许「脚本在这、
资源在那」，而那种分裂只会多一份要维护的清单。

**格式：资源区插在字节码前面**（`[launcher][资源区][资源头 12B][字节码][尾部 16B]`）。
尾部那 16 字节是「字节码在哪」的唯一答案，`--unbundle` 与 Python 侧 oracle
都按它定位——资源只能插在它前面，那条索引才一个字节都不用改。这条踩过：
一开始写在字节码后面，尾部长度算出的起点就指向资源中间，`loadAttached` 读到
垃圾并静默退化，症状是双击后弹「读不到自己的映像文件」。

**XML 只描述结构与外观，回调留在脚本里。** XML 里塞不进函数，硬加一套
「事件名 → 函数名」的映射等于发明一个只有半截能力的语言。所以模式是
`find(id)` 找回控件再赋值。标签按 Android 写法（`LinearLayout` /
`TextView`），属性 camelCase（`textSize`），都只是**别名**——真名仍是本库的
`group` / `font_size`，别名只在编译器那一层收敛，产物里存的已经是真名。

**不做容错解析。** 未知标签、未知属性、类型不对、少一个闭合标签都在**打包**
时失败，并给 `资源名:行号`。这恰恰是 XML 相对脚本建树的唯一真实收益：错在
哪个标签上一眼看见，而且是在交付之前。静默跳过未知属性的话，`backgroud` 拼错
的症状是「少一块底色」，而那时人会去查绘制代码。

判据由 `aipy_lib_ui` 两头守着：静态错误必须让 `pcc` 打包失败并点出那个名字；
产物里那段资源的头 8 字节必须是 `AIPYLAY1` 而不是 `<`（后者才证明「运行期
没有 XML」）。

### 示例要展示全部控件，不只是能跑

`examples/ui/assets/dashboard.xml` 里 **每个控件类各出现一次**，按用途分进四个
`TabView` 页签（输入 / 展示 / 容器 / 绘制）。`dashboard.py` **逐页选中**再逐个
读出实际尺寸，打印 `drawn: 32/32`，那条计数是 `aipy_lib_ui` 的期望值之一。

这条是被用户报上来的：「dashboard 没看到其他控件的演示展现」。当时那份示例
只有容器 / 文本 / 输入框 / 按钮四样，剩下十六样控件在库里存在、在测试里能
构造，但**没有任何一处能看见它们**——于是「这个控件长什么样」只能去翻 C++。

判据是「宽高都为正」，不是「节点存在于 XML 里」：控件进了 XML 却没被排出来
（尺寸 0×0）在画面上同样是「看不见」。而那正是下面那个布局缺陷的症状。

**分页签之后判据绕了一圈：没选中的页被排成空矩形**（见「可滚动控件统一继承
`ScrollView`」一节），所以脚本必须先 `pages.selected = index` 再读尺寸——那段
循环本身也是「切页真的会重排」的验收，一举两得。

**计数写死是有意的。** 加一个控件就该同时改示例与这个数；否则「示例完整」这条
会在没人注意时退化回「能跑就行」。

**「容器」那一页放两份 `ScrollView`，是这条规则唯一的例外。** 那一页要证明的
是「两个方向各自独立」：纵向那份只在纵向溢出、横向那份只在横向溢出。只放一份
时，一个把两个方向算反的实现也能通过——而两种方向本来就是两个独立的开关
（`scrollable` 与 `scrollable_x`）。所以判据是两行而不是一行：

```
scroll_y:True|True|False      # 纵向溢出、横向不、指针没进来不画条
scroll_x:True|True|False
y_axis:40|0                   # 纵向那份的 scroll 生效，scroll_x 仍是 0
x_axis:60|0                   # 横向那份反过来
```

`y_axis` / `x_axis` 这两条必须在**两份容器上各取一半**。只在一份上验时，
「设了 `scroll_x = 30` 却没动」看不出是 bug 还是预期——纵向那份本来就没有横向
可滚空间，夹回 0 是正确行为。

原来这一页是三栏列表（`ListView` / `TreeView` / `ScrollView`）。改成容器页的
理由：列表/Tree 的演示已经在 `examples/ui/recyclerview/` 那三份示例里各有
一份专门讲透（含模型、适配器、回收），dashboard 再放一遍只是重复；而「两个
方向都能自由滚的容器」在别处没有任何一处能看见。

### 可滚动控件统一继承 `ScrollView`，滚动条是浮层

`ScrollView` 是本库所有「内容可能比视口大」的控件的基类，通用可滚动容器就是
它自己（XML 里写 `<ScrollView>`）。滚动位置、滚轮、滚动条绘制与拖动、延时隐
藏全在基类；子类只回答三件事：

```cpp
int contentHeight() const;   // 主轴长度：纵向是行数 × 行高、横向是项数 × 项宽
int contentWidth()  const;   // 最长一行的右边缘（横向列表是同一个主轴长度）
void onScrollChanged();      // 自己画内容的子类覆写成只 invalidate()
```

判据是「只要能在里面滚，行为就必须一模一样」：早先 `ListView` 自己存了一个
`scroll_`、自己画了一条 4px 的细条，于是列表的条比树的条细一档、鼠标移上去
也不会变粗。两个控件两套滚动实现，只要改一处就会漂一处。

### `RecyclerView` 是独立一层：回收与轴向无关

**回收池不属于 `ListView`，也不属于某个轴向。** 早先池子长在列表里，于是
「横向列表」只能靠 `ScrollView` 拼一个横排容器——内容一多就得整排都建出来，
回收那套完全用不上。池子上移到 `RecyclerView` 之后，横向与纵向是同一份代码：

```
ScrollView           滚动、滚动条、滚轮
  └ RecyclerView     回收池 + 适配器 + 轴向几何
      ├ ListView     默认项视图 = 一个 Label（「只需文字」的形态）
      ├ GridView     一排装 `columns` 项（唯一差别）
      └ TreeView     缩进 + 折叠箭头，行数由可见行决定
```

轴向只影响三处几何，其余代码对轴向无感：

```cpp
int  mainViewport() const;   // 视口在主轴上有多长（纵向高、横向宽）
int  itemPitch()    const;   // 项在主轴上占多少（rowHeight + rowGap）
int  crossExtent()  const;   // 项在交叉轴上占多少（纵向视口宽、横向视口高）
```

外加两个坐标换算（`mainCoordOf` / `crossCoordOf`）与一个偏移访问器
（`mainOffset()`）。**所有几何都必须走 `mainOffset()`**，不要直接读
`scrollOffset()`：横向列表里前者是 `scrollX_`，读后者会让项按纵向偏移摆，
而 `scroll_x` 读回来明明在变——症状是「横着拖不动，数字却在动」。

同一个属性名在两轴上指同一件事，所以没有第二套名字：`row_height` 在横向是
**项宽**、`rowGap` 是项间距、`scroll` 是**主轴**偏移（横向列表写
`scroll = 240` 就是横滚 240，不必换成 `scroll_x`）。

**`orientation` 必须写进基类那一份。** `View` 已经有这个成员，`RecyclerView`
不能另立一个同名的：脚本赋值会落在子类那个上，而 `View::getProperty` 读的是
基类那个——症状是「设了横向，读回来还是纵向，但画面确实是横向的」。`setProperty`
截住赋值时一定要自己把成员写回去。这条由 `check_ui.py` 的
`h_orientation` / `h_vertical_off` 两条守着：只验前者的实现能通过，而一个
「读回横向、布局照旧纵向」的实现会在第二条上露馅。

**横向的判据不能只看 `scrollable_x`。** 还要看纵向**没有**溢出
（`h_vertical_off:False|True`）：项在横向上会铺满交叉轴，纵向本来就没东西可滚；
一个把主轴算反的实现会让两边同时为真。

### 网格：列表的一个几何参数，不是第二个控件

`GridView` 的全部内容是覆写 `columns()` 与默认项视图（一个居中的 Label）。
池子、轴向、选中、滚动、适配器、滚动条全在 `RecyclerView` 那一层——加网格
**没有**新增一份回收逻辑。

几何上只有一句话：**主轴按「排」划分，交叉轴按「格」划分**。

```cpp
int columns() const;                            // 列表恒 1，网格覆写成 columnCount
int cellExtent() const;                         // crossExtent / columns
int rowsCount() const;                          // ceil(count / columns)
int itemMainPos(int i) const { return (i / columns()) * itemPitch(); }
```

`columns() == 1` 时这些式子与加网格之前**逐字节相同**，所以列表的行为没有
任何变化。判据由 `recyclerview/grid_view.py` 的三条守着：同排两项纵坐标相同、
换排两项横坐标相同、1 列的网格里第 1 项换排。**不要写死像素**——那会在换 DPI
或改行高时变成假绿。

两个容易漏掉的推导：

* **内容长度按排数算，不是按项数**（`rowsCount() * itemPitch()`）。按项数算
  的症状是「滚到底还有一大片空白」——滚动范围比内容长出一截。
* **`ensureSelectedVisible` 必须用 `itemMainPos`**，不能写 `selected * pitch`：
  同一排的项共用一个主轴起点，乘下标会把第 2 项算到第 2 排去，症状是「选中
  第 2 项却滚到第 2 排」。

`columns` 不走「按宽度自动算」：自动列数要先知道「一项多宽」，而本库里项宽由
列表给（`row_height`）——自动算会把两个本该独立的属性绑在一起，改行高就换列数。

**交叉轴尺寸由列表定死，模板必须按格子设计。** `buildRow` 里纵向网格写的是
`width = cellExtent()`，横向写 `height = cellExtent()`——那是「一格多宽」的
唯一答案。模板（`ui.load("cell")`）若按更大的容器设计（比如给横向列表用的
200px 卡片），塞进 6 列的格子就会被裁掉一截，而 `count` / `live_rows` /
`rows` 全部正确。判据只能是**子控件的矩形落在项框内**（`grid_view.py` 的
`*_fits`），以及**格子宽 = 视口宽 / columns**（`*_cell_w`，守着「三列叠在
一起」那种也「在框内」的假通过）。

主轴长度（`row_height`）不能让模板撑开：列表要拿它算滚多远、滑块多长，
逐项可变会让「第 n 项在哪」从闭式解变成前缀和。所以「格子装不下」不是库该
自适应的事，而是模板与 `row_height` 要配对——这条分工与普通列表完全一致。

### 两套下标：`binderIndex` 是唯一答案

列表的行号与数据下标是同一个数，树不是：`selected` / `items` / `text` 用
**items 下标**，`row_view` / `row_bound` 用**可见行号**，折叠一次两者就分叉。

所以「这一行代表哪一条数据」只有一个答案：`binderIndex(row)`。三处必须一致地
用它，否则症状各不相同但根因相同：

| 用错的地方 | 症状 |
|---|---|
| 绑定 / 回收回调 | 折叠后脚本查到别人的数据（「文件名对了、图标却是另一个目录的」） |
| **选中底色比较** | `selected` 读回来一直正确，**高亮却落在别的行** |
| `on_bind` 传可见行号 | 脚本按它查数据表时整行错位 |

最后一条是最难发现的一类：状态全对，只有画出来的那一笔错。所以
`RecyclerView::drawSelf` 里那个比较写成 `binderIndex(row) == selected`，而
`check_ui.py` 用 `selected_row_painted`（这一帧真的铺了选中色的**可见行号**）
钉住它——`selected` 里看不出这种缺陷，只有「这一帧落在哪一行」能断言。

注意 `hoverRow_` 反过来是**可见行号**（`rowAt` 的结果），它直接比，不要再走
`binderIndex`。

**`notifyDataSetChanged` 的越界检查也要让子类回答。** 基类写的是
`selected < rowCountImpl()`——在列表里对，在树里错：`rowCountImpl()` 是
**可见行数**，而树的 `selected` 是 **items 下标**。折起一支子树，可见行数
掉到下标之下，选中当场被判成越界、清成 -1。症状是「展开/收起目录要再点
一次」——第一次点击确实改了树，但它同时报告了「没选中」，脚本的回调于是
不动。所以那条判据抽成 `selectionStillValid()`，树覆写成「在 `items` 范围
内就算数，不必可见」。

这条与上面那三条是同一条规则的第四次应用：**凡是拿 `selected` 与行号比
的地方，都要先问「这两边是同一套下标吗」**。

### 树的「点两次」有四个独立成因，别只修一个

用户报的同一句症状（「展开/收拢偶尔要点两次」）实测下来是四条互不相关的
缺陷叠在一起。每修好一条之后症状都还在，因为下一条会顶上：

| 成因 | 症状的形状 |
|---|---|
| `notifyDataSetChanged` 拿可见行数夹 items 下标 | 折叠时选中被清成 -1 |
| `CS_DBLCLKS` 把第二次点击改写成 DBLCLK、吞掉 DOWN | **点得快**才失效 |
| 「已选中」被当成切换的前提 | 只在**这一行没有选中**时失效 |
| `items` 重赋时把 `expandDefault_` 填进每一行 | 只在**懒加载新插入的行**上 |

第二条：窗口类注册了 `CS_DBLCLKS`（双击标题栏最大化要用），系统于是把
第二次点击改写成 `WM_LBUTTONDBLCLK`，**不再发 `WM_LBUTTONDOWN`**。
`View::dispatchDoubleClick` 默认只往子视图转发，`RecyclerView` 没覆写，那
一次点击就整个消失。修法是覆写成一次完整点击（按下 + 松开），语义即「再点
一次同一项」。判据只能用真实消息：脚本的 `win.mouse_down/mouse_up` 直接调
`Window::mouseDown`，永远不产生 DBLCLK——所以「脚本全绿」证明不了这条路。

第三条：早先的判据是「已选中 **且** 已展开」才切换，其余情况只「选中并展
开」。于是「已展开但没选中」的目录第一次点击只选中它，可见行数一行不变。
而这个状态恰恰是最常见的一屏——`tree.expanded = True`（示例里的「全部展
开」）之后每一行都是。现在只要有孩子就切换，与选中无关：收拢一个尚未选中
的目录同时也是「我要这一项」，两个意图合并进同一次按下。

第四条：「整棵树要不要展开」是一个**意愿**（`expandDefault_`），不是每一行
的初始值。早先 `items` 重赋写的是 `expanded_.assign(size, expandDefault_)`，
于是只要调用过 `tree.expanded = True`，此后**每次懒加载插入的行都一出生就
带「已展开」标记**——箭头朝下，而它的子项还没读，画面上是「三级目录默认
打开、里面什么都没有」。第一次点它还变成「收拢一个本来就没内容的行」，行数
不变，于是症状与第三条一模一样。

判据是两条一起：`expanded_` 的初值只能来自 `hasLoadedChildren`（与
`expandAll` 同一条判据），并且**新行第一次点击要改变行数、改变后子项真的
出现**。后者不能省——只看行数时，一个「把父目录折起来」的实现也能通过。

判据因此也不能从「先点中它」起步（那时 `isSelected` 已为真，验不到第三条），
必须从**空选中 + 全部展开**起步，要求第一次点击就改变行数。`check_ui.py` 的
`all_open_sel:-1` / `lazy_fold_1:True` 守着第三条，`tree_click_select:0|1`
守着「点一下既选中、也收拢」，`deepa_changed`/`deepa_child` 守着第四条。

### `ui.adapter()`：C++ 定义的适配器基类，脚本 import 后继承

```python
class Rows(ui.adapter()):
    def get_count(self): return len(self.titles)
    def get_item(self, index): return self.titles[index]

lst.adapter = Rows()          # 一行接线
```

**为什么基类由 C++ 定义，而不是脚本里定义一个**：脚本定义的类只存在于写了它
的那份脚本里，别的脚本 import 不到。`ui.adapter()` 返回的是一个真实的类值
（`makeClass` + 五个 `makeNativeFunction`），任何脚本都能继承。

**为什么需要原生函数值**：类成员表只装函数值，而脚本函数值必须先有字节码。
`makeNativeFunction` 让 C++ 函数也能当类成员——继承、绑定、调用全部复用脚本
方法那条现成路径，VM 不需要认识「适配器」这个概念。

五个方法名用蛇形（与库其余属性一致，不照抄 Android 的驼峰）：

| 本库 | Android |
|---|---|
| `get_count` | `getItemCount()` |
| `get_item` | `getItem(position)` |
| `create_view` | `onCreateViewHolder(...)` |
| `bind_view` | `onBindViewHolder(holder, position)` |
| `recycle_view` | `onViewRecycled(holder)` |

**默认实现是兜底，不是占位。** 基类给「零条 / 一个 Label / 写文本 / 什么也
不做」，所以只覆写前两个也能跑。但「什么也不做」是刻意留空的：基类里假装清
一下状态，只会掩盖「子类没覆写 `recycle_view`」。

判据是**继承真的生效**：`check_ui.py` 的 `adapterbase` 用例只覆写两个方法，
要求其余三个走默认实现、列表仍按它显示。只验第一条的话，一个「五个都必须
覆写」的实现也能通过。

`adapter` 属性**只写不读**：读完回「当前挂的是哪个对象」没有用处，而保存一份
`Value` 会让列表替脚本持有那个对象（引用计数不归零，适配器永远不会被回收）。**滚动条是浮层，不占布局。** 它横向压在最右边那 10px 上（`ScrollBarStyle`
的 `width`），鼠标不在控件里时不画。为什么不做成占位的（像 Win32 的
`WS_VSCROLL`）：占位会让行宽在「内容刚好溢出」与「不溢出」之间跳 10px，而那
一跳发生在**鼠标划过控件的那一刻**——用户看到的是「条子浮出来，文字跟着缩了
一下」。所以：

| | 行为 |
|---|---|
| 平时 | 不画，不占位 |
| 鼠标进入控件 | 浮出来（`barShown_`） |
| 鼠标离开 | 立刻收起（`hideDelayMs` 默认 0） |
| 悬停滑块 | 滑块从 6px 加粗到 9px（轨道不变粗） |
| 点轨道空白 | 向点击方向翻一页 |

**`scrollBarReserve()` 恒返回 0**：滚动条纯浮层。早先它按「内容是否溢出」让出
`margin + width`，后果是屏幕右边缘留一条永远空着的缝，而且内容「刚好溢出」时
让位量一变、末字当场左跳一格。保留这个函数是给子类留一个覆写点（比如带固定
表头的表格），而不是让它现在有值。

**`hideDelayMs` 的定时器不能取消**（`Window::after` 没有返回 id），所以延时
回调带一个单调递增的 `hideGeneration_` 序号：醒来时序号已经过了就什么都不做。
这是「过期回调」最小的正确写法，比让 `Window` 长出定时器句柄便宜。

**滚轮的两半必须分开验。** `win.wheel(x, y, delta)` 走的是「命中链 →
`dispatchWheel`」，而真实滚轮还多两环：平台消息与坐标换算。早先只测了前者、
漏了 `WM_MOUSEWHEEL` 分支本身，于是「脚本能滚、鼠标滚不动」。而且第一版那个
分支把坐标从 `wparam` 取（`delta` 才在 `wparam` 高位，坐标在 `lparam`），
读出来的是键状态，换算成一个离谱的点——命中链永远落空，症状与「没接这条消息」
一模一样。两条都要靠真的投递一条消息才验得出来：

```python
user32.PostMessageW(hwnd, 0x020A, ((delta & 0xFFFF) << 16), (y << 16) | x)
```

`lparam` 是**屏幕坐标**，所以消息处理里必须 `ScreenToClient`；不转换时指针在
右下角算出来的点落在原点附近，滚的永远是最上面那个控件。

### `TabView`：页签文字取子视图的 `text`

不另设 `tabs` 列表。那会把「第几个文字配第几个子视图」变成一份要维护的对应
关系，而两份信息一旦错位，症状是「点了第二个页签显示第一个页的内容」。

页（子视图）**总是铺满**标签条以下的整块，不理会它自己的 `width` / `height`：
一个页的尺寸由容器决定是唯一说得通的语义，否则「切到另一个页尺寸变了」会让
整个窗口跟着跳。

**没选中的页被排成空矩形，而不是 `visible = false`。** 空矩形不画、也不参与
命中；用 `visible` 的话脚本会看到「这个页看不见了」，而那与「它在另一个页签
里」是两件事——按 `visible` 写的脚本会在切页时误判。

切页必须走 `window()->requestLayout()`：`View::requestLayout()` 只
`invalidate()`，页的矩形变了却不重排，症状是「页签换了、内容还是上一页的」。

### 文字输入框失焦要取消选区

焦点走了，那段高亮就没有主人了。留着它更糟：用户会以为「还选着，按 Ctrl+C
能复制到」，而 `copy()` 早就跟着焦点回到空——同一个状态有两个答案。

做法是给 `View::clearFocus()` 加 `virtual`，`Input` 覆写它把
`selectBegin_ = selectEnd_ = caret_`。**光标位置留着**（`caret_` 不动）：用户
点回来时应该还在刚才那一处，不是跳回开头。这同样是系统输入框的行为。


### 容器量出来的尺寸必须被可用空间夹住

`GroupView::measureSelf` 末尾把主轴/交叉轴的结果夹到 `available`：

```cpp
if (available.width > 0) out.width = std::min(out.width, available.width);
if (available.height > 0) out.height = std::min(out.height, available.height);
```

**这是 `dashboard` 里「后面那些控件根本没显示」的直接原因。** 那个窗口是两栏
布局：横排容器里两个竖排栏，栏内的 `ListView` / `ProgressBar` / `ComboBox` 都
写 `width="match"`。`match` 在测量阶段回报的是**父给的整个可用宽度**，于是每栏
都量出 1870，横排一加得到 3770——右栏被整块排到 960 宽的窗口外。

症状与原因隔得很远：画面上是「右栏那些控件没了」，第一反应会去查控件建没建
出来、`find()` 找没找到，而它们全都在，只是坐标在窗口外。所以修在测量这一层
（量出来超过给的空间就是在违反契约），不是改示例的写法把它绕过去。

判据在 `aipy_lib_ui` 的布局用例里：一个 300 宽的横排套两个各含 `match` 子视图
的栏，要求 `cols_width:300`、右栏右边界不越界、两栏各占一半。

### `icon`：根元素上的 `fill="none"` 与「图片控件不画图」

`ImageView::drawSelf` 早先把 `kNoColor` 当 `tint` 传给 `Icon::drawInto`，而后者
第一句是 `if ((tint >> 24) == 0) return;`——于是**图片控件一个像素都不画**，
画面上只剩 `placeholder` 那层底色（示例里是一块白色矩形）。脚本侧完全看不出
问题：`logo.icon` 不是 None、`fit` 也对。

同一处还藏着第二个缺陷：`fill="none"` 只从 `<path>` 上读。而 Feather / Lucide
那一整套现成图标都写成 `<svg ... fill="none">`，把开关放在根元素上——于是这类
图标被判成「填充」，画出来是一个实心黑块。文件本身完全正确。

两条都补了判据：
* `Icon::stroke()` 只读属性 → `stroke_root` / `stroke_path` / `stroke_solid`
  三条一起断言（只看中间那条的话，一个「永远返回描边」的实现也能通过）。
* 图片控件的绘制由宿主侧截图验收（`check_ui.py` 里没有截图能力，脚本层只能
  验状态）。

教训是同一个：**「设了但没画」和「画了但画错」在脚本侧都不可见**。所以外观类
缺陷要么给一个与渲染无关的只读属性（`ink` / `stroke`），要么在宿主侧真的抓一次
像素。

### 示例不自己退出

`examples/ui/` 的两份示例都以 `win.show()` 结尾，**不写 `after()` 自动关窗**。

这条是被用户报上来的：「example 里面的 ui，怎么会自动关闭呀」。原因是那行
`win.after(2000, finish)` —— 为了「自动化测试跑得完」给它加了自退出，代价是
人手工双击时窗口闪一下就消失。那等于为了测试的方便改了产品的行为，方向反了。

正确的判据是**反过来的**：一个窗口程序在用户关掉它之前就该一直开着，所以
「它自己退出了」是 bug。`aipy_lib_ui` 因此用 `stays_open=True`：启动产物、
等两秒、断言它**仍在运行**（然后杀掉）。同名参数在命令行库那边不存在，那里
「没退出」才是死锁的信号——两类程序的期望恰好相反，所以是两个参数。

副作用：证据（`loaded:` / `field:` 这类会被断言的输出）必须打在 `show()`
**之前**。`show()` 阻塞在消息循环，写在它后面的输出只有在用户关窗之后才
出现，而测试要的正是「窗口开着」那一刻的内容。

### 示例 exe 必须依赖 `.pylib` 文件，不是 target 名

`add_custom_command(DEPENDS ...)` 里写 `aipy_pylibs`（一个 custom target）
只建立**顺序**依赖，**不建立文件级依赖**：库代码改了、`system.pylib` 重打
了，示例 exe 仍然不会重新打包。

症状是最难查的那一种：**改了库、构建通过、跑起来还是旧样子**。于是人会去
怀疑绘制代码没生效，而实际上跑的是上一个版本的库。实测踩过——`view.cpp`
21:45 就更新了，`dashboard.exe` 还停在 21:20，我在旧产物上量了三次图标尺寸，
每一次都是错的。

所以 `DEPENDS` 要写 `${AIPY_PYLIB_ARCHIVES} ${AIPY_CORE_ARCHIVE}`（真正的
归档文件）。代价是那组变量必须在示例循环**之前**定义——这也是为什么
`CMakeLists.txt` 里「打包 examples」那一段排在「打包 .pylib」之后。顺序看着
像无关，其实是硬要求。

判据：改一下 `src/libs/ui/src/view.cpp` 的时间戳，构建，然后看示例 exe 的
mtime 有没有跟着变。没变就是依赖写错了。

## 铁律一：不认识界面

`include/aipy/`、`src/` 下任何文件都不许出现 `View`、`Window`、`Painter`、
`Surface`、`HWND`、`HDC`、`Theme`，也不许 include 任何 `pyui/` 的头。

需要持有宿主对象时用 `Host`（`void*`）：原样存、原样带回去，不解释它
指向什么。`Value::asHost()` 是唯一出口，把它转成什么类型是宿主的事。

这条边界由**本项目自己的** `tools/check_no_ui.py` 守着（CTest 里的
`aipy_layers`）。检查留在 AiPy 而不是只交给消费方：AiPy 被整个复制到另一个
仓库时，那份消费方的检查根本不在，而那正是最需要保护的时刻。

违反的症状是「AiPy 单独发布时突然拖进一整套图形代码」——那种退化在编译期
完全看不出来，只有真的去切一次包才会发现。

## 铁律二：`Value` 是 16 字节，不许长大

它被每次表达式求值拷贝。实测代价：96 字节 → 300 万次循环 805 ms；
16 字节 → 1.11 ms。

- 不许加 `std::string` 成员（它一个人 32 字节）
- 不许加 `std::shared_ptr` 成员（它一个人 16 字节）
- 容器与字符串的载荷统一放 `HeapData`，由侵入式引用计数管理

加任何成员之前先跑一次体积检查。

**引用计数用 `std::atomic`，不许改回裸整数。** 这是对象回收机制自身的
正确性，不是「支持多线程的代价」：非原子计数只在「所有持有者恰好同线程」
时正确，而这条约定没有编译期或运行期检查。两个线程各持一个 list 句柄时，
`--refs` 竞争会让它提前归零（用已释放内存）或永不归零（泄漏），症状远离
出错点。`refs` 是 4 字节、`atomic<uint32_t>` 也是 4 字节，`Value` 仍 16
字节；实测代价在噪声级（容器句柄拷贝 +0.2%，算术求值 0%）。

## 铁律三：语义对齐 CPython，不是「更合理」

每个内建的行为都以 CPython 的可观察结果为准。`tests/test_value.cpp` 里
每条用例的注释都写出对应的 Python 代码。

「这样设计更安全」不是理由。真实反例：`" ".join([1, 2])` 在 Python 里抛
错，但如果这里改成静默转字符串，脚本迁回 CPython 时就会行为不一致——
而兼容性承诺是这个项目存在的全部意义。

## 铁律四：分发出的库关 `/GL`

`/GL` 产物是 MSIL，链接期要 `c2.dll`。用户机器上只有 `link.exe`。
`aipy` 与 `aipy_base` 必须显式 `/GL-`（见 `CMakeLists.txt`）。

## 铁律五：编译器与加载器属于本项目，不属于宿主

`tools/pcc/`（脚本 → 字节码 → exe）与 `src/bytecode.cpp`（字节码 → 程序）
都在这里，且只依赖标准库。理由和 CPython 把 `compile`/`marshal` 放进
解释器一样：换宿主不该意味着重写编译器。

C++ 实现而不是 Python：用户机器上不该有解释器。`tools/aipyic/` 的 Python 版
因此降级成**测试 oracle**（`tests/check_compiler_parity.py` 拿它守着字节码
逐字节一致），不再进 `dist/`。

这条被真实踩到过：最初把编译器放在 `PyUI/tools/pyuic/`，构建期引用那一
路径。把 `PyUI` 改名藏起来验证独立性时，`cmake` 直接报
`ninja: error: '.../PyUI/tools/pyuic/vm_compiler.py' missing`——语言项目
因为「编不了自己的语言」而不能独立构建。

判断标准：**这个文件在「把 AiPy 单独拷到另一个仓库」后还需要吗？**
需要就属于这里。

这条只约束**语言本身**（编译器、加载器、VM）。具体能力不适用——那些是
`pylib`，本来就该在别的仓库（见「设计理念」第二条）。

## 铁律六：执行循环不拆，语义拆

`src/vm/` 按职责分文件（算子、方法、命名、反汇编、热加载），但
`Machine::run` 那个大 switch 必须留着。

拆成「每条指令一个函数」会让每条指令多一次调用与返回，而这一层的全部
理由就是「一次 switch + 几次直接下标」。477 ms / 300 万次累加的基准里，
分派本身占可观份额。

判断标准：**改动它是因为「语言语义变了」还是「指令怎么执行」？**
前者拆出去（`operators.cpp`/`methods.cpp`），后者留在 `machine.cpp`。

`internal.h` 里的 `Frame` 不放进 `aipy/vm.h`：它是执行循环的私有数据，
让宿主看见等于承诺永不变。

## 铁律七：示例必须能跑，而且要有测试

示例分两层，各自的判据不同：

```
examples/*.py            语言示例（语法与内建），与 CPython 逐字节对拍
examples/<模块>/*.py     库示例（目录名就是脚本里写的模块名，如 os.path）
examples/custom/         库作者样板（唯一有 C++ 的目录，见铁律八）
```

**子目录里也可以有入口脚本**，只要它自己不是被别人 import 的模块：
`examples/basics/`（三份基础语法 + 一份多文件交付）、
`examples/ui/recyclerview/`（三份回收视图示例）。判据是 import 关系而不是
目录层级——一份文件被别的示例 `import` 过就是模块，不当入口打包。

**判据必须与编译器一致：import 名相对「入口脚本所在目录」解析**，不是导入方
自己的目录。`shop/receipt.py` 里的 `from shop.money import ...` 也是去入口层
的 `shop/money.py` 找。所以判断「谁被 import 了」时，要从每个文件的所在目录
**一路往上试到示例根**，命中即算。按导入方自身目录判断会把 `shop.money` 拼成
`shop/shop/money.py`，于是 `shop/money.py` 被当成入口去打包、然后报错。这条
规则在 CMake、`tests/libs/libtest.py`、`tests/libs/check_example_linking.py`
与 `tests/check_examples.py` 四处都写着，改动要同步。

**「多文件交付」与基础语法示例同目录**（`basics/multi_scripts.py` + `shop/`）。
它演示的是「`import` 旁边的一个 `.py` 会被编进同一个产物」这条语言事实，与
`basics.py` 讲循环属于同一层，不属于任何库。单开 `multi_scripts/` 会让它看起来
像 `examples/fs/`、`examples/json/` 那样一个库的示例目录，而它不 import 任何
pylib——判据（与 CPython 逐字节对拍）也因此与 `basics.py` 完全一样。

**示例目录名不必等于模块名**：`examples/ui/recyclerview/` 演示的是 `ui` 库的
一组示例，不是 `recyclerview` 库。目录名表意优先，不追求与某个模块同名。

`CMakeLists.txt` 用 `file(GLOB)` 自动把两层都打进 `build/examples/`，所以
加示例不用改构建。判据：

1. **语言示例**：与 CPython 输出逐行比对（`aipy_examples`）
2. **库示例**：由那个库自己的 `tests/libs/check_<库>.py` 打包并断言关键输出
3. **每一份都打包成 exe 实跑一遍**，输出必须与脚本一致

第 3 条不是重复劳动：尾部索引写错时字节码本身完全正确，坏的是「怎么读
回来」，只有真的跑一次 exe 才发现。

库示例为什么不用 CPython 对拍：它们演示的是 `os.tray` 这类 AiPy 独有的能力，
CPython 里没有可比的实现。判据只能是「关键输出在不在」，而那条判据由库
自己的测试持有——`examples/<模块>/` 里新增一份却没登记期望值时，测试当场
报错，不会静默跳过。

示例过时的受害者是照着它写代码的新用户，而他们不会去读源码确认哪边错了。

## 铁律八：示例里不许出现 C++，应用开发是纯 Python

`examples/` 下只放 `.py`。要演示的能力就用脚本演示，不要写一个
`main.cpp` 来「展示怎么用 C++ 调 AiPy」——那会把「AiPy 是把 Python
打成 exe 的工具」说成「AiPy 是个 C++ 库」。

这条踩过：一开始 `examples/embed/` 里有 `main.cpp` + 两个 `.py`，用来
演示热加载。方向是错的——它教的是宿主用法，而 AiPy 的用户模型是
「写 .py，打成 exe」。现在四份示例都是 `.py`，构建时自动产出对应 exe。

`tools/` 里的 C++ 是 launcher 与测试，不是示例。

**唯一豁免：`examples/custom/`。** 它演示的不是应用开发，而是**库作者**
那条路——「怎么给 AiPy 加一个新库」天然必须有 C++，否则无以为例。豁免是
目录级的，且必须**有判据**：`tests/libs/check_custom.py` 会真的编译它、
打包它、读注册节确认按需链接、运行 `use_custom.py`。没有这些断言，这个
目录就退回成「一份不跑的死示例」，那比没有更糟——它看起来像在教人怎么写
库，实际早就编译不过了。

## 铁律九：打包不编译 C++

`pcc --exe` **不得**引入「生成 `.cpp` 再 `cl.exe` 编译」的路径。

理由：那条路要求每次改脚本都重新编译链接，而用户机器上只有 `link.exe`。
一旦为了「打包方便」把编译器拉回打包链路，整个交付模型就退回
「用户装一套 MSVC」。

判断标准：**打包时用到 `cl.exe` 了吗？** 用到了就是错的方向。

注意边界：**链接 `pylib` 的 `.lib` 不算编译**（见「设计理念」第二条）。
打包用到扩展时确实会调 `link.exe` 把 `.lib` 链进 launcher——那是拼装
成品，不是编译源码。今天的实现就是这么做的
（`tools/pcc/src/backend/link.cpp`），
它读 CMake 的构建配方来拿 `link.exe` 路径与库清单，不硬编码任何路径。

## 铁律十：launcher 里不许用 iostream

`tools/aipy_app/` 读文件用 `fopen`/`fread`，**不许**用 `std::ifstream` +
`istreambuf_iterator`，也不许 include `<fstream>` / `<sstream>`。

实测代价：那套代码把 `basic_ifstream`、`codecvt`、`use_facet` 与整套格式化
机器拖进产物，多出 **68 KB**（393.5 → 325.5 KB）。launcher 只需要「把一个
文件读进内存」，用不到 locale、用不到格式化。

同一个问题在 `aipy_run.exe` / `aipy_vm_dump.exe` 里还在，但它们是开发工具、
不是交付产物，可以容忍。**launcher 是唯一会被复制进每个应用 exe 的二进制**，
所以约束只加在它身上。

## 铁律十一：`.pylib` 是 ZIP 归档，写包用 Python、读包用 C++

交付出去的扩展库是**一个 ZIP 文件**，不是一个散落的 `.lib`：

```
<模块>.pylib   (ZIP, deflate)
  manifest.json          module / formatVersion / version / platforms
                         / functions / 可选 bytecode
  lib/<平台>/<模块>.lib   真正的静态库（按平台分目录）
  bytecode/<模块>.bc      可选：这个库的 Python 层实现
```

多文件包（`core.pylib`）用第二种形状：`platform_files` 表把「平台 → 角色 →
归档内路径」写出来，文件按角色命名而不是原始文件名。

```
core.pylib     (ZIP, deflate)
  manifest.json
  lib/<平台>/runtime.lib    语言运行时（aipy.lib）
  lib/<平台>/base.lib       UTF-8 与平台无关工具（aipy_base.lib）
  lib/<平台>/launcher.lib   重链接入口
```

为什么单文件包不也写成列表：绝大多数模块就是一个库里一个文件，让它们都写
列表形态会把 manifest 变啰嗦，而老读取端（只看 `platforms`）会读不懂。
两种形状各有各的表，读取端统一走 `filesForHost()` / `extractFile()`。

为什么必须是实体归档：`.lib` 本身不说明「它提供哪些函数、属于哪个模块」。
那些信息现在写在 `manifest.json` 里，于是打包器不必去解析链接器的文本输出
（这条踩过：MSVC 当前的 `link.exe` 已经不认 `/dump`，解析永远拿不到东西，
失败时静默退化成整库链接——不报错，只是产物变大）。

**静态库按平台分目录**（`lib/<平台>/<模块>.lib`）：布局本身就是答案，
「这个库支持哪些平台」看目录名即可；`platforms` 表把同一件事写成显式字段，
读取端据此挑当前平台那份，挑不到就明确报错而不是退回别的平台。

**写包在构建期用 Python，读包在用户机器上用 C++。** 这不是随手选的分工，
是两个约束的交点：写包只在构建机发生，那时一定有解释器，`zipfile` 直接
可用；读包发生在终端用户机器上（`pcc --exe`），那里不能有解释器。
所以 inflate **复用 7-Zip 的 `DeflateDecoder`**（`src/libs/archive/third_party/7z/`
里的完整源码树，`aipy_deflate` 只从里面挑 6 个文件编），不自己写——手写
inflate 是纯风险，没有收益。

两条踩过的坑：

- **COFF 静态库的符号索引是「大端」**，GNU ar 的同名字段是小端。写错会把
  成员数读成二十亿，表现为缓冲区越界读取。
- **ar 索引只收「被别处引用到的」符号**。pylib 的注册项天生没人引用（它们
  靠节合并被发现），所以索引里根本没有 `aipy_text_fn_upper`——实测库里出现
  3 次、索引里 0 次。

**库只有 `.pylib` 一种形态，没有裸 `.lib` 兜底。** 构建目录也产出 `.pylib`，
`--lib-dir build` 与 `--lib-dir dist` 走完全相同的代码路径。

这条是硬约束，不是洁癖：如果允许裸 `.lib`，那条路就只会在测试里活着——
测试通过不代表「拿到 dist 的人能打包」。两种形态并存时，出问题也没人知道
是哪一条在生效。

**函数清单只信 manifest。** 不再从库里反推（不解析 `link.exe /dump`，也不
解析 COFF/ELF 符号表）。那两条路失败时会**静默退化成整库链接**——产物变大
却不报错，是最难发现的一类退化。脚本调了 manifest 里没有的函数就当场报错：

```
the script calls text.upper but the library in text.pylib does not provide it
(available: shout); the script and the library are out of sync
```

**原生库按平台用不同扩展名**：Windows `.lib`、Linux/macOS `.a`。归档内路径
由 manifest 的 `platforms` 表给，解出来落到临时目录时用本平台的扩展名——
链接器按扩展名判断它是不是库。所以 `.pylib` 是**跨平台**归档，同一个包里
可以同时有 `lib/win-x64/text.lib` 与 `lib/linux-x64/text.a`。

**库可以声明产物需要哪种可执行子系统**（manifest 的 `subsystem` 字段，
目前只有 `"gui"`）。判据是「脚本要用窗口消息循环吗」——那取决于**库**在
做什么（`os.tray.run()` 就是消息循环），不是脚本作者该记的开关，所以没有
`pcc --gui`。

判断要放在**点分模块解析之后**：`program.extensions` 里的顶层模块名是
`os`，而真正的能力在 `os.tray` 里。早期版本在顶层名那一步查，查的是
`os.pylib`，永远看不到 `os.tray` 的声明——症状是托盘产物照样带控制台窗口
（实测踩过）。

### 库的身份：文件名就是模块名

**归档文件名必须与 manifest 的 `module` 字段完全一致**，打开时校验，不符即报错：

```
fs.pylib: this archive is named 'fs' but its manifest declares module 'os';
the file name must match the module name
```

不校验的后果实测过：一个名叫 `fs.pylib`、里面写着 `module: "os"` 的包会被
当作 fs 链进去，而它注册的是 os。症状是「链接信息显示一切正常，运行时却报
扩展函数没有链接进来」——那条错误会把排查引向按需链接，而真正的问题是包名
与内容对不上。

为什么用文件名当唯一身份：脚本里 `import fs` 找的就是 `fs.pylib`，那是用户
能看见的唯一名字。让 manifest 再声明一个不同的名字，等于允许「包叫什么」有
两个答案。

### 裸名：让库注册一个「内建」

脚本里 `open(p)` 与 `len(p)` 看起来是同一类东西——都不用 import。区别只在
实现归属：`len` 编在 VM 里，`open` 必然依赖平台文件 API。

所以 `open` 走这条路：**库提供实现、注册一个裸名**，脚本照常写 `open(p)`。
核心 VM 仍然一行文件代码都没有。

```
AIPY_PYLIB_FUNCTION(fs, open, openImpl);   // 模块里的函数
AIPY_PYLIB_BUILTIN(fs, open, open);        // 给它起个短名
```

两条必须分处不同 `.cpp`：按需链接的粒度是 `.obj`，同处一个 obj 就一起被抽。

manifest 里记成 `"bare_names": ["open"]`，链接器扫 `--lib-dir` 找出谁声明了它。

**一个裸名只能由一个库声明。** 两个库都想占用同一个全局名字时明确报错，不
静默取第一个：

```
the bare name 'open' is declared by more than one library (fs, opener);
a bare name is a global name, so only one library may provide it
```

静默取第一个是最坏的处理：谁生效取决于文件名排序，同一次构建换个文件名结果
就变，而且不报错。

**代价与收益**：裸名调用在编译期无法判定（编译器不认识具体能力，库是可插拔
的），所以编成按名字的扩展调用，**打包期**才判断能不能解析。解析不到就报：

```
'not_a_real_builtin' is not a builtin, and no library in dist/lib declares it
as a bare name
```

拼写错误因此从编译期推迟到打包期。换来的是「新增裸名不用改编译器」——那正是
「核心 VM 只认语法」这条约束的要求。

### 系统库的分工

Python 的内建与标准库里的名字，归属按 CPython 划：

| 脚本里写的 | 谁提供 | 是 CPython 的 |
|---|---|---|
| `open(p)` | `fs.pylib`（裸名） | 内建 |
| `input()` | `fs.pylib`（裸名） | 内建 |
| `os.listdir` | `os.pylib` | `os` |
| `os.makedirs` | `os.pylib` | `os.makedirs` |
| `os.remove` | `os.pylib` | `os` |
| `os.path.exists` | `os.path.pylib` | `os.path` |
| `os.path.isfile` / `isdir` / `getsize` | `os.path.pylib` | `os.path` |
| `sys.argv()` / `sys.executable()` | `sys.pylib` | `sys`（改成函数） |
| `os.tray.*` | `os.tray.pylib` | 无（AiPy 扩展） |
| `os.fileassoc.*` | `os.fileassoc.pylib` | 无（AiPy 扩展） |

`sys.argv()` / `sys.executable()` 写成**函数**而不是常量：本语言没有模块级
常量（`import sys` 只登记名字，不构造模块对象），所以「拿一次列表」只能走
调用。`argv` 由宿主的语言层记录（`vm::setCommandLine`），库自己不碰平台
API——换平台不用改这个库。

**`fs` 只提供 `open` 与 `input`。** 原先堆在 `fs` 里的 `read_text` /
`write_text` / `append_text` 已删除——标准 Python 没有这些（`pathlib` 才有），
留着就等于发明一套与 CPython 不一致的接口，迁移时必然踩坑。

**`input` 也在 `fs`，不在 VM。** 它是 CPython 的内建，但读 stdin 是平台
能力（铁律一）。「内建」说的是脚本里不用 import，与「必须编进解释器」是
两件事——用 `AIPY_PYLIB_BUILTIN` 注册成裸名就同时满足了这两点，与 `open`
完全同构。`aipy_input` 拿 CPython 逐字节对拍守着提示语位置、行尾剥除与
EOF 行为。

**`os` 与 `os.path` 是分开的模块**：只判存在性的脚本不该把 `listdir` 的目录
遍历拖进产物。实测 `os.path.exists` 产物比 `os.listdir` 小约 12 KB。

两者现在同一个 `system.pylib` 里，但**不在同一个模块条目下**：函数级按需
的粒度是 `.obj`，只要 `listdir` 与 `exists` 各在自己的 `fn_*.cpp` 里，合
库不改变任何一件产物的大小（实测 ±0）。合并改的是「几个文件」，不是「抽
哪个函数」。

**点分模块名的符号规则**：`os.path` 的符号前缀是 `os_path`（C++ 标识符里
不能有点），注册项里记带点的真名。规则只有一条——**符号前缀 = 模块名把点
换成下划线**，打包器与链接器用同一条，不在 manifest 里多记字段。用
`AIPY_PYLIB_MODULE_NAMED` / `AIPY_PYLIB_FUNCTION_NAMED` 两个宏。

### 共用代码：OBJECT 库，跟着每个 `.pylib` 走

共用层是 `src/fsutil.cpp` + `include/aipy/fsutil.h`：路径转换、存在性判断、换行
归一、错误描述——`fs` / `os` / `os.path` / `os.tray` / `os.fileassoc` 都要用。

它是 **OBJECT 库**，通过 `$<TARGET_OBJECTS:aipy_fsutil>` 把那组 `.obj` 编进
系统库。不能做成被依赖的 STATIC 库：静态库之间不传递，`fs` 的 obj 引用了
`aipy_fsutil` 的符号时，链接产物里只有 `system.pylib`，`aipy_fsutil.lib` 根本不在
命令行上——结果是 LNK2001 一堆未解析符号（实测踩过）。

它开了 `/Gy`（每个函数一个 COMDAT 段），所以可以合法地写成**一个文件**：
不开 `/Gy` 时抽出一个函数就连带整份，实测 `os.tray` 因此多 512 B。
`/OPT:REF` 只能按段丢弃，而默认编译出的函数不是独立段。

两个编码转换器里只有 `toNativeUtf8(const wchar_t*)` 是头文件 `inline`：
它在 `os.listdir` 的目录项循环里，跨 obj 调用会失去内联（本项目关 `/GL`），
实测多 512 B。另一个重载与 `toNativePath` 留在 `.cpp`——全 inline 反而让
`os.path` 与 `os` 各多 1024 B。

同一个 obj 被几个 `.pylib` 各带一份、一起链进产物时，MSVC 的 COMDAT 折叠加
会把它们并成一个（实测：两个库各带一份 `shared.obj`，链接零警告）。所以这里
不需要把共用代码塞进核心库——**核心库仍然零平台代码**。

文件读写（`readAll` / `writeAll`）**不**在这个共用层：只有 `fs.open` 用，
放进去等于让每个判存在性的产物都带上读写缓冲。

`src/winreg.cpp` + `include/aipy/winreg.h` 也在这一层：`HKCU\Software\Classes`
下的键读写，`os.fileassoc` 与 `os.shellmenu` 共用。

**它是为了让两个库写的是同一套注册表代码。** 前者写 `.ext` 与 `<ProgID>\shell\...`，
后者写 `*\shell\...` / `Directory\shell\...`——键路径不同，底下的
`RegCreateKeyExW` / `RegSetValueExW` / `RegDeleteTreeW` 一模一样。

抄两份的代价不是几十行代码，而是**一份改了另一份没改**。具体的坑是
`RegDeleteTreeW` 不删键自己（见下节），它修在一处、漏在另一处时的症状是
「某个库卸载之后注册表里留一个空壳」，而两个库看起来都工作正常。

### `os.shellmenu`：资源管理器右键菜单，不是应用里画的菜单

```python
import os.shellmenu
os.shellmenu.add("myzip", "用 MyZip 压缩", '"myzip.exe" --zip "%1"', "files")
os.shellmenu.remove("myzip")
```

**这条能力在 `os.` 下，不在 `ui.` 下。** 判据是「谁画出那些像素、谁执行那条
命令」：`os.shellmenu` 登记的项由**资源管理器**画出来、由**外壳**启动一个
进程执行；`ui` 里的菜单是本进程自己画的像素、在本进程的消息循环里回调。两者
没有一行代码重叠，混在一个库里只会让人以为「ui 能改系统右键菜单」。

**三个目标，三个不同的键。**

| 脚本写的 | 注册表 | 右键在哪里 |
|---|---|---|
| `"files"` | `*\shell\<id>` | 任意文件 |
| `"directories"` | `Directory\shell\<id>` | 文件夹图标 |
| `"background"` | `Directory\Background\shell\<id>` | 文件夹里的空白处 |

名字照用户能听懂的说法起，不照注册表键名——`*` 与 `Directory` 是 Windows 的
实现细节。`targetKey` 也认 `file` / `dirs` / `folder` / `bg` 这些常见写法：
静默不认时的症状是「加了但右键里没有」，而那是这个库最难查的失败（注册表里
没写就是没写，脚本却不报错）。

**`%1` 与 `%V` 不是一回事。** 文件/文件夹目标用 `%1`（被右键的路径）；文件夹
空白处**没有 `%1`**，只有 `%V` 是当前目录。所以在 `background` 目标上传
`%1` 会被拒绝——比让它启动出一个参数错位的命令好，后者不报错，只是行为怪。

**命令行必须由调用方写 `%1`，库不自动拼。** 自动拼等于把「模板」变成「一种
约定」：它只能覆盖「用本程序打开它」，而 `explorer /select,%1` 这类动作就没
地方写了。

**静态动词是默认那条；动态文案另有一条通用组件。** 官方给「按选中项变化」
留的是 `IContextMenu` 扩展：一个由资源管理器加载的进程内 DLL。它能按实际
文件名算文案（`解压到 "a"`），代价是必须以 DLL 形式存在。

本库把这两条分开：

| API | 形态 | 何时用 |
|---|---|---|
| `add` / `remove` / `has` / … | 注册表静态动词 | 文案固定，点了启动本程序 |
| `register_component` / `unregister_component` / `component` | 通用 `IContextMenu` DLL | 文案要按文件名算 |

**通用组件不是每个应用各写一份。** `shellmenu.dll` 是 AiPy 自带的，随
`system.pylib` 的载荷表走，`pcc --exe` 链接完把它解到产物 exe 旁边。它不含
任何应用名字——菜单模型（标题、后缀表、每项的条件与参数）由
`register_component` 写进 `CLSID\{...}\Menu`，组件每次弹菜单读一遍。

**只用静态动词时不带这个 dll。** 载荷声明了 `triggerFunctions`
（`register_component` / `unregister_component` / `component`），`pcc --exe`
只在本次真的链进其中之一时才解它。否则一个只调 `os.shellmenu.add` 的程序会
平白多出一个 165 KB 的 dll——而那正是「一刀切全部打包」。

**CLSID 必须写 HKLM，不能写 HKCU。** Win11 22H2 的外壳扩展加载器不认
`HKCU\Software\Classes\CLSID`。用同一个 dll 做过四组对照（handler 挂载键 ×
CLSID 根键），在 **medium 与 high 两种完整性**下各跑一遍，结果一致：

| handler 键 | CLSID 登记 | shell 加载吗 |
|---|---|---|
| HKCU | HKCU | 否 |
| HKCU | HKLM | **是** |
| HKLM | HKCU | 否 |
| HKLM | HKLM | **是** |

也就是说 handler 键挂在哪无所谓，**`InprocServer32` 必须在 HKLM**。写在
HKCU 时症状是「注册表查什么都对、菜单就是不出现」，而且没有任何错误。

**为什么这条特别难查**：用 `CoCreateInstance` 按 CLSID 直接创建时，**HKCU 里
那份是成功的**——通用 COM 激活会读用户类登记。于是「COM 能创建、注册表逐项
都对、右键就是没有项」同时成立，很容易把排查引向组件本身。分界在更上面一层：
外壳枚举 `shellex\ContextMenuHandlers` 时只接受 HKLM 登记的 CLSID。

所以判据必须走 `SHCreateDefaultContextMenu`（Explorer 弹菜单的同一段代码）；
`IShellFolder::GetUIObjectOf` 不合并 shellex，用它测会得到全灰结果。

写 HKLM 要管理员权限，所以 `register_component` 失败时要能把这个原因报给
调用方，而不是静默当成功。

**挂载键（`*\shellex\ContextMenuHandlers\...`）仍然留在 HKCU。** 四组对照
里 `handler=HKCU clsid=HKLM` 是能加载的，而 HKLM 的挂载键会让**所有用户**
都看到这一项，`AppPath` 却指向装这个程序的那个用户的目录——别的用户点了会
启动一个不存在的 exe。HKCU 的挂载键只对当前用户生效，与「谁装谁用」一致。

**组件读模型时两个根键都读，HKLM 优先。** 配置端写在 HKLM，但老版本写在
HKCU，只读一个根键会漏掉另一种：只读 HKCU 时新装的菜单一个字都不出现，
只读 HKLM 时升级用户会以为菜单坏了。

```python
import os.shellmenu
os.shellmenu.register_component({
    "title": "用爱压打开...",                     # 第一项，永远显示
    "archive_exts": [".zip", ".7z"],             # 哪些后缀算压缩包
    "double_exts": [".tar.gz"],                  # 双段后缀
    "items": [
        {"label": "解压到 \"{stem}\"", "argument": "-extract-to-folder",
         "when": "singleArchive"},
        {"label": "压缩到 \"{target}.zip\"", "argument": "-compress-zip",
         "when": "notSingleArchive"},
    ],
})
```

三种 `when` 覆盖了「压缩包只给解压、其余给压缩」：`always` /
`singleArchive` / `notSingleArchive`。文案里可用 `{stem}`（压缩包主名）、
`{name}`（文件名）、`{parent}`（父目录名）、`{target}`（压缩输出名）、
`{path}`（完整路径）——**全是纯字符串替换**，组件里没有 JSON、没有表达式。

**升级清理由应用在模型里声明，组件不认识任何应用的 GUID。** 一个应用换了
实现之后，旧那份登记还留在注册表里：右键会同时出现两份菜单（文案几乎一样，
用户看到的是「同一项重复了两遍」），卸载之后还会剩一项点了没反应的。所以
模型可以带三个可选的列表：

```python
os.shellmenu.register_component({
    ...,
    "legacy_clsids": ["{旧实现的-GUID}"],        # 只写 GUID，不带 CLSID\ 前缀
    "legacy_handler_ids": ["AIUI_旧ID", "更旧的ID"],
    "legacy_verb_ids": ["旧版.add.用的.id"],
})
```

注册与卸载时会一并清掉它们（两个根键都清）。这几项也进模型摘要，所以老机器
升级后第一次启动必然触发一次重写；不清的话，「文案没变」的机器永远不会走
到清理那一步。

**不声明就不清**——组件是一份通用的，它不该猜「哪些旧 GUID 是我的」。这条
边界与「组件里没有 AiZip 这个名字」是同一条。

**这就是「一个 exe」的下限，不是破例。** 交付目录从「exe」变成「exe + 一个
固定名字的 dll」，而那个 dll 是语言运行时的一部分、由 `pcc --exe` 自动放好；
应用作者一行 C++ 都不用写。要「零 DLL」就只能接受静态文案，那正是 `add`
那条路。

**静态动词那条仍然要清空壳父键。** `RegCreateKeyExW` 写
`*\shell\<id>` 时会顺手建出 `*\shell` 这一层，删掉 `<id>` 之后它留着一个
空壳——「装了又卸」在注册表里留下 `*\shell` 与 `Directory\shell` 一眼可见，
卸载脚本跑十次就留十个。

所以 `remove` 调 `winreg::deleteIfEmpty` 往上清一层。**判据是「没有子键也
没有值」**，不是无条件删：`*\shell` 下面可能真有系统或别的程序装的项，那种
情况下 `Directory\Background` 会因为本机的 `ShellEx` 而正确保留。

这条是踩出来的：第一版只删 `<id>`，`aipy_lib_os_shellmenu` 的
「删完之后 `*\shell` 这个空壳也被清掉」当场红。

### `os.filedialog`：系统文件对话框，不自己画文件浏览器

```python
import os.filedialog
path  = os.filedialog.open("打开压缩包", ["压缩包", "*.zip;*.7z", "所有文件", "*.*"], "", False)
paths = os.filedialog.open("选几个文件", [], "", True)      # 多选 → 列表
dest  = os.filedialog.save("导出为", [], "", "a-export.zip")
dir   = os.filedialog.folder("选一个目录", "")
seen  = os.filedialog.reveal("C:\\out\\a.zip")                # 打开所在目录并选中
```

**三个「让用户挑路径」加一个「指给用户看」。** 前三个走现代 COM 对话框
`IFileOpenDialog` / `IFileSaveDialog`；`reveal` 走
`SHOpenFolderAndSelectItems`（打开父目录并把目标高亮）。四者没有共用一行
代码，但对脚本作者是同一件事：本程序产出了一个文件，现在要让用户选一个、
或者看见它。分到两个模块里，写代码的人得记两个名字。

**用 `IFileDialog`（COM 版），不用旧的 `GetOpenFileNameW`。** 旧 API 在
Win10/11 上仍是旧式对话框；`IFileOpenDialog` + `FOS_PICKFOLDERS` 才是资源
管理器风格、与系统一致的现代窗口。代价是必须处理 COM 初始化：AiPy 交付的
是单个 exe，进程里不一定调过 `CoInitializeEx`，直接 `CoCreateInstance` 会
得到 `CO_E_NOTINITIALIZED`（症状是「点按钮没反应」，与 WIC 那一节同一个
坑）。`filedialog.h` 的 `ComScope` 在每个入口先按 STA 初始化，`S_OK` /
`S_FALSE` 配对 `CoUninitialize`，遇到 `RPC_E_CHANGED_MODE`（线程已由别处按
MTA 初始化）不替别人收尾、沿用现有 COM 尝试；失败就返回空值而不是崩。

**选目录也是 `IFileOpenDialog` + `FOS_PICKFOLDERS`，不用
`SHBrowseForFolder`。** 后者是 Win95 时代的选择框：一棵树、点一下只选中不
进去、外观与现在的资源管理器完全不同。以前用 `GetOpenFileNameW` 加
`OFN_PICKFOLDERS`（0x00200000，SDK 里没有公开宏名）并子类化对话框来拦「确认」
按钮，仍然落回旧式窗口；现在交给系统自己的目录选择模式。

**过滤器是列表、成对出现**（名称、模式、名称、模式…）。不用
`"文本文件|*.txt"` 那种分隔串：路径里本来就可能出现 `|`，那种写法要求一套
转义规则，而本语言没有 `%` 格式化、没有反转义，规则表达不出来。元素个数是
奇数时最后那个名字丢掉——留着的话 Windows 会把下一个名字当模式用。

**返回值约定**：前三个取消时返回 `None`（取消不是错误，写成错误会让每个调用点
都要判一次）；`reveal` 返回 `True`/`False`（它是一个动作，没有「取消」这第三种
状态）。`open(multi=True)` 返回列表，单选返回一串——返回类型由那个参数决定，
而不是让单选也包一层列表逼调用方写 `for`。

**别让这个库的 `open` 和 `fs` 的裸名 `open` 撞上。** `fs` 用
`AIPY_PYLIB_BUILTIN(fs, open, open)` 把 `open` 注册成**裸名**（脚本里直接写
`open(p)`）。链接器早先按短名记「脚本用到了哪些裸名」，于是脚本里只要出现
`open(...)`，就会给每个模块里叫 `open` 的函数都加一条
`/INCLUDE:aipy_<模块>_bare_open`——`os.filedialog` 也有一个叫 `open` 的普通
函数，于是去找 `aipy_os_filedialog_bare_open`，那个符号不存在，报 LNK2001，
而错误里只有符号名，完全看不出根因。

现在记成 `模块.函数`（`fs.open`），只在**那个模块**点它的裸名注册项。
`aipy_lib_os_filedialog` 有一条专门的用例：同一个脚本里既写裸名 `open(...)`、
也写 `os.filedialog.reveal(...)`，要求打包成功且两个模块都被链进来。

### 函数里的绑定目标：`for` / `with ... as` / `except ... as` 也是局部量

```python
def inner():
    for x in [100, 200]: ...     # x 是本函数的局部量

def outer():
    for x in [1, 2]:             # 同样的 x，另一个函数的局部量
        inner()
        print(x)                 # 实测曾打印 200（CPython 是 1、2）
```

**函数里的名字靠预扫描占局部槽**（见 `scope.cpp` 文件头）。预扫描原来只认
`x = ...` 这一类赋值，于是 `for` 的循环变量、`with ... as` 的名字、
`except ... as` 的名字被当成模块级变量写进**全局槽**——两个函数各用一个同名
循环变量时开始互相踩。单线程、只用一个函数时完全看不出来，这正是它藏得住的
原因。

**「占局部槽」与「漏写 global 的检查」是两条判据，覆盖范围故意不同。**
`for i in ...` 撞上模块级 `i` 是正常写法（`with open(p) as f` 更是），把它们
也纳入漏写 global 的检查会误伤每一个脚本——库自己的示例第一个打包不过。
所以分成 `collectBindings`（占槽，含全部绑定）与 `collectAssigned`（检查，
只含普通赋值）。混成一个函数的后果我在修的时候实测到了。

**模块级预扫描仍然只收普通赋值。** 模块级 `nameStore` 本来就按需 `globalSlot`，
不需要提前占位；把 `for` 目标收进来会让 `for a, b in ...` 的槽号提前，字节码
随之改变——而「单文件脚本与改动之前逐字节相同」那条承诺会破
（`aipy_compiler_parity` 当场红）。

判据是 `tests/scripts/scope_binding.py`：三种绑定各让两个函数用同一个名字、
其中一个调用另一个，逐变量与 CPython 对拍。


## 铁律十二：`dist/` 是发布目录，不是构建目录

`dist/` 里的每一样东西都是「拿到它就能用」的成品。判据只有一句：
**这个东西会不会被人直接执行、或被程序直接打开？**

```
dist/
  pcc.exe              编译器 / 打包器（内建布局编译）
  layoutc.exe          布局编译器（单独编译 / dump 一份布局）
  lib/core.pylib       语言运行时（runtime / base / launcher）
  lib/system.pylib     十个系统模块（fs / os / os.path / time / json /
                       sys / os.tray / os.fileassoc / ui）
  lib/threading.pylib  独立第三方库样板（证明一个库能脱离 system 打包）
```

**根目录只有编译器，其余全进 `lib/`。** 按类别归档而不是摊在根上：拿到
目录的人一眼看得出哪个能跑、哪些是被它用的资源。

**`dist/` 里没有任何配置文件。** 曾经有一个 `link_recipe.json` 记录链接器
路径与系统库清单，三项逐一实测后都不该存在：

| 字段 | 为什么删 |
|---|---|
| `linker` | 打包**那台机器**的事实，不是构建机的。写进发布件换机即失效，而对方明明装着链接器（实测过这种误报）。pcc 改为自己找：PATH → vswhere |
| `libraries` | MSVC 的 `.obj` 自带 `/DEFAULTLIB`，链接器自己引入。实测含线程库的四份示例，去掉后打包与运行都正常。留着它等于把 Windows 的库名固化进发布件 |
| `core` | 固定是 `lib/core.pylib`，写进代码即可 |

判据是「这份信息属于谁」：**构建机的事实可以写进产物，使用者的环境不行。**
链接器装在哪是使用者的事，系统库有哪些是链接器套件的事。

实测过最关键的一条：PATH 只剩 `C:\Windows\system32` 时 pcc 仍能打包运行
——链接器来自 vswhere，不依赖 `vcvars64.bat`。「拷到任何机器都能用」若
靠 vcvars 就是假的，用户拿到 dist 不会先跑一遍它。

**`lib/` 里只有 `.pylib`，没有裸 `.lib`。** 语言运行时三件套（`aipy.lib` /
`aipy_base.lib` / `launcher.lib`）封进 `core.pylib`，归档内按**角色**命名
（`runtime` / `base` / `launcher`）而不是原始文件名——读取端按角色取，
「哪个是运行时、哪个是入口」才是显式的。

规则因此收敛成一句：**`.pylib` 都是库，`core` 是语言、其余是可插拔能力。**
散放的 `.lib` 与 `.pylib` 长得像、语义却不同（一个必须、一个可选），混在一起
没人分得清哪个该留哪个能删——实测被问过「`aipy.lib` 能不能删」。

**测试夹具不进 `dist/`。** `tests/pylib/text` 是验证按需链接的样板库（三个
函数），它在构建目录里产出 `text.pylib` 供测试用，但发布清单里没有它。
`examples/custom/` 打出的 `custom.pylib` 同理：它是「怎么写库」的样板，不是
可用的库。

所以打包清单是**三行**平行列表：目标名、模块名、是否发布。

**系统库不再一模块一文件。** 十三个能力模块合进 `system.pylib`，所以发布目录
从十个文件降到三个（`core` + `system` + `threading`）。合并之后**必须**删掉
残留的分库归档（`fs.pylib`、`os.pylib`…）：读取端先找 `<module>.pylib`，留
一份旧的就会盖住 `system.pylib` 里的新版，而「哪个在生效」又变成两个答案。

**`.obj` 绝不允许出现在这里。** 它是编译中间产物，出现就意味着有人把
构建目录当发布目录用了。重链接确实需要 launcher 的入口代码，但它的发布
形态是静态库——静态库是成品，`.obj` 不是。库里的 `main` 没人引用，所以
重链接时显式 `/INCLUDE:main`，否则链接器报「未指定对象文件」+
「`mainCRTStartup` 无法解析」。

**`lib/` 整体重建，不逐个删旧文件。** 靠一张「要删哪些」的清单永远漏得掉
一个（实测漏过 `text.pylib`）。发布目录必须精确，重拷约 1 MB 的代价换
「目录里有什么」不依赖历史，值得。

配套约束：**构建目录与 `dist/` 产出的库必须是同一种文件**。`dist/` 里的
`.pylib` 是构建期在 `build/` 里打好、拷过去的，不是另打一份。两份各自打包
就会有「构建能跑、dist 不能跑」这种只在交付时才暴露的差异。

## `os.dll.call` 的返回类型：`'i'` 是 32 位有符号，`'q'` 是 64 位

被调方声明 `int f(...)` 时只写 EAX，高 32 位是调用约定留下的东西。X64 上
用 64 位函数指针去接，**负的 int 会被零扩展**：

| C 返回值 | 按 `'i'`（正确） | 按 64 位读（错） |
|---|---|---|
| `-1` | -1 | 4294967295 |
| `-2` | -2 | 4294967294 |

症状不在这一层，而在调用方：`aizip_compress_step` 的 `-2` 是「取消」，
被读成 4294967294 之后就落进了「未知状态」，于是一次正常的取消显示成
「压缩失败」——而 `error()` 是空的，因为内核根本没报错。这个缺陷在 AiZip
里藏了很久（用户报「正在压缩时点右上角关闭，提示压缩失败」）。

所以 `returnKind` 的语义是固定的：

| kind | 语义 |
|---|---|
| `'i'` | C 的 `int`：按 `int32_t` 收，符号扩展回 `long long` |
| `'q'` | 真正的 64 位整数（也用于需要完整 64 位的句柄/指针返回值） |
| `'w'` | 宽字符串 |
| `'v'` | 无返回值 |

判据在 `aipy_lib_os_dll`：调内核 `aizip_compress_step(0, ...)`，它第一句
就是「session 为空 → return -1」，不碰任何指针，所以能确定拿到一个负 int。
断言读回来等于 `-1`。做过反向验证：把 `'i'` 改回按 64 位读，这条当场变红
（读到 4294967295）。

## 注释风格

- 中文，只说「为什么」
- 不复述代码
- 踩过的坑要写清症状，那比结论有用

## 构建与测试

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
cd build && ctest --output-on-failure
```

### 只测改动过的模块

**改了哪个模块就只跑那个模块的测试。全量跑是浪费时间，不是严谨。**

判据是「这次改动可能破坏什么」，不是「把所有东西都跑一遍」。改
`src/libs/archive7z/` 的一个 `fn_*.cpp`，`aipy_lib_ui` 与 `aipy_lib_os_tray`
通过与否完全由同一次改动决定不了——它们要么本来就红、要么本来就绿，跑一遍
只是多等 40 秒。

```bat
:: 只跑一个库
ctest -R aipy_lib_archive7z --output-on-failure

:: 跑几个相关的（正则）
ctest -R "aipy_lib_archive|aipy_lib_archive7z|aipy_example_linking" --output-on-failure

:: 看看有哪些测试名
ctest -N
```

**什么时候才值得全量**：

- 改了 `src/` 顶层（VM、`Value`、内建、字节码加载器）——那是所有库的地基
- 改了 `include/aipy/` 下的公共头
- 改了 `tools/pcc/`（编译器 / 链接器 / 打包器）——它决定每个产物怎么链
- 改了 CMake 的全局设置（编译选项、`aipy_pylib_*` 目标、打包清单）
- 交付之前

**改一个库的 `fn_*.cpp` 或只改一个 `tests/libs/check_*.py` 时**：跑那一个
就够，加一条 `aipy_example_linking`（它扫全部示例，能抓到「这个库的示例
和产物注册节对不上」）。

`aipy_cross_obj` 与 `aipy_standard` 是**静态扫描**，几秒钟完事，而且它们的
判据覆盖整个 `src/libs/`——改任何库都值得一起跑，成本可忽略。

三十五个测试。每个系统库一条（`aipy_lib_<库>`），另加语言层、逐字节对拍与发布契约：

| 测试 | 作用 |
|---|---|
| `aipy_tests` | 41 个语义用例，对着 CPython 行为；加 `kObject` 属性表的读写与四种报错 |
| `aipy_standalone` | 只链 `aipy` 的程序，同时是独立性的回归测试 |
| `aipy_vm_tests` | 字节码端到端：循环、函数、方法、切片、错误行号、状态搬运 |
| `aipy_compiler_parity` | C++ 版与 Python 版编译器产出逐字节相同的字节码（本地模块示例跳过：oracle 不做磁盘解析） |
| `aipy_disasm` | 反汇编器与 C++ 加载器各自解码同一份 `.bc` |
| `aipy_examples` | 语言示例（`examples/*.py`）与 CPython 逐行比对 + 打包实跑 |
| `aipy_import` | 本地模块 `import`：两条写法、类的 INSTANTIATE、模块级常量、别名、传递依赖、同名隔离；三类错误（缺名 / 环 / 模块语法错）；单文件产物不变 |
| `aipy_activity` | `class X(Activity)` 展开路径：字段、增强赋值、方法前向调用 |
| `aipy_pylib` | 按需链接：链了能调、没链报错、不用扩展的产物里无 pylib 符号 |
| `aipy_lib_fs` | `fs`：文件对象、`open`/`input` 两个裸名、函数级按需、示例 |
| `aipy_lib_os` | `os`：目录操作、失败返回值约定、函数级按需、示例 |
| `aipy_lib_os_path` | `os.path`：四个查询、失败返回值、函数级按需、示例 |
| `aipy_lib_time` | `time`：五个函数、格式化、函数级按需、示例 |
| `aipy_lib_json` | `json`：往返、整数/浮点区分、失败返回 None、函数级按需、示例 |
| `aipy_lib_archive` | `archive`：压缩往返（含空块、不可压数据）、u32/u64 字节序与偏移、失败返回 None、与安装包 Trailer 对拍、函数级按需、示例 |
| `aipy_lib_archive7z` | `archive7z`：ZIP / 7Z 建包 → 枚举 → 解压往返、路径分隔符统一、失败返回 None、**整库链接真的生效**（格式注册没被丢）、打包器只记脚本调到的函数、示例 |
| `aipy_lib_sys` | `sys`：`argv()` / `executable()`、函数级按需、示例 |
| `aipy_lib_threading` | 线程库：`Thread`/`Event` 对齐、函数级按需、`with` 完整语义、提交时校验 |
| `aipy_lib_os_tray` | `os.tray`：函数级按需、`gui` 子系统、失败返回值约定 |
| `aipy_lib_os_fileassoc` | `os.fileassoc`：函数级按需、注册表写入能干净撤销 |
| `aipy_lib_os_shellmenu` | `os.shellmenu`：函数级按需、三个目标各归其位、注册表能干净撤销（连 `*\shell` 空壳也清掉） |
| `aipy_lib_os_filedialog` | `os.filedialog`：函数级按需（只调 reveal 不链三个对话框）、参数不够返回空值、裸名 `open` 与本库 `open` 同名共存 |
| `aipy_lib_image` | `image`：尺寸与透明区、像素级 90° 重排（四角换位、模 4）、PNG/JPEG/BMP 转换、失败返回 None、函数级按需、不 include 任何 `ui` 头 || `aipy_lib_ui` | `ui`：属性接管系统行为（命中测试）、布局、输入框按码点编辑、`on_paint`、定时器、`on_wheel` 带指针坐标、`on_double_click`、`picture.pixels` 读一块像素、`ui.photo` 原生看图控件（缩放 / 锚点 / 旋转 / 网格 / 真实帧循环）、XML 资源加载、无标题栏但保留边框、图标三种来源、`role` 自带系统按钮外观、回收视图（列表 / 树 / 网格 / 适配器基类 / 选中底色不错行）、示例关窗前不退出 |
| `aipy_lib_custom` | **第三方库样板**：`examples/custom/` 真的编译、打包、按需、运行 |
| `aipy_example_linking` | `examples/` 每份脚本的扩展表 == 产物注册节：调什么链什么，不多不少 |
| `aipy_cross_obj` | 跨 `.obj` 调用都被分类：热循环必须 inline、单点调用须有理由；禁重量级 STL |
| `aipy_fs_open` | `fs.open` 与 CPython `open` 逐行 + 逐字节对拍（14 组用例） |
| `aipy_input` | `input()` 与 CPython 逐字节对拍：提示语、行尾、EOF 文案 |
| `aipy_vm_semantics` | VM 结果与 CPython 逐变量一致 |
| `aipy_layers` | 边界守护：核心无界面符号、系统库只用 Win32 外壳 API、`Host` 是不透明 `void*`、ui 的控件全部自绘 |
| `aipy_standard` | Design.md 第 4 节：系统库与用户库同一套宏、一函数一编译单元、平台细节集中在 `tools/pcc` |
| `aipy_merged_pylib` | 合并成 `system.pylib` 后：按需仍精确到函数、`<module>.pylib` 仍优先 |
| `aipy_dist` | `dist/` 发布契约：只有 `.pylib`、`core` 带齐三角色、只用它就能打包 |

**库的测试为什么按模块分成十条**：一份测试同时验十个库，红了分不清是注册
坏了、按需链接坏了，还是某个模块的语义和 CPython 对不上。合进
`system.pylib` 只是打包形态变了，判据仍然按模块独立。

**`aipy_example_linking` 为什么不并进 `aipy_lib_<库>`**：那些验的是「这个库
提供什么、能不能调」，判据是固定期望值。这一条的判据是「**恰好**」——字节码
里的扩展表与产物注册节逐条相等，覆盖 `examples/` 下每一份脚本（语言示例也
一起）。按需链接退化时症状极轻：功能全对、测试全绿，只有产物偏大。而断言
「产物里有 greet」在整库链接时同样成立，等于没验。

**「恰好」在整库链接的库上意味着「它的全部函数」。** 脚本调
`archive7z.version` 一个函数，产物里就会出现全部六个——那是
`/WHOLEARCHIVE` 的定义，不是退化。所以这条测试先读每个 `.pylib` 的
manifest，对 `wholeArchive` 为真的模块把期望集合换成它的全部函数；其余库
仍然逐条比。不这样分时它会对**正确**的产物报失败，然后人就会把判据改成
「包含」——那会让整库链接之外的每个库都失去保护。

这条测试自己踩过一个坑：最初 `AIPY` 只回退一级，`EXAMPLES` 指向不存在的
`tests/examples`，`os.walk` 一份也收不到，然后它报「全部通过」。空集合上的
全称命题恒真——所以它现在会先断言「至少扫到一份示例」，且「至少一份真的
用到扩展」。

**`aipy_cross_obj` 守的是「写完才发现」的那类问题**：本项目关 `/GL`（铁律
四），跨 `.obj` 调用**无法内联**。所以「这个函数放在哪个 `.cpp` 里」直接
决定产物大小，而代码里完全看不出来。实测踩过两次：

- `fsutil::toNativeUtf8` 在 `os.listdir` 的逐项目录循环里，从库内联改成跨 obj
  调用后 `os/directories.exe` +1024 B
- `fsutil::toNativePath` 与 `reasonOf` 同处一个 obj，抽出前者连带后者 +512 B

判据不是「禁止跨 obj」（共用层本来就是跨的），而是「**每个跨 obj 的调用点
都被明确分类过**」：热循环里的必须 `inline`，只被一处调用的必须写明理由。
理由写不出来，就说明那个函数只是碰巧在现在的位置。

**两个新增的豁免类别，各自有判据。**

`WHOLE_SUBSYSTEM` 是「整段搬来的子系统」——`archive7z` 的
`aizip_kernel.cpp` / `kstreams.cpp` / `kutil.cpp` / `z7api.cpp`。它们原本是
`AiZipKernel.dll` 的内部布局，搬过来只换了命名空间、没有重新划分编译单元，
所以「每个函数只有一个调用者」是那份设计的形状。逐函数登记会变成 60 行
「XX 的实现，调用一次」，而那条判据要找的是「碰巧长在那里的函数」——流水线
内部没有这种候选。包装层（`support.cpp`、各个 `fn_*.cpp`）仍然逐条登记。

`callers_of` 现在也把**取地址**算作一次引用（`&name`）。本项目里确实有函数
从不被直接调用、只把地址交给另一层去调：会话推进就是那样
（`stepOnce(&aizip_extract_step, ...)`），因为「把脚本函数传进 C++」在这个
语言里做不到，只能反过来传 C++ 函数进去。只认 `name(` 时这些函数会被算成
「0 个调用者」，而它们恰恰是跨 obj 传过去的——判据漏掉的正是它该抓的那一半。

## 体积判据必须看 `.text`，不能看文件大小

这一条是踩出来的，代价是一晚上。

`FileAlignment = 512`。每个段的 `size of raw data` 按 512 向上取整，所以
**只要某段的 virtual size 越过一个 512 边界，整个文件就跳 512 字节**——
代码一个字都没多。

实测：`probe.exe` 从 624,317 涨到 624,829（+512），看起来像退化。但
`.text` 的 virtual size 是 481,324，距上一个边界 481,280 只有 44 字节，
距下一个边界还剩 468 字节——**一直是 481,324，没有变过**。那 512 全是填充。

所以：

```python
# 判据：.text 的 virtual size（真实代码量）
# 噪声：文件大小（受 512 对齐量化）
```

用文件大小做「体积回归」的判据会产生假阳性，然后人去追一个不存在的问题。
`aipy_example_linking` 那条之所以可靠，是因为它比的是**注册节内容**，不是
体积。

同理，**删死代码不会让产物变小**：没人引用的函数根本不会被从 `.obj` 里
抽出来，删了只是让源码干净。实测删掉 `fs::openForUpdate` 与
`fileassoc::keyExists` 后，六个代表性产物的 `.text` 一字节没变。

**`aipy_fs_open` / `aipy_input` 为什么不并进 `aipy_lib_fs`**：那两个的判据是
「与 CPython 跑同一段逻辑、输出逐字节相同」，而 `aipy_lib_fs` 的判据是固定
期望值。混在一起会让「这一条红了是语义偏了还是按需坏了」分不清。

`aipy_standalone` 不只是演示：它断言了算术、字符串内建、容器引用语义、
UTF-8 字符下标等行为。哪天某个内建悄悄改了行为，它会红。

`aipy_vm_semantics` 与 `aipy_examples` 的期望值不是人写的，而是 CPython
自己跑出来的结果。手写的期望值写错就永远绿，保护不了任何东西。

跑测试需要 Python 3.8+（构建期与测试期，运行期不需要）：构建期要用它把
`tests/scripts/*.py` 编成字节码，还要跑边界守护与语义对拍。

查找顺序是 **PATH → conda → 常见安装路径**：

1. `find_program(python3 python)`，尊重已激活的环境
2. PATH 上没有就问 conda（`conda run python -c "import sys; ..."`）
3. 最后猜几个默认安装位置（`~/miniconda3`、`~/anaconda3`、
   `%LOCALAPPDATA%/Programs/Python/Python31x` 等）

第 2 步是踩出来的：本机装了 conda 但**没跑过 `conda init`**，PATH 上只有
`condabin`——它提供 `conda` 命令、不提供 `python`。于是只查 PATH 的写法报
`AIPY_PYTHON-NOTFOUND`，构建在打包 `.pylib` 那一步失败。「PATH 上没有」不等于
「机器上没有」，所以去问一次 conda。

三步都失败时打警告并跳过依赖 Python 的测试（`.pylib` 打包会失败，但 C++ 部分
仍能编）。显式指定永远有效：`-DAIPY_PYTHON=<python.exe>`。

字节码是派生物，**不入库**、在构建期生成。曾经手动放在源码树里，结果改完
脚本忘了重新生成，测试对着旧字节码报了两次假失败。
