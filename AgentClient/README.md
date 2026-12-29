# AgentClient

基于 AiPy 的微信风格桌面客户端。界面控件保持 1 倍设计尺寸，默认窗口只放大
宽高到 1080×760 客户区：

- 左侧导航栏、搜索框、原生 `ListView` 会话列表与选中态；会话来自本机 Codex
  CLI 的 `~/.codex/sessions`，行内仅显示标题与最近用户消息，不显示头像、时间
- 左侧导航从上到下为文件、会话、模型图标：未选中时是空心描边中性灰 `#34363A`，
  选中时以主题蓝 `#2E7CF6` 填充并保留同色描边（轮廓粗细与未选中一致）；
  底部设置图标保持空心中性灰，无底色且水平居中
- 点击文件图标后，中间切换为 AiPy 原生 `TreeView` 文件目录树，支持节点选中、
  展开/折叠，并像 VS Code 一样把多层单目录链自动压缩成一个节点；文件模式下
  不显示属于会话列表的搜索框与加号栏
- 文件树行高收紧，左右两侧保留内边距；目录节点不显示文件夹图标，名称紧贴折叠
  箭头（箭头即目录图标）；文件节点继续显示矢量文件图标
- 文件页顶部显示当前项目。点击“切换项目”查看名称、路径和当前标记，选中其他项目后切换。
  点击菜单外部、按 Esc 或重选当前项目会保留文件树和预览
- 点击“切换项目”右侧的“＋”选择文件夹，或将文件夹拖入主窗口并确认。
  同时拖入多个文件夹时会一起添加并打开第一个。手动添加的目录和上次选择保存在
  `%APPDATA%\AgentClient\projects.json`，没有会话的新项目也能在重启后继续使用
- 会话列表和搜索按项目根目录筛选。第一次打开项目会选中最近的会话，没有历史时显示新会话。
  在同一窗口中切回项目时恢复之前的会话和未发送的草稿。运行中的会话需完成或停止后再切换
- 点击目录只折叠/展开，不在右侧展示预览
- 点击文件时右侧直接切换为铺满整个右侧内容区的 AiPy 原生 `CodeEditor`：没有
  卡片、圆角或描边，也没有标题、文件大小等信息栏；白底满铺，采用参考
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
  自定义，或读取 `%APPDATA%\AgentClient\highlight.json` 覆盖全局配色与语言规则
- 按后缀识别文本文件（txt/md/py/html/css/js/json/xml/csv 等）直接预览；不支持的
  格式先提示，并提供“以文本形式打开”和“以十六进制形式打开”两个按钮，打开后在
  预览区顶部持续说明当前为不支持的格式及打开方式。选定方式后才在后台读取前 64 KB。
- 文本预览上限为 8 MB，超出时在标题中提示。文件读取、解码和 Git 查询都在后台完成。
  当 HEAD 和工作区都是预览范围内的完整文本且有差异时，两侧按 Git 区段对齐并标出增删行。
  切换文件或项目后，迟到的结果不会覆盖当前文件。超过 4096 字节的单行按纯文本分段绘制，
  保留原文的换行、制表符和复制内容。
- 整段会话共用一个 AiPy 原生 `MarkdownPreview`。正文居中，最大宽度为 736 个逻辑像素，
  两侧各保留至少 18 个逻辑像素，滚动条贴右边缘。用户消息用自定义块包裹，浅灰色圆角背景
  靠右显示，最大宽度为正文区的 70%，无头像和尖角。AI 回复靠左显示。双方均支持
  Markdown 标题、段落、强调、行内代码、链接、列表、代码块、引用、表格和分隔线。
  每条消息独立解析，未闭合的代码块不会影响下一条消息。显示用的块标记不写入会话记录。
  助手回复中的 `:codex-file-citation{path="C:/输出/演示文稿.pptx" purpose="output"}`
  显示为文件卡片，点击“打开”由系统默认程序打开本地文件。历史消息和实时回复共用此规则。
  用户图片从会话内嵌数据生成缩略图，靠右排列在正文上方。图片缺失时显示图片编号，
  不读取附件标签中的路径。选择题答案归入原回合的“已选择”记录。
  上下文压缩只在展开后显示“上下文已自动压缩”，压缩摘要不进入正文或复制内容。
- 每轮的进度说明、公开思考摘要和工具操作次数默认收起。点击灰色的“正在思考”或
  “用时”行即可展开或收起，最终回复始终可见。用时统计整个回合。只有耗时的记录
  不显示展开箭头。点击带箭头的活动分组可查看命令及其耗时、修改过的文件、集成名称
  或图片缩略图。短命令完整显示，长命令和多行脚本可展开为代码块，含常见凭据标记的
  行会隐藏敏感部分。工具查看的图片按回合归并，
  展开时才加载本地图片，缺失时显示文件名。聊天区最多缓存 24 张不同的缩略图，
  单张图片编码前的文件大小上限为 12 MiB。
  折叠使用预览的自定义格式和链接回调，缩略图和图标通过 `image_sources` 提供。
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
- 模型配置页支持从本机 `opencode.json` 自动导入 Provider/模型、手动增删改
  LLM Provider 与模型、设为当前模型、测试连接，并持久化到
  `%APPDATA%\AgentClient\models.json`
- 聊天输入接入真实 Codex `app-server --stdio`（JSON-RPC 协议）：应用启动即建立
  常驻连接，连续消息复用同一个子进程；模型/Provider 或项目目录变化时自动重连；
  已有会话走 `thread/resume` 并继承该 thread 原有 `modelProvider`，新会话走
  `thread/start`；使用项目根目录作为 cwd，通过 `-c` 覆盖注入当前模型/Provider/
  Base URL/Token，不修改本机 `config.toml`、不生成临时 profile；停止回合发送
  `turn/interrupt` 而不结束常驻进程，模型连接测试仍使用一次性临时进程；退出时
  终止常驻连接并清理 `runs`
