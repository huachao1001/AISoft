# AiZip 开发约定

AiZip 是一个 Python（AiPy）写的压缩工具，用户绝大多数时候**不打开它的主界面**：
他们从资源管理器的右键菜单点一下，就该看到一个完成这件事所需要的最小界面。

## 主界面只在「要浏览压缩包」时出现

`perform_pending()` 的返回值决定主窗口是否 `reveal()`。判据只有一条：

> **这次动作做完之后，用户还有没有一个「包里的东西」要看？**

| 入口 | 主界面 | 理由 |
|---|---|---|
| 双击压缩包 / 拖放 / 「用爱压打开...」 | **要** | 他要浏览包里的条目 |
| 「添加到压缩文件...」(`-compress`) | **不要** | 参数框本身完成这次压缩 |
| 「解压到...」(`-extract`) | **不要** | 目录框本身完成这次解压 |
| 「压缩到 x.zip」(`-compress-zip`) | **不要** | 一键完成 |
| 「解压到当前目录」(`-extract-here`) | **不要** | 一键完成 |
| 「解压到 "包名"」(`-extract-to-folder`) | **不要** | 一键完成 |
| 不是压缩文件 / 找不到源 | **不要** | 只要那句提示 |

**两个「弹框」入口（`-compress` / `-extract`）同样不露主界面。** 这一点踩过：
早先它们返回 `True`，于是用户在资源管理器里点「添加到压缩文件...」，屏幕上
同时出现一个压缩参数框**和一个与本次操作无关的浏览器主窗口**（还停在空白的
「拖放压缩包到这里」首页）。用户看到的是「我点个压缩，怎么开了一个程序窗口」，
而他下一步还得先关掉那个窗口。

弹框是独立窗口、不占主界面的消息循环也一样能跑：主流程末尾

```python
if dialog_open(app):
    app.win.show_hidden()   # 建隐藏主窗 + 跑消息循环，但不显示它
else:
    app.win.close()
```

`show_hidden()` 正是为这个场景存在的——**它提供消息循环，不出一个像素的主界面**。
所以「弹框需要主窗口陪着」是错觉。

**别把判据写成「有对话框就要主界面」。** 两者是独立的：对话框决定「要不要
泵消息」，主界面决定「用户能不能浏览包」。`-compress` 需要前者、不需要后者。

## 右键菜单的两个「弹框」入口

`-compress` 弹压缩参数框（输出路径、ZIP/7Z/TAR/GZ/TAR.GZ、级别、分卷、密码），
`-extract` 弹目标目录框。两者都**只**弹那一个框。

想看解出来的东西，用户会再点「用爱压打开...」——那是唯一该给主界面的入口。
把「解压」和「浏览」合成一个动作，会让每个只想解压的人都多关一个窗口。

## 一键动作在冷启动时不能依赖已有窗口

右键每次都起一个新进程。冷启动（没有爱压在跑）时动作必须自己跑完：

- `-compress-zip` / `-extract-here` / `-extract-to-folder` 都是同步做完就退出；
- 主窗口已经在跑时，新进程抢不到单实例锁，把请求写进收件箱转发给那个进程
  （见 `src/instance.py` 与 `drain_forwarded`）。两条路的行为必须一致。

测试这两条路要分开跑：**先确认没有 AiZip 进程**再测冷启动，否则测的其实是
转发路径。

## 一次性动作：弹窗关完必须让进程退出

一键动作（`-compress` / `-extract` / `-compress-zip` / `-extract-*` / 「不是
压缩文件」提示）都不显示主界面，但消息循环必须挂在某个窗口上——于是主窗是
**建了但隐藏**的（`show_hidden`）。循环的锚点是主窗，它不销毁循环就不退。

**别写「弹窗关掉之后没有别的窗口可等，循环自然退出」**。弹窗是另一个窗口，
它销毁时只是自己关掉（不是锚点），隐藏的主窗还活着。症状是用户关掉提示框
之后屏幕上一个窗口都没有、进程却留在后台——任务管理器里才看得见。

现在的做法：`main()` 走「一次性」那条路时把 `RUN_STATE["oneshot"]` 与
`RUN_STATE["app"]` 记上；`hide_dialog` 在弹窗收干净之后排一轮
`close_oneshot_when_idle`，由它关掉隐藏主窗。

