# 示例

示例分三层，判据各不相同。

**`examples/*.py`（根上）只演示语言本身**：最基础的 Python 语法与内建。
这一层的判据只有一条——**它必须能在 CPython 里跑，且输出逐字节一致**。

每个示例只教一件事，都是能跑的完整脚本——不是片段。根上这几份是纯 Python，
没有 C++ 文件，也不 import 任何一个系统库。

**`examples/<模块>/` 是该库的示例**，目录名就是脚本里写的模块名
（`os.path`、`os.tray` 这类点分名也是目录名）。判据由那个库自己的
`tests/libs/check_<库>.py` 持有：打包、实跑、断言关键输出。它们是 AiPy 独有
或平台相关的能力，CPython 里没有可比实现，所以不对拍。

**`examples/custom/` 是库作者样板**——怎么给 AiPy 加一个新库，含 C++ 源码。
它是唯一带 C++ 的示例目录（见 AGENTS.md 铁律八的豁免），由
`tests/libs/check_custom.py` 真的编译、打包、按需链接、运行。说明见那里的
`README.md`。

## 先跑起来

```bat
build\pcc.exe examples\01_basics.py build\01.bc
build\aipy_run.exe build\01.bc
```

`pcc.exe` 把脚本编成字节码，`aipy_run.exe` 执行它。两步都能单独看：
`pcc.exe --disasm build\01.bc` 显示生成的指令流。

## 打包成 exe

这是 AiPy 的交付形态。构建一次就自动产出对应的 exe：

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

需要 Python 3.8+（构建期与测试期）；不给 `-DAIPY_PYTHON` 时会依次查 PATH、
conda、常见安装位置。

产物在 `build/examples/`，目录形状与源码一一对应：

```
build\examples\01_basics.exe
build\examples\02_wordcount.exe
build\examples\03_builtins.exe
build\examples\04_tool.exe
build\examples\os.path\probe.exe
build\examples\threading\threads.exe
build\examples\custom\use_custom.exe
...
```

每个都是**单文件**：双击或在任何目录运行都行，不需要 Python、不需要 MSVC、
不需要 `.bc` 放在旁边。

单个脚本打包也是一行：

```bat
build\pcc.exe --exe examples\04_tool.py build\invoice.exe
```

### 打包在做什么

把字节码追加到预编译 launcher 的尾部，再写 16 字节尾部索引：

```
[aipy_app.exe 原始字节][资源区][资源头 12B][字节码][magic "AIPYAPP1" + 长度 u64]
```

Windows 加载器只按节表映射镜像，尾部多余字节不参与加载，所以不需要资源段，
也不需要任何编译器参与打包。**打包全过程是文件复制。**

**脚本旁边的 `assets/` 会一起进产物。** 资源名 = 相对路径去掉扩展名：
`assets/pages/home.xml` → `pages/home`。脚本里用 `ui.load("pages/home")`
取出来。资源区插在字节码**前面**——尾部那 16 字节是「字节码在哪」的唯一
答案，`--unbundle` 靠它定位，资源插在后面会让那个偏移指到资源中间（踩过：
症状是双击后弹「读不到自己的映像文件」）。

**图标也是同样的资源。** `assets/logo.svg` → 资源名 `logo`，脚本写
`ui.icon("logo.svg")` 或 `ui.icon("logo")`——两种写法都行。不带后缀时会看
内容首字节判断是 SVG 还是位图。所以图标不需要单独的打包选项：它和 XML
一样是「脚本旁边的文件」。

```bat
:: 看产物里到底带了哪些资源
build\pcc.exe --resources build\examples\ui\dashboard.exe
```

为什么不把脚本编成 C++ 数组再编译：那要求每次改脚本都重新编译并链接，而
用户机器上只有 `link.exe`。那条路会把「改一行脚本」变成「装一套 MSVC」。

XML 布局同理不做代码生成，但它也**不在运行时解析**：`pcc --exe` 会在打包时
把每份 `assets/*.xml` 编成二进制布局再嵌进资源区（用的是 `tools/layoutc`，
与 `pcc` 同一份代码）。所以产物里没有 XML，运行期只读结构化字节。写错标签
或属性会在**打包**那一刻失败并指出 `资源名:行号`，不是等界面缺一块才被发现。

```bat
:: 单独编译一份布局（改布局时不必打整个包）
build\layoutc.exe examples\ui\assets\dashboard.xml dashboard.bin
:: 摊开看产物里到底写了什么
build\layoutc.exe --dump dashboard.bin
```

### 两个附带命令

```bat
:: 从打包产物里取回字节码（调试用）
build\pcc.exe --unbundle build\invoice.exe build\back.bc
:: 反汇编看指令流
build\pcc.exe --disasm build\back.bc
```

