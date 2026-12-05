# AiInstaller

**独立的通用安装器工具**：一个安装器 exe + 一个打包器。它不认识任何具体应用
——给定一份清单和一堆文件，就打出一个能装它们的安装包。换软件只需要换清单
与文件，不改一行代码。

两样东西，发布形态就是并排的两个 exe：

- **`AiSetup.exe`**：通用安装器。脚本在 `app/install.py`，界面是
  `app/assets/setup.xml`，构建期用 AiPy 的 `pcc` 打成 exe。
- **`aiinstaller_pack.exe`**：打包器。把清单与逐文件压缩块追加到安装器副本末尾。

## 最快用法：拷到任何地方就能打包

把 `dist\` 里的两个 exe 放在一起，准备一个软件目录：

```
我的发布\
├── AiSetup.exe
├── aiinstaller_pack.exe
└── 我的软件\            ← --root
    ├── setup.ini        ← 清单（默认就在 root 下）
    ├── MyApp.exe
    └── config\x.dll
```

```bat
aiinstaller_pack --root 我的软件 --out 我的软件Setup.exe
```

只给两个参数就够了：`--installer` 默认取**本程序同目录**的 `AiSetup.exe`，
`--manifest` 默认取 `<root>\setup.ini`。

完整参数：

| 参数 | 缺省 | 含义 |
|---|---|---|
| `--root` | （必填） | 软件包目录，清单里的文件相对这里 |
| `--out` | （必填） | 产物安装包路径 |
| `--manifest` | `<root>\setup.ini` | 清单文件 |
| `--installer` | 同目录的 `AiSetup.exe` | 通用安装器本体 |
| `--icon` | 无 | 安装包自己的 exe 图标（`.ico`） |
| `--verbose` | 关 | 逐个文件打印压缩前后大小 |

## 在 CMake 工程里用

```cmake
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../AiInstaller ${CMAKE_CURRENT_BINARY_DIR}/AiInstaller)

aiinstaller_add_package(
  MANIFEST  "${CMAKE_CURRENT_SOURCE_DIR}/setup.ini"
  ROOT      "${CMAKE_CURRENT_BINARY_DIR}/setup_root"   # 清单里的文件相对这里
  OUTPUT    "${CMAKE_CURRENT_BINARY_DIR}/MyAppSetup.exe"
  ICON      "${CMAKE_CURRENT_SOURCE_DIR}/src/res/myapp.ico"
  DEPENDS   MyApp my_config
)
```

`INSTALLER` 可省略（默认就是本库编出来的 `AiSetup.exe`）。

## 产物结构

```
MyAppSetup.exe
├── AiSetup.exe            通用安装器本体
├── 清单（UTF-8 INI）       含文件表与压缩块偏移
├── 压缩块…                逐文件独立压缩（Windows compressapi / XPRESS_HUFF）
├── Trailer（40 字节）      末尾倒查魔数 AISETUP1
└── AiPy 的字节码、资源区与尾部索引（安装器本体自带的）
```

数据插在**资源区之前**，也就是 `[launcher][清单][压缩块…][Trailer][资源区]
[资源头][字节码][AIPYAPP1]`。这样 AiPy 的字节码与索引相对位置不变，
安装器照常能启动。

格式契约在 `include/AiInstaller/archive.h`（`kFormatVersion = 2`），打包器
`tools/pack/pack_main.cpp` 与读取端 `src/libs/setup/src/package.cpp` 必须一致。

**两条顺序不能反**：

1. **先改资源（图标、版本），再追加数据。** 实测 `UpdateResource` 会按节表
   重写整个 PE 映像，追加在映像之后的字节码与索引整段丢失。
2. **追加数据要在资源区之前，而不是文件末尾。** 末尾是 AiPy 的尾部索引，
   它记着字节码在哪，往里插东西等于把索引算错。

改资源那一步会把尾巴剪掉，所以打包器先把它整段存下来、改完再接回去。

## 清单长什么样

INI 文本，分五段，键名大小写不敏感。下面这份就是完整示例。

```ini
[app]
displayName=我的应用          ; 界面与卸载列表里的名字
version=1.0.0
publisher=我的公司
exeName=MyApp.exe             ; 主程序
installSubdir=AISoft\MyApp    ; 只写子目录，盘符由安装器在运行期挑
afterInstall=MyApp.exe        ; 完成页「打开程序」要执行的命令，可带参数

[ui]                          ; 界面只有一个通用模板，全靠这些文案与图标品牌化
windowTitle=安装我的应用
title=我的应用
description=……
icon=logo.png                 ; 随包携带，同时进资源区给 ui.icon() 用
installText=安装
cancelText=退出
browseText=浏览...
allUsers=0                    ; 1 = 默认装到所有用户（要提权）

