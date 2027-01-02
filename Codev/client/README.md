# Codev 桌面客户端

## 多设备预览版

以下路径以 `Codev/client/` 为根目录。运行 `..\build_windows.ps1` 构建多设备版。
启动 `../dist/remote/Codev.exe`，点击左侧 Git 下方的远程图标，再点击设备列表底部的「服务器账号」。账号开通、
双端配对、手机访问、模型共享和撤权见 [多设备部署指南](../server/README.md)。

本机固定在设备列表首位，未连接时也会显示。登录后，列表实时显示同账号的在线设备，包括未配对的电脑。桌面端自动获取计算机名，若登录时填写了不同的别名，会同时显示。图标表示设备的操作系统，旧版设备缺少系统信息时使用通用图标。

点击设备列表底部的「设备授权」完成配对。选择电脑，点击右侧的已授权项目即可打开，无需再次登录。主窗口显示所选项目的会话、只读文件和 Git 状态。点「返回本机」恢复原工作区。断线时会保留草稿并禁用发送，重连后重新验证项目授权。

同一会话的所有可执行客户端都能发消息，模型运行时仍可发送。聊天区同步显示执行状态和模型输出。执行电脑可以从「远程图标 → 查看当前会话」进入。普通消息只显示正文，排队中或发送失败时附带状态。

工作区切换由 `src/workspace.py` 管理。`src/pages/remote/` 负责界面，`src/agent/turn_inputs.py` 负责按回合排队和核对 Codex 回执，`src/native/gateway/turn_stream.cpp` 负责向订阅端增量推送。
普通 `build_dist.py` 只打包 AiPy 界面，未配置网关时仍可单机使用。

### 在聊天中选择其他电脑的模型

登录并配对后，选择对方电脑，在「共享模型」右栏勾选允许对方调用的本机模型，左栏勾选要接入本机聊天的模型。每台电脑独立保存。聊天输入框下方的模型菜单会显示远程供应商及来源设备，长列表可用滚轮切换。设备断开或撤权后，当前选择会显示不可用，保留未发送的内容。用户可以选择其他模型或点击「切回本机」。

`src/pages/remote/model_panel.py` 负责双向勾选。`src/agent/model_links.py` 只合并在线且已接入的模型。`src/native/gateway/model_access.cpp` 保存分设备授权并生成模型目录，`models.cpp` 处理请求和流式响应。远程来源只供本机选择，不会出现在对外授权的本机供应商列表中。

基于 AiPy 的微信风格桌面客户端。默认客户区为 1360×920 个逻辑像素，在较小的
屏幕上按工作区大小缩小并居中。字号、侧栏宽度和聊天正文宽度上限保持不变。

- 左侧导航栏、搜索框、原生 `ListView` 会话列表与选中态；会话来自本机 Codex
  CLI 的 `~/.codex/sessions`，行内仅显示标题与最近用户消息，不显示头像、时间
- 左侧导航从上到下为文件、会话、源代码管理、远程设备图标。未选中时是空心描边中性灰 `#34363A`，
  选中时以主题蓝 `#2E7CF6` 填充并保留同色描边（轮廓粗细与未选中一致）；
  设置图标位于标题栏最小化按钮左侧，保持空心中性灰
- 点击文件图标后，中间切换为 AiPy 原生 `TreeView` 文件目录树，支持节点选中、
  展开/折叠，并像 VS Code 一样把多层单目录链自动压缩成一个节点；文件模式下
  不显示属于会话列表的搜索框与加号栏
- 文件树每行高 26 个逻辑像素，行间距为零，左右两侧保留内边距。目录节点不显示文件夹图标，名称紧贴折叠
  箭头（箭头即目录图标）；文件节点继续显示矢量文件图标
- 浅色文件树通过名称、图标和状态字母标识 Git 变化，文字保持常规字重。修改 `M` 为黄色，
  新增 `A` 为绿色，未跟踪 `U` 为青绿色，删除 `D` 为红色，重命名 `R` 为紫色，冲突 `!` 为玫红色，忽略项为灰色。
  目录汇总子项状态，混合变化显示为修改，冲突优先。已删除目录仍可展开，点击已删除
  的文本文件可以对比 HEAD。打开文件页或切换项目时在后台获取状态，停留在文件页时
  每隔约 5 秒刷新一次。非 Git 项目沿用普通文件树。
