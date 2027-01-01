cmake_minimum_required(VERSION 3.20)
project(AiPy LANGUAGES CXX)

# AiPy：Python 语义的 C++ 运行时。
#
# 定位是「一门语言的最小实现」：动态值、算术/比较/容器、字符串内建。
# 它**不认识任何界面**——没有窗口、没有控件、没有绘制。因此它可以
# 独立构建、独立链接、独立测试，也可以被任何宿主使用（GUI、命令行、
# 服务端）。PyUI 只是它众多可能的宿主之一。
#
# 这个项目能被单独拿走，证据是 `tests/test_standalone.cpp`：一个只链
# aipy 的程序，不碰任何 UI 头。

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(AIPY_BUILD_TESTS "Build AiPy unit tests" ON)

# 边界守护脚本用 Python 写（与 PyUI 侧同一套检查思路）。
# 只在跑测试时需要，运行期与分发产物都不需要。
#
# ── 为什么要问 conda，而不只是查 PATH ──
#
# 只装 conda、没跑过 `conda init` 的机器上，PATH 里只有 `condabin`——它提供
# `conda` 命令，不提供 `python`。于是 `find_program(python3 python)` 找不到
# 任何东西，报 `AIPY_PYTHON-NOTFOUND`，构建在打包 .pylib 那一步失败。
#
# 「PATH 上没有」不等于「机器上没有」。conda 的位置本来就在 PATH 上
# （`condabin`），所以用它问一次即可。
#
# 顺序很关键：先 PATH（用户显式激活的环境优先），再 conda（本机默认），
# 最后猜几个常见安装路径。这个顺序保证 `conda activate` 之后能覆盖掉
# 这里找到的那个。
find_program(AIPY_PYTHON NAMES python3 python
             HINTS ENV PYTHON
             DOC "跑 tools/check_no_ui.py 的解释器")

# AiZipKernel.dll 曾经在这里被记录成一个目录变量，供 `aipy_lib_os_dll`
# 拿它验证「脚本经 os.dll 真的能调到原生函数」。7-Zip 内核后来静态链进了
# `archive7z`（AiPy 自己的库），那个 DLL 不再存在——而那条测试验的签名规则
# 与 AiZip 无关，所以夹具改成项目内的 `tests/tools/dll_probe.cpp`（真共享库，
# 判据只依赖本项目构建）。这一段因此不再需要。

if(NOT AIPY_PYTHON)
  # 问 conda 要它自己的解释器。`conda run` 会激活 base 环境再执行，
  # 所以拿到的 python 是可用的（不是只有 exe 没有标准库的半成品）。
  find_program(AIPY_CONDA NAMES conda conda.bat)
  if(AIPY_CONDA)
    execute_process(
      COMMAND ${AIPY_CONDA} run python -c "import sys; print(sys.executable)"
      OUTPUT_VARIABLE AIPY_CONDA_PYTHON
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET
      RESULT_VARIABLE AIPY_CONDA_STATUS)
    if(AIPY_CONDA_STATUS EQUAL 0 AND EXISTS "${AIPY_CONDA_PYTHON}")
      set(AIPY_PYTHON "${AIPY_CONDA_PYTHON}")
      message(STATUS "AIPY_PYTHON: 取自 conda → ${AIPY_PYTHON}")
    endif()
  endif()
endif()

if(NOT AIPY_PYTHON)
  # 最后一招：conda / python.org 的默认安装位置。
  #
  # 写死路径很不优雅，但没有它就是「装了 Python 也编不过」，而失败信息
  # 是 `AIPY_PYTHON-NOTFOUND`——它不会告诉任何人「你的 python 在
  # D:\\Software\\miniconda3」。相比之下，猜几个路径的成本低得多。
  #
  # 用 $ENV{...} 与 ~ 而不是写死盘符：换台机器照样能猜中。
  foreach(candidate
      "$ENV{USERPROFILE}/miniconda3/python.exe"
      "$ENV{USERPROFILE}/anaconda3/python.exe"
      "$ENV{LOCALAPPDATA}/Programs/Python/Python312/python.exe"
      "$ENV{LOCALAPPDATA}/Programs/Python/Python311/python.exe"
      "D:/Software/miniconda3/python.exe"
      "C:/Software/miniconda3/python.exe"
      "C:/ProgramData/miniconda3/python.exe"
      "C:/ProgramData/anaconda3/python.exe")
    if(EXISTS "${candidate}")
      set(AIPY_PYTHON "${candidate}")
      message(STATUS "AIPY_PYTHON: 按常见安装路径找到 → ${AIPY_PYTHON}")
      break()
    endif()
  endforeach()
endif()

if(NOT AIPY_PYTHON)
  message(WARNING
    "找不到 Python：依赖它的测试（aipy_layers / aipy_standard / "
    "aipy_cross_obj / aipy_examples 等）会被跳过，.pylib 打包也会失败。\n"
    "  显式指定：cmake -DAIPY_PYTHON=<python.exe> ...\n"
    "  或用 conda：conda activate <env> 后重新 configure")
endif()

if(MSVC)
  # ── 只给 C / C++，不能用裸 add_compile_options ──
  #
  # 这几个是 `cl.exe` 的开关。裸写在 add_compile_options 里会一起进
  # `ASM_MASM` 的规则，而 `ml64` 对 `/Zc:__cplusplus` 的处理是把它当
  # `/Z` 的参数、然后**静默不产出 .obj**——编译报告「成功」，归档时才发现
  # 找不到那个文件（LNK1181）。实测：MSVC 2022 的 ml64 收到
  # `/Zc:__cplusplus` 时不报错、不写输出，退出码 0。
  #
  # sash 不是唯一的受害者：`/permissive-`、`/utf-8` 在 ml64 里只产生
  # A4018 警告，但那几个 `/Z*` 会被拆成合法的单字母选项。统一按语言挡住
  # 最省事，也最不会有下一个受害者。
  # 每一条各用一个生成器表达式：一条里的 `;` 会被当成列表分隔符，拼出来的
  # 参数就成了 `$<1:/utf-8`（实测报「无法打开源文件 $<1:/utf-8」）。
  foreach(_flag /utf-8 /W4 /permissive- /Zc:__cplusplus)
    add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:${_flag}>)
  endforeach()
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
  # 静态 CRT：宿主不需要装 VC 运行库。这与「产物体积优先」是同一件事。
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
  add_compile_options(-Wall -Wextra)
endif()