**必须延后一轮，不能当场关**：对话框的「确定」往往同步接着下一个弹窗
（参数框确定 → 进度框）。当场关主窗会把后续弹窗的消息循环宿主一起带走，
进度框从此不刷新、也点不了取消。所以先 `after(0, ...)`，等这一轮同步代码
跑完再判断：又挂上新弹窗就什么都不做。

判据是端到端、看进程退没退：`GetProcessId` 在弹窗关闭 1 秒后必须查不到。
只断言「窗口没了」会漏掉这个缺陷——那正是它藏住的原因。

## 压缩取消：是「已取消」，不是「压缩失败」

用户在压缩过程中点进度框右上角 ×（或「取消」），意图就是「别压了」。
提示必须是「已取消压缩」，并且明确告诉他未完成的文件已经删掉；不能弹
「压缩失败」——那既错，又让人以为程序坏了。

**根因踩过一次，在返回值宽度上**：内核 `aizip_compress_step` 返回 C 的
`int`，取消是 `-2`。`os.dll.call` 早先把它当 64 位读，`-2` 变成
`4294967294`，`pump` 于是判成 `error`——状态栏与提示框都成了「压缩失败」，
而 `error` 文本是空的（内核根本没报错）。现在 `os.dll.call` 的 `'i'` 按
32 位有符号解读，`'q'` 才是 64 位（见 AiPy 的 `dll_call.cpp`）。

**产物清理不能只靠工作线程**：`RunOnce` 在「看见取消」时会丢弃产物，但
「编码器刚好干完、用户才按取消」那一刻它返回的是成功。所以
`CompressSession::Run` 末尾按最终 `status_ == -2` 再删一次（`DeleteFile`
对不存在的文件是成功的）。

判据要同时落在三处，缺一不可：

| 判据 | 抓什么 |
|---|---|
| 状态文字 == 「已取消压缩」 | 取消被当成失败（返回值宽度） |
| 目标文件不存在 | 半截产物残留在磁盘上 |
| 提示框里没有「失败」 | 文案错，用户以为出故障 |

只验第一条时，一个「把 4294967294 也当取消」的补丁能通过，而产物可能还
留在磁盘上。`selftest_dialogs` 的「压缩取消」一节用真源文件、真点 ×、真
看产物，做过反向验证：把 `os.dll` 的 `'i'` 改回 64 位解读，这一节当场变红。

**测试夹具要够大、压不动**：几 KB 的文本在一轮 step 内就压完，那时点取消
只会落进「完成后才取消」，验不到中途取消。用伪随机内容凑十几 MB（压不动）
才能保证取消真的发生在压缩过程中。别用 `bytearray`——AiPy 没有它。

## 验证一个菜单项真的能用：必须走聚合路径

`QueryContextMenu` 只证明「项出现了」，证明不了「点了会干活」。用户报的
「点了没反应」永远在后一半。

**判据必须用 `SHCreateDefaultContextMenu`**——它正是 Explorer 合并 shellex 时
走的同一段系统代码。`aipy_shellmenu_shell_probe <路径> --invoke <序号>` 就是
这条：列菜单 → 按位置找到组件项 → 用菜单里读到的 id 调 `InvokeCommand`。

### 踩过的坑：聚合时外壳会重编号命令 id

这是「右键点压缩没反应」的**真正根因**，藏了很久：

| 阶段 | 组件收到的 |
|---|---|
| `QueryContextMenu` | `firstCmd = 65` |
| 组件插入的 id | 65 / 66 / 67 |
| `InvokeCommand` 收到 | `lpVerb = 1` / `2` |

外壳按**自己的** `idCmdFirst`（1）把 id 重新编号了。旧代码算
`index = lpVerb - firstCommand_ = 1 - 65`，无符号下溢成 4294967232，判超限
返回 `E_INVALIDARG`。外壳把这次点击当失败、什么也不做——而注册表、菜单文案、
COM 加载、`has_component` 全都正常。

**为什么之前的测试全绿**：它们用 `CoCreateInstance` 直接造单个 handler，外壳
原样送回 `firstCmd + i`，那条路一直是对的。**单 handler 路径测不到这个缺陷。**

现在的判据按三条依次尝试（`shellmenu.cpp` 的 `InvokeCommand`）：

1. `lpVerb` 恰好等于插入的 id（单 handler、部分外壳）
2. `lpVerb` 是 1 起的相对序号（聚合外壳，**实测这是主路径**）
3. `lpVerb` 是绝对 id（`firstCmd + i`）

