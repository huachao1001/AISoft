# AiInstaller 开发约定

AiInstaller 是**独立的通用安装器工具**：一个安装器 exe，加上把清单与逐文件
压缩块追加进它的打包脚本。它服务于任意软件包，本身不认识任何具体应用——不能
出现某个应用的名字、路径或私有配置。所有设计都按「别人拿它打包自己的软件」
来审查。

应用侧只提供 `setup.ini` 与待打包文件，不写安装代码、不重新编译安装器。

## 零 C++

本工程**没有 C++ 源码，也没有 CMake**。它曾经有：一个按 `config_abi.h` 导出的
配置 dll、一套 `src/libs/setup/` 原生库（28 个函数）、一个 600 行的
`tools/pack/pack_main.cpp`。全部删掉了，旧实现完整备份在 `../AiInstaller_v1/`。

删除的判据不是「脚本更时髦」，而是**换流程不用重编 exe**：旧版把整套安装编排
写成 C++，改一个卸载顺序就得重新链接安装器，而安装器要复用给所有应用。

搬走的东西：

| 旧实现 | 现在 |
|---|---|
| `src/libs/setup/` 的 28 个函数 | 一半进 AiPy 的 `os` / `os.registry`（通用系统动作），一半改成脚本 |
| `apply_config` / `remove_config` | 删除。配置 ABI 那一整套（`config_abi.h`、`AISETUP_CONFIG_INLINE`）没有使用者了 |
| `create_shortcut` / `remove_shortcut` | 删除。没人用 |
| 6 个拆包函数 | 脚本用清单里的 `offset/size/packed` 自己切块、调 `archive.decompress` |
| `embed_manifest` / `copy_self_to` | 脚本自己按输出布局重排 |
| `tools/pack/` 打包器 | `pack.py`（构建机上的 Python） |

**加一条新系统动作之前先问：能写成几行脚本吗？** 只有必须碰 Win32 的才进
AiPy 的 pylib——而且那是 AiPy 的改动，不是本工程的（本工程因此保持零 C++）。

## 交付形态

`dist/` 是发布目录（`.gitignore` 已忽略），由 `build.py` 生成：

```
dist/AiSetup.exe            通用安装器（pcc 打的 exe）
dist/aiinstaller_pack.py    打包器（脚本）
```

**为什么打包器不是 exe**：它在构建机上跑，那里一定有解释器。做成 exe 就得为它
写压缩、PE 资源改写、尾部拼接——那正是被删掉的 600 行。安装器那一侧（终端用户
机器）仍然是单个 exe，那才是不能要求解释器的地方。

`pack.py` 的两个缺省值：