- 源代码管理显示当前项目所在的整个 Git 仓库。点击“更改”中的文件对比暂存区与工作区，
  点击“已暂存”中的文件对比 HEAD 与暂存区。二进制文件及任一侧超过 8 MB 的文件不做文本对比。
  支持单个或批量暂存和取消暂存。提交前显示仓库路径和已暂存的文件，只提交已暂存内容。
  跟踪文件和暂存区均无待处理修改时，可选本地分支或远程跟踪分支合入当前分支。
  合并不会自动推送。存在冲突时，在外部解决冲突后逐项确认暂存。
- 文件页和源代码管理页顶部显示当前项目。点击“切换项目”查看名称、路径和当前标记，选中其他项目后切换。
  点击菜单外部、按 Esc 或重选当前项目会保留文件树和预览
- 点击“切换项目”右侧的“＋”选择文件夹，或将文件夹拖入主窗口并确认。
  同时拖入多个文件夹时会一起添加并打开第一个。手动添加的目录和上次选择保存在
  `%APPDATA%\Codev\projects.json`，没有会话的新项目也能在重启后继续使用
- 会话列表和搜索按项目根目录筛选。第一次打开项目会选中最近的会话，没有历史时显示新会话。
  在同一窗口中切回项目时恢复之前的会话和未发送的草稿。运行中的会话需完成或停止后再切换
- 点击目录只折叠/展开，不在右侧展示预览
- 点击文件后，标题栏右侧按文件类型和实际可用的版本显示视图按钮。蓝底标出当前视图，
  悬停片刻会在指针下方显示圆角提示，移开即隐藏，标题和图标位置保持不变。未修改和新增文本直接显示当前文件，有差异的文本默认打开单栏差异视图，以红绿行和折叠的未修改区段展示差异，
  支持切到 HEAD 或当前源码。已删除文件只提供仍然可用的版本。
- `.md` 和 `.markdown` 还支持纯预览、源码与预览联动双栏。预览使用当前内容，
  已删除文件则使用 HEAD。链接相对于文档目录解析。首次切换时才排版，超过 1 MiB 或单行
  超过 16,384 字符时保留源码视图并提示。常见图片可点右上角图片图标打开大图。
- 只读 `CodeEditor` 铺满右侧内容区，采用参考
  VS Code Light+ / CodeMirror 默认浅色主题的样式：VS Code 语法配色（关键字蓝、
  字符串暗红、数字青绿、注释绿、函数橄榄棕、类型青蓝）、青蓝行号、当前行浅灰
  高亮、蓝色选区与无分隔线的行号栏，支持滚轮/横向滚动、拖选/双击选词、
  `Ctrl+A`、`Ctrl+C`
- 编辑器度量对齐 VS Code 默认值：14px 等宽编程字体（Windows 默认字体栈
  Consolas，未安装时依次尝试 Cascadia Mono/Code、JetBrains Mono、Fira Code、
  Source Code Pro、Courier New）、1.5 倍行高（21px）、顶部无额外内边距、
  4 空格 Tab；选区与当前行底色仍逐行贴合无间隙
- 代码编辑器按可视区虚拟化渲染：只为视口附近的行建立对象并缓存，滚出视口的行
  会被回收复用，超大文件也不会因逐行建模而 OOM
- 内置 25 种常见语言的默认高亮方案，支持通过 `set_highlight` / `reset_highlight`
  自定义，或读取 `%APPDATA%\Codev\highlight.json` 覆盖全局配色与语言规则
- 按后缀识别文本文件（txt/md/py/html/css/js/json/xml/csv 等）直接预览；不支持的
  格式先提示，并提供“以文本形式打开”和“以十六进制形式打开”两个按钮，打开后在
  预览区顶部持续说明当前为不支持的格式及打开方式。选定方式后才在后台读取前 64 KB。
- 文本预览上限为 8 MB，超出时在标题中提示。文件读取、解码和 Git 查询都在后台完成。
  当 HEAD 和工作区都是预览范围内的完整文本且有差异时，两侧按 Git 区段对齐并标出增删行。
  切换文件或项目后，迟到的结果不会覆盖当前文件。超过 4096 字节的单行按纯文本分段绘制，
  保留原文的换行、制表符和复制内容。