`--exe` 从 `core.pylib` 里解出 launcher 再重链接（见「打包在做什么」）。
换构建目录或库目录时用 `--build-dir` / `--lib-dir` 显式指定，免得用着旧
launcher 却以为是新脚本的问题。

## 清单

### 语言示例（根上的 `.py`）

| 文件 | 教什么 | 能在 CPython 里跑吗 |
|---|---|---|
| `01_basics.py` | 变量、算术、条件、循环、函数、列表、字典、切片、中文按字符处理 | 能，输出逐字节一致 |
| `02_wordcount.py` | 一个真能干活的小工具：切词、字典累加、打擂台找最大、分组 | 能，输出逐字节一致 |
| `03_builtins.py` | 内建的实用部分，含 AiPy 独有的 `format_text` / `char_from_code` | 不能（用了独有内建） |
| `04_tool.py` | 可交付的小工具：满减/折扣/税额/运费，**打包成 exe 的示例** | 能，输出逐字节一致 |

`tests/check_examples.py` 每次构建都拿 CPython 的输出逐行比对，跑题了就构建
失败；并且**每一份都打包成 exe 实跑一遍**，输出必须与脚本一致。

`03` 用了独有内建，CPython 跑不了，所以只断言若干条关键输出。它是这里唯一
一份不能对拍的示例——但它换来了「内建名表」那条路径的覆盖。

### 库示例（`examples/<模块>/`）

| 目录 | 示例 | 演示什么 |
|---|---|---|
| `fs/` | `read_write.py` `input_loop.py` `seek_tell.py` | 文件对象、`input()`、定位 |
| `os/` | `directories.py` | 目录创建、遍历、删除 |
| `os.path/` | `probe.py` | 存在性、文件/目录判定、大小 |
| `time/` | `clock.py` | 时间戳、单调时钟、格式化 |
| `json/` | `roundtrip.py` | 序列化往返、类型保持 |
| `sys/` | `args.py` | `argv()` / `executable()` |
| `threading/` | `threads.py` `batch.py` | 线程、锁、批量提交 |
| `os.tray/` | `tray.py` | 托盘图标与菜单（图形子系统） |
| `os.fileassoc/` | `fileassoc.py` | 扩展名关联与撤销 |
| `ui/` | `dashboard.py` `titlebar.py` + `assets/dashboard.xml` `assets/titlebar.xml` `assets/logo.svg` | 界面写进 XML、打包成资源、运行时加载；`titlebar.py` 演示隐藏系统标题栏（边框保留）+ 在 XML 里自己拼标题栏 + 图标三种来源；三个系统按钮只写 `role`，图标与悬停红底白叉由系统给；两份都关窗前不退出 |
| `custom/` | `use_custom.py` + `src/*.cpp` | **怎么写一个自己的库**（见那里的 README） |

## 库的示例在哪

各库的示例在 `examples/<模块>/`，目录名就是脚本里写的模块名：

```
examples/fs/                examples/os/            examples/os.path/
examples/time/              examples/json/          examples/sys/
examples/threading/         examples/os.tray/       examples/os.fileassoc/
examples/ui/                （界面与 XML 布局）
examples/custom/            库作者样板（含 C++）
```

每个库的测试在 `tests/libs/check_<库>.py`（点分名换成下划线：
`check_os_path.py`）。加一个库只需要新目录 + 两条宏，测试与示例自动跟上。

**为什么和语言示例分开：** 示例的读者分两类。「这门语言长什么样」的读者在
看 `examples/` 根上，那里出现 `import threading` 会让他以为线程是语言的一
部分；而「我要用线程」的读者该看到一个完整闭环——示例、测试、实现三样在
一起。

这也让判据只落在一个地方：根上的每份脚本与 CPython 逐字节对拍，
`examples/<模块>/` 的每份脚本由那个库自己的测试断言关键输出。两者不混。

## 语言子集的边界

这些语言特性本身都支持（见 `LANGUAGE.md`），示例里不写只是为了让每份
示例**只教一件事**、篇幅短到能一次读完：

- f-string 与 `+` 拼接都能用，示例选了后者
- 元组 `(a, b)` 与列表 `[a, b]` 都是独立类型，示例统一用列表
- 默认参数、关键字传参、`*args`、嵌套函数、`class` 都支持
- 异常可用，但 `parse_number` 这类转换函数按约定失败返回 `None`
- `dict.keys()` 返回列表而不是 `dict_keys`（B6 类差异，`01_basics.py` 里注明了）

`input()` **可以用**，但它属于 `fs` 库，示例在 `examples/fs/input_loop.py`。
一处差异由语言决定：stdin 到底时抛 `EOFError`，与 CPython 一致。