| 参数 | 缺省值 | 理由 |
|---|---|---|
| `--installer` | 本脚本目录的 `build\AiSetup.exe`（其次 `dist\`） | 源码树里这两个位置就是产物所在 |
| `--manifest` | `<root>\setup.ini` | 软件包里的清单按惯例就叫这个名字 |

`module_dir()` 用 `__file__` 而不是 `sys.executable`：本脚本由构建机的解释器跑，
`sys.executable` 是 `python.exe`，它的目录与 `AiSetup.exe` 无关。

同理，源码与注释里**不许出现某个应用的名字**（包括当示例用）：用 `MyApp.exe`、
`AISoft\MyApp` 这类占位名。这个库被拷到别的仓库时，出现一个具体产品的名字会让
人以为它只服务那个产品。

## 架构：一切都在脚本里

| 层 | 位置 | 职责 |
|---|---|---|
| 脚本 | `app/install.py` | 解析清单、选目录、解压、执行命令、卸载 |
| 界面 | `app/assets/setup.xml` | 三页布局，构建期由 `pcc` 编成二进制 |
| 打包 | `pack.py` | 清单改写、压缩、图标、尾部拼装 |
| 构建 | `build.py` | 调 `pcc --exe`，发布到 `dist/` |

判断一条逻辑该写在哪：**全在脚本里**。碰 Win32 的那几个动作已经在 AiPy 的
`os` / `os.registry` 里了（见 README 的对照表），本工程不再有自己的原生层。

## 不内置任何应用的私有知识

以下内容**不得**出现在本库：

- 右键菜单的 CLSID、组件名、要挂到哪些对象
- 文件类型关联的后缀表、ProgID
- 应用特有的注册表路径、配置项

它们写成清单 `[commands]` / `[uninstall]` 里的命令行。需要 COM 或复杂逻辑的集成
放进应用自己的代码（比如一个 `--install-integration` 子命令），用一条命令调它。
安装器只按顺序执行命令、展开 `${dir}` / `${root}`，不认识其中任何一条的具体含义。

## 安装包是追加数据，不是编译期资源

安装器 exe 打一次就固定，应用的名字、文案、文件表全在追加到它内部的清单里。
因此：

- 界面只有一个通用模板，靠清单的图标与文案做品牌化；不要为某个应用加布局分支。
- 清单是 INI 文本，不引入运行时 XML 解析（界面布局是构建期编好的二进制）。

## 磁盘布局：数据插在资源区之前

```
[PE 映像][清单][载荷][AISETUP1 40B][资源区][资源头 12B][字节码][AIPYAPP1 16B]
```

**Trailer 不在文件末尾。** 末尾 16 字节是 AiPy 的索引（字节码长度），它的位置
不能动。所以定位顺序是：先按 `AIPYAPP1` 算出打包区（资源区 + 字节码 + 索引）的
起点，再往回 40 字节读 `AISETUP1`。

两处改动都要同步（`pack.py` 的 `FORMAT_VERSION` / `main()` 与
`app/install.py` 的 `read_tail()`）。

**踩过的坑**：早期版本把 Trailer 当成「文件末尾 40 字节」来读，而它在中间。
症状是 `read_tail()` 返回 None、清单为空、安装器弹「这个程序没有携带安装内容」
——而包本身完全正确，排查会一路怀疑打包器。

## 打包顺序是格式的一部分

正确的顺序只有一种：

```
复制安装器 → 剪下 AiPy 追加区 → 改 PE 资源（图标）→ 接回追加区
→ 往资源区起点插 [清单][载荷][Trailer] → 写回
```

两条实测出来的硬约束：

1. **`UpdateResource` 会丢掉 PE 映像之后的数据。** 实测 1235651 字节的安装器
   改完资源变成 1206272，`AIPYAPP1` 索引整段没了。所以「追加」不能排在
   「改资源」之后——必须先剪下尾巴，改完再接回去。
2. **数据要插在资源区之前，不是文件末尾**（理由同上）。

反过来的症状是打包器报「安装器不是 AiPy 打包产物」。

`icon` 还有一个独立的坑：`EnumResourceNamesW` 不声明 `argtypes` 时，ctypes 按
C `int` 转换第一个实参（`HMODULE` 是 64 位指针），一调用就抛
`OverflowError: int too long to convert`。报错指向那一行，看起来像「句柄拿错
了」，实际只是缺声明。

## 逐文件独立压缩

每个文件一个压缩块（Windows `compressapi`，`COMPRESS_ALGORITHM_XPRESS_HUFF`），
不是整包压成一块。理由：整包解压要把全部内容同时放进内存，一个 2 GB 的
安装包就要 2 GB 峰值内存；逐文件解压的峰值只有「一个文件」的大小。

两端用同一个算法：`pack.py` 用 `ctypes` 调 `compressapi`（构建机上有），
安装器用 AiPy 的 `archive.decompress`（同一个 API）。不必各自实现一份，也不必
约定一个自研格式。

**`Compress` 查上界那次调用故意返回 FALSE**（`ERROR_INSUFFICIENT_BUFFER`），
但需要的字节数已经写好。把返回值当判据会得到「每个文件都压缩失败」——判据只能
看 `bound` 是否为 0。

**压不动就存原样**：`packed == size` 是「这一块没压缩」的约定，安装器先看这两个
数字是否相等，不等才解压。

## 卸载工具就是安装器副本

`uninstall.exe` 是 `AiSetup.exe` 的副本，按原布局重排：

```
[启动器][清单][AISETUP1 载荷=0][资源区][资源头][字节码][AIPYAPP1]
```

它因此仍是一个能独立运行的应用，同时是一个**载荷为空、带清单的合法安装包**
——`read_tail()` 一条路径同时服务「安装包」与「卸载工具」两种身份。

`copy_self_with_manifest()` 的顺序不能换：必须先复制到 `MANIFEST_START`、再写
清单、再拷 `BUNDLE_START` 之后那一段。反过来会在复制时把刚写入的数据截掉。

## 卸载副本靠载荷与命令行两种方式识别

卸载项登记的命令行带 `--uninstall`；用户双击 `uninstall.exe` 时没有参数，此时靠
`PAYLOAD_SIZE == 0` 判断：真正的安装包一定有载荷。

**不要只靠文件名**（`uninstall.exe`）——用户可以改名，而拷贝到别处的安装器不该
因此变成卸载器。

`--uninstall` 的安装目录取 `self_dir()`，范围取 `installed_scope()` 按卸载项
反查——同一个 exe 在别的目录里就是另一个应用的卸载器。

**提权重来时参数必须带全**：`--uninstall --elevated-retry --dir=…`（加 `--silent`
时再带上）。提权后是一个新进程，它要从头判定「这次是安装还是卸载」；只带
`--elevated-retry` 会让它落到安装分支、弹一个安装向导，而该删的文件一件都不动。

## 落盘与删除的语义

- 安装失败**不回滚**已落盘的文件：留在目录里比删掉更安全，重装会覆盖。
- 卸载只删清单里登记的文件，目录里用户自己放的东西保留。
- 卸载时先执行 `[uninstall]` 命令再删文件：注册表先把指向断掉，界面才不会有
  「点开报错」的窗口。
- 删除不掉的自身用「写 .cmd + 等进程退出后执行」处理，不原地硬删。
- 单个文件删不掉就挂到重启，不因为一个文件中断整场卸载。

## 卸载必须真的删掉组件 dll：被 explorer 占用就重启它

进程内 shell 扩展（右键菜单组件）的 dll 会被 `explorer.exe` 加载，而且可能长期
留在它的地址空间里。这时 `DeleteFileW` 报 `ERROR_ACCESS_DENIED`，早先的做法只是
挂到重启时删——于是「卸载完成」之后安装目录里还留着那份 dll，重装之后用户右键
看到的可能还是旧版本。

所以卸载走 `os.remove_force(path, restart_explorer)`：

```
返回 [error, restarted, shell_restored]
  error          "" 表示删掉了，否则是可读原因
  restarted      这次是否**结束过**资源管理器（任务栏会闪；调用方据此重扫目录）
  shell_restored 调用结束时桌面是完好的（托盘窗口在）。结束 explorer 却没能
                 拉回来时是 false，界面必须提示用户手动运行 explorer.exe