- 会话共用一个 Codev C++ 组件 `ChatPreview`，继承 AiPy 的 `MarkdownPreview`。
  组件接收分段的会话数据，复用 Markdown 排版、选择、复制和滚动。正文居中，最大宽度为 736 个逻辑像素，
  两侧各保留至少 18 个逻辑像素，滚动条贴右边缘。用户消息用自定义块包裹，浅灰色圆角背景
  靠右显示，最大宽度为正文区的 70%，无头像和尖角。AI 回复靠左显示。双方均支持
  Markdown 标题、段落、强调、行内代码、链接、列表、代码块、引用、表格和分隔线。
  每条消息独立解析，未闭合的代码块不会影响下一条消息。消息边界由分段数据确定，正文里的自定义标记不影响相邻消息。
  助手回复中的 `:codex-file-citation{path="C:/输出/演示文稿.pptx" purpose="output"}`
  显示为文件卡片，点击“打开”由系统默认程序打开本地文件。历史消息和实时回复共用此规则。
  用户图片从会话内嵌数据生成缩略图，靠右排列在正文上方。图片缺失时显示图片编号，
  不读取附件标签中的路径。选择题答案归入原回合的“已选择”记录。
  上下文压缩只在展开后显示“上下文已自动压缩”，压缩摘要不进入正文或复制内容。
- 每轮的进度说明、公开思考摘要和工具操作次数默认收起。点击灰色的“正在思考”或
  “用时”行即可展开或收起，最终回复始终可见。用时统计整个回合。只有耗时的记录
  不显示展开箭头。带箭头的标题按按钮响应，按住移动不会选中文字，移出标题再松开会取消点击。
  点击带箭头的活动分组可查看命令及其耗时、修改过的文件、集成名称
  或图片缩略图。短命令完整显示，长命令和多行脚本可展开为代码块，含常见凭据标记的
  行会隐藏敏感部分。工具查看的图片按回合归并，
  展开时才加载本地图片，缺失时显示文件名。聊天区最多缓存 24 张不同的缩略图，
  单张图片编码前的文件大小上限为 12 MiB。
  客户端 C++ 管理折叠开关、卡片样式、缩略图与链接分发，`PicturePanel` 复用 AiPy 的 `PhotoView`。
  脚本负责会话聚合、文件路径校验、读取应用允许的图片及调用系统默认程序。
- 展开工具组后，每次调用可以独立查看已记录的查询、脚本和文本结果。长结果默认只显示
  前 16 行或 1600 个字符，点击“显示全文”可展开。内容按纯文本显示。
- 会话从最新的完整回合开始加载，每页最多 20 轮。大型回合会提前分页。
  向上滚动接近顶部时，后台继续读取更早的记录，保持当前阅读位置，直到会话开头。
- 点击附件或操作记录中的缩略图可进入大图预览，支持滚轮缩放、拖动、适应窗口和原始大小。
  按 Esc 或点击关闭可返回原来的阅读位置。预览在点击时加载，长边上限为 8192 像素。
  网页、邮件链接和本地文件链接交给 Windows 默认程序打开。操作记录中的文件路径也可点击，
  相对路径以当前会话的工作目录为准。
- 支持会话切换、搜索过滤、新建会话和发送消息。运行中可随时停止，聊天区实时展示
  运行状态和流式回复内容。
- 设置页模型服务支持从本机 `opencode.json` 自动导入模型服务、新增/编辑/删除
  模型服务；点击“获取模型列表”后勾选要使用的模型，并持久化到
  `%APPDATA%\Codev\models.json`
- 聊天输入接入真实 Codex `app-server --stdio`（JSON-RPC 协议）：应用启动即建立
  常驻连接，连续消息复用同一个子进程；模型/Provider 或项目目录变化时自动重连；
  用户在界面切换模型后会立即写回 `~/.codex/config.toml` 并重建常驻连接，
  不必等到发送下一条消息；
  已有会话走 `thread/resume` 并继承该 thread 原有 `modelProvider`，新会话走
  `thread/start`；使用项目根目录作为 cwd，通过 `-c` 覆盖注入当前模型/Provider/
  Base URL/Token，同时不生成临时 profile；停止回合发送
  `turn/interrupt` 而不结束常驻进程，模型连接测试仍使用一次性临时进程；退出时
  终止常驻连接并清理 `runs`
- 输入框权限选择对齐 ChatGPT 桌面应用，并通过 Codex app-server 权限接口切换：
  请求批准（`:workspace` 沙盒、人工审批）、帮我批准（`:workspace` 沙盒、
  自动审查）、完全访问权限（`:danger-full-access` 沙盒、无需审批）；
  切换后立即调用 `thread/settings/update` 同步当前线程，并在每次 `turn/start`
  时携带权限覆盖参数