`check_os_shellmenu.py` 用聚合路径逐个点每一项，必须全部 `S_OK`。这条测试
做过反向验证：把修复改回 `lpVerb - firstCmd_`，它当场变红；恢复后变绿。

**`IShellExtInit::Initialize` 必须传 `IDataObject`**（`SHCreateDataObject` 造的
那份），否则组件拿不到选中路径，菜单是空的。

## 菜单里带位图的项读不到文字

组件用 `MF_STRING` 插项、再 `SetMenuItemInfo(MIIM_BITMAP)` 挂图标。这类项
`GetMenuStringW` 可能返回空串，所以**按文案找项不可靠**——探针按「文案前缀 +
出现顺序」认组件项，真实点击测试传的是序号。

## 单选组点击必须触发组级 `on_change`

`RadioGroup` 的 `on_change` 有两条进入路径，必须**都**通知：

| 路径 | 触发点 |
|---|---|
| 脚本赋值 `radios.checked_index = n` | `setCheckedIndex` → `syncFrom` |
| **用户点一下某个单选钮** | `OptionView::toggle` → `groupSync` |

早先只有 `syncFrom` 会调组级 `onChange`。症状是「压缩对话框里换了格式，
输出路径的扩展名不变」——因为那个联动正是挂在组的 `on_change` 上，而
`checked_index` 读回来**是对的**，所以脚本侧完全看不出问题。

判据必须落在「点一下之后」：`check_ui.py` 的 `radio_click_group_change`
用真实 `mouse_down/mouse_up` 点，断言组的回调收到新下标。只验
`checked_index` 抓不到它（那个值在两条路径下都对）。

**测试本身也有个坑**：点「已经选中」的那个单选钮是空操作
（`toggle` 对 `radio && checked` 直接 return）。所以点之前必须确认目标
不是当前选中项，否则测试会误报「回调没触发」。

## 自绘控件的真实点击验证：两个必须的前提

要从窗口外部真的点中一个自绘控件（验证「用户换格式，产物跟着变」），
有两件事不满足时点击会被静默丢弃——`WindowFromPoint` 明明命中窗口，
进程却毫无反应，看起来完全像「点了没反应」：

1. **坐标必须按独立窗口量。** 产品默认 `DIALOG_AS_WINDOW["on"] = True`，
   弹窗是 690x270 的小窗。overlay 模式下量出来的 bounds 属于主窗口坐标系
   （1180x755），拿它去点小窗会全部落空。
2. **必须先把弹窗抢到前台。** `SetForegroundWindow` 常被系统的前台锁拒绝，
   得先 `AttachThreadInput(当前线程, 前台窗口线程, true)` 再
   `BringWindowToTop` + `SetForegroundWindow` + `SetFocus`。

自绘控件在 UIAutomation 里读不到元素、剪贴板也读不到文字，所以判据只能
落在**产物**上：点格式 → 点确定 → 看产物扩展名。五个格式实测：
`样本.zip / .7z / .tar / .gz / .tar.gz` 全部正确。

## 单实例锁是 mutex，不是文件

`os.dll.mutex("AIZip.SingleInstance")` 在进程退出时由系统释放。所以强杀
（`Stop-Process -Force`）不会留下「假死的锁」。残留的只有收件箱文件，
它们在启动时被 `drain()` 读空，不影响下一次启动。

## 构建与验证

```bat
& "D:\Software\miniconda3\envs\ys\python.exe" build_dist.py
```