[commands]                    ; 安装后按顺序执行，text 显示在进度条下方
cmd.0.path=reg.exe            ; 裸文件名走 PATH；相对路径相对安装目录
cmd.0.args=add "${root}\Software\Classes\MyApp.Archive" /ve /d "说明" /f
cmd.0.text=正在登记文件类型说明...
cmd.0.required=0              ; 失败是否影响安装结果，默认 1
cmd.0.wait=1                  ; 0 = 不等待它结束

[uninstall]                   ; 卸载工具执行完这些再删文件
cmd.0.path=reg.exe
cmd.0.args=delete "${root}\Software\Classes\MyApp.Archive" /f
cmd.0.text=正在撤销文件类型说明

[files]
file.0.path=MyApp.exe         ; 相对 ROOT；offset/size/packed 由打包器补
file.1.path=my_config.dll
file.2.path=logo.png
file.2.install=0              ; 只随包携带，不落盘
```

## 卸载会真的删掉 dll

`[files]` 里登记的文件卸载时全部删除。若某个 dll 是进程内 shell 扩展、正被
`explorer.exe` 加载着，`DeleteFileW` 会报拒绝访问——安装器会结束那个 explorer、
等它退出后再删，并把桌面重新拉起来（任务栏会闪一下，完成页会说明）。

被**别的**程序占用时不会去杀它，只在结果里点名那个进程，并把文件挂到重启时
删除。判据与边界见 `AGENTS.md` 的「卸载必须真的删掉组件 dll」。

命令的 `path` / `args` 里可用两个占位符，由安装器按本次安装展开：

| 占位符 | 展开成 |
|---|---|
| `${dir}` | 安装目录（不含尾部分隔符） |
| `${root}` | 注册表根键：所有用户 → `HKLM`，仅当前用户 → `HKCU` |

**必须用 `${root}`，不要写死 `HKLM`**：选「仅当前用户」或静默安装时写 HKLM
是越权，而卸载只清 HKCU，留下的项没人收。

## 安装流程

界面三页，数据结构固定、文字与图标全来自清单：

1. **配置**：显示默认安装目录（可改、可浏览），一个「安装」按钮。
2. **进度**：解压 + 执行命令 + 生成卸载工具 + 登记卸载入口，逐项报告。
3. **完成**：可「打开程序」（清单有 `afterInstall` 才显示）或「完成」。

每一步都在工作线程里跑：解压几十 MB 并等命令返回会把 UI 线程占满，进度条
一格都不动。进度回调只写快照，UI 线程用 60ms 定时器取走，避免每条进度都
投递窗口消息灌满队列。

## 安装目录里有什么

```
<安装目录>\
├── MyApp.exe              清单里 install=1 的文件
├── my_config.dll
└── uninstall.exe          安装器本体的副本 + 嵌在末尾的清单
```

安装目录里**只有应用自己的文件**。清单嵌在 `uninstall.exe` 末尾，不在目录里
多留一个记录文件：那份清单是「卸载该删什么」的唯一依据，而卸载工具反正要在
这里常驻，把它放进去既省一个文件，也不给用户留下看不懂的东西。

做法是复制出 `uninstall.exe` 之后，把清单追加到它末尾——它因此成为一个
**载荷为空的合法安装包**，`package_manifest()` 一次就能同时服务「安装包」
与「卸载工具」两种身份，读取路径只有一条。

顺序不能换：必须先复制、再追加，反过来会在复制时把刚写入的数据截掉。

`uninstall.exe` 就是 `AiSetup.exe` 换了个名字：复制时剪掉清单与载荷，保留
字节码、资源区与尾部索引，所以它仍是一个能独立运行的应用，图标也沿用安装包
本体写进资源段的那一个。

## 卸载

`uninstall.exe` 有两种进法：卸载项登记的命令行带 `--uninstall`；用户直接
双击时没有参数，靠「包里有没有载荷」判断——真正的安装包一定有载荷。

顺序：

1. 执行清单 `[uninstall]` 里的命令（撤销注册表项、清理关联等）。
2. 删掉快捷方式与「应用与功能」里的卸载项。
3. 删掉清单登记的文件。
4. 收回安装时新建的空目录。
5. 写一个 `.cmd` 交给 `cmd.exe`：等本进程退出后删掉 `uninstall.exe`，
   再收回安装目录本身。

顺序不能换：先撤集成再删文件，注册表先断掉指向，界面不会出现「点开报错」
的窗口。删除不掉的自身文件交给重启，不原地硬删。

**只删清单登记过的东西**：目录里用户自己放的文件必须留着，所以收尾脚本用
`rd`（不带 `/s`）、只在目录为空时才删。

## 静默安装

```bat
MyAppSetup.exe --silent --dir=D:\Apps\MyApp
```

不建界面，装完直接退出：成功退出码 0，失败退 1——没有界面可看，退出码是
唯一信号。`--dir=` 可省略，省略时按默认策略选盘（优先非系统盘）。

`--silent` 默认「仅当前用户」：无人值守部署没人能点 UAC 的「是」。清单
`allUsers=1` 时安装要写 HKLM，而非提权的静默进程写不进去——这时它**直接失败**
（退出码 1）并说明需要提权，而不是装出「文件都在、只有系统集成失败」的半套。
要静默装所有用户，就在提权后的上下文里跑（管理员命令行或部署工具）。也不执行
`afterInstall`——部署机器上没有理由弹出一个 GUI 应用。

配置模块还会收到 `AISETUP_CONFIG_INLINE` 标志（`config_abi.h`）：告诉它「在
安装器进程里同步做完，不要拉起主程序」。这不是命令而是协商——模块不认这一位
就当它是 0，安装器也不会因此判失败。

**交互式安装走的是同一条路**：配置模块一律同步做完系统集成，不启动主程序。
早先交互式安装让模块顺手把主程序拉起来，结果是安装还没走到完成页、程序窗口
已经弹出来了，用户以为点错了什么。安装器只负责把文件与集成放到位置上，
要不要启动程序由用户点「打开程序」决定。

## 提权

清单 `[ui] allUsers=1` 或界面上选了「所有用户」时，写 HKLM 需要管理员权限。
安装器用 `--elevated-retry` 参数往返：带目录重开一个提权进程，用户只点一次
UAC。

## 它不负责什么

**应用私有的系统集成**——右键菜单、文件类型关联、开机自启——不在安装器里，
写成清单 `[commands]` / `[uninstall]` 里的命令行。安装器只负责按顺序执行
它们、按 `${dir}` / `${root}` 展开占位符，不认识其中任何一条的具体含义。

需要 COM 或复杂逻辑的集成，把实现放进应用自己的 dll，用一条命令调它即可。

## 命令行

| 参数 | 含义 |
|---|---|
| （无） | 交互式安装 |
| `--silent [--dir=<目录>]` | 不建界面，装完退出（成功 0，失败 1） |
| `--uninstall` | 卸载，安装目录即本程序所在目录（`uninstall.exe` 用它） |
| `--elevated-retry --dir=…` | 提权后的新进程，直接继续装 |

## 构建

依赖同级目录的 AiPy（提供 `pcc` 与 `core.pylib`）：

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

产物：

```
dist/AiSetup.exe            通用安装器
dist/aiinstaller_pack.exe   打包器
```

`dist\` 就是可以直接拷走的发布目录——两个 exe 放在一起即可独立打包。
构建中间产物在 `build\`（`setup.pylib` 等），不要拷它们。

已经有一份 AiPy `dist/` 时，可以不重复构建 VM：

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release ^
      -DAISETUP_BUILD_AIPY=OFF ^
      -DAISETUP_PCC=<dist>\pcc.exe ^
      -DAISETUP_LIB_DIR=<dist>\lib ^
      -DAISETUP_PACK_PYLIB=<AiPy 源码>\tools\pcc\pack_pylib.py
```