```

`restarted` 与 `shell_restored` 不能合并：结束 explorer 但拉起失败时，前者 true、
后者 false。只看前者会把白桌面当成成功；只看后者会漏掉「该重扫目录」（桌面没
回来，句柄同样已经释放）。

判据与边界：

| 情况 | 行为 |
|---|---|
| 能直接删 | 删掉，不惊动任何进程 |
| 被 `explorer.exe` 持有 | 结束那个 explorer，等它退出，再删；桌面没自动回来时主动拉起 |
| 被别的程序持有 | **不**碰那个进程，报出它的名字，由脚本挂到重启删除 |
| 找不到占用者 | 不猜、不乱杀，直接挂到重启删除 |

**不做「找不到占用者就按名字杀全部 explorer」的兜底。** 那种猜测会让用户的桌面
无故重建（打开的文件夹全关掉），而且未必能解决问题。宁可晚一次重启，也不要无端
打断用户。

**卸载顺序：先删普通文件，dll 留到最后。** 重启 explorer 会让桌面重建，此时若
还有别的文件没删，它们的句柄状态又要重来一遍。所以 `do_uninstall` 分两轮：第一轮
用 `restart_explorer = False` 删能删的，第二轮才动 dll。

**重启过就要告诉用户。** 任务栏会闪一下，那不是出错。`do_uninstall` 因此返回一句
「已重启资源管理器，右键菜单组件已被释放」，由完成页显示在第二行。

实现细节在 AiPy 的 `src/libs/os/src/fn_remove_force.cpp`。其中一条与这里直接相关：
`explorer.exe` 在 Windows 目录，不在 System32。

## 收尾脚本里的 cmd.exe 必须给完整路径

`os.cleanup_script` 写一个 `.cmd` 交给 `cmd.exe /c` 在退出后收尾。两条实测约束：

1. **`CreateProcessW` 的 `lpApplicationName` 不查 PATH。** 传 `L"cmd.exe"` 时它
   直接返回 0，收尾脚本一次都不执行——症状是卸载「成功」、退出码 0，而
   `uninstall.exe` 与空目录一直留在盘上，`%TEMP%` 里的 `aisetup_cleanup_*.cmd` 还
   会越积越多。必须用 `GetSystemDirectoryW` 拼出完整路径。
2. **不能用 `DETACHED_PROCESS`。** 它让子进程完全没有控制台，`cmd.exe` 一件命令
   都不执行就退出，收尾永远不跑。用 `CREATE_NO_WINDOW`。

脚本内容按 UTF-8 写、开头 `chcp 65001`：`%USERPROFILE%` 可能带中文用户名，默认
代码页的 cmd 读不了。

`rd` 不带 `/s`、只在目录为空时才删：目录里用户自己放的东西必须留着。**顺序是先
子目录、后安装目录**——`rd` 只删空目录，反过来的话安装目录必然还非空、删不掉，
而它之后再没有第二次机会。

## 静默安装：要求全机则必须已提权，装完必须退出

`--silent` 这条路上没有人能点 UAC 的「是」。装载要求「所有用户」（清单
`allUsers=1`）时，安装必须写 HKLM；非提权的静默进程写不进去。所以这时**直接失败
并说明原因**（退出码 1），而不是装出半套：文件与卸载项都就位、只有系统集成那步
拿到「拒绝访问」，用户会得到一个没有右键菜单却显示「安装成功」的程序。要装所有
用户，静默安装必须在提权后的上下文里跑（管理员命令行或部署工具）。不需要全机的
包把 `allUsers` 留空，默认写 HKCU。

无人值守部署等不到人来点「完成」，停在完成页就是永远不返回。所以 `--silent`
成功、失败都不留在界面上：成功退出码 0，失败退 1。也不执行 `afterInstall`——
部署机器上没有理由弹出一个 GUI 应用。

失败信息走 `os.exit(1, 说明)`（它会写 stderr）。**不要用 `sys.stderr` / `sys.exit`
**：AiPy 的 `sys` 只提供 `argv()` 与 `executable()`。

## 清单命令不得写死根键与盘符

`[commands]` / `[uninstall]` 里的 `path` / `args` 用 `${root}`
（`HKLM` / `HKCU` 按范围）与 `${dir}`（安装目录），由 `run_command()` 按本次请求
展开。

写死 `HKLM` 会踩两个坑：选「仅当前用户」或 `--silent` 时越权写全机注册表，而卸载
只清 HKCU，留下的项没人收；换台机器装到别的盘时写死路径直接指错。清单是构建期
产物，装到哪个盘、哪个范围是运行期才知道的。

`os.run` 与 `os.launch` 都会自己把裸文件名解析成完整路径（`SearchPathW`）：
`CreateProcessW` 的 `lpApplicationName` **不查 PATH**，传 `reg.exe` 会直接失败。

## 清单里的图标要进资源区

`ui.icon()` 只从 AiPy 的资源区取，不读磁盘。所以打包器把清单 `icon=` 指向的图片
按「相对路径去扩展名」的名字写进资源区（`setup/logo.png` → `setup/logo`）。

资源区的格式：`u32 条目数 + (u32 名长 + 名, u32 数据长 + 数据) * n`。它插在字节码
之前，长度变了不影响它前面的清单与载荷。

`--icon` 是**另一件事**：那是安装包 exe 自己的图标（PE 资源段里的 `RT_GROUP_ICON`），
用户在资源管理器里看到的。两者互不影响，可以只给其中一个。

## 注释与命名

注释、文档用中文，简洁，只说「为什么」。函数动词开头，类型名词首字母大写。

写「为什么」时优先写**踩过的症状**：`UpdateResource` 丢尾部的数字、
「每个文件都压缩失败」的错误归因、Trailer 位置读错后弹出的那句「没有携带安装
内容」，比一句结论有用得多。

## AiPy 的语言限制（写脚本时会撞上）

这些不是偏好，是编译期就会失败的硬约束：

| 写不了 | 替代 |
|---|---|
| `struct` / `int.from_bytes` / `int.to_bytes` | 手工移位拼字节（见 `u64_at_offset`） |
| `bytes(...)` 构造 | `''.join(chr(b))` 再 `.encode('latin-1')` |
| `bytearray` | `bytes` 拼接或 `list` |
| `sys.stderr` / `sys.exit` | `os.exit(code, message)` |
| `os.sep` | `relative.replace('/', '\\')` |
| `%` 格式化 | `str()` 拼接 |
| `__file__`（脚本内） | 没有；用 `sys.executable()` |
| `str.split(sep)` 带第二参数 | 只收 1 个参数 |
| 函数默认参数里的字符串字面量 | 传 `None` 再在函数里兜底 |

## 构建验证

端到端必须真的跑一遍（不能只看打包成功）：

```bat
python build.py
python dist\aiinstaller_pack.py --root <payload> --out DemoSetup.exe
DemoSetup.exe --silent --dir=<临时目录>
<临时目录>\uninstall.exe --uninstall --silent
```

判据：装完文件内容与源文件一致（比哈希，不比大小）、`[commands]` 的副作用出现、
卸载项登记正确、`installOnly`（`install=0`）的文件**没有**落盘、安装目录里**没有**
`.aisetup.ini`；卸载后命令副作用撤销、文件消失、卸载项消失、安装目录消失、
`%TEMP%` 里没有残留的 `aisetup_cleanup_*.cmd`。

`--silent` 那条要用 `cmd /c` 起：PowerShell 的 `&` 会把它自己的引号处理带进去，
`--dir="…"` 可能真的带上引号，导致一个看起来「装了但目录是空的」假失败。

**比较内容时必须按哈希。** 按大小判断会静默跳过该更新的文件：两个版本的 dll 可以
字节数完全相同、内容不同（实测两个版本都是 179200 字节，只差 PE 时间戳）。症状是
「改了代码、装了、还是旧行为」，而安装过程一切正常。