- 应用 logo 与 `agentclient.ico` 统一为主题蓝 `#2E7CF6`；仅保留用户头像位图，
  未使用的 AI 头像资源已删除
- 所有功能图标使用 SVG 矢量图；右上角最小化/最大化/关闭与设置按钮使用
  AiPy 系统图标和窗口 `role`
- 聊天区支持跨消息拖选和复制，`Ctrl+A` 选取当前显示的整段会话。流式回复在底部自动跟随，
  向上翻阅时保留阅读位置。聊天区与文件预览均支持滚轮、双击选词和 `Ctrl+C` 复制。
- 自绘输入面板与工具栏，使用真实 `ui.Input` 接收搜索和消息输入
- 会话切换、搜索过滤、发送消息（回车 / 点击按钮）、窗口缩放与自绘标题栏
- 资源已精简，只保留当前图标、头像与布局；全部打包进单文件
  `AgentClient.exe`，运行时不依赖 Python 或外部图片

## 目录

```
agentclient.py              入口（与 assets/ 同级，供 pcc 收集资源）
assets/                     头像、SVG 图标、应用图标与 layouts/*.xml
src/main.py                 窗口装配、界面状态、自绘、主题与文件预览逻辑
src/codex_data.py           Codex 会话/项目扫描、文件树模型与 CLI 运行管理
src/model_store.py          LLM Provider/模型存储与 opencode 配置导入
tools/make_assets.py        生成主题蓝应用图标/头像（仅开发期使用）
tests/test_core.py          核心逻辑单元测试（标准 Python + AiPy 运行时桩）
tests/check_agentclient.py  真实 exe 端到端验收（隔离夹具，不污染本机配置）
build_dist.py               打包 dist/AgentClient.exe
```

## 构建与运行

```powershell
# 直接打包（默认使用 ..\AiPy\build\pcc.exe）
D:\Software\miniconda3\python.exe build_dist.py

# 运行
.\dist\AgentClient.exe

# 核心逻辑单元测试
D:\Software\miniconda3\python.exe -m unittest tests.test_core -v

# 完整验收：先重新打包，再启动真实 exe 执行全部交互与 Codex CLI 链路测试
D:\Software\miniconda3\python.exe tests\check_agentclient.py

# 跳过打包，直接验收已有 dist/AgentClient.exe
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
- 点击左侧模型图标：管理 Provider/模型、导入 opencode 配置、设为当前模型并测试连接
- 工具栏图标：表情插入、剪切清空、文件/语音等提示反馈
- 聊天区与文件预览：滚轮滚动；拖选/双击选词、`Ctrl+A` 全选、`Ctrl+C` 复制
- 右上角：最小化、最大化、关闭（使用 AiPy 原生 Button role 与系统图标）

## 验收

验收脚本会先做资源/源码契约与打包资源清单检查，再使用仓库根目录 `.tmp/` 下的
隔离夹具启动真实 `dist/AgentClient.exe`，覆盖系统边框与贴顶命中、透明参数、
会话列表/搜索/新建/复制/滚动、模型导入与 CRUD、测试连接、Codex app-server
流式回复与状态展示/`thread/resume` 继承 provider/停止与强制停止链路、文件树项目切换与自动折叠、代码编辑器多语言高亮/
虚拟化滚动/行距/复制/窗口拉伸重绘、不支持格式的文本与十六进制打开，以及退出后
临时 runs 与 fake Codex 子进程清理。脚本不落盘截图，正常或失败都会清理
自己的夹具目录。

## 模型与 Codex CLI

- `models.json` 保存 Provider（名称、Base URL、API Key、wire API）与模型列表；
  启动时若没有配置会尝试导入本机 opencode 配置，但不会擅自覆盖当前模型
- 选择当前模型后，聊天运行通过 `codex -c ... app-server --stdio` 的 `-c` 覆盖
  注入 Provider 名称、Base URL、wire API、Bearer Token 与模型；不改本机配置、
  不写临时 profile，`runs/` 目录在运行结束/停止/退出后清理
- 聊天连接在 AgentClient 启动时建立并保持常驻：连续消息复用同一子进程，只按
  会话切换 `thread/resume` / `thread/start`；模型、Provider、Base URL/Token 或
  项目目录变化时重建连接；停止当前回合通过 `turn/interrupt` 中断而不杀死进程；
  模型连接测试使用独立的短生命周期进程，避免打断聊天连接；退出时终止常驻连接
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
  着色色与透明度由 `src/main.py` 里的 `CHROME_BG` 控制（ARGB `#8CFBF8F8`，
  主色 `#FBF8F8`，55% 不透明）
- 会话列表、聊天区与输入面板保持不透明，透明只作用于顶部/侧栏/边缘区域
- hover 背景使用半透明灰色，黑色/白色桌面背景下都保持柔和过渡

## 代码高亮配置

主题优先读取 `%APPDATA%\AgentClient\theme.json`，不存在时兼容读取旧版
`highlight.json`。可用 `extends` 继承内置主题（如 `vscode-light`）或
`%APPDATA%\AgentClient\themes/<name>.json` 中的自定义主题；`languages` 里的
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
- 验收脚本的夹具目录为 `.tmp/agentclient_check_<pid>`，在 `finally` 中自动删除；
  截图与探针使用后应及时清理