产出在 `dist\`：`AiZip.exe` + `AiZipKernel.dll` + `shellmenu.dll` + `AiZipSetup.exe`。

端到端必须真的跑，不能只看编译通过：

1. **冷启动一键压缩**：没有 AiZip 在跑时执行 `AiZip.exe -compress-zip <文件>`，
   断言目标 zip 出现、进程干净退出。
2. **弹框不露主界面**：执行 `AiZip.exe -compress <文件>`，断言只有一个可见窗口
   （参数框），主窗口 `IsWindowVisible` 为假。
3. **浏览才露主界面**：执行 `AiZip.exe <压缩包>`，断言主窗口可见。
4. **真实菜单点击**：用第 4 节的 `InvokeCommand` 顺序调一遍，断言
   `InvokeCommand` 返回 `S_OK`。

## 语言限制：AiPy 没有 `%` 格式化

写诊断输出时不能用 `"x=%s" % (value,)`——会报
`unsupported operand type(s) for %`。用 `str()` 拼接，或者 `+`。
这条踩过：一句诊断把整条代码路径崩掉，症状看起来像「产品逻辑坏了」。

## 注释与文档

中文，只说「为什么」。写「为什么」时优先写**踩过的症状**——「点一下压缩，
屏幕上多出一个无关的窗口」，比「减少干扰」有用得多。

## 包内条目名乱码：`CP_OEMCP` 被 Windows 改成 UTF-8

用户报「打开压缩包，里面的中文全是乱码」。根因不在显示层，也不在编码转换，
而在**内核取名字的那一刻**：

ZIP 只在「名字确实是 UTF-8」时才置 flag `0x800`。没置标志的名字，7-Zip 按
`CP_OEMCP` 解释。Windows 一旦打开「Beta: 使用 Unicode UTF-8 提供全球语言
支持」，`CP_OEMCP` 就变成 **65001**，于是 GBK 字节被当成 UTF-8 解，非法
字节全部退化成 `U+FFFD`——界面上一片菱形问号。

实地核对（本机就是开的）：

| 读法 | 结果 |
|---|---|
| 注册表 `ACP` / `OEMCP` | `65001` |
| `GetACP()` / `GetOEMCP()` | `65001` |
| locale 原生 ANSI 代码页 | **936**（`GetLocaleInfoW(LOCALE_IDEFAULTANSICODEPAGE)`） |

**不能一律改成 936**：资源管理器在 UTF-8 Beta 模式下压出来的包也是「UTF-8
字节 + 无标志」，强制 936 会让它们变坏。两种包必须同时对：

| 夹具 | 字节 | 标志 | 谁产生 |
|---|---|---|---|
| `gbk.zip` | GBK | 无 | WinRAR / 旧工具 / 老系统 |
| `utf8_nomark.zip` | UTF-8 | 无 | 开了 UTF-8 Beta 的资源管理器 |

内核的做法（`aizip_open`）：

1. 先按 7-Zip 的默认判断解一遍；
2. 名字里**出现 `U+FFFD`** 才用 locale 原生代码页（936）重解一次；
3. **只在坏字符更少时采纳**，然后 `SetProperties(nullptr, nullptr, 0)` 复位。

复位不能省：`cp` 是粘性属性，留着会让后面 `Extract` 的条目名检查也走它。
「只在更好时采纳」也不能省：那是「GBK 包」与「UTF-8 无标志包」同时正确的
唯一交点，去掉它测试第二份夹具立刻变红（已实测）。

**判据必须落在真实包上**。`selftest_codepage` 用 `struct` 手工拼两份 zip（带
标志的包用 `zipfile` 就能造，而要验的恰恰是**没有**标志），断言「名字正确」
且「一个 `U+FFFD` 都没有」。这条做过双向验证：关掉补救→红；改成一律 936 且
去掉择优→红（换成 `utf8_nomark.zip` 失败）；恢复→绿。

## 无标题栏窗口：`system_frame = False` 的两个前提

`system_frame = False` 的语义是「把系统标题栏那一条还给客户区」，**不是**删
样式位——`WS_CAPTION` 必须留着，否则圆角、投影、贴边吸附一起消失。

这里踩过两个坑，症状都是「设了 `system_frame = False`，标题栏还在，客户区
比设计值高出整整一条标题栏（实测设计 176、实际 207）」：

1. `applyFrame` 早先写「样式位没变就 `return`」。而 `system_frame` 通常在
   建窗**之前**就设好了，`createWindow` 用的已经是无标题栏的样式——于是判
   「没变」直接返回，`WM_NCCALCSIZE` 一次都没派发。现在无条件发
   `SWP_FRAMECHANGED`。
2. `AdjustWindowRectEx` 按样式位加边框，带 `WS_CAPTION` 就多算一条标题栏
   高度；而 `WM_NCCALCSIZE` 又把那条还给了客户区，两边叠加就多出来。现在
   建窗后用 `frameInsets()` 量真实边框、按「客户区 = 设计值」反推窗口尺寸，
   只在 `system_frame = False` 时做。

改这两个地方的代价是**所有窗口**都走这条路径，所以必须跑
`AiPy` 的 `aipy_lib_ui`（含 `check_ui.py` 里 `system_frame` / 贴靠浮层 /
dashboard 三组用例），不能只看 AiZip 自己。