- 应用 logo 与 `codev.ico` 统一为主题蓝 `#2E7CF6`，界面不显示用户头像
- 所有功能图标使用 SVG 矢量图；右上角最小化/最大化/关闭与设置按钮使用
  AiPy 系统图标和窗口 `role`
- 聊天区支持跨消息拖选和复制，`Ctrl+A` 选取当前显示的整段会话。流式回复在底部自动跟随，
  向上翻阅时保留阅读位置。聊天区与文件预览均支持滚轮、双击选词和 `Ctrl+C` 复制。
- 自绘输入面板与工具栏，使用真实 `ui.Input` 接收搜索和消息输入
- 会话切换、搜索过滤、发送消息（回车 / 点击按钮）、窗口缩放与自绘标题栏
- 资源已精简，只保留当前图标与布局，全部打包进单文件
  `Codev.exe`，运行时不依赖 Python 或外部图片

## 目录

```
codev.py                    桌面入口（与 assets/ 同级，供 pcc 收集资源）
assets/                     SVG 图标、应用图标与 layouts/*.xml
src/main.py                 兼容入口与启动函数
src/common.py               通用常量、坐标换算、自绘适配与基础几何
src/app_base.py             基础窗口、控件装配与共享布局行为
src/app_app.py              页面路由与窗口级交互胶水（按菜单界面分发事件）
src/pages/chat/           聊天页模块
  chat_page.py            页面级命中/点击分发
  composer.py             输入区、输入状态与消息提交
  sessions.py             会话列表、搜索过滤与消息加载
  run_status.py           运行状态、流式事件与结束处理
  model_picker.py         模型/推理强度选择弹层
  access_popup.py         访问权限选择弹层
  history.py              消息预览、历史分页与链接打开
src/pages/files/          文件与 Git 文件预览模块
  file_page.py            视图按钮与页面级命中/点击分发
  file_preview.py         预览区背景、提示条与占位绘制
  file_editor.py          编辑视图、高亮配置与视图模式切换
  file_tree.py            文件树状态、节点加载、选择与展开
  file_io.py              文件读取任务池与异步结果应用
  file_tips.py            视图按钮提示与悬浮延迟显示
  file_media.py           图片、视频与 SVG 内嵌预览
  tree_actions.py         文件树右键菜单、重命名与删除
src/pages/git/git_page.py Git 页源代码管理交互
src/pages/model/          模型服务与设置页模块
  model_paint.py          供应商/模型卡片与状态绘制
  model_state.py          选择状态、模型标签与列表行命中
  model_modal.py          新增/编辑/删除弹窗与输入框同步
  model_test.py           模型连接测试
  model_refresh.py        获取模型列表流程
  model_actions.py        页面按钮动作分发
  model_menu.py           供应商右键菜单
  model_interaction.py    悬停、点击与滚轮交互
  settings_page.py        设置页分类导航
  model_geometry.py       Provider/模型配置页布局计算
src/pages/project/        项目切换与管理模块
  project_menu.py         项目下拉菜单
  project_drop.py         拖放确认弹窗
  project_state.py        项目列表维护、切换与状态应用
src/ui_utils.py             公共 UI 工具函数（卡片、胶囊、按钮、阴影、弹窗定位、预览适配）
src/ui_controls.py          页面共用弹窗与锚定菜单控制器
src/chat_render.py          聊天消息、工具调用和附件转换为 MarkdownPreview 块
src/file_helpers.py         文件类型、读取、Git 版本视图和预览辅助
src/theme.py                主题、语言高亮和项目设置配置
src/agent/                  本机 Codex 进程适配、远程请求与审批
src/pages/remote/           远程会话窗口、设备设置与授权
src/native/agentui/         AiPy 的 C++ 扩展，包含聊天、文件树、看图和托盘组件
src/native/gateway/         C++ 远程网关，负责设备鉴权、消息转发与模型共享，内嵌 frpc
src/source_control.py       Git 变更列表、暂存、提交与合并
src/codex_data.py           Codex 会话/项目扫描、文件树模型与 CLI 运行管理
src/model_store.py          LLM Provider/模型存储与 opencode 配置导入
tools/make_assets.py        生成主题蓝应用图标（仅开发期使用）
tests/test_core.py          核心逻辑单元测试（标准 Python + AiPy 运行时桩）
tests/check_agentclient.py  真实 exe 端到端验收（隔离夹具，不污染本机配置）
tests/check_remote.py       双桌面远程会话验收
build_dist.py               打包 ../dist/Codev.exe
```

