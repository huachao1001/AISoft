# Codev 多设备预览版

## 组件和访问边界

- **Codev.exe** 使用 AiPy 显示本地与远程会话。登录后，执行端可以收起到托盘，继续管理本机 Codex CLI。只启动网关无法执行 Codex 任务。
- **codev-gateway.exe** 是随桌面安装的 C++ 网关。它通过进程管道连接界面，校验授权，提供文件预览与模型代理。内置 FRP 客户端。
- **codev-server** 是独立部署的 C++ 账号与消息服务。它用 SQLite 管理登录，转发已加密的聊天消息，并在启用模型通道时运行内嵌 FRP 服务端。公网机器无需安装 AiPy、Codex 或提供模型密钥。
- **web/** 是手机和桌面浏览器的同源 Web 客户端。浏览器只扮演控制端，支持会话历史、流式聊天、停止、审批、模型选择、只读文件和 Git 状态。手机端无需安装 FRP。
- **protocol/frp/** 通过 Go Modules 锁定上游 FRP v0.65.0 源码。CMake 分别用 Go 的 c-archive 构建客户端和服务端静态库，经 C ABI 链接进网关和服务器。无需部署、启动或配置单独的 frpc / frps 程序。Go 仅在构建时使用。

第一版聊天使用 HTTPS/WSS。共享模型请求在两台电脑间优先使用 XTCP，打洞超时约 1.5 秒后回退到 STCP。两种路径都需要两端保持已登录且在线。模型请求和聊天都用逐设备配对密钥保护。公网服务只保存账号、设备、令牌摘要和有效期，不持久化会话内容。可见元数据包括设备名称、在线状态、通信端点和流量大小。必须信任提供网页和处理账号密码的服务器及其管理员。

## Windows 构建

桌面端沿用仓库中的 AiPy SDK、pcc 及 VS 2022。网关和服务端使用 Go 1.24 以上、MinGW-w64、Ninja、CMake 3.22 以上、OpenSSL 3、SQLite 3.38 以上。已在 Go 1.25、MinGW-w64 GCC 15 上构建。初次构建要能访问 Go 模块代理和 GitHub，头文件和模块会校验摘要。在 `Codev/` 目录运行以下 PowerShell 命令。

~~~powershell
.\build_windows.ps1
~~~

可传入 -Mingw 和 -Python 指定工具位置。保留 `dist/remote` 和 `server/dist` 中各自的全部文件，包括运行库。原有单机版可以继续使用。不要把测试用数据库、真实模型配置、临时构建目录打包到公网镜像。

构建完成后运行 `python tools/package_remote.py`，生成桌面发布包 `dist/Codev-Remote-win64.zip` 和公网部署源码包 `server/dist/CodevServer-deploy.zip`。部署包仅包含服务端、手机网页和服务端需要的共享源码。

桌面原生代码分为 `client/src/native/agentui` 和 `client/src/native/gateway`。前者由单机版构建脚本使用 VS 2022 编译。后者与公网服务复用 `protocol/CMakeLists.txt` 中的协议库和 FRP 静态链接配置。`server/CMakeLists.txt` 只生成公网服务，根目录的 `CMakeLists.txt` 联合构建网关和服务端。

开发时可在 `Codev/` 下分别编译。以下命令假设 MinGW-w64、Ninja 和 Go 已加入 PATH。单独编译网关只需要网关源码与 `protocol/`，无需 AiPy 和 SQLite。

~~~powershell
cmake -G Ninja -S client/src/native/gateway -B client/build/gateway -DCMAKE_BUILD_TYPE=Release
cmake --build client/build/gateway
cmake -G Ninja -S server -B build/server -DCMAKE_BUILD_TYPE=Release
cmake --build build/server
~~~

## 公网安装

在具有公网地址的 Linux 主机上准备域名和 Docker Compose。DNS 应直接指向服务器，FRP 的 TCP 端口需要能直达。HTTPS 可由示例中的 Caddy 自动获取证书。放行 TCP 80、443 和 7000，保持 8270 只监听回环。使用已有反向代理时可以只运行 server，并把 HTTPS 和 WebSocket 转发到 127.0.0.1 的 8270 端口。代理应覆盖 X-Real-IP 为连接的实际来源。

部署只需要 `Codev/` 下的 `server/`、`protocol/` 和 `web/`，请保留三个目录的相对位置。从源码或部署包中的 `server/` 目录执行以下命令。替换示例域名和用户名，交互输入 12 至 256 字节的独立强密码。

~~~sh
export CODEV_DOMAIN=codev.example.com
docker compose build server
docker compose run --rm server add /data/accounts.db owner
docker compose up -d
docker compose run --rm server list /data/accounts.db owner
~~~

Compose 项目名保留为 `codevserver`，沿用原有数据卷。若之前通过 `-p` 指定了其他项目名，请继续使用原项目名。使用 Linux host 网络，数据卷 accounts 保存数据库，certificates 保存 Caddy 数据。服务端账号由管理员开通，没有公开注册接口。反向代理以外的原生服务始终绑定回环，原生服务参数中的 ORIGIN 必须与浏览器访问的源一致，无末尾斜杠。服务启动时设置 CODEV_FRP_PORT 开启内嵌 frps，CODEV_FRP_BIND 默认是 127.0.0.1，示例 Compose 将它设为 0.0.0.0。未启用 FRP 时仍可以聊天。

只在本机验证时，可在 `Codev/` 目录用下列 PowerShell 命令。无需域名或 Docker。此时网页也只能从同一台电脑访问。

~~~powershell
$server = ".\server\dist\codev-server.exe"
$db = "$env:LOCALAPPDATA\codev-preview.db"
& $server add $db owner
$env:CODEV_FRP_PORT = "7000"
& $server serve $db 8270 http://127.0.0.1:8270 .\web
~~~

## 登录并连接电脑

1. 在 A、B 两台电脑上启动远程版 Codev，点击 Git 下方的远程图标，再点设备列表底部的「服务器账号」。填写同一台公网服务器的 HTTPS 地址、同一账号和密码。设备名默认取本机计算机名，可改为别名。本机测试可填 http://127.0.0.1:8270 。登录后服务器实时推送同一账号的在线设备。发现设备无需配对，访问项目仍需授权，无需向目标电脑重复登录。
2. 在 A 的设备列表底部选择「设备授权」，复制顶部的本机 ID。请核对服务器随机分配的完整 ID。计算机名、别名和系统图标仅供辨认，不能作为授权依据。桌面端每次连接时上报当前计算机名和系统，浏览器只上报推断的系统类型。服务器只在连接期间保留这些附加信息，登录时填写的设备名则随设备记录保存。
3. 在执行电脑 B 的文件页选择要共享的项目，回到「设备授权」。输入 A 的设备 ID，核对目录及共享项目名称。第三栏默认为 read，仅能查看。需要对话时填写 read,run。点击「授权项目」，将第二栏的配对密钥经可信的独立渠道交给 A。不要把密钥发到聊天或工单。
4. A 在「设备授权」中填写 B 的 ID，最下栏填配对密钥，点击「接收密钥」。等待配置生效后点 Git 下方的远程图标，在中间栏选择 B，点击右侧共享项目，即可打开已有会话或新建会话。
5. 手机上打开同一 HTTPS 地址，登录后复制当前客户端 ID。B 为这个 ID 单独授权。手机选择 B，输入 B 给手机的配对密钥。建议先用 read 确认项目，再开放执行权限。浏览器令牌存于当前标签页的 sessionStorage，配对密钥只留在页面内存中。刷新需重新输入密钥。重新登录会得到新的设备 ID。

对每台对端设备，授权操作会整体替换其权限和项目列表。已配对设备可以反向授权，各自的权限独立。多个项目使用下方命令行授权。重新授权同一个已配对 ID 时沿用当前密钥。发现泄露请先撤销，再重新配对。

| 权限 | 范围 |
|---|---|
| read | 授权项目中的聊天历史、活动回合与可选模型名称 |
| run | 在授权项目发起任务、向运行中的会话发消息、停止当前任务，要求 read |
| approve | 回答当前会话的审批请求，首次有效答复生效，要求 read,run |
| files | 只读目录与小型文本文件，要求 read |
| git | 仓库根目录的 Git 状态，要求 read |
| model | 调用该机共享的模型列表和推理 API，可单独授予 |

**run 属于高权限授权。** 远程提交使用执行端的工作区权限和人工审批策略，允许 Codex 在项目内读写、运行工具并可能产生模型费用。files 和 git 只控制专用浏览接口。请使用隔离账号和专门的项目目录，确保执行环境本身具备合适的沙盒策略。read 包含授权项目已有会话内容。授予 approve 的设备可以单次批准工作区之外的操作，未经批准的额外权限默认拒绝，待审批超时 120 秒。原始 Codex RPC、任意端口和服务商密钥都不提供远程读取接口。

## 同一会话，多端收发

各端独立登录并完成项目授权。打开同一会话后，所有有运行权限的客户端都可直接发送消息和停止当前任务。执行电脑也可以点击「远程图标 → 本机 → 查看当前会话」。聊天消息和模型输出中不显示发送设备。执行端在内部根据已鉴权的连接记录消息来源。

- 每台执行电脑同时运行一个 Codex 回合。多个客户端同时发送时，执行端按收到的顺序提交。已开始的回合使用 Codex app-server 的 `turn/steer`，每条请求绑定当前线程与回合 ID。需要支持该方法的 Codex 版本。其他项目、不同会话及不匹配的显式模型不会被合并。
- 每回合最多接收 64 条补充指令，合计最多 128000 字符，单条最多 32000 字符。只允许向工作区沙盒、按需人工审批的任务追加远程指令。回合结束时尚未送达的消息会标记为未发送或结果未知，不会自动重发到下一回合。
- 只读客户端可同步查看消息、模型执行状态和流式输出。首次订阅、重连和回合完成时同步完整状态。连续输出按约 60 毫秒合并后推送增量，发现序号缺口会重新订阅。
- 获得 `approve` 的客户端可以响应当前审批，执行电脑在会话页也可处理。多端同时提交时，仅第一份有效答复生效。其他客户端只能看到等待状态。无人获准审批时默认拒绝。

## 模型共享

### 使用桌面界面

先在服务器开启嵌入式 FRP，并在提供模型的电脑上用「设置 → 模型服务」添加供应商和模型。聊天用的上游需要兼容所用 Codex 版本的 API。当前 Codex 建议使用 Responses。两端登录同一服务器账号后，按以下步骤操作。

1. 在「在线设备」选中对方，点「设备授权」。只共享模型时，在一端选择「仅配对」，将第二栏的密钥私下交给另一端。另一端填写发起方的设备 ID 和密钥，点「接收密钥」。已配对可跳过此步。
2. 提供方 B 选中 A，在「允许对方调用」勾选本机模型，点「保存更改」。调整共享不会替换项目授权。保存时网关会短暂重连，建议避开运行中的调用。
3. 使用方 A 选中 B，在「接入本机聊天」勾选模型并保存。在本机聊天的模型菜单选带有「远程」和设备名的供应商，再选模型。可同时接入多个设备和供应商。反向调用时，两端交换角色重复第 2、3 步。
4. 停止共享或接入时，取消相应的勾选并保存。提供方撤权后，新请求会被拒绝。已选的远程模型不可用时，程序阻止发送，用户可以切回本机或另选模型。

真正的模型密钥只在提供方读取。使用方的网关自动选择本机回环端口，并按设备和来源生成临时访问令牌。聊天选择不会把远程凭据写进 `models.json` 或 `config.toml`。提供方和其上游会收到推理请求内容，可能包含代码及会话上下文。使用前请确认可信度和费用。共享模型权限独立于项目权限，授予模型权限不开放文件、Git 或任务执行。

### 手动配置单条本地 API

下面示例让 A 的本机 Codex 使用 B 上的模型。B 应已在「模型服务」保存供应商和模型。使用真实的供应商 ID 和模型 ID。两端分别在远程版目录打开 PowerShell。配置文件默认位于用户主目录的 .config\codev，使用 CODEV_DATA_DIR 时相应替换。授权和配置变更会使网关自动重连。

在 B 上执行以下命令。若已授予聊天权限并想保留它，grant 一并列出原有权限和项目，例如 read,run,model demo 。单独写 model 将保留模型调用，撤下原有项目授权。

~~~powershell
$cfg = "$HOME\.config\codev\remote.json"
.\codev-gateway.exe provider $cfg my-provider 18220 my-model
.\codev-gateway.exe grant $cfg A的完整设备ID model
~~~

在 A 上执行以下命令。accept 会从标准输入读入 B 给出的配对密钥，已完成该配对可跳过。consumer 打印一个仅供 A 本机使用的访问令牌。

~~~powershell
$cfg = "$HOME\.config\codev\remote.json"
.\codev-gateway.exe accept $cfg B的完整设备ID
.\codev-gateway.exe consumer $cfg B的完整设备ID 18123 18221
~~~

在 A 的「模型服务」新增供应商，Base URL 填 http://127.0.0.1:18123/v1 ，密钥填 consumer 打印的本地令牌。选择 my-model。18220 是 B 的模型网关，18221 是 A 的私有隧道入口，18123 是 A 的 OpenAI 兼容 API，三个地址均只绑定回环。实际 API 密钥从 B 本机 models.json 读取。更换上游地址后重新运行 provider。使用兼容的 Responses 或 Chat Completions 上游，此版不做两种协议之间的转换。支持 GET /v1/models 和 POST /v1/responses、/v1/chat/completions 及 SSE。模型请求体上限 3 MiB。手动 provider 和 consumer 各保留一条配置。多来源请统一使用桌面界面管理，避免对同一设备混用两套配置。

FRP 服务地址取自 Codev 登录域名，端口由服务端通知。通过已认证连接发放临时隧道票据。FRP 注册仅支持指定的私有代理类型和本设备的命名空间。代理和访问端名称根据设备 ID 自动生成。无需另存 FRP 密码或 TOML。默认使用 FRP 的 STUN 服务进行打洞，可在两端 remote.json 顶层配置 stun 为自有 STUN 地址（主机名加端口）。有隐私或网络限制时两端设置 relayOnly 为 true，只走中继。需要强制直连时两端设置 directOnly 为 true，直连失败即报错。两者不可同时启用。

## 撤权、退出和排查

- 暂停本机服务可点「停止共享」。共享打开时关闭窗口会进入系统托盘，单击图标恢复。任务在控制端退出后继续。停止共享后关闭主窗口会终止本机任务。
- 在执行端「设备授权」填对方 ID 后点击「撤销授权」，或运行 codev-gateway.exe revoke 配置路径 对方ID。该操作也会移除本机指向此设备的模型通道。配置文件更新后网关通常在一秒内重载。撤权不会自动撤回已提交的任务。
- 停止模型提供或消费，分别运行 codev-gateway.exe unshare 配置路径、codev-gateway.exe disconnect 配置路径。
- 管理员可用 docker compose run --rm server revoke /data/accounts.db owner 设备ID 撤销设备登录，现有连接定期复核。登录凭据有效期 30 天。桌面凭据过期时，停止共享，妥善移走旧 remote.json，重新登录和配对。网页「退出」会请求服务端注销。
- 请限制 remote.json、models.json、数据库目录的读写权限，仅授予对应操作系统用户。设备令牌、配对密钥和本地模型令牌保存在本机配置，不要提交到版本库。账号验证失败或模型源变化时检查配置。服务端日志只用于诊断连接，不包含聊天正文。
- 当前每台执行电脑串行执行一个回合。桌面和手机都能订阅活动回合。重连使用当前快照和执行端落盘历史，未引入离线队列。此版未实现跨账号邀请、Git 写入接口、模型计费额度、手机后台推送、独立无界面 Codex 守护程序。

## 命令行与测试

~~~powershell
$cfg = "$HOME\.config\codev\remote.json"
.\codev-gateway.exe login $cfg https://codev.example.com owner office
.\codev-gateway.exe project $cfg demo D:\work\demo
.\codev-gateway.exe grant $cfg 对方ID read,run,approve,files,git demo
~~~

在 `Codev/` 目录运行以下回归测试，需要 Node 22.13 以上、Python 和已构建的 Windows 包。使用临时账号、隔离的模拟 Codex 进程及模型接口，所有测试服务均在本机。

~~~powershell
node tests/remote/integration.mjs --desktop
node tests/remote/integration.mjs --desktop --xtcp
node tests/remote/integration.mjs --desktop --direct
node tests/remote/integration.mjs --models
node tests/remote/integration.mjs --models --direct
python client/tests/check_remote.py
~~~

前三个 Node 用例依次覆盖强制 STCP、打洞失败回退及强制 XTCP 直连。强制直连使用本地 STUN 测试夹具，可用 `CODEV_TEST_STUN_IP` 指定本机局域网 IPv4 地址。`--models` 额外验证三端多来源并发、模型权限及撤权。双桌面用例覆盖主窗口打开项目、两端向同一回合发送指令、跨回合续聊、托盘运行和新建会话。把环境变量 `CODEV_TEST_CODEX_EXE` 指向本机 codex.exe 后再运行 `check_remote.py`，将改为通过两个原生窗口互相授权模型并用真实 Codex 和本机模拟 Responses 服务验证双向调用。真实跨网连通性仍取决于部署域名、TLS、防火墙与两端 NAT。

如需验证手机网页，可用本机安装的 Chrome 运行以下触屏测试。Edge 用户可设置环境变量 CODEV_BROWSER 为 msedge。测试会创建临时浏览器配置，检查登录、配对、两轮对话、逐次审批、文件预览和退出。

~~~powershell
npm install --prefix build/browser --ignore-scripts --no-audit --no-fund playwright-core@1.56.1
$env:NODE_PATH = "$PWD\build\browser\node_modules"
node tests/remote/integration.mjs --desktop --browser
~~~