# ── 核心库 ──
#
# 两个库而不是一个：utf8 是「字符串按字符处理」的工具，语义上不属于
# 语言运行时，而是它依赖的地基。分开的好处是需要 UTF-8 工具而不需要
# Value 的宿主可以只链 base。
add_library(aipy_base STATIC src/utf8.cpp)
target_include_directories(aipy_base PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

add_library(aipy STATIC
  src/value.cpp
  src/builtins.cpp
  src/builtins_types.cpp
  src/builtins_containers.cpp
  src/builtins_keywords.cpp
  src/builtins_identity.cpp
  src/builtins_help.cpp
  src/strings.cpp
  src/bytecode.cpp
  # 从 C++ 反向调用脚本：`host::Env`（对齐 JNI 的 JNIEnv）。
  #
  # 它必须编进 aipy 而不是某个 pylib：反向调用的语义是**语言**的（类查找、
  # 描述符、方法绑定），不是某种具体能力。放进 pylib 会让「脚本能不能被
  # C++ 调用」取决于链接了哪些库。
  src/host.cpp
  # pylib 注册：靠节合并发现「已链接进来的扩展模块」。这里只有机制，
  # 没有任何具体能力（见 include/aipy/pylib.h 头部）。
  src/pylib.cpp
  # VM 按职责分文件：执行循环 / 算子 / 方法 / 命名 / 反汇编 / 热加载。
  # 执行循环刻意留在一个 switch 里（见 src/vm/machine.cpp 头部）。
  src/vm/machine.cpp
  src/vm/operators.cpp
  src/vm/methods.cpp
  src/vm/classes.cpp
  src/vm/names.cpp
  src/vm/disasm.cpp
  src/vm/state.cpp
)
target_include_directories(aipy PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(aipy PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(aipy PUBLIC aipy_base)

if(MSVC)
  # **分发出的静态库必须关 /GL**：/GL 产物里是 MSIL，链接期要调 c2.dll
  # 重新生成机器码。用户机器上只有 link.exe，开 /GL 等于让它在别人机器上
  # 链接失败。这一点与 PyUI 里对扩展库的要求是同一条。
  foreach(target aipy_base aipy)
    target_compile_options(${target} PRIVATE $<$<CONFIG:Release>:/GL->)
    target_link_options(${target} PRIVATE $<$<CONFIG:Release>:/LTCG:OFF>)
  endforeach()
endif()

# ── 独立性的活证据 ──
#
# 一个只链 aipy 的命令行程序。它证明了「这门语言不需要界面也能跑」，
# 同时也是一个可用的最小解释入口（读表达式、打印结果）。
add_executable(aipy_standalone tests/test_standalone.cpp)
target_link_libraries(aipy_standalone PRIVATE aipy)

# 跑一份字节码、把全局变量打成 JSON。语义对拍（tests/check_vm_semantics.py）
# 用它，日常调试也用它：`aipy_vm_dump app.bc` 直接看所有状态。
add_executable(aipy_vm_dump tools/aipy_vm_dump/main.cpp)
target_link_libraries(aipy_vm_dump PRIVATE aipy)

# 跑脚本、把 `print` 打到 stdout——「像 python 那样」。与 aipy_vm_dump
# 分开是因为两者的 stdout 含义不同（程序输出 vs 机器读的 JSON）。
add_executable(aipy_run tools/aipy_run/main.cpp)
target_link_libraries(aipy_run PRIVATE aipy)

# 打包成 exe 的执行端。它的**唯一**形态是静态库：`pcc --exe` 一律重链接，
# 从 `core.pylib` 里解出 `launcher.lib` 再拼字节码。
#
# 曾经还有一个 `aipy_app.exe`（纯脚本直接复制它，不用链接器）。取消它的
# 理由是**第三方库必然要链接**——既然交付目录里一定有一份能链的语言运行时，
# 就不该再维护第二个基座。代价是打包一定需要 link.exe，收益是 `dist/` 里
# 不再有两份同源的入口代码，也就没有「哪份在生效」这个问题。
#
# 刻意不是 GUI 子系统：控制台程序的 stdout 能直接重定向到文件，而
# `subsystem:windows` 的产物要额外 attach 到父控制台才看得见输出。
add_library(aipy_app_entry OBJECT
  tools/aipy_app/main.cpp
  tools/aipy_app/dpi_awareness.cpp)
target_link_libraries(aipy_app_entry PRIVATE aipy)
target_include_directories(aipy_app_entry PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/include)

add_library(aipy_launcher STATIC $<TARGET_OBJECTS:aipy_app_entry>)
if(MSVC)
  # 与 aipy / aipy_base 同一条理由：发布出去的东西必须 /GL-，
  # 否则链接期要 c2.dll，而用户机器上只有 link.exe。
  target_compile_options(aipy_app_entry PRIVATE $<$<CONFIG:Release>:/GL->)
  target_link_options(aipy_launcher PRIVATE $<$<CONFIG:Release>:/LTCG:OFF>)
endif()

# ── 编译器：脚本 → 字节码 → exe ──
#
# 这是 `tools/aipyic/*.py` 的 C++ 移植，也是**唯一**进 dist/ 的编译器。
# 用户机器上不该有 Python：凡「打包一个脚本」需要的步骤都必须能在没有任何
# 解释器的机器上跑完，所以这一步必须是二进制。
#
# 分目录是为了「一块职责一个目录」，而不是一个几百行的 main.cpp：
#   frontend  词法 / 语法 / AST
#   codegen   AST → 字节码
#   backend   二进制格式 / 打包 / 链接 / 进程
#   shell     命令行与反汇编
#
# 它**不链 aipy**：编译器在构建期跑，不需要 VM。链上会把整个运行时
# 拖进 pcc.exe，而它只用标准库。
add_executable(pcc
  tools/pcc/src/main.cpp
  tools/pcc/src/diagnostics.cpp
  tools/pcc/src/frontend/ast.cpp
  tools/pcc/src/frontend/lexer.cpp
  tools/pcc/src/frontend/parser.cpp
  tools/pcc/src/frontend/statements.cpp
  tools/pcc/src/frontend/expressions.cpp
  tools/pcc/src/codegen/emit.cpp
  tools/pcc/src/codegen/tables.cpp
  tools/pcc/src/codegen/scope.cpp
  tools/pcc/src/codegen/nested.cpp
  tools/pcc/src/codegen/module.cpp
  tools/pcc/src/codegen/statements.cpp
  tools/pcc/src/codegen/expressions.cpp
  tools/pcc/src/codegen/operators.cpp
  tools/pcc/src/backend/pack.cpp
  tools/pcc/src/backend/bundle.cpp
  tools/pcc/src/backend/fsutil.cpp
  tools/pcc/src/backend/process.cpp
  tools/pcc/src/backend/toolchain.cpp
  tools/pcc/src/backend/json.cpp
  tools/pcc/src/backend/zip.cpp
  tools/pcc/src/backend/inflate.cpp
  tools/pcc/src/backend/coff.cpp
  tools/pcc/src/backend/peimage.cpp
  tools/pcc/src/backend/pylib.cpp
  tools/pcc/src/backend/link.cpp
  tools/pcc/src/backend/resources.cpp
  tools/pcc/src/shell/disasm.cpp
  tools/pcc/src/shell/cli.cpp
)
target_include_directories(pcc PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/tools/pcc/include
  # 异常类清单（aipy/exceptions.h）必须与运行期共用同一份：编译器认的名字
  # 和 VM 认的名字分叉，症状是「编译通过、运行期 except 永远不匹配」。
  ${CMAKE_CURRENT_SOURCE_DIR}/include)

# 读 `.pylib` 需要解 deflate。用 7-Zip 的源码（`src/libs/archive/third_party/7z`），
# 而不是自己写 inflate：deflate 的位数与回溯拷贝是经典的正确性陷阱。
# 只有 pcc 需要它——VM 侧不解 ZIP。
#
# ── 为什么源码在 archive 库里，而不是顶层 third_party ──
#
# 7-Zip 是 `archive` 的源码依赖（pcc 只用它的 deflate 解码器，将来的
# `7z.pylib` 用它的完整内核）。核心 VM 不认识压缩，所以它不属于语言层。
# 这里只是把 `aipy_deflate` 从那个目录引出来链接。
add_subdirectory(src/libs/archive/third_party/7z)
target_link_libraries(pcc PRIVATE aipy_deflate)

# ── 布局编译器 ──
#
# 布局 XML 在**构建期**编译成二进制，运行期只读二进制。理由见
# `tools/layoutc/include/layoutc/format.h` 的文件头：XML 里那些「猜」的事
# （别名、数字与布尔、简写展开）全是编译期的决定，而它们错的时候症状最差
# ——打包成功、界面也出来，只是某一块不对。
#
# 两个入口共用同一份编译器代码，不是靠 `pcc` 去 spawn 一个兄弟 exe：
#
#     pcc --exe app.py app.exe        自动编译 assets/*.xml 再嵌进产物
#     layoutc assets/main.xml main.bin 单独编译，可 dump 出来肉眼比对
#
# 静态链接同一份 .obj 而不是「按路径找 layoutc.exe」：后者要决定「在构建
# 目录、dist 目录、被挪走时分别去哪里找」，而每一种都是一类新的失败模式
# （找不到时报什么、报告里怎么写）。这些都与「布局能不能编译」无关。
#
# 这个库只依赖标准库（与 pcc 同一条约束）：它在构建期跑，不需要 VM。
add_library(aipy_layoutc STATIC
  tools/layoutc/src/compiler.cpp
  tools/layoutc/src/vocabulary.cpp
)
target_include_directories(aipy_layoutc PUBLIC tools/layoutc/include)
if(MSVC)
  # 与 aipy 同一条理由（铁律四）：/GL 的产物要 c2.dll 才能链接，而它会被
  # 链进 pcc、pcc 又被拷进 dist/。关掉只是为了与其余产物保持一致。
  target_compile_options(aipy_layoutc PRIVATE $<$<CONFIG:Release>:/GL->)
  target_link_options(aipy_layoutc PRIVATE $<$<CONFIG:Release>:/LTCG:OFF>)
endif()
target_link_libraries(pcc PRIVATE aipy_layoutc)

# 可独立运行的布局编译器。存在的理由见
# `tools/layoutc/src/main.cpp` 的文件头：让「XML 在运行期不存在」这件事
# 有一个能看见、能验证的工具，而不是只在 pcc 内部偷偷发生。
add_executable(layoutc tools/layoutc/src/main.cpp)
target_link_libraries(layoutc PRIVATE aipy_layoutc)
if(MSVC)
  target_compile_options(layoutc PRIVATE $<$<CONFIG:Release>:/GL->)
  target_link_options(layoutc PRIVATE $<$<CONFIG:Release>:/LTCG:OFF>)
endif()

if(WIN32)
  # 读 Windows SDK 的安装位置（注册表 KitsRoot10）。advapi32 是 RegOpenKeyExW
  # 所在的库——SDK 装在非默认盘时，不读注册表就找不到 kernel32.lib。
  target_link_libraries(pcc PRIVATE advapi32)
endif()
if(MSVC)
  # `wmain` 需要它：默认入口是 `mainCRTStartup`，它按 ANSI 代码页转命令行。
  # 换成 `wmainCRTStartup` 才会把命令行按 UTF-16 交给 `wmain`。
  target_link_options(pcc PRIVATE /ENTRY:wmainCRTStartup)
  # 与 aipy 同一条理由：/GL 的产物要 c2.dll 才能链接，而 pcc 会被
  # 拷进 dist/ 并被别人直接运行——不过它是 exe，链接发生在构建期。
  # 这里关掉只是为了和其余分发出的产物保持一致，避免以后加库时踩坑。
  target_compile_options(pcc PRIVATE $<$<CONFIG:Release>:/GL->)
  target_link_options(pcc PRIVATE $<$<CONFIG:Release>:/LTCG:OFF>)
endif()

# ── 一个真实的 pylib，用来验证「按需链接」 ──
#
# 它不算示例（examples/ 里只许有 .py）。它是 tests/check_pylib.py 的
# 被测对象：那个测试会造两个 exe——一个链了它、一个没链——断言前者能调
# `text.upper`、后者报「没有链接进来」。所以它必须真的按 pylib 的方式
# 注册，不能用任何捷径。
#
# 同时它是**用户自定义库的样板**：用的宏与 src/libs/threading 完全一样
# （AIPY_PYLIB_MODULE + AIPY_PYLIB_FUNCTION），没有私有 registry。
# 三个函数各一个编译单元，`/INCLUDE` 才能精确到函数。
add_library(aipy_pylib_text STATIC
  tests/pylib/text_pylib.cpp
  tests/pylib/fn_upper.cpp
  tests/pylib/fn_repeat.cpp
  tests/pylib/fn_shout.cpp
)
target_link_libraries(aipy_pylib_text PRIVATE aipy)
if(MSVC)
  # 与 aipy 同一条理由：分发出的 pylib 必须关 /GL，否则用户机器上
  # 只有 link.exe、没有 c2.dll，链接会失败。
  target_compile_options(aipy_pylib_text PRIVATE $<$<CONFIG:Release>:/GL->)
endif()
# 产物名必须是 <模块名>_pylib.lib：pack_pylib.py 按它取原生库并打进 .pylib。
# 那个 .lib 是构建中间产物，交付形态只有 <模块>.pylib。
set_target_properties(aipy_pylib_text PROPERTIES OUTPUT_NAME "text_pylib")

# ── 自定义 pylib 示例：examples/custom/ ──
#
# 这是**库作者**那条路的完整样板：C++ 源码、打包、脚本、测试、示例都在
# 一个目录里。它与系统库、与 tests/pylib/text 用的是同一套宏，没有特权接口
# ——这正是要演示的东西。
#
# ── 为什么源码在 examples/ 里 ──
#
# 铁律八说 examples/ 下只放 .py，那条约束的是**应用开发**：用户模型是
# 「写 .py，打成 exe」，不该有人以为要先写 main.cpp。库作者不是用户，他的
# 产物本来就是 C++。所以豁免只开给这一个目录，判据由 check_custom.py 兜着
# （真的编译、打包、运行它），不是「放一份不跑的死示例」。
#
# ── 为什么它不进 dist ──
#
# 与 tests/pylib/text 同一条理由：dist 里出现 `custom.pylib` 等于告诉用户
# 「这个库可以用」，而它只是示例。它必须在构建目录里产出来给示例与测试用。
add_library(aipy_pylib_custom STATIC
  examples/custom/src/module.cpp
  examples/custom/src/fn_greet.cpp
  examples/custom/src/fn_shout.cpp
)
target_link_libraries(aipy_pylib_custom PRIVATE aipy)
if(MSVC)
  # 与 aipy 同一条理由：分发出的 pylib 必须关 /GL，否则用户机器上
  # 只有 link.exe、没有 c2.dll，链接会失败。
  target_compile_options(aipy_pylib_custom PRIVATE $<$<CONFIG:Release>:/GL->)
endif()
# 产物名必须是 <模块名>_pylib.lib：pack_pylib.py 按它取原生库并打进 .pylib。
set_target_properties(aipy_pylib_custom PROPERTIES OUTPUT_NAME "custom_pylib")

# ── src/libs/threading：第一个「独立第三方库」样本 ──
#
# 线程不是语言语义，是具体能力，所以它在 src/libs/ 下、不属于 aipy.lib。
# 模块名就叫 `threading`，与 CPython 的标准库同名——脚本从 CPython 搬过来
# 时 `import threading` 不用改。
#
# **每个导出函数单独一个源文件**：MSVC 链接器按 .obj 抽取，一个 .obj 里有
# 几个函数就会一起被拉进来。函数级按需要求「用了 start 就不该把 join 拖进
# 来」，所以 fn_start.cpp / fn_thread.cpp / ... 各自独立。
#
# 注册分两层（见 src/libs/threading/src/module.cpp 头部）：
#   模块级  AIPY_PYLIB(threading, ...)      让 VM 认识 "threading.Thread"
#   函数级  AIPY_THREADING_FN(Thread, ...)  让打包器能 /INCLUDE 单个函数
add_library(aipy_pylib_threading STATIC
  src/libs/threading/src/module.cpp
  src/libs/threading/src/pool.cpp
  src/libs/threading/src/fn_start.cpp
  src/libs/threading/src/fn_thread.cpp
  src/libs/threading/src/fn_event.cpp
  src/libs/threading/src/fn_poll.cpp
  src/libs/threading/src/fn_pending.cpp
  src/libs/threading/src/fn_wait_all.cpp
  src/libs/threading/src/fn_lock.cpp
  src/libs/threading/src/fn_active_count.cpp
  src/libs/threading/src/fn_current_thread.cpp
)
target_include_directories(aipy_pylib_threading PUBLIC src/libs/threading/include)
target_link_libraries(aipy_pylib_threading PRIVATE aipy)
if(MSVC)
  # 与 aipy 同一条理由：分发出的 pylib 必须关 /GL，否则用户机器上
  # 只有 link.exe、没有 c2.dll，链接会失败。
  target_compile_options(aipy_pylib_threading PRIVATE $<$<CONFIG:Release>:/GL->)
endif()
set_target_properties(aipy_pylib_threading PROPERTIES OUTPUT_NAME "threading_pylib")

# ── src/libs/：系统库 ──
#
# Design.md 第 2.2 条：非核心能力以系统库方式提供，对齐标准 Python 接口。
# 线程、文件、目录、路径、时间、数据交换全属于这一类，都用与 threading
# 相同的宏注册——AIPY_PYLIB_MODULE + AIPY_PYLIB_FUNCTION，没有各自的 registry。
#
# 每个导出函数一个编译单元：只读文件的脚本不该把 fs.open 的文件对象拖进产物。
#
# ── 为什么先有 aipy_fsutil ──
#
# 路径转换、存在性判断、错误描述、换行归一是 fs / os / os.path / os.tray /
# os.fileassoc 共用的。抽成一处而不是各写一份：同一份代码被多个 .pylib
# 各带一份、一起链进产物时，MSVC 的 COMDAT 折叠加会把它们并成一个（实测
# 零警告）。所以这里不需要「把共用代码塞进核心库」——核心库仍然零平台代码。
#
# ── 为什么源码在 src/ 而不在 src/libs/ ──
#
# `src/libs/` 下每个目录都是一个 pylib：有自己的 `module.cpp`，用
# `AIPY_PYLIB_MODULE` 声明模块名，导出若干 `模块.函数` 供脚本调用。
#
# `aipy_fsutil` 三样都没有——它不导出任何脚本可见的名字，只是几个 C++ 工具
# 函数。放进 `src/libs/` 会让它看起来像一个可以 `import` 的库，而
# `tests/check_standard.py` 得专门把它从「系统库」列表里排掉才不误报。
# 那是「目录名在说谎」的信号：位置应该反映性质，而不是反过来加例外。
#
# 所以它在 `src/fsutil.cpp` + `include/aipy/fsutil.h`，与 `utf8.cpp` / `strings.cpp`
# 同一层——**属于本项目的代码，但不属于语言**。名字仍叫 io：`io` 是
# CPython 的标准库名，做同一类事（字节与文本、平台表示与脚本表示互换）。
#
# ── 文件读写不在这里 ──
#
# 只有 fs.open 用，放进来等于让每个判存在性的产物都带上读写缓冲。
#
# ── 一个文件，但开 /Gy ──
#
# 这些函数原先挤在一个 `.obj` 里、且没有 `/Gy`，于是抽出任何一个都会把整份
# 带进产物：实测 `os.tray` 从 587,945 B 涨到 588,457 B（+512 B），多出来的
# 是它根本用不到的七条中文错误文案。
#
# `/Gy` 让每个函数成为独立 COMDAT 段，`/OPT:REF` 才能按函数丢弃——于是
# 「写在一个文件里」与「拆成八个文件」产出的 exe 一样大，而这个文件的八个
# 函数本就是一件事：「在脚本表示与平台表示之间换」。
add_library(aipy_fsutil OBJECT
  src/fsutil.cpp
  # 注册表读写是「平台表示 ↔ 脚本表示」的同一类事，而且 os.fileassoc 与
  # os.shellmenu 都要它。放这里而不是各写一份：`RegDeleteTreeW` 不删键自己
  # 那条坑修在一处、漏在另一处时，症状是「某个库卸载后留个空壳键」。
  src/winreg.cpp
)
# PUBLIC 而不是 PRIVATE：每个用到路径的 pylib 都要能 include 它。
target_include_directories(aipy_fsutil PUBLIC include)
target_link_libraries(aipy_fsutil PRIVATE aipy)
if(MSVC)
  # 这些 obj 会被编进分发出的 .pylib，所以同样必须 /GL-：用户机器上
  # 只有 link.exe，没有 c2.dll。
  target_compile_options(aipy_fsutil PRIVATE $<$<CONFIG:Release>:/GL->)
  # /Gy：每个函数一个 COMDAT 段。没有它，抽出这个 obj 就把八个函数全带上
  # ——实测 os.tray 因此多 512 B。见上面「一个文件，但开 /Gy」。
  target_compile_options(aipy_fsutil PRIVATE /Gy)
endif()

# ── 为什么是 OBJECT 库而不是 STATIC ──
#
# 共用代码必须**留在每个 .pylib 里**，不能是一个被依赖的独立静态库。
# 静态库之间不传递：`fs.pylib` 里的 obj 引用了 `aipy_fsutil` 的符号，而
# 链接产物时只有一个 `fs.pylib`，`aipy_fsutil.lib` 根本不在命令行上——结果是
# LNK2001 一堆「无法解析的外部符号」（实测踩过）。
#
# OBJECT 库带的是「一组 .obj」，可以同时进多个归档。同一个 obj 被几个
# .pylib 各带一份、一起链进产物时，MSVC 的 COMDAT 折叠加会把它们并成一个
# （实测：两个库各带一份 shared.obj 链接零警告）。所以这里不需要把共用
# 代码塞进核心库——核心库仍然零平台代码。

# ── 系统库：一个静态库，九个模块 ──
#
# ── 为什么合成一个 ──
#
# 抽取粒度是 `.obj`，与「库里有几个模块」无关：一个 `.lib` 里装一百个
# `fn_*.obj`，`/INCLUDE` 点一个仍然只抽一个。实测（合并前后各打一份产物）：
#
#     只调 open 的 exe    615,105 B → 615,105 B（+0）
#     不用扩展的 exe      568,493 B → 568,493 B（+0）
#     注册节              [('fs','open')] → [('fs','open')]
#
# 所以「按需链接精确到函数」不受影响，而源码、构建目标、发布文件各从九份
# 变成一份。
#
# ── 唯一真实的代价：属性必须下移到模块级 ──
#
# 九个模块共享一份原生库，但**对外属性各不相同**：函数清单不同、裸名只有
# fs 有（`open` / `input`）、子系统只有 os.tray 要 gui。合成一个包之后，
# `subsystem` 如果留在归档级就只能挑一个值代表九个模块——托盘产物会带回
# 黑窗口，或者所有系统库产物都失去控制台。所以 manifest 多了 `modules`
# 表，每个模块记自己的函数、裸名与子系统。
#
# ── 第三方库完全不受影响 ──
#
# `<module>.pylib` 的查找**优先于** `system.pylib` 的模块表（见
# findPylibForModule）。用户放一个自己的 `fs.pylib` 进 lib 目录就覆盖掉
# 内置的 fs，与合并前一样。合并只是给系统库多留了一条兜底。
#
# ── 每个导出函数仍是一个编译单元 ──
#
# 这条没有变，也不能变：`module.cpp` 只声明「这个模块参与链接」，每个
# `fn_*.cpp` 一个函数。只读文件的脚本不该把 fs.open 的文件对象拖进产物。
set(AIPY_SYSTEM_LIBRARY_SOURCES
  # fs：`open` 与 `input`（都是 Python 内建，用 AIPY_PYLIB_BUILTIN 注册成裸名）
  src/libs/fs/src/module.cpp
  src/libs/fs/src/io.cpp
  src/libs/fs/src/fn_open.cpp
  src/libs/fs/src/fn_read_range.cpp
  src/libs/fs/src/fn_input.cpp
  src/libs/fs/src/bare_open.cpp
  src/libs/fs/src/bare_input.cpp
  # os：目录与文件系统操作
  src/libs/os/src/module.cpp
  src/libs/os/src/fn_listdir.cpp
  src/libs/os/src/fn_makedirs.cpp
  src/libs/os/src/fn_remove.cpp
  src/libs/os/src/fn_rename.cpp
  src/libs/os/src/fn_rmdir.cpp
  src/libs/os/src/fn_run.cpp
  src/libs/os/src/fn_launch.cpp
  src/libs/os/src/fn_remove_force.cpp
  src/libs/os/src/fn_move_on_reboot.cpp
  src/libs/os/src/fn_cleanup_script.cpp
  src/libs/os/src/fn_elevated.cpp
  src/libs/os/src/fn_relaunch_elevated.cpp
  src/libs/os/src/fn_message.cpp
  src/libs/os/src/fn_exit.cpp
  src/libs/os/src/fn_default_install_dir.cpp
  src/libs/os/src/fn_getenv.cpp
  # os.path：路径查询（模块名带点，符号前缀是 os_path）
  src/libs/os_path/src/module.cpp
  src/libs/os_path/src/fn_exists.cpp
  src/libs/os_path/src/fn_isdir.cpp
  src/libs/os_path/src/fn_isfile.cpp
  src/libs/os_path/src/fn_getsize.cpp
  src/libs/os_path/src/fn_expanduser.cpp
  src/libs/os_path/src/fn_join.cpp
  src/libs/os_path/src/fn_dirname.cpp
  src/libs/os_path/src/fn_basename.cpp
  src/libs/os_path/src/fn_splitdrive.cpp
  src/libs/os_path/src/fn_getcwd.cpp
  src/libs/os_path/src/fn_abspath.cpp
  # time
  src/libs/time/src/module.cpp
  src/libs/time/src/fn_time.cpp
  src/libs/time/src/fn_monotonic.cpp
  src/libs/time/src/fn_sleep.cpp
  src/libs/time/src/fn_localtime.cpp
  src/libs/time/src/fn_strftime.cpp
  # json
  src/libs/json/src/module.cpp
  src/libs/json/src/codec.cpp
  src/libs/json/src/fn_dumps.cpp
  src/libs/json/src/fn_loads.cpp
  # archive：XPRESS_HUFF 块压缩 + bytes 的大小端读写
  src/libs/archive/src/module.cpp
  src/libs/archive/src/codec.cpp
  src/libs/archive/src/bytes_le.cpp
  src/libs/archive/src/fn_available.cpp
  src/libs/archive/src/fn_compress.cpp
  src/libs/archive/src/fn_decompress.cpp
  src/libs/archive/src/fn_get_u32.cpp
  src/libs/archive/src/fn_get_u64.cpp
  src/libs/archive/src/fn_pack_u32.cpp
  src/libs/archive/src/fn_pack_u64.cpp
  # sys：命令行与进程信息
  src/libs/sys/src/module.cpp
  src/libs/sys/src/fn_argv.cpp
  src/libs/sys/src/fn_executable.cpp
  # process：原生双向管道、进程树终止与线程安全事件派发
  src/libs/process/src/module.cpp
  src/libs/process/src/process_win.cpp
  src/libs/process/src/fn_open.cpp
  # os.registry：通用注册表读写（HKLM / HKCU，任意相对路径）
  src/libs/os_registry/src/module.cpp
  src/libs/os_registry/src/support.cpp
  src/libs/os_registry/src/fn_write_text.cpp
  src/libs/os_registry/src/fn_read_text.cpp
  src/libs/os_registry/src/fn_delete_tree.cpp
  src/libs/os_registry/src/fn_exists.cpp
  # os.fileassoc：关联文件默认打开
  src/libs/os_fileassoc/src/module.cpp
  src/libs/os_fileassoc/src/assoc_paths.cpp
  src/libs/os_fileassoc/src/assoc_write.cpp
  src/libs/os_fileassoc/src/assoc_query.cpp
  src/libs/os_fileassoc/src/fn_register.cpp
  src/libs/os_fileassoc/src/fn_unregister.cpp
  src/libs/os_fileassoc/src/fn_icon.cpp
  src/libs/os_fileassoc/src/fn_query.cpp
  src/libs/os_fileassoc/src/fn_owned.cpp
  # os.tray：托盘图标 + 右键菜单（平台能力，只有 Windows 实现）
  src/libs/os_tray/src/module.cpp
  src/libs/os_tray/src/tray_state.cpp
  src/libs/os_tray/src/tray_loop.cpp
  src/libs/os_tray/src/fn_icon.cpp
  src/libs/os_tray/src/fn_item.cpp
  src/libs/os_tray/src/fn_separator.cpp
  src/libs/os_tray/src/fn_on.cpp
  src/libs/os_tray/src/fn_run.cpp
  src/libs/os_tray/src/fn_quit.cpp
  src/libs/os_tray/src/fn_notify.cpp
  # os.filedialog：系统文件对话框、定位与默认程序打开（只有 Windows）
  #
  # 每个函数各占一个编译单元：只调 `reveal` 的脚本不该把三个对话框
  # （连带 ole32 / shell32 / uuid 的导入表）拖进产物。
  src/libs/os_filedialog/src/module.cpp
  src/libs/os_filedialog/src/fn_open.cpp
  src/libs/os_filedialog/src/fn_save.cpp
  src/libs/os_filedialog/src/fn_folder.cpp
  src/libs/os_filedialog/src/fn_reveal.cpp
  src/libs/os_filedialog/src/fn_open_with.cpp
  # os.shellmenu：给资源管理器的右键菜单加项（注册表静态动词，只有 Windows）
  src/libs/os_shellmenu/src/module.cpp
  src/libs/os_shellmenu/src/shellmenu_target.cpp
  src/libs/os_shellmenu/src/shellmenu_add.cpp
  src/libs/os_shellmenu/src/shellmenu_remove.cpp
  src/libs/os_shellmenu/src/shellmenu_query.cpp
  src/libs/os_shellmenu/src/fn_add.cpp
  src/libs/os_shellmenu/src/fn_remove.cpp
  src/libs/os_shellmenu/src/fn_has.cpp
  src/libs/os_shellmenu/src/fn_label.cpp
  src/libs/os_shellmenu/src/fn_applies_to.cpp
  src/libs/os_shellmenu/src/fn_command.cpp
  src/libs/os_shellmenu/src/fn_icon.cpp
  src/libs/os_shellmenu/src/fn_entries.cpp
  src/libs/os_shellmenu/src/shellmenu_component.cpp
  src/libs/os_shellmenu/src/fn_register_component.cpp
  src/libs/os_shellmenu/src/fn_unregister_component.cpp
  src/libs/os_shellmenu/src/fn_component.cpp
  # os.dll：按函数表调用本机共享库（AiZipKernel 这类扁平 C ABI 的唯一通道）
  src/libs/os_dll/src/module.cpp
  src/libs/os_dll/src/dll_load.cpp
  src/libs/os_dll/src/dll_call.cpp
  src/libs/os_dll/src/dll_box.cpp
  src/libs/os_dll/src/dll_state.cpp
  src/libs/os_dll/src/fn_load.cpp
  src/libs/os_dll/src/fn_close.cpp
  src/libs/os_dll/src/fn_symbol.cpp
  src/libs/os_dll/src/fn_call.cpp
  src/libs/os_dll/src/fn_error.cpp
  src/libs/os_dll/src/fn_new_box.cpp
  src/libs/os_dll/src/fn_box_int.cpp
  src/libs/os_dll/src/fn_box_text.cpp
  src/libs/os_dll/src/fn_free_box.cpp
  src/libs/os_dll/src/fn_mutex.cpp
  src/libs/os_dll/src/fn_mutex_release.cpp
  src/libs/os_dll/src/dll_mutex.cpp
  # ui：属性驱动的自绘界面（View 树 + 原生窗口，GDI+ 后端）
  #
  # 分层按「谁改它」分，不按文件大小分：
  #   core/       基类语义（树、几何、布局、命中、事件、主题、窗口）
  #   widgets/    每个控件一个文件，一个类一个编译单元
  #   painting/   颜色、路径——纯数据，没有平台与画布
  #   platform/   两个后端：窗口（Win32）与绘制（GDI+）
  #   icons/      字形 / 位图 / 矢量三种图标来源
  #   xml/        布局解析与资源读取
  #   script/     kObject 绑定层；fn/ 下每个导出函数一个编译单元
  #
  # `fn_*.cpp` 一函数一文件是硬要求（见 AGENTS.md 铁律）：按需链接的粒度是
  # `.obj`，几行写在同一个 obj 里就会一起被抽进产物。
  src/libs/ui/src/core/module.cpp
  src/libs/ui/src/core/theme.cpp
  src/libs/ui/src/core/view.cpp
  src/libs/ui/src/core/view_kit.cpp
  src/libs/ui/src/core/window.cpp
  src/libs/ui/src/painting/color.cpp
  src/libs/ui/src/painting/path.cpp
  src/libs/ui/src/layout/resource.cpp
  src/libs/ui/src/layout/parse.cpp
  src/libs/ui/src/icons/icon.cpp
  src/libs/ui/src/icons/icon_resource.cpp
  src/libs/ui/src/platform/native_win32.cpp
  src/libs/ui/src/platform/native_gdiplus.cpp
  src/libs/ui/src/script/objects.cpp
  src/libs/ui/src/widgets/group.cpp
  src/libs/ui/src/widgets/label.cpp
  src/libs/ui/src/widgets/button.cpp
  src/libs/ui/src/widgets/input.cpp
  src/libs/ui/src/widgets/code/code_editor.cpp
  src/libs/ui/src/widgets/code/code_view.cpp
  src/libs/ui/src/widgets/code/md_preview.cpp
  src/libs/ui/src/widgets/code/diff_view.cpp
  src/libs/ui/src/widgets/option.cpp
  src/libs/ui/src/widgets/radio_group.cpp
  src/libs/ui/src/widgets/progress.cpp
  src/libs/ui/src/widgets/slider.cpp
  src/libs/ui/src/widgets/combo.cpp
  src/libs/ui/src/widgets/groupbox.cpp
  src/libs/ui/src/widgets/tag.cpp
  src/libs/ui/src/widgets/divider.cpp
  src/libs/ui/src/widgets/image.cpp
  src/libs/ui/src/widgets/choice.cpp
  src/libs/ui/src/widgets/breadcrumb.cpp
  src/libs/ui/src/widgets/list.cpp
  src/libs/ui/src/widgets/scrollview.cpp
  src/libs/ui/src/widgets/treeview.cpp
  src/libs/ui/src/widgets/tabview.cpp
  src/libs/ui/src/widgets/statusbar.cpp
  src/libs/ui/src/widgets/buttonbar.cpp
  src/libs/ui/src/widgets/sidepanel.cpp
  src/libs/ui/src/widgets/photoview.cpp
  src/libs/ui/src/widgets/audio_player.cpp
  src/libs/ui/src/script/fn/app/fn_window.cpp
  src/libs/ui/src/script/fn/app/fn_themes.cpp
  src/libs/ui/src/script/fn/icon/fn_icon.cpp
  src/libs/ui/src/script/fn/icon/fn_icons.cpp
  src/libs/ui/src/script/fn/icon/fn_picture.cpp
  src/libs/ui/src/script/fn/resource/fn_load.cpp
  src/libs/ui/src/script/fn/fn_view.cpp
  src/libs/ui/src/script/fn/fn_adapter.cpp
  src/libs/ui/src/script/fn/fn_group.cpp
  src/libs/ui/src/script/fn/fn_label.cpp
  src/libs/ui/src/script/fn/fn_button.cpp
  src/libs/ui/src/script/fn/fn_input.cpp
  src/libs/ui/src/script/fn/fn_code_editor.cpp
  src/libs/ui/src/script/fn/fn_markdown_preview.cpp
  src/libs/ui/src/script/fn/fn_code_view.cpp
  src/libs/ui/src/script/fn/fn_rich_text.cpp
  src/libs/ui/src/script/fn/fn_diff_view.cpp
  src/libs/ui/src/script/fn/fn_git_file_diff.cpp
  src/libs/ui/src/script/fn/fn_git_status.cpp
  src/libs/ui/src/script/fn/fn_compare_view.cpp
  src/libs/ui/src/script/fn/fn_password_box.cpp
  src/libs/ui/src/script/fn/fn_checkbox.cpp
  src/libs/ui/src/script/fn/fn_radio.cpp
  src/libs/ui/src/script/fn/fn_radio_group.cpp
  src/libs/ui/src/script/fn/fn_grid.cpp
  src/libs/ui/src/script/fn/fn_progress.cpp
  src/libs/ui/src/script/fn/fn_slider.cpp
  src/libs/ui/src/script/fn/fn_combo.cpp
  src/libs/ui/src/script/fn/fn_groupbox.cpp
  src/libs/ui/src/script/fn/fn_tag.cpp
  src/libs/ui/src/script/fn/fn_divider.cpp
  src/libs/ui/src/script/fn/fn_image.cpp
  src/libs/ui/src/script/fn/fn_photo.cpp
  src/libs/ui/src/script/fn/fn_audio_player.cpp
  src/libs/ui/src/script/fn/fn_list.cpp
  src/libs/ui/src/script/fn/fn_scroll.cpp
  src/libs/ui/src/script/fn/fn_tree.cpp
  src/libs/ui/src/script/fn/fn_tabview.cpp
  src/libs/ui/src/script/fn/fn_statusbar.cpp
  src/libs/ui/src/script/fn/fn_buttonbar.cpp
  src/libs/ui/src/script/fn/fn_breadcrumb.cpp
  src/libs/ui/src/script/fn/fn_choice.cpp
  src/libs/ui/src/script/fn/fn_sidepanel.cpp
  # 共用层：路径转换、存在性判断、换行归一。以 OBJECT 库编进来——
  # 静态库之间不传递，做成独立 STATIC 会 LNK2001。
  $<TARGET_OBJECTS:aipy_fsutil>
)

# ── 三个系统库（os_fileassoc / os_tray）只在 Windows 上有效 ──
#
# 它们的实现直接调 `Shell_NotifyIcon`、`RegSetValueExW` 这些 Win32 API，
# 在别的平台上编都编不过（`windows.h` 都不在）。而 `sys` / `time` / `json`
# 是纯标准库，可以一直编。
#
# 判据不是「这个库属不属于标准库」，是「它有没有非 Windows 实现」。将来
# 补上 Linux 实现时，把这两处换回无条件编译即可，读取端不用改。
#
# 注：这一段目前是注释而不是条件编译——`linux-x64` 还没有构建目标
# （见 pylib.cpp 的 hostPlatformKey），先让它保持可见，别让人以为
# 「已经跨平台了」。
add_library(aipy_pylib_system STATIC ${AIPY_SYSTEM_LIBRARY_SOURCES})
# ── archive7z：完整 7-Zip（整库链接） ──
#
# ── 为什么单独一个 pylib，不并进 system.pylib ──
#
# 7-Zip 的格式 / 编解码器注册对象靠静态初始化，而静态库的 `.obj` 没被引用
# 就会被链接器丢掉。实测：只 `/INCLUDE` 入口时 `aizip_open(zip)` 返回 0；
# 加 `/WHOLEARCHIVE` 才返回 1。
#
# `/WHOLEARCHIVE` 按**库文件**生效，不能只作用于其中几个 `.obj`。所以它
# 一旦并进 `system.pylib`，任何 `import archive7z` 的产物都会把整个
# `system_pylib.lib`（fs/os/ui/tray 全部）整库拉进来——按需链接就废了。
# 分开之后，整库链接的作用范围停在 `archive7z.lib` 身上。
#
# 代价是明确的：用到它的产物多 1.56 MB 代码。不用它的产物一个字节都不多。
#
# ── 为什么语言要在这里启起 ──
#
# 7-Zip 有 C 源文件（`C/Alloc.c`、`LzmaDec.c`）与 MASM 汇编。两者都得在
# 用它们的 `foreach(... Z7_C_SOURCES ...)` **之前**就 enable，否则 CMake
# 生成阶段报 `Missing variable is: CMAKE_C_COMPILE_OBJECT`——那句话完全
# 指不出根因。
enable_language(C)
enable_language(ASM_MASM)
# 7-Zip 的格式 / 编解码器注册对象靠静态初始化，而静态库的 `.obj` 没被引用
# 就会被链接器丢掉。实测：只 `/INCLUDE` 入口时 `aizip_open(zip)` 返回 0；
# 加 `/WHOLEARCHIVE` 才返回 1。
#
# `/WHOLEARCHIVE` 按**库文件**生效，不能只作用于其中几个 `.obj`。所以它
# 一旦并进 `system.pylib`，任何 `import archive7z` 的产物都会把整个
# `system_pylib.lib`（fs/os/ui/tray 全部）整库拉进来——按需链接就废了。
# 分开之后，整库链接的作用范围停在 `archive7z.lib` 身上。
#
# 代价是明确的：用到它的产物多 1.56 MB 代码。不用它的产物一个字节都不多。
set(AIPY_ARCHIVE7Z_SOURCES
  src/libs/archive7z/src/module.cpp
  # 内核胶水（原 AiZipKernel.dll 的实现，现在静态编进来）
  src/libs/archive7z/src/aizip_kernel.cpp
  src/libs/archive7z/src/kstreams.cpp
  src/libs/archive7z/src/kutil.cpp
  src/libs/archive7z/src/z7api.cpp
  src/libs/archive7z/src/support.cpp
  # 脚本层：方法表 + 每个模块函数一个编译单元
  src/libs/archive7z/src/methods.cpp
  src/libs/archive7z/src/fn_open.cpp
  src/libs/archive7z/src/fn_version.cpp
  src/libs/archive7z/src/fn_error.cpp
  src/libs/archive7z/src/fn_is_archive_path.cpp
  src/libs/archive7z/src/fn_needs_password.cpp
  src/libs/archive7z/src/fn_begin_compress.cpp
  # 7-Zip 的静态入口与两个导出表（格式 / 编解码器注册）
  ${AIPY_7Z_DIR}/CPP/7zip/Archive/Z7StaticExports.cpp
  ${AIPY_7Z_DIR}/CPP/7zip/Archive/ArchiveExports.cpp
  ${AIPY_7Z_DIR}/CPP/7zip/Compress/CodecExports.cpp
)

add_library(aipy_pylib_archive7z STATIC ${AIPY_ARCHIVE7Z_SOURCES})
# ── 7-Zip 的源码清单来自哪 ──
#
# `sources.cmake` 由 7z 子目录 include，写进的是**子目录作用域**，父目录
# 看不见。所以那边在 include 之后把三个列表 PARENT_SCOPE 出来（见
# `third_party/7z/CMakeLists.txt` 末尾）。
#
# 不用「父目录再 include 一次」：那份清单里除了三个列表还有一份 `Z7_ASM_*`
# 的配套设置，二次 include 会让同名变量互相覆盖，生成阶段报
# 「required internal CMake variable not set」。
# ── 必须排除 WIN32_LEAN_AND_MEAN ──
#
# 顶层 CMakeLists 全局加了它，而它会把 OLE 相关声明（LPUNKNOWN / LPCOLESTR /
# PROPVARIANT）排除掉——7-Zip 的 IUnknown 包装全依赖这些。症状是一屏
# 「语法错误: 标识符 LPUNKNOWN」，看起来像 7-Zip 源码坏了。
#
# 目录属性在这里显式重置，而不是在命令行上加 /U：后者与 /D 冲突并触发
# D9025（重写选项）。与 `archive/third_party/7z/CMakeLists.txt` 同一条理由。
get_directory_property(_archive7z_inherited_defs COMPILE_DEFINITIONS)
if(_archive7z_inherited_defs)
  list(REMOVE_ITEM _archive7z_inherited_defs WIN32_LEAN_AND_MEAN)
  set_directory_properties(PROPERTIES COMPILE_DEFINITIONS
                          "${_archive7z_inherited_defs}")
endif()
# 7-Zip 的完整内核：所有格式与编解码器。这是 1.56 MB 代码的来源，也是
# 它必须单独一个 pylib 的原因（见上面那段说明）。
foreach(_f IN LISTS Z7_CPP_SOURCES)
  target_sources(aipy_pylib_archive7z PRIVATE ${AIPY_7Z_DIR}/${_f})
endforeach()
foreach(_f IN LISTS Z7_C_SOURCES)
  target_sources(aipy_pylib_archive7z PRIVATE ${AIPY_7Z_DIR}/${_f})
endforeach()
# ── MASM 汇编：LZMA / AES / SHA / CRC 的加速版 ──
#
# 这些 `.asm` 提供 `AesCbc_Encode_HW`、`Sha256_UpdateBlocks_HW`、
# `CrcUpdateT12` 这类硬件加速符号。纯 C 路径在 `#ifdef` 里引用它们，所以
# **不编汇编就链接不过**（不是「慢一点」，是 11 个未解析符号）。
#
# ── 为什么用 add_custom_command 生成 .asm ──
#
# 7-Zip 的汇编用 `include ../../../../Asm/x86/7zAsm.asm` 引用共享宏，而
# MASM 按**当前工作目录**解析相对 include，CMake 的 ASM_MASM 规则固定以
# 构建目录为 CWD。所以生成一份把那条 include 换成绝对路径的副本。
#
# 生成目标必须是 `.asm` 文件本身（不是 `.obj`）：`ASM_MASM` 的编译规则
# 挂在源文件上，只有 CMake 认为「这个 .asm 由某个 custom command 产出」
# 时，才会在编译它之前先跑那条命令。直接 `file(WRITE)` 的话文件在配置期
# 就存在了，CMake 不再为它建立生成依赖，增量构建时会拿旧内容。
set(AIPY_7Z_ASM_DIR ${CMAKE_CURRENT_BINARY_DIR}/archive7z_asm)
file(MAKE_DIRECTORY ${AIPY_7Z_ASM_DIR})
file(TO_NATIVE_PATH "${AIPY_7Z_DIR}/Asm/x86/7zAsm.asm" AIPY_7Z_ASM_SHARED)
set(AIPY_7Z_ASM_GEN "")
foreach(_f IN LISTS Z7_ASM_SOURCES)
  get_filename_component(_name ${_f} NAME_WE)
  set(_out ${AIPY_7Z_ASM_DIR}/${_name}.asm)
  add_custom_command(
    OUTPUT ${_out}
    COMMAND ${CMAKE_COMMAND}
            -DIN=${AIPY_7Z_DIR}/${_f}
            -DSHARED=${AIPY_7Z_ASM_SHARED}
            -DOUT=${_out}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/rewrite_asm_include.cmake
    DEPENDS ${AIPY_7Z_DIR}/${_f}
            ${CMAKE_CURRENT_SOURCE_DIR}/cmake/rewrite_asm_include.cmake
    COMMENT "生成 ${_name}.asm（改写共享 include 为绝对路径）"
    VERBATIM)
  list(APPEND AIPY_7Z_ASM_GEN ${_out})
endforeach()
set_source_files_properties(${AIPY_7Z_ASM_GEN} PROPERTIES
  LANGUAGE ASM_MASM COMPILE_OPTIONS "/c")
target_sources(aipy_pylib_archive7z PRIVATE ${AIPY_7Z_ASM_GEN})
# LZMA 解码的汇编加速版需要这个宏才会被 LzmaDec.c 调用。
set_source_files_properties(${AIPY_7Z_DIR}/C/LzmaDec.c PROPERTIES
  COMPILE_DEFINITIONS "Z7_LZMA_DEC_OPT")

target_include_directories(aipy_pylib_archive7z
  PUBLIC include src/libs/archive7z/include
  PRIVATE src/libs/archive7z/src
          ${AIPY_7Z_DIR}/CPP ${AIPY_7Z_DIR}/CPP/7zip ${AIPY_7Z_DIR}/C)
target_link_libraries(aipy_pylib_archive7z PRIVATE
  aipy oleaut32 ole32 user32 advapi32 shell32)
if(MSVC)
  # 7-Zip 是旧式 C++：/W4 + /permissive- 会刷满警告。
  target_compile_options(aipy_pylib_archive7z PRIVATE
    $<$<COMPILE_LANGUAGE:C,CXX>:/WX->
    $<$<COMPILE_LANGUAGE:C,CXX>:/wd4996 /wd4244 /wd4267 /wd4100 /wd4189>
    $<$<COMPILE_LANGUAGE:C,CXX>:/wd4701 /wd4702 /wd4706 /wd4310 /wd4464>
    $<$<CONFIG:Release>:/GL->)
endif()

# ── image：图片的像素与编码（不进 system.pylib） ──
#
# ── 为什么单独一个包 ──
#
# 它内部链的是 WIC（`windowscodecs.lib`）。并进 `system.pylib` 之后，任何
# `import image` 的产物都会把 WIC 那一串解码器拖进来——而绝大多数用 ui 的
# 程序只需要画图标，从不解码磁盘图片。分开之后作用范围停在 image 自己身上。
#
# ── 它不认识界面 ──
#
# 只 include `<wincodec.h>` 与自己的头，不 include 任何 `ui/*`。边界由
# `aipy_layers` 与这个库自己的测试守着：它编得出来、单独能跑，说明这条成立。
add_library(aipy_pylib_image STATIC
  src/libs/image/src/module.cpp
  src/libs/image/src/decode.cpp
  src/libs/image/src/encode.cpp
  src/libs/image/src/transform.cpp
  src/libs/image/src/fn_info.cpp
  src/libs/image/src/fn_rotate.cpp
  src/libs/image/src/fn_save.cpp
)
target_include_directories(aipy_pylib_image PUBLIC src/libs/image/include)
target_link_libraries(aipy_pylib_image PRIVATE aipy)
if(MSVC)
  target_compile_options(aipy_pylib_image PRIVATE $<$<CONFIG:Release>:/GL->)
endif()
set_target_properties(aipy_pylib_image PROPERTIES OUTPUT_NAME "image_pylib")

# ── CodeEditor 语言配置：构建期把 JSON 配置嵌入 C++ ──
#
# 语言高亮规则是数据，不写在 C++ 里。每种语言一个
# `src/libs/ui/src/widgets/code/languages/<id>.json`，配置改动后重新配置/构建即可生效；
# 产物仍是单文件，不依赖运行期目录。
file(GLOB AIPY_UI_LANGUAGE_FILES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/src/libs/ui/src/widgets/code/languages/*.json")
list(SORT AIPY_UI_LANGUAGE_FILES)
set(AIPY_UI_LANGUAGE_INC
    "${CMAKE_CURRENT_BINARY_DIR}/generated/code_editor_languages.inc")
file(WRITE "${AIPY_UI_LANGUAGE_INC}"
     "// 由 CMake 从 src/libs/ui/src/widgets/code/languages/*.json 生成，勿手改。\n")
foreach(_lang_file IN LISTS AIPY_UI_LANGUAGE_FILES)
  get_filename_component(_lang_id "${_lang_file}" NAME_WE)
  file(READ "${_lang_file}" _lang_json)
  file(APPEND "${AIPY_UI_LANGUAGE_INC}"
       "{\"${_lang_id}\", R\"AIPY_LANG(${_lang_json})AIPY_LANG\"},\n")
endforeach()

target_include_directories(aipy_pylib_system
  PUBLIC src/libs/fs/include src/libs/json/include
         src/libs/archive/include
         src/libs/os_tray/include src/libs/os_fileassoc/include
         src/libs/os_shellmenu/include
         src/libs/os_filedialog/src
         src/libs/os_dll/include
         src/libs/threading/include src/libs/ui/include
  # ui 的源码分成 core/ widgets/ platform/ … 之后，内部头用
  # `#include "core/view_kit.h"` 这种从 src 起算的写法——一条相对路径
  # 在 `widgets/` 与 `platform/` 里必须指向同一个文件。
  PRIVATE src/libs/ui/src ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(aipy_pylib_system PRIVATE aipy)

if(MSVC)
  # 与 aipy 同一条理由：分发出的 pylib 必须关 /GL，否则用户机器上
  # 只有 link.exe、没有 c2.dll，链接会失败。
  target_compile_options(aipy_pylib_system PRIVATE $<$<CONFIG:Release>:/GL->)
endif()

set_target_properties(aipy_pylib_system PROPERTIES OUTPUT_NAME "system_pylib")

# ── 版本发布：把交付件拷进 dist/ ──
#
# Design.md 第 3 节：发布包含「自己的 Python 编译器 + exe 打包 + .pylib 库
# 链接能力」，且每次编译后把文件拷进 dist/。
#
# 三项对应关系：
#   编译器    pcc.exe（脚本 → 字节码 / 打包 / 链接，单个二进制）
#   打包      aipy_app.exe（launcher，字节码接到它尾部就是成品 exe）
#   库链接    pcc 的 link 子命令 + 各个 <模块>.pylib
#
# **dist/ 里没有任何 .py，也没有任何 .obj**：用户机器不该装 Python，而 .obj
# 只是编译中间产物。Python 版的编译器降级成测试 oracle
# （tests/check_compiler_parity.py），只在开发机上跑。
#
# dist/ 放在**源码树**而不是构建目录：它是给人拿走的成品，构建目录随时会被
# 删掉重建。路径可用 -DAIPY_DIST_DIR=... 覆盖。
#
# 为什么用 copy_if_different 而不是 copy：dist 在源码树里，每次构建无条件
# 重写会让增量构建的产物时间戳全部变化，进而让「dist 有没有更新」失去意义。
set(AIPY_DIST_DIR ${CMAKE_CURRENT_SOURCE_DIR}/dist CACHE PATH
    "版本发布产物的输出目录")

# TODO(链接器打包)：dist 目前假设持有者机器上有 MSVC 的 link.exe。
# 「把链接器与 CRT 一起放进 dist」这件事单独处理，见 cmake/linkkit.cmake
# 的历史记录（实测 link.exe+依赖仅 5.2 MB，体积大头是 /MT 的 CRT 静态库）。

# ── .pylib 归档 ──
#
# 交付物是一个实体：ZIP 里带 manifest + 静态库（+ 可选的 Python 层字节码），
# 而不是「一个 .lib + 若干口头约定」。格式见 tools/pcc/include/pcc/
# backend/pylib.h。
#
# 打包含在构建期用 Python（zipfile 直接可用），读包在用户机器上用 C++
# （deflate 解码走 src/libs/archive/third_party/7z）。这与「编译器必须是 C++」
# 是同一条约束的两个方向。
#
# 函数清单从静态库自己的 COFF 符号表读，不依赖 link.exe 的输出格式——
# 当前的 link.exe 已经不认 /dump 了。
#
# ── 构建目录与 dist 用的是同一种文件 ──
#
# 打包在**构建目录**里先做一遍（`<模块>.pylib` 落在 CMAKE_BINARY_DIR），
# dist 只是把它拷过去。这样 `--lib-dir build` 与 `--lib-dir dist` 走完全
# 相同的代码路径——不留「裸 .lib 也能跑」的第二条路。
#
# 否则那条裸库路径只会在测试里活着：测试通过不代表 dist 能用。
#
# 平台目录由工具链决定（Windows `win-x64` / `.lib`，Linux `linux-x64` /
# `.a`）。`.pylib` 本身是跨平台归档，同一个包里可以有多份实现。
if(MSVC)
  set(AIPY_PYLIB_PLATFORM "win-x64")
else()
  set(AIPY_PYLIB_PLATFORM "linux-x64")
endif()

# ── 打包清单：三种形态 ──
#
# 1. **合并的系统库**：`system.pylib` 一个包，九个模块，进 dist。
# 2. **第三方库**：`<module>.pylib` 一个包一个模块，进 dist（`threading`）。
# 3. **测试夹具**：`text.pylib`，只在构建目录，不进 dist。
#
# 三者的读取端完全一致：先按 `<module>.pylib` 找，找不到再问 `system.pylib`
# 的模块表（见 findPylibForModule）。所以合并没有改变任何一条用户路径。
#
# ── 为什么 text 不发布 ──
#
# `tests/pylib/text` 是验证「按需链接真的按函数挑」的测试夹具（三个函数
# upper/repeat/shout），不是 CPython 标准库的一部分。它必须在**构建目录**
# 里产出 `.pylib`（aipy_pylib 测试要用它），但绝不能进 dist——那等于告诉
# 用户「这个库可以用」。

# ── 合并包：system.pylib ──
#
# 模块表用 `--module-spec 名字:符号前缀:子系统` 给。它是**唯一一份**系统
# 库模块清单：链接器读它回答「谁提供 os.path.exists」，不需要第二处列表。
set(AIPY_SYSTEM_ARCHIVE ${CMAKE_CURRENT_BINARY_DIR}/system.pylib)
set(AIPY_SYSTEM_MODULE_SPECS
  "fs:fs:"
  "os:os:"
  "os.path:os_path:"
  "time:time:"
  "json:json:"
  "archive:archive:"
  "sys:sys:"
  "process:process:"
  "os.registry:os_registry:"
  "os.fileassoc:os_fileassoc:"
  "os.tray:os_tray:gui"
  "os.shellmenu:os_shellmenu:"
  "os.filedialog:os_filedialog:"
  "os.dll:os_dll:"
  "ui:ui:gui")
set(AIPY_SYSTEM_SPEC_FLAGS)
foreach(spec ${AIPY_SYSTEM_MODULE_SPECS})
  list(APPEND AIPY_SYSTEM_SPEC_FLAGS --module-spec ${spec})
endforeach()

# ── 右键菜单组件（进程内 COM DLL） ──
#
# `os.shellmenu` 的菜单要按「右键那一刻选中的文件名」算文案，而注册表静态
# 动词做不到。能做的只有资源管理器进程内的 `IContextMenu` 扩展——那是一
# 个 DLL，由 Explorer 加载，不能链接进 exe。
#
# 它不链 aipy：被 Explorer 加载时不该把整个语言运行时也拖进去（那会让每个
# 右键都多几百 KB 的映射）。所以它自成一个独立的小 dll，只依赖系统库。
#
# 交付方式：打进 `system.pylib` 的载荷表，`pcc --exe` 链接完解到产物 exe
# 旁边。用户看到的仍是「一个 exe + 一个 dll」，而不是「自己去找一份组件」。
if(WIN32)
  add_library(aipy_shellmenu_com SHARED
    src/libs/os_shellmenu/src/shellmenu.cpp
    src/libs/os_shellmenu/src/shellmenu.def)

  target_compile_definitions(aipy_shellmenu_com PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
  target_compile_options(aipy_shellmenu_com PRIVATE
    /O2 /Gy /utf-8 /W4 /permissive- /Zc:__cplusplus)
  # .def 显式交给链接器，MSVC 才会按它导出 Dll* 入口。
  # /MANIFEST:NO：资源管理器不需要清单，少一次加载。
  target_link_options(aipy_shellmenu_com PRIVATE
    "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/src/libs/os_shellmenu/src/shellmenu.def"
    /OPT:REF /OPT:ICF /INCREMENTAL:NO /MANIFEST:NO)
  target_link_libraries(aipy_shellmenu_com PRIVATE
    shell32 shlwapi ole32 uuid advapi32 user32 gdi32)
  set_target_properties(aipy_shellmenu_com PROPERTIES
    PREFIX ""
    OUTPUT_NAME "shellmenu"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

  # 验收探针：按资源管理器的方式加载组件、算出菜单、可以「点」一项。
  #
  # 只在构建/测试里编，不进交付物（`pcc --exe` 的链路没有它），所以不受
  # 「打包不编译 C++」那条约束。放进构建目录是因为它验的是**组件**，而不是
  # 脚本层能观察到的注册表状态。
  add_executable(aipy_shellmenu_probe tests/tools/shellmenu_probe.cpp)
  source_group("tests" FILES tests/tools/shellmenu_probe.cpp)
  target_compile_definitions(aipy_shellmenu_probe PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_compile_options(aipy_shellmenu_probe PRIVATE /utf-8 /W4 /permissive-)
  target_link_libraries(aipy_shellmenu_probe PRIVATE
    ole32 oleaut32 uuid shell32 shlwapi user32)

  # 第二个探针：**外壳**会不会按注册表加载那个组件。
  #
  # 上面那个探针直接 LoadLibrary 手头的 dll，完全不看注册表；它能过而用户
  # 右键里什么都没有。这一份走 `SHCreateDefaultContextMenu`，与 Explorer 弹
  # 菜单是同一段代码——`clsid=HKCU` 修不好时只有它能报出来。
  add_executable(aipy_shellmenu_shell_probe
    tests/tools/shellmenu_shell_probe.cpp)
  source_group("tests" FILES tests/tools/shellmenu_shell_probe.cpp)
  target_compile_definitions(aipy_shellmenu_shell_probe PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_compile_options(aipy_shellmenu_shell_probe PRIVATE
    /utf-8 /W4 /permissive-)
  target_link_libraries(aipy_shellmenu_shell_probe PRIVATE
    ole32 oleaut32 uuid shell32 shlwapi user32)

  # ── os.dll 的夹具 DLL ──
  #
  # 它是 `aipy_lib_os_dll` 的被调目标：那条测试验的是「脚本经 os.dll 能不能
  # 真的调到原生函数、签名有没有传错」。夹具必须是一个**真共享库**（不是
  # 静态库），否则 `LoadLibrary` 那条路径根本走不到。
  #
  # 以前借的是 `AiZipKernel.dll`——另一个仓库的产物。那个内核后来静态链进
  # `archive7z`，DLL 不再存在，于是这条测试变成「找不到夹具就失败」，而它
  # 验的东西与 AiZip 无关。夹具放进本项目后，判据只依赖本项目的构建。
  add_library(aipy_dll_probe SHARED tests/tools/dll_probe.cpp)
  source_group("tests" FILES tests/tools/dll_probe.cpp)
  target_compile_definitions(aipy_dll_probe PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_compile_options(aipy_dll_probe PRIVATE
    $<$<COMPILE_LANGUAGE:C,CXX>:/utf-8;/W4;/permissive->)
  set_target_properties(aipy_dll_probe PROPERTIES
    OUTPUT_NAME "dll_probe"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
endif()

# 载荷文件表：`--file 模块:角色=路径`。只给 `system.pylib` 用——它是唯一
# 一个装系统模块的归档，而组件只服务 `os.shellmenu`。
set(AIPY_SYSTEM_PAYLOAD_FLAGS)
set(AIPY_SYSTEM_PAYLOAD_DEPS)
if(WIN32)
  # `@register_component,unregister_component,component`：只有脚本真的用到
  # 动态菜单才带这个 dll。单纯用静态动词（`add` / `remove`）的程序只需要
  # 注册表，多一个 165 KB 的 dll 是白带的——而那正是「一刀切」。
  #
  # 三个函数都要列：`unregister_component` 是卸载路径，`component` 是查
  # 就绪状态。只列 `register_component` 的话，一个只做卸载的程序会因为
  # 没链 `register_component` 而拿不到 dll，卸载时删不掉它。
  list(APPEND AIPY_SYSTEM_PAYLOAD_FLAGS
       --file "os.shellmenu:shellmenu@register_component,unregister_component,component=$<TARGET_FILE:aipy_shellmenu_com>")
  # 组件重建后必须重新打进归档（否则升级后释放的还是旧组件），所以它要
  # 进 DEPENDS——写成 custom target 依赖只保证顺序，不保证「文件变了就重跑」。
  list(APPEND AIPY_SYSTEM_PAYLOAD_DEPS
       $<TARGET_FILE:aipy_shellmenu_com>)
  add_dependencies(aipy_pylib_system aipy_shellmenu_com)
endif()

add_custom_command(
  OUTPUT ${AIPY_SYSTEM_ARCHIVE}
  COMMAND ${AIPY_PYTHON}
          ${CMAKE_CURRENT_SOURCE_DIR}/tools/pcc/pack_pylib.py
          --module system
          --library $<TARGET_FILE:aipy_pylib_system>
          --platform ${AIPY_PYLIB_PLATFORM}
          ${AIPY_SYSTEM_SPEC_FLAGS}
          ${AIPY_SYSTEM_PAYLOAD_FLAGS}
          --output ${AIPY_SYSTEM_ARCHIVE}
  DEPENDS $<TARGET_FILE:aipy_pylib_system>
          ${CMAKE_CURRENT_SOURCE_DIR}/tools/pcc/pack_pylib.py
          ${AIPY_SYSTEM_PAYLOAD_DEPS}
  COMMENT "打包 system.pylib（系统模块）"
  VERBATIM)

# 合并之前的**分库归档**必须从构建目录删掉。
#
# 读取端先找 `<module>.pylib`、找不到再问 `system.pylib`，所以一份 11 月留下
# 的 `os.path.pylib` 会盖住新版合并包里的 `os.path`——症状是「函数级按需坏了」
# （旧包里 isfile/isdir 同处一个 obj），而源码与 CMake 全是分开的，排查会指向
# 链接器。这不是多虑：增量构建不会删已经不存在的产物，旧文件会一直留着。
#
# dist 那边已有同样的清理，这里补的是构建目录——`--lib-dir build` 与
# `--lib-dir dist` 走同一条查找路径，两边都必须干净。
set(AIPY_STALE_SPLIT_ARCHIVES)
foreach(spec ${AIPY_SYSTEM_MODULE_SPECS})
  string(REGEX REPLACE ":.*$" "" stale_module "${spec}")
  list(APPEND AIPY_STALE_SPLIT_ARCHIVES
       ${CMAKE_CURRENT_BINARY_DIR}/${stale_module}.pylib)
endforeach()
add_custom_target(aipy_clean_split_pylibs ALL
  COMMAND ${CMAKE_COMMAND} -E rm -f ${AIPY_STALE_SPLIT_ARCHIVES}
  COMMENT "清理合并前的分库归档残留"
  VERBATIM)
add_dependencies(aipy_clean_split_pylibs aipy_pylib_system)

# ── 单模块包：第三方库与测试夹具 ──
#
# 三行平行列表：目标名、对外模块名、是否进 dist。
#
# `threading` 是与系统库同构的样板——它不进 system.pylib，因为它的存在意义
# 就是证明「一个独立的第三方库能单独打包、单独按需链接」。`custom` 是同一
# 件事的**用户视角**版本：源码在 examples/custom/，从零到能 import 全在
# 一个目录里。
#
# 两者都不进 dist：dist 里出现它们等于告诉用户「这个库可以用」。
set(AIPY_STANDALONE_TARGETS text custom threading archive7z image)
set(AIPY_STANDALONE_NAMES text custom threading archive7z image)
set(AIPY_STANDALONE_PUBLISH OFF OFF ON ON ON)

set(AIPY_PYLIB_ARCHIVES ${AIPY_SYSTEM_ARCHIVE})
set(AIPY_DIST_PYLIB_ARCHIVES ${AIPY_SYSTEM_ARCHIVE})
list(LENGTH AIPY_STANDALONE_TARGETS standalone_count)
math(EXPR last_standalone "${standalone_count} - 1")
foreach(index RANGE ${last_standalone})
  list(GET AIPY_STANDALONE_TARGETS ${index} target_name)
  list(GET AIPY_STANDALONE_NAMES ${index} module_name)
  list(GET AIPY_STANDALONE_PUBLISH ${index} publish)
  set(archive ${CMAKE_CURRENT_BINARY_DIR}/${module_name}.pylib)
  # 整库链接型库：format handlers 靠静态初始化注册（见 CMakeLists 里
  # `archive7z` 那段的说明）。其它库按函数 /INCLUDE 抽取。
  set(whole_flag)
  if(target_name STREQUAL "archive7z")
    set(whole_flag --whole-archive)
  endif()
  list(APPEND AIPY_PYLIB_ARCHIVES ${archive})
  if(publish)
    list(APPEND AIPY_DIST_PYLIB_ARCHIVES ${archive})
  endif()
  add_custom_command(
    OUTPUT ${archive}
    COMMAND ${AIPY_PYTHON}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/pcc/pack_pylib.py
            --module ${module_name}
            --library $<TARGET_FILE:aipy_pylib_${target_name}>
            --symbol-prefix ${target_name}
            --platform ${AIPY_PYLIB_PLATFORM}
            ${whole_flag}
            --output ${archive}
    DEPENDS $<TARGET_FILE:aipy_pylib_${target_name}>
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/pcc/pack_pylib.py
    COMMENT "打包 ${module_name}.pylib"
    VERBATIM)
endforeach()

add_custom_target(aipy_pylibs ALL DEPENDS ${AIPY_PYLIB_ARCHIVES})

# ── core.pylib：语言运行时本身 ──
#
# `aipy.lib`（Value / 内建 / VM / 字节码加载器）、`aipy_base.lib`（UTF-8 与
# 平台无关工具）、`launcher.lib`（重链接入口）是**每一份产物都必须包含**的
# 东西。它们不是能力，是语言——所以不进 `src/libs/`、也不能像扩展库那样挑着装。
#
# 封成 `.pylib` 而不是散放在 `dist/lib` 里，是为了让发布目录的规则单一：
# **`.pylib` 都是可插拔的库，其中 `core` 是语言本身。** 散放的 `.lib` 与
# `.pylib` 长得像、语义却不同（一个是必须的、一个是可选的），混在一起没人
# 分得清。
#
# 三件套在归档里按**角色**命名（runtime / base / launcher），不是原始文件名：
# 读取端按角色取，不按文件名猜，于是「哪个是运行时、哪个是入口」是显式的。
set(AIPY_CORE_ARCHIVE ${CMAKE_CURRENT_BINARY_DIR}/core.pylib)
add_custom_command(
  OUTPUT ${AIPY_CORE_ARCHIVE}
  COMMAND ${AIPY_PYTHON}
          ${CMAKE_CURRENT_SOURCE_DIR}/tools/pcc/pack_pylib.py
          --module core
          --library $<TARGET_FILE:aipy>
          --library $<TARGET_FILE:aipy_base>
          --library $<TARGET_FILE:aipy_launcher>
          --library-role runtime
          --library-role base
          --library-role launcher
          --platform ${AIPY_PYLIB_PLATFORM}
          --no-functions
          --output ${AIPY_CORE_ARCHIVE}
  DEPENDS aipy aipy_base aipy_launcher
          ${CMAKE_CURRENT_SOURCE_DIR}/tools/pcc/pack_pylib.py
  COMMENT "打包 core.pylib（语言运行时）"
  VERBATIM)
add_custom_target(aipy_core_pylib ALL DEPENDS ${AIPY_CORE_ARCHIVE})

# ── 把 examples/ 下的每个脚本都打成 exe ──
#
# 这是交付形态的样板：构建一次就得到一批独立 exe，双击即可运行，不需要
# Python、不需要 .bc 放在旁边。
#
# 目录约定：`examples/` 根上是**语言**示例（基础语法与内建，不 import 任何
# `src/libs/` 下的库）；`examples/<模块>/` 是该库的示例，目录名就是脚本里写的
# 模块名（`examples/os.path/`）。两者用同一个循环打包，因为「怎么打包」是
# 同一件事，只有「判据」不同：语言示例与 CPython 逐字节对拍，库示例由那个
# 库自己的测试断言关键输出。
#
# 打包走 `pcc --exe`（编译 + 按需链接 + 纯文件追加），**不编译 C++**。
# 所以这里每加一个示例只是多一次几百 KB 的文件复制，而不是多一个编译单元。
#
# `DEPENDS` 必须是**归档文件**（`${AIPY_PYLIB_ARCHIVES}` /
# `${AIPY_CORE_ARCHIVE}`），不能写 `aipy_pylibs` 这种 custom target 名。
# CMake 对 custom target 只建立**顺序**依赖，不建立文件级依赖：库改了、
# `system.pylib` 重打了，示例 exe 仍然不会重新打包。症状是「改了 ui 的绘制
# 代码，跑示例看到的还是旧样子」——而人会去怀疑绘制代码没生效。实测踩过：
# `view.cpp` 21:45 就更新了，`dashboard.exe` 还停在 21:20。
#
# 变量在这里才定义（归档块在上面），所以这个循环也必须在归档块之后。
#
# 产物目录可配置：默认落在构建目录的 `examples/` 子目录里，构建目录保持
# 「一眼看出哪些是 CMake 自己的东西」。设成构建目录本身就是另一种合理用法
# （`-DAIPY_EXAMPLE_DIR=<build>`）：一个目录进去就是一堆可双击的 exe，
# 不用再往下一层找。两种都由使用者选，不在这里替人决定。
set(AIPY_EXAMPLE_DIR "${CMAKE_CURRENT_BINARY_DIR}/examples"
    CACHE PATH "examples 产物输出目录")

if(AIPY_PYTHON)
  set(AIPY_EXAMPLE_EXES)

  # 语言示例：examples/*.py
  file(GLOB AIPY_LANGUAGE_EXAMPLES CONFIGURE_DEPENDS
       ${CMAKE_CURRENT_SOURCE_DIR}/examples/*.py)
  foreach(script ${AIPY_LANGUAGE_EXAMPLES})
    get_filename_component(stem ${script} NAME_WE)
    set(example_exe ${AIPY_EXAMPLE_DIR}/${stem}.exe)
    add_custom_command(
      OUTPUT ${example_exe}
      COMMAND ${CMAKE_COMMAND} -E make_directory ${AIPY_EXAMPLE_DIR}
      COMMAND $<TARGET_FILE:pcc>
              --exe ${script} ${example_exe}
              --build-dir ${CMAKE_CURRENT_BINARY_DIR}
              --lib-dir $<TARGET_FILE_DIR:aipy_pylib_system>
      DEPENDS ${script} pcc aipy_launcher
              ${AIPY_PYLIB_ARCHIVES} ${AIPY_CORE_ARCHIVE}
      COMMENT "打包示例 ${stem}.exe"
      VERBATIM)
    list(APPEND AIPY_EXAMPLE_EXES ${example_exe})
  endforeach()

  # 库示例：examples/<模块>/*.py
  #
  # 模块列表来自**目录名**而不是 `src/libs/` 下的目标名：`os.path` 与 `os_path`
  # 是同一件事的两种写法，只认脚本里写的那个（读目录的人也不必对照表）。
  #
  # 先 GLOB 所有条目再筛目录：`file(GLOB ... examples/*/)` 的尾部斜杠在
  # CMake 里匹配不到任何东西（实测：一个目录都没进列表，而构建零报错）。
  file(GLOB AIPY_EXAMPLE_ENTRIES CONFIGURE_DEPENDS
       ${CMAKE_CURRENT_SOURCE_DIR}/examples/*)

  # ── 被 import 的模块文件不是示例入口 ──
  #
  # `examples/shop/` 里那几份是 `04_tool.py` 用 `from shop.money import ...`
  # 引入的模块，本身不是能独立运行的程序。把它们当主脚本打包会直接失败
  # （`format_amount` 不是内建），而那不是缺陷，是判据放错了对象。
  #
  # 判据与 `tests/libs/libtest.py` 的 `check_examples` 是**同一条**：被别的
  # 示例 import 过的文件不算入口。不用「在不在子目录里」判断——`examples/os/`
  # 也在子目录里、却是独立示例；用 import 关系判断，新增模块时不必回来
  # 登记任何清单（清单永远会漏）。
  #
  # ── 为什么按「文件名 + import 名」粗匹配而不是按完整路径 ──
  #
  # import 名是相对**导入方所在目录**的：`examples/ui/recyclerview/list_view.py`
  # 里写的是 `from model import ...`，展开成 `model.py` 只要与本文件同目录。
  # CMake 里做完整的路径展开会变成一个很小的算法；这里用「文件 stem 是否出现
  # 在 ` import <stem> ` 里」这一条近似——它只会**多**跳过（把同名模块当模块），
  # 而多跳一个文件在测试里立刻报「未登记」，不会静默。
  file(GLOB_RECURSE AIPY_EXAMPLE_SOURCES CONFIGURE_DEPENDS
       ${CMAKE_CURRENT_SOURCE_DIR}/examples/*.py)
  set(AIPY_EXAMPLE_SOURCE_TEXT "")
  foreach(source ${AIPY_EXAMPLE_SOURCES})
    file(READ "${source}" source_body)
    string(APPEND AIPY_EXAMPLE_SOURCE_TEXT "${source_body}\n")
  endforeach()
  string(REGEX REPLACE "[ \t\r\n]+" " " AIPY_EXAMPLE_SOURCE_TEXT
         "${AIPY_EXAMPLE_SOURCE_TEXT}")

  foreach(dir ${AIPY_EXAMPLE_ENTRIES})
    if(NOT IS_DIRECTORY ${dir})
      continue()
    endif()
    get_filename_component(module ${dir} NAME)
    # 递归：`examples/ui/recyclerview/` 这类把一组示例收进子目录的布局也要被
    # 扫到。不递归时它们既不会被打包、也不会进 `aipy_example_linking`，而
    # 那两处静默跳过看起来和通过一样。
    file(GLOB_RECURSE lib_examples CONFIGURE_DEPENDS ${dir}/*.py)
    if(NOT lib_examples)
      continue()
    endif()
    set(out_dir ${AIPY_EXAMPLE_DIR}/${module})
    # 资源目录也要进依赖：`examples/ui/assets/main.xml` 改了却不重新打包，
    # 症状是「改了 XML 界面没变」——而人会怀疑是解析器缓存住了。
    file(GLOB_RECURSE lib_assets CONFIGURE_DEPENDS
         ${dir}/assets/*
         ${dir}/*/assets/*)
    foreach(script ${lib_examples})
      # 这一份被别人 import 着，说明它是模块而不是示例入口。
      #
      # ── 判据必须与编译器一致：import 名相对**入口脚本所在目录** ──
      #
      # 编译器按入口那一层解析点分名（`shop/receipt.py` 里的
      # `from shop.money import ...` 也去入口层的 `shop/money.py` 找），所以
      # 这里对每个可能的名字，从本文件所在目录一路往上试到示例根目录。
      # 只按「导入方自身目录」判断会漏掉 `shop.money`（它拼成
      # `shop/shop/money.py`），症状是 `shop/money.py` 被当成入口去打包、
      # 然后报错。
      #
      # 三种写法都要认：从示例根看（`shop.money`）、从 topic 根看
      # （`recyclerview.model`）、同目录直接写（`model`）。
      get_filename_component(script_dir ${script} DIRECTORY)
      set(script_is_module FALSE)
      set(probe_dir ${script_dir})
      while(TRUE)
        file(RELATIVE_PATH probe_rel "${probe_dir}" "${script}")
        string(REGEX REPLACE "\\.py$" "" probe_dotted "${probe_rel}")
        string(REPLACE "/" "." probe_dotted "${probe_dotted}")
        string(REPLACE "." "\\." probe_dotted_re "${probe_dotted}")
        if(AIPY_EXAMPLE_SOURCE_TEXT MATCHES " (import|from) ${probe_dotted_re} ")
          set(script_is_module TRUE)
          break()
        endif()
        get_filename_component(parent_dir ${probe_dir} DIRECTORY)
        if(parent_dir STREQUAL probe_dir OR
           NOT parent_dir MATCHES "^${CMAKE_CURRENT_SOURCE_DIR}/examples")
          break()
        endif()
        set(probe_dir ${parent_dir})
      endwhile()
      if(script_is_module)
        continue()
      endif()
      get_filename_component(stem ${script} NAME_WE)
      # 产物保留子目录结构（`examples/ui/recyclerview/list_view.py` →
      # `build/examples/ui/recyclerview/list_view.exe`）。摊平到一层会让
      # 不同子目录里的同名脚本互相覆盖，而且产物目录看起来与源码目录不一致
      # ——改哪个 exe 对应哪份脚本要多想一步。
      file(RELATIVE_PATH script_sub ${dir} ${script})
      get_filename_component(script_sub_dir ${script_sub} DIRECTORY)
      if(script_sub_dir)
        set(example_dir ${out_dir}/${script_sub_dir})
      else()
        set(example_dir ${out_dir})
      endif()
      set(example_exe ${example_dir}/${stem}.exe)
      add_custom_command(
        OUTPUT ${example_exe}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${example_dir}
        COMMAND $<TARGET_FILE:pcc>
                --exe ${script} ${example_exe}
                --build-dir ${CMAKE_CURRENT_BINARY_DIR}
                --lib-dir $<TARGET_FILE_DIR:aipy_pylib_system>
        DEPENDS ${script} ${lib_assets} pcc aipy_launcher
                ${AIPY_PYLIB_ARCHIVES} ${AIPY_CORE_ARCHIVE}
        COMMENT "打包 ${module} 示例 ${stem}.exe"
        VERBATIM)
      list(APPEND AIPY_EXAMPLE_EXES ${example_exe})
    endforeach()
  endforeach()

  # ALL：默认构建就产出，不用记得单独跑一个目标。
  add_custom_target(aipy_examples_exe ALL DEPENDS ${AIPY_EXAMPLE_EXES})
else()
  message(WARNING "找不到 Python，跳过示例打包（examples/*.exe 不会生成）")
endif()


set(AIPY_DIST_COMMANDS)

# ── dist 不带任何配置文件 ──
#
# 曾经有一个 `link_recipe.json` 记录「链接器在哪、运行时在哪个归档、要链哪些
# 系统库」。三项逐一实测后都不该存在：
#
#   linker     是**打包那台机器**的事实，不是构建机的事实。写进发布件，
#              换台机器就失效，而对方明明装着链接器（实测过这种误报）。
#              现在由 pcc 自己找：PATH → vswhere。
#   libraries  MSVC 的 .obj 自带 /DEFAULTLIB，链接器自己会引入。实测（含
#              线程库的四份示例）去掉清单后打包与运行都正常。留着它等于
#              把 Windows 的库名固化进发布件，换平台要重打一份。
#   core       固定是 `lib/core.pylib`，每个 dist 都同一个值——写进代码。
#
# 于是 dist 是纯的「一个二进制 + 一个归档目录」，拷到任何机器都能用。
add_custom_target(aipy_dist ALL
  # dist/lib 整体重建而不是逐个删：发布目录必须精确，靠一张「要删哪些旧文件」
  # 的清单永远漏得掉一个（实测漏过 text.pylib）。全量重建只有代价是每次
  # 重拷约 1 MB，而它换来的是「目录里有什么」这件事不再依赖历史。
  COMMAND ${CMAKE_COMMAND} -E remove_directory ${AIPY_DIST_DIR}/lib
  COMMAND ${CMAKE_COMMAND} -E make_directory ${AIPY_DIST_DIR}/lib
  # 清掉旧布局的残留：Python 版编译器目录、根上的 .pylib、以及早已被
  # lib/launcher.lib 取代的 launcher.obj；配方文件也已取消。
  #
  # 旧的分库 .pylib 一并删掉：合并之后它们不该以任何形态留在发布目录里，
  # 否则「哪个在生效」又变成两个答案（读取端先找 `<module>.pylib`，留下
  # 一份旧的就会盖住 system.pylib 里的新版）。
  COMMAND ${CMAKE_COMMAND} -E remove_directory ${AIPY_DIST_DIR}/aipyic
  COMMAND ${CMAKE_COMMAND} -E remove
          ${AIPY_DIST_DIR}/link_recipe.json
          ${AIPY_DIST_DIR}/launcher.obj
          ${AIPY_DIST_DIR}/fs.pylib
          ${AIPY_DIST_DIR}/json.pylib
          ${AIPY_DIST_DIR}/text.pylib
          ${AIPY_DIST_DIR}/threading.pylib
          ${AIPY_DIST_DIR}/time.pylib
          ${AIPY_DIST_DIR}/os.pylib
          ${AIPY_DIST_DIR}/os.path.pylib
          ${AIPY_DIST_DIR}/sys.pylib
          ${AIPY_DIST_DIR}/os.tray.pylib
          ${AIPY_DIST_DIR}/os.fileassoc.pylib
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          $<TARGET_FILE:pcc> ${AIPY_DIST_DIR}/pcc.exe
  # 布局编译器单独发一份。`pcc --exe` 已经内置同一份代码，所以它不是
  # 「打包必需」——但它让「XML 只存在于构建期」这件事有一个能看见、能单独
  # 跑、能把产物 dump 出来的工具。作者只想改一份布局时，不必打整个包。
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          $<TARGET_FILE:layoutc> ${AIPY_DIST_DIR}/layoutc.exe
  # `.pylib` 从构建目录拷过来：构建期已经打好了，dist 只是搬运。
  # 只拷要发布的那些（text 是测试夹具，不进 dist）。
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${AIPY_DIST_PYLIB_ARCHIVES} ${AIPY_DIST_DIR}/lib/
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${AIPY_CORE_ARCHIVE} ${AIPY_DIST_DIR}/lib/core.pylib
  DEPENDS pcc layoutc aipy_pylibs aipy_core_pylib
          ${CMAKE_CURRENT_SOURCE_DIR}/tools/pcc/pack_pylib.py
  COMMENT "拷贝发布件到 ${AIPY_DIST_DIR}"
  VERBATIM)

if(AIPY_BUILD_TESTS)
  enable_testing()
  add_executable(aipy_tests
    tests/test_framework.cpp
    tests/test_value.cpp
    tests/test_property.cpp
  )
  target_link_libraries(aipy_tests PRIVATE aipy)
  add_test(NAME aipy_tests COMMAND aipy_tests)
  add_test(NAME aipy_standalone COMMAND aipy_standalone)

  # VM 的端到端测试：先跑 Python 编译器生成字节码，再让 C++ 侧执行。
  # 这一步同时校验「操作码表两边一致」——顺序错一条就是全部指令错位，
  # 而症状是「结果莫名其妙」而不是崩溃。
  #
  # 字节码在**构建期**生成而不是入库：它是派生物，脚本改一行就该重新生成。
  # 曾经把它留在目录里手动生成，结果改完脚本忘了跑，测试对着旧字节码
  # 报了两次假失败。
  add_executable(aipy_vm_tests tests/test_vm.cpp)
  target_link_libraries(aipy_vm_tests PRIVATE aipy)

  # 字节码必须由 Python 编译器生成，没有解释器就跳过这几条（与
  # aipy_layers 一致）：仓库里不再存派生物，所以没有兜底路径可退。
  if(NOT AIPY_PYTHON)
    message(WARNING "找不到 Python，跳过 VM 的端到端测试")
  else()
    set(AIPY_BYTECODE_DIR ${CMAKE_CURRENT_BINARY_DIR}/bytecode)
    file(GLOB AIPY_VM_SCRIPTS CONFIGURE_DEPENDS
         ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/*.py)
    add_custom_command(
      OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/bytecode.stamp
      COMMAND ${CMAKE_COMMAND} -E make_directory ${AIPY_BYTECODE_DIR}
      COMMAND ${AIPY_PYTHON}
              ${CMAKE_CURRENT_SOURCE_DIR}/tests/build_bytecode.py
              $<TARGET_FILE:pcc>
              --output-dir ${AIPY_BYTECODE_DIR}
      COMMAND ${CMAKE_COMMAND} -E touch ${CMAKE_CURRENT_BINARY_DIR}/bytecode.stamp
      DEPENDS ${AIPY_VM_SCRIPTS}
              ${CMAKE_CURRENT_SOURCE_DIR}/tests/build_bytecode.py
              ${CMAKE_CURRENT_SOURCE_DIR}/tools/pcc/src/codegen/tables.cpp
              ${CMAKE_CURRENT_SOURCE_DIR}/include/aipy/vm.h
              ${CMAKE_CURRENT_SOURCE_DIR}/src/builtins.cpp
              pcc
      COMMENT "生成 VM 测试字节码"
      VERBATIM)
    add_custom_target(aipy_bytecode DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/bytecode.stamp)
    add_dependencies(aipy_vm_tests aipy_bytecode)

    add_test(NAME aipy_vm_tests COMMAND aipy_vm_tests ${AIPY_BYTECODE_DIR})

    # ── 从 C++ 反向调用脚本（`host::Env`）──
    #
    # 单独一个可执行文件而不是并进 aipy_tests：那一条验的是「值层与内建的
    # 语义」，一条用例一个断言，不需要编译器；这一条要真的加载字节码、跑
    # 类与实例，是端到端的东西。混在一起会让「红了是值层偏了还是反向调用
    # 坏了」分不清。
    add_executable(aipy_host_tests tests/test_host.cpp)
    target_link_libraries(aipy_host_tests PRIVATE aipy)
    add_dependencies(aipy_host_tests aipy_bytecode)
    add_test(NAME aipy_host
             COMMAND aipy_host_tests ${AIPY_BYTECODE_DIR})

    # 编译器移植的验收：C++ 版与 Python 版必须产出**逐字节相同**的字节码，
    # 报错文案的语义也要一致（C++ 版是英文，所以比的是翻译后的一致性）。
    #
    # Python 版在这里降级成 oracle：它不进 dist/，只当标尺。
    add_test(NAME aipy_compiler_parity
             COMMAND ${AIPY_PYTHON}
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_compiler_parity.py
                     $<TARGET_FILE:pcc>)

    # 反汇编器与 C++ 加载器读同一份文件、各自解码。两边对不上说明格式
    # 定义或打包有 bug——这是唯一能自动发现的「静默错位」证据。
    add_test(NAME aipy_disasm
             COMMAND $<TARGET_FILE:pcc> --disasm
                     ${AIPY_BYTECODE_DIR}/control.bc)

    # 语言示例：01/02/04 与 CPython 输出逐字节比对，03 校验关键行，
    # 并把每一份都打包成 exe 实跑一遍（交付形态必须真的能跑）。
    # 示例过时的受害者是照着它写代码的新用户，所以它必须进测试。
    #
    # 只跑 `examples/` 根上的脚本：库示例在 `examples/<模块>/`，由各自的
    # `aipy_lib_<库>` 测试打包并实跑，判据与这里不同（不与 CPython 对拍）。
    add_test(NAME aipy_examples
             COMMAND ${AIPY_PYTHON}
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_examples.py
                     $<TARGET_FILE:pcc>
                     $<TARGET_FILE:aipy_run>
                     ${CMAKE_CURRENT_BINARY_DIR}
                     $<TARGET_FILE_DIR:aipy_pylib_system>)

    # `class X(Activity)` 的展开路径：self.x → 模块变量、self.m() → m()。
    # 这条路径在 CPython 里跑不了（没有 Activity），所以不能塞进示例；
    # 但它有三处会静默算错的地方（global 检查误拦、方法前向调用、
    # 增强赋值），必须真的跑。期望值手写，用例刻意写短以便一眼核对。
    add_test(NAME aipy_activity
             COMMAND ${AIPY_PYTHON}
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_activity.py
                     $<TARGET_FILE:pcc>
                     $<TARGET_FILE:aipy_run>)

    # pylib 按需链接：造两个 exe（一个链了 text_pylib、一个没链），
    # 断言前者能调、后者报「没有链接进来」，且不用扩展的产物里没有
    # pylib 符号。三条都会静默出错，只能真的链接并运行来验。
    add_test(NAME aipy_pylib
             COMMAND ${AIPY_PYTHON}
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_pylib.py
                     $<TARGET_FILE:pcc>
                     ${CMAKE_CURRENT_BINARY_DIR}
                     $<TARGET_FILE_DIR:aipy_pylib_text>)

    # ── 库的示例与测试：`examples/<模块>/` + `tests/libs/check_<库>.py` ──
    #
    # 库的示例与测试是**库的一部分**，所以它们按模块名分目录，而不是塞进
    # `examples/` 根上或 `tests/` 根上：
    #
    #   examples/threading/        这个库怎么用（由 check_threading.py 实跑）
    #   tests/libs/check_threading.py   这个库的判据（功能 + 按需 + 示例）
    #
    # 这一段是循环而不是清单：加一个库只需要新目录 + 两条宏，测试和示例
    # 自动跟上。清单式写法的代价是「加库要回来改两处顶层列表」，而漏改
    # 不会报错——那个库就这样静静地没有任何测试。
    # 每个库一个测试、各自独立：合进 `system.pylib` 只是打包形态变了，
    # 失败时的判据仍然按模块分开——一份测试同时验九个库，红了分不清是
    # 注册坏了、按需链接坏了，还是某个模块的语义和 CPython 对不上。
    set(AIPY_LIB_MODULES
        fs os os.path time json archive sys threading os.tray os.fileassoc
        os.shellmenu os.filedialog os.dll custom ui archive7z os.registry
        image)
    foreach(module ${AIPY_LIB_MODULES})
      # `os.path` → 测试文件名 `check_os_path.py`
      string(REPLACE "." "_" target_key ${module})
      set(script ${CMAKE_CURRENT_SOURCE_DIR}/tests/libs/check_${target_key}.py)
      if(NOT EXISTS ${script})
        # 没有测试的库是可疑的：要么忘了写，要么判据被塞进了别处。
        message(WARNING "${module} 没有 tests/libs/check_${target_key}.py")
        continue()
      endif()
      add_test(NAME aipy_lib_${target_key}
               COMMAND ${AIPY_PYTHON} ${script}
                       $<TARGET_FILE:pcc>
                       ${CMAKE_CURRENT_BINARY_DIR}
                       $<TARGET_FILE_DIR:aipy_pylib_system>
                       # 第四个参数只有 os.dll 用：夹具 DLL（dll_probe.dll）
                       # 所在目录。其它库会忽略多余的位置参数。
                       ${CMAKE_CURRENT_BINARY_DIR}
                       # 第五个参数只有 os.shellmenu 用：组件 COM 探针所在目录。
                       # 那个目录里同时有两个探针——`aipy_shellmenu_probe`
                       # 验组件本体（不看注册表），
                       # `aipy_shellmenu_shell_probe` 验外壳会不会按登记加载它。
                       $<TARGET_FILE_DIR:aipy_shellmenu_probe>)
    endforeach()

    # 每份示例的链接都是**恰好**按需的：字节码里的扩展表 == 产物注册节。
    #
    # 为什么不并进上面那个循环：那边验的是「这个库提供什么、某个函数能不能
    # 调」，判据是固定期望值。这一条的判据是「调什么链什么，不多不少」，覆盖
    # `examples/` 下**每一份**脚本（语言示例也一起），走的是另一条代码路径。
    #
    # 为什么必须单列：按需链接退化时症状极轻——功能全对、测试全绿，只有产物
    # 偏大。所以判据必须是「恰好」而不是「包含」：断言「产物里有 greet」在整
    # 库链接时同样成立，等于没验。
    if(AIPY_PYTHON)
      add_test(NAME aipy_example_linking
               COMMAND ${AIPY_PYTHON}
                       ${CMAKE_CURRENT_SOURCE_DIR}/tests/libs/check_example_linking.py
                       $<TARGET_FILE:pcc>
                       ${CMAKE_CURRENT_BINARY_DIR}
                       $<TARGET_FILE_DIR:aipy_pylib_system>)
    endif()


    # ── 本地模块 import ──
  #
  # 这一条单独出去，不并进 aipy_examples：那一条的判据是「语言示例与 CPython
  # 输出一致」，而本地模块的语义**刻意**与 CPython 不同（编译期静态拼接，
  # 没有运行期模块对象、循环 import 直接拒绝）。把两种判据混在一起，红了
  # 分不清是语义偏了还是模块解析坏了。
  #
  # 它同时守着「不用这个功能的人不受影响」：最后两条用例编一份没有 import
  # 的脚本，断言输出与 CPython 逐字节一致。这条容易退化的地方不是功能本身，
  # 而是为它改动的公共路径（globalSlot / rawFunctionIndex）。
  if(AIPY_PYTHON)
    add_test(NAME aipy_import
             COMMAND ${AIPY_PYTHON}
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/libs/check_import.py
                     $<TARGET_FILE:pcc>
                     $<TARGET_FILE:aipy_run>)
    # `aipy_run` 不链 pylib，但用例里有一条要把脚本打包成 exe 再跑，所以
    # 依赖归档：没有它们 `--exe` 会因为找不到 core.pylib 失败。
    set_tests_properties(aipy_import PROPERTIES
                         DEPENDS "aipy_pylib;aipy_dist")
  endif()

  # ── 两个「逐字节对拍」的补充判据 ──
    #
    # 它们不属于上面那个循环：循环按模块一条，而这两个验的是**某个函数与
    # CPython 的细节一致性**，判据是「两边跑同一段逻辑，输出逐字节相同」。
    #
    # 为什么不并进 check_fs.py：那边断言的是「fs 提供哪些函数、按需链接对
    # 不对」，判据是固定的期望值。混进来会让「这一条红了是语义偏了还是按需
    # 坏了」变得分不清。
    #
    # `fs.open` 是最容易记错的一处（write 返回字符数、readline 保留行尾、
    # seek 允许越过末尾），而 `input()` 的提示语位置与 EOF 文案也只能对拍。
    foreach(probe fs_open input)
      add_test(NAME aipy_${probe}
               COMMAND ${AIPY_PYTHON}
                       ${CMAKE_CURRENT_SOURCE_DIR}/tests/libs/check_${probe}.py
                       $<TARGET_FILE:pcc>
                       ${CMAKE_CURRENT_BINARY_DIR}
                       $<TARGET_FILE_DIR:aipy_pylib_system>)
    endforeach()
  endif()

  # 语义对拍：同一份脚本，CPython 跑一遍、VM 跑一遍，逐变量比较。
  #
  # 比 C++ 单测强在哪：单测的期望值是人手写的，写错就永远绿。这里的事实
  # 来源是 CPython 自己——脚本改了期望值自动跟着变。
  if(AIPY_PYTHON)
    add_test(NAME aipy_vm_semantics
             COMMAND ${AIPY_PYTHON}
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_vm_semantics.py
                     $<TARGET_FILE:pcc>
                     $<TARGET_FILE:aipy_vm_dump>)
  endif()

  # ── 合并成 system.pylib 之后的验收 ──
  #
  # 两条用户能感知的承诺，在合并之后都只能靠这个测试守着：
  #
  #   * 按需链接仍精确到函数（不是「库个数变了所以整库链接也看不出来」）
  #   * `<module>.pylib` 仍优先于 system.pylib（用户能替换系统实现）
  #
  # 第二条尤其容易丢：合并之后构建目录里不再有 `fs.pylib`，任何「找一份
  # 现成的分库包来覆盖」的写法都会静默跳过——跳过看起来和通过一样。
  if(AIPY_PYTHON)
    add_test(NAME aipy_merged_pylib
             COMMAND ${AIPY_PYTHON}
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/probe_merged_pylib.py
                     ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(aipy_merged_pylib PROPERTIES
                         ENVIRONMENT "PYTHONUTF8=1")
  endif()

  # 边界守护在**本项目自己**的 CTest 里，而不是只由消费方检查。
  # 理由见 tools/check_no_ui.py 头部：AiPy 被单独复制的场景才是最需要它的时候。
  if(AIPY_PYTHON)
    add_test(NAME aipy_layers
             COMMAND ${AIPY_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_no_ui.py)
  else()
    message(WARNING "找不到 Python，跳过 aipy_layers 边界检查（不影响构建）")
  endif()

  # Design.md 第 4 节的两条：pylib 标准化（系统库与用户库同一套宏）
  # 与跨平台预留（平台细节集中在 toolchain.py）。两条退化时都不会报错，
  # 只能靠结构断言守住。
  if(AIPY_PYTHON)
    add_test(NAME aipy_standard
             COMMAND ${AIPY_PYTHON}
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_standard.py
                     ${CMAKE_CURRENT_SOURCE_DIR})
  endif()

  # 跨 `.obj` 调用：本项目关 `/GL`（铁律四），所以跨编译单元调用**无法内联**。
  # 一个函数放在哪个 `.cpp` 里，因此直接决定产物大小，而代码里看不出来。
  #
  # 两次实测踩过：
  #   * `io::toNativeUtf8` 在 `os.listdir` 的逐项目录循环里，跨 obj 后 +1024 B
  #   * `io::toNativePath` 与 `reasonOf` 同处一个 obj，抽出前者连带后者 +512 B
  #
  # 判据不是「禁止跨 obj」（共用层本来就是跨的），而是「每个跨 obj 的调用点
  # 都被明确分类过」：热循环里的必须 inline，只被一处调用的必须写明理由。
  # 顺带禁掉 iostream / sstream / regex / locale 这类重量级头。
  if(AIPY_PYTHON)
    add_test(NAME aipy_cross_obj
             COMMAND ${AIPY_PYTHON}
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_cross_obj.py
                     ${CMAKE_CURRENT_SOURCE_DIR})
  endif()

  # dist/ 的发布契约：只有 .pylib、core 带齐三个角色、只用它就能打包。
  #
  # 为什么单列一条：任何功能测试都发现不了「发布目录里多了一个裸 .lib」——
  # 那个文件不影响构建、不影响运行，只是让人不知道该不该删。而它是真实
  # 发生过的问题（`aipy.lib` / `aipy_base.lib` / `launcher.lib` 曾被问
  # 「能不能删」，`text.pylib` 曾混进发布目录）。
  if(AIPY_PYTHON)
    add_test(NAME aipy_dist
             COMMAND ${AIPY_PYTHON}
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_dist.py
                     ${AIPY_DIST_DIR})
  endif()
endif()