源码导入约定：每个 `import` 单独一行，按标准库 / AiPy 平台库 / 项目内模块分组；
优先 `import 模块` 并通过 `模块.名称` 调用，少量符号使用短 `from 模块 import 名称`，
不使用星号导入、多行括号导入或长枚举导入。

## 构建与运行

Windows 构建需要 CMake 3.20 及以上、VS 2022 x64 C++ 工具链，以及 `../../AiPy` 工程的头文件、
打包脚本和已构建的配套运行库。`build_dist.py` 会先在 `build/native` 构建私有的
`agentui.pylib`，再由 pcc 链接进可执行文件。可用 `--output` 指定独立测试程序路径。
单机版的 CMake 入口 `src/native` 只构建 `agentui`，无需安装 Go 或下载 FRP。
远程版网关使用独立的 MinGW 构建目录，详见[多设备部署指南](../server/README.md#windows-构建)。

```powershell
# 直接打包（默认使用 ..\..\AiPy\build\pcc.exe）
D:\Software\miniconda3\python.exe build_dist.py

# 运行
..\dist\Codev.exe

# 核心逻辑单元测试
D:\Software\miniconda3\python.exe -m unittest discover -s tests -p "test_core.py" -v

# 完整验收：先重新打包，再启动真实 exe 执行全部交互与 Codex CLI 链路测试
D:\Software\miniconda3\python.exe tests\check_agentclient.py

# 跳过打包，直接验收已有 ../dist/Codev.exe
D:\Software\miniconda3\python.exe tests\check_agentclient.py --no-build
```

也可通过 `AIPY_PCC` 指定其他 `pcc.exe`。

## 交互

- 点击会话行：切换当前会话并更新标题栏与聊天内容；选中行显示主题蓝
- 点击左侧文件图标：在会话列表与文件目录树之间切换；点击目录行选中并折叠/展开，
  不切换右侧编辑器
- 点击文件树顶部的“切换项目”后选择目标目录，文件树和聊天历史会同步切换
- 点击文件节点：右侧全区域展示代码编辑器正文，支持滚轮滚动与选字复制
- 点击不支持的格式：按提示选择“以文本形式打开”或“以十六进制形式打开”，可随时切换
- 搜索框根据标题和最近用户消息筛选当前项目的会话
- 输入框输入：发送按钮由灰色禁用变为主题蓝；回车或点击“发送”调用 Codex CLI；
  运行期间按钮变红，点击可停止并清理子进程树
- 点击左侧栏左下角的设置图标：管理模型服务、获取并勾选要使用的模型
- 工具栏图标：表情插入、剪切清空、文件/语音等提示反馈
- 聊天区与文件预览：滚轮滚动；拖选/双击选词、`Ctrl+A` 全选、`Ctrl+C` 复制
- 右上角：最小化、最大化、关闭（使用 AiPy 原生 Button role 与系统图标）

## 验收

验收脚本会先做资源/源码契约与打包资源清单检查，再使用仓库根目录 `.tmp/` 下的
隔离夹具启动真实 `../dist/Codev.exe`，覆盖系统边框与贴顶命中、透明参数、
会话列表/搜索/新建/复制/滚动、模型导入与 CRUD、测试连接、Codex app-server
流式回复与状态展示/`thread/resume` 继承 provider/停止与强制停止链路、文件树项目切换与自动折叠、代码编辑器多语言高亮/
虚拟化滚动/行距/复制/窗口拉伸重绘、不支持格式的文本与十六进制打开，以及退出后
临时 runs 与 fake Codex 子进程清理。脚本不落盘截图，正常或失败都会清理
自己的夹具目录。

## 模型与 Codex CLI

- `models.json` 保存 Provider（名称、Base URL、API Key、wire API）与模型列表；
  启动时若没有配置会尝试导入本机 opencode 配置，但不会擅自覆盖当前模型
- 启动时读取本机 `~/.codex/config.toml` 的 `model` / `model_provider`；当该选择
  发生变化时同步为 Codev 当前模型（按 Base URL 与模型 ID 匹配已有 Provider），
  之后在 Codev 内切换模型会持久化并写回 `~/.codex/config.toml`，不会被旧配置反复覆盖
- 在 Codev 内切换模型后立即更新本机 `~/.codex/config.toml` 的顶层 `model`、
  `model_provider` 与对应 `[model_providers.<id>]` 的 `name` / `base_url` /
  `wire_api` / `requires_openai_auth` / `experimental_bearer_token`，保留文件中的
  其他配置与注释；同时立即重建常驻 `app-server` 连接，不必等到发消息
  （运行中的回合结束后再立即重建，避免打断当前回复）
- Codex 的 `configWarning` 与已知本机诊断警告（如 `config.toml` 中已弃用配置项、
  自定义模型缺少内置元数据）不进入运行警告，也不会在聊天完成后作为 toast 弹出
- 聊天运行通过 `codex -c ... app-server --stdio` 的 `-c` 覆盖注入 Provider 名称、
  Base URL、wire API、Bearer Token 与模型；除同步写入 `config.toml` 外，`-c`
  覆盖仍保留，用于确保已有会话恢复和单次运行使用当前选择，不生成临时 profile，
  `runs/` 目录在运行结束/停止/退出后清理
- 聊天连接在 Codev 启动时建立并保持常驻：连续消息复用同一子进程，只按
  会话切换 `thread/resume` / `thread/start`；模型、Provider、Base URL/Token 或
  项目目录变化时重建连接（界面切换模型会立即触发重建）；停止当前回合通过
  `turn/interrupt` 中断而不杀死进程；模型连接测试使用独立的短生命周期进程，
  避免打断聊天连接；退出时终止常驻连接
- 已有 Codex 会话通过 `thread/resume` 恢复上下文，`modelProvider` 必须沿用该
  thread 原有的 provider（`session_meta.model_provider`），否则 Codex app-server
  会返回 `-32600 Cannot change this thread's model provider on resume`；模型本身
  可使用当前选择，并通过 `-c model_providers.<原 provider>.base_url=...` 注入
  当前配置。新会话通过 `thread/start` 启动，连接测试使用 `thread/start` +
  `ephemeral: true`；运行目录使用当前会话/项目对应根目录作为 cwd
- 发送消息后聊天区立即显示右对齐的用户消息与运行状态，随后按
  `item/agentMessage/delta` 增量实时渲染 AI 回复（直接 Markdown 渲染、无气泡）；
  `turn/completed` 后以最终消息与 rollout 记录收尾
- 入口、会话目录与临时目录可通过 `AGENTCLIENT_CODEX_HOME`、
  `AGENTCLIENT_TEMP_DIR`、`AGENTCLIENT_DATA_DIR`、`AGENTCLIENT_OPENCODE_CONFIG`
  环境变量覆盖，便于隔离测试

## 窗口与透明

- 窗口沿用 AiPy 原生系统边框（`system_frame = False` 只隐藏系统标题栏），
  四边缩放、投影与贴边吸附由系统负责，不手动实现边界拉伸
- 顶部标题栏与左侧边栏空白区域支持拖动窗口
- 顶部栏、左侧栏以及右/下 4px 边缘为半透明：底层由 DWM Acrylic 模糊背景，
  着色色与透明度由 `src/common.py` 里的 `CHROME_BG` 控制（ARGB `#8CFBF8F8`，
  主色 `#FBF8F8`，55% 不透明）
- 会话列表、聊天区与输入面板保持不透明，透明只作用于顶部/侧栏/边缘区域
- hover 背景使用半透明灰色，黑色/白色桌面背景下都保持柔和过渡

## 代码高亮配置

主题优先读取 `%APPDATA%\Codev\theme.json`，不存在时兼容读取旧版
`highlight.json`。可用 `extends` 继承内置主题（如 `vscode-light`）或
`%APPDATA%\Codev\themes/<name>.json` 中的自定义主题；`languages` 里的
`base` 表示继承某个内置语言的关键字、符号与配色：

```json
{
  "name": "My Theme",
  "extends": "vscode-light",
  "colors": {
    "editor_background": "#FFFFFF",
    "keyword": "#D73A49",
    "string": "#0A3069",
    "comment": "#6E7781",
    "selection": "#ADD6FF",
    "active_line": "#F7F7F7"
  },
  "languages": {
    "myLang": {
      "base": "python",
      "keywords": ["myword"],
      "colors": {"keyword": "#CF222E"}
    }
  }
}
```

## 临时文件约定

- 调试截图、探针脚本、补丁草稿与测试夹具统一放在仓库根目录 `.tmp/`（或
  `.tmp_*`），根目录 `.gitignore` 已忽略这些路径，避免误提交
- 验收脚本的夹具目录为 `.tmp/codev_check_<pid>`，在 `finally` 中自动删除；
  截图与探针使用后应及时清理