## 目录约定

```
app/install.py           安装器脚本（清单解析、解压、命令、卸载）
app/assets/setup.xml     三页界面布局，构建期编成二进制资源
src/libs/setup/          安装器要的系统动作，以 pylib 形式被脚本调用
  include/aipy/setup/     公共 API（28 个函数）
  src/package.cpp         包读取 + 压缩/解压 + AiPy 产物定位
  src/system.cpp          快捷方式、提权、进程、选盘、收尾、消息框
  src/install_state.cpp   卸载项登记/查询/范围
include/AiInstaller/     打包器与包格式的公开接口
src/archive.cpp          压缩、资源区改写、AiPy 产物定位
src/manifest.cpp         清单解析与序列化
tools/pack/              打包器 aiinstaller_pack
cmake/                   aiinstaller_add_package()
```

**`src/libs/setup/` 里每个导出函数独占一个 `fn_*.cpp`**：AiPy 按需链接的
粒度是 `.obj`，写在一个文件里会连带拉进整份实现。

**压缩/解压与「定位 AiPy 产物」必须在同一个编译单元里**
（`package.cpp`、`archive.cpp`）：静态库按需抽取时，散在别处的 `.obj` 不会
进产物，链接期报未解析外部符号。

## 默认路径不含盘符

`installSubdir` 只写子目录（如 `AISoft\MyApp`），盘符由安装器在运行期决定：
装到哪个盘是本机事实，写进清单的 `D:\` 换台机器就可能不存在。

选盘规则：按盘符字母序找第一个**可写**的固定盘，非系统盘全部不可写时才
回退系统盘。盘存在不代表装得进去（有些机器的盘根只给管理员写权限），所以
会先建一个探针文件确认可写性。
