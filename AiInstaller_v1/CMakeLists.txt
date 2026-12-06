cmake_minimum_required(VERSION 3.20)
project(AiInstaller CXX)

# AiInstaller：通用安装器
#
# 交付两样东西：
#
#   AiSetup.exe       通用安装器。脚本写在 app/install.py，用 pcc 打成 exe；
#                     界面是 app/assets/setup.xml，构建期编成二进制资源。
#   aiinstaller_pack  打包器。把清单与逐文件压缩块追加到安装包副本末尾。
#
# 应用侧只写一份 setup.ini 加一堆文件，调 aiinstaller_add_package 打成品包，
# 不为安装界面写一行代码，也不重新编译安装器。
#
# 它负责所有应用共通的安装事实：装到哪个盘、落盘、执行清单里的初始化命令、
# 生成卸载工具、卸载时删文件与撤销。应用私有的系统集成（右键菜单、文件
# 关联）走清单里的命令行，不在这里写死。

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
  message(FATAL_ERROR "AiInstaller 目前只实现了 Windows 后端")
endif()

# 静态链接 CRT，免安装运行库
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

# ── AiPy：pcc 与 core.pylib ──
#
# AiSetup.exe 是 AiPy 产物，构建它需要 pcc 和语言运行时。两种接法：
#
#   1. 同级目录有 AiPy 源码（默认）→ 直接引入，一条命令出全部产物。
#   2. 已经有一份 AiPy 的 dist → 传 -DAISETUP_PCC=... -DAISETUP_LIB_DIR=...
#      并关掉 AISETUP_BUILD_AIPY，下游工程不必重复编一遍 VM。
option(AISETUP_BUILD_AIPY "从同级 AiPy 源码构建 pcc 与 core.pylib" ON)

# AiPy 的变量只在它自己的目录作用域里，传不到这里：AIPY_PYTHON 与
# AIPY_CORE_ARCHIVE 都得按约定位置自己算一遍。
set(AISETUP_AIPY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../AiPy)
set(AISETUP_AIPY_BINARY_DIR ${CMAKE_BINARY_DIR}/AiPy)

if(AISETUP_BUILD_AIPY)
  if(NOT TARGET pcc)
    # 只借 pcc 与运行时：测试与示例与本库无关，关掉能省一大截构建时间。
    set(AIPY_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    # dist 默认写进 AiPy 源码树；作为子目录引入时不该往别人的工作区里写。
    set(AIPY_DIST_DIR "${CMAKE_BINARY_DIR}/aipy-dist" CACHE PATH "" FORCE)
    add_subdirectory(${AISETUP_AIPY_DIR} ${AISETUP_AIPY_BINARY_DIR})
  endif()
  set(AISETUP_PCC $<TARGET_FILE:pcc>)
  # core.pylib 落在 AiPy 子目录的构建目录里，名字由它的 CMakeLists 定死。
  set(AISETUP_CORE_PYLIB ${AISETUP_AIPY_BINARY_DIR}/core.pylib)
  set(AISETUP_SYSTEM_PYLIB ${AISETUP_AIPY_BINARY_DIR}/system.pylib)
  set(AISETUP_THREADING_PYLIB ${AISETUP_AIPY_BINARY_DIR}/threading.pylib)
  # AiPy 会把 AIPY_PYTHON 找到并存进缓存；这里只是兜底（比如 pcc 已存在、
  # 上面那次 add_subdirectory 被跳过）。
  if(DEFINED AIPY_PYTHON)
    set(AISETUP_PYTHON ${AIPY_PYTHON})
  endif()
  if(NOT AISETUP_PYTHON)
    find_program(AISETUP_PYTHON NAMES python3 python)
  endif()
  if(NOT AISETUP_PYTHON)
    message(FATAL_ERROR "找不到 python（打包 setup.pylib 需要它）：加 -DAISETUP_PYTHON=<python.exe>")
  endif()
else()
  if(NOT AISETUP_PCC OR NOT AISETUP_LIB_DIR)
    message(FATAL_ERROR
      "关掉 AISETUP_BUILD_AIPY 时必须同时给出：\n"
      "  -DAISETUP_PCC=<pcc.exe>\n"
      "  -DAISETUP_LIB_DIR=<含 core.pylib 的目录>")
  endif()
  set(AISETUP_CORE_PYLIB "${AISETUP_LIB_DIR}/core.pylib")
  set(AISETUP_SYSTEM_PYLIB "${AISETUP_LIB_DIR}/system.pylib")
  set(AISETUP_THREADING_PYLIB "${AISETUP_LIB_DIR}/threading.pylib")
  if(NOT AISETUP_PYTHON)
    find_program(AISETUP_PYTHON NAMES python3 python)
  endif()
  if(NOT AISETUP_PYTHON)
    message(FATAL_ERROR "找不到 python（打包 setup.pylib 需要它）：加 -DAISETUP_PYTHON=<python.exe>")
  endif()
endif()

# pack_pylib.py 是构建期工具，dist 里不发它。源码树在场时用它，否则
# 由调用方用 -DAISETUP_PACK_PYLIB=... 指一份。
if(NOT AISETUP_PACK_PYLIB)
  set(AISETUP_PACK_PYLIB ${AISETUP_AIPY_DIR}/tools/pcc/pack_pylib.py)
endif()
if(NOT EXISTS ${AISETUP_PACK_PYLIB})
  message(FATAL_ERROR
    "找不到 pack_pylib.py：${AISETUP_PACK_PYLIB}\n"
    "它只在 AiPy 源码树里，用 -DAISETUP_PACK_PYLIB=<path> 指定。")
endif()

# ── setup pylib ──
#
# 安装器要做的系统动作（解压、写注册表、提权、收尾）都在这里，以 pylib 的
# 形式被 app/install.py 调用。函数级按需链接的粒度是 .obj，所以每个导出
# 函数独占一个 fn_*.cpp——写在一个文件里会连带拉进整份实现。
set(SETUP_PYLIB_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/src/libs/setup)

add_library(aipy_pylib_setup STATIC
  ${SETUP_PYLIB_ROOT}/src/module.cpp
  ${SETUP_PYLIB_ROOT}/src/util.cpp
  ${SETUP_PYLIB_ROOT}/src/registry.cpp
  ${SETUP_PYLIB_ROOT}/src/package.cpp
  ${SETUP_PYLIB_ROOT}/src/install_state.cpp
  ${SETUP_PYLIB_ROOT}/src/system.cpp
  ${SETUP_PYLIB_ROOT}/src/config.cpp
  ${SETUP_PYLIB_ROOT}/src/script_util.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_self_path.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_is_elevated.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_can_write_machine_registry.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_package_manifest.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_package_has_payload.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_package_file_size.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_package_matches.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_package_files.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_package_extract.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_copy_self_to.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_embed_manifest.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_missing_directories.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_register_uninstall.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_unregister_uninstall.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_query_installed.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_installed_scope.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_create_shortcut.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_remove_shortcut.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_relaunch_elevated.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_list_volumes.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_default_install_dir.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_run.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_launch.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_schedule_cleanup.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_show_message.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_exit_process.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_apply_config.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_remove_config.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_remove_empty_dir.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_delete_on_reboot.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_replace_on_reboot.cpp
  ${SETUP_PYLIB_ROOT}/src/fn_remove_file_ex.cpp
  ${SETUP_PYLIB_ROOT}/src/file_removal.cpp
)

target_include_directories(aipy_pylib_setup
  PUBLIC ${SETUP_PYLIB_ROOT}/include
  PRIVATE ${SETUP_PYLIB_ROOT}/src ${CMAKE_CURRENT_SOURCE_DIR}/include
          ${AISETUP_AIPY_DIR}/include
)

# 编译单元里写了 #pragma comment(lib, ...)，这里显式再列一次只是为了
# 一眼看出依赖——静态库被下游按需抽取时，pragma 才是真正生效的那一半。
target_link_libraries(aipy_pylib_setup PRIVATE aipy shell32 shlwapi ole32 cabinet)

if(MSVC)
  # 与 aipy 同一条理由：分发出的 pylib 必须关 /GL，否则用户机器上只有
  # link.exe、没有 c2.dll，链接会失败。
  target_compile_options(aipy_pylib_setup PRIVATE $<$<CONFIG:Release>:/GL->)
endif()
set_target_properties(aipy_pylib_setup PROPERTIES OUTPUT_NAME "setup_pylib")

# 打成 .pylib。构建目录与 dist 用同一种文件，pcc 只认这一种形态。
set(AISETUP_PYLIB_ARCHIVE ${CMAKE_CURRENT_BINARY_DIR}/setup.pylib)
set(AISETUP_PYLIB_PLATFORM "win-x64")
add_custom_command(
  OUTPUT ${AISETUP_PYLIB_ARCHIVE}
  COMMAND ${AISETUP_PYTHON}
          ${AISETUP_PACK_PYLIB}
          --module setup
          --library $<TARGET_FILE:aipy_pylib_setup>
          --platform ${AISETUP_PYLIB_PLATFORM}
          --output ${AISETUP_PYLIB_ARCHIVE}
  DEPENDS $<TARGET_FILE:aipy_pylib_setup>
          ${AISETUP_PACK_PYLIB}
  COMMENT "打包 setup.pylib"
  VERBATIM)
add_custom_target(aipy_setup_pylib ALL DEPENDS ${AISETUP_PYLIB_ARCHIVE})

# ── 通用安装器 ──
#
# pcc 靠「`<lib-dir>/lib/core.pylib` 在不在」区分两种模式：在就是 dist 模式，
# 语言运行时从 core.pylib 里解出来，不看构建目录。所以这里把三份归档摆成
# 发布目录的形状，而不是往 AiPy 的构建目录里塞 setup.pylib——构建目录属于
# 别人，不该被下游工程写入。
set(AISETUP_LIBSTAGE ${CMAKE_CURRENT_BINARY_DIR}/pylibs)
add_custom_command(
  OUTPUT ${AISETUP_LIBSTAGE}/lib/core.pylib
         ${AISETUP_LIBSTAGE}/lib/system.pylib
         ${AISETUP_LIBSTAGE}/lib/threading.pylib
         ${AISETUP_LIBSTAGE}/lib/setup.pylib
  COMMAND ${CMAKE_COMMAND} -E make_directory ${AISETUP_LIBSTAGE}/lib
  # 先清掉本目录里的散装归档：pcc 找库时先看目录根再进 lib/，一份旧布局
  # 留下的 setup.pylib 会盖住 lib/setup.pylib，症状是「刚改的函数库里没有」
  # ——排查会一路指向 pack_pylib，而它其实工作正常。
  COMMAND ${CMAKE_COMMAND} -E rm -f
          ${AISETUP_LIBSTAGE}/core.pylib
          ${AISETUP_LIBSTAGE}/system.pylib
          ${AISETUP_LIBSTAGE}/threading.pylib
          ${AISETUP_LIBSTAGE}/setup.pylib
  # 用 copy 而不是 copy_if_different：后者会保留源文件的 mtime，而 AiSetup.exe
  # 那条命令按目标文件时间戳判断是否重跑，于是「内容变了、时间没变」会
  # 让 pcc 读到旧库，报「脚本调了 setup.exit_process，但库里没有」。
  COMMAND ${CMAKE_COMMAND} -E copy
          ${AISETUP_CORE_PYLIB} ${AISETUP_LIBSTAGE}/lib/core.pylib
  COMMAND ${CMAKE_COMMAND} -E copy
          ${AISETUP_SYSTEM_PYLIB} ${AISETUP_LIBSTAGE}/lib/system.pylib
  COMMAND ${CMAKE_COMMAND} -E copy
          ${AISETUP_THREADING_PYLIB} ${AISETUP_LIBSTAGE}/lib/threading.pylib
  COMMAND ${CMAKE_COMMAND} -E copy
          ${AISETUP_PYLIB_ARCHIVE} ${AISETUP_LIBSTAGE}/lib/setup.pylib
  DEPENDS ${AISETUP_PYLIB_ARCHIVE} ${AISETUP_CORE_PYLIB}
          ${AISETUP_SYSTEM_PYLIB} ${AISETUP_THREADING_PYLIB}
  COMMENT "汇总 setup.pylib 与 AiPy 的运行时库"
  VERBATIM)

set(AISETUP_EXE ${CMAKE_CURRENT_BINARY_DIR}/AiSetup.exe)
add_custom_command(
  OUTPUT ${AISETUP_EXE}
  COMMAND ${AISETUP_PCC}
          --exe ${CMAKE_CURRENT_SOURCE_DIR}/app/install.py ${AISETUP_EXE}
          --lib-dir ${AISETUP_LIBSTAGE}
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/app/install.py
          ${CMAKE_CURRENT_SOURCE_DIR}/app/assets/setup.xml
          ${AISETUP_LIBSTAGE}/lib/core.pylib
          ${AISETUP_LIBSTAGE}/lib/system.pylib
          ${AISETUP_LIBSTAGE}/lib/threading.pylib
          ${AISETUP_LIBSTAGE}/lib/setup.pylib
  COMMENT "打包 AiSetup.exe"
  VERBATIM)
add_custom_target(AiSetup ALL DEPENDS ${AISETUP_EXE})

# ── 界面预览 ──
#
# 用同一份 setup.xml 建真实窗口，填假清单，只模拟进度。改界面时看它，
# 不必打安装包、也不会往磁盘写东西。它不链 setup.pylib：不装任何东西。
set(AISETUP_PREVIEW ${CMAKE_CURRENT_BINARY_DIR}/AiSetupPreview.exe)
add_custom_command(
  OUTPUT ${AISETUP_PREVIEW}
  COMMAND ${AISETUP_PCC}
          --exe ${CMAKE_CURRENT_SOURCE_DIR}/app/preview.py ${AISETUP_PREVIEW}
          --lib-dir ${AISETUP_LIBSTAGE}
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/app/preview.py
          ${CMAKE_CURRENT_SOURCE_DIR}/app/assets/setup.xml
          ${AISETUP_LIBSTAGE}/lib/core.pylib
          ${AISETUP_LIBSTAGE}/lib/system.pylib
          ${AISETUP_LIBSTAGE}/lib/threading.pylib
  COMMENT "打包 AiSetupPreview.exe"
  VERBATIM)
add_custom_target(AiSetupPreview ALL DEPENDS ${AISETUP_PREVIEW})

# ── 打包器 ──
#
# 只做文件与资源操作，不链 AiPy 也不链界面库：它在构建期跑。
add_executable(aiinstaller_pack
  tools/pack/pack_main.cpp
  src/manifest.cpp
  src/archive.cpp
)

target_include_directories(aiinstaller_pack PRIVATE include)

# 必须定义 UNICODE：RT_ICON / RT_GROUP_ICON 要展开成宽字符版本，否则
# UpdateResourceW 收到的类型字符串对不上，编译直接失败。
target_compile_definitions(aiinstaller_pack PRIVATE UNICODE _UNICODE)
target_compile_options(aiinstaller_pack PRIVATE /O2 /EHsc /utf-8 /W4 /permissive- /Zc:__cplusplus)

# shell32 给版本信息里的字符串表，cabinet 给 compressapi（逐文件压缩）。
target_link_libraries(aiinstaller_pack PRIVATE shell32 cabinet)

set_target_properties(aiinstaller_pack PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

# ── 发布目录 dist\ ──
#
# 与本仓库其余工程一致：一个工程一个 dist\，与 build\ 并列。安装器是**独立
# 工具**，发布形态就是这两个 exe 放在一起——拿到这个目录，`aiinstaller_pack`
# 就能自动找到旁边的 `AiSetup.exe` 去打包，不必再传 --installer。
#
# 整体重建而不是逐个删：发布目录必须精确，靠「要删哪些旧文件」的清单永远
# 漏得掉一个。这里只有两个文件，代价可以忽略。
set(AISETUP_DIST_DIR ${CMAKE_CURRENT_SOURCE_DIR}/dist)
add_custom_target(AiInstallerDist ALL
  COMMAND ${CMAKE_COMMAND} -E remove_directory ${AISETUP_DIST_DIR}
  COMMAND ${CMAKE_COMMAND} -E make_directory ${AISETUP_DIST_DIR}
  COMMAND ${CMAKE_COMMAND} -E copy ${AISETUP_EXE} ${AISETUP_DIST_DIR}/AiSetup.exe
  COMMAND ${CMAKE_COMMAND} -E copy ${AISETUP_PREVIEW} ${AISETUP_DIST_DIR}/AiSetupPreview.exe
  COMMAND ${CMAKE_COMMAND} -E copy
          $<TARGET_FILE:aiinstaller_pack> ${AISETUP_DIST_DIR}/aiinstaller_pack.exe
  DEPENDS AiSetup aiinstaller_pack AiSetupPreview
  COMMENT "拷贝发布件到 ${AISETUP_DIST_DIR}"
  VERBATIM)

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/AiInstallerPackage.cmake)

# 安装器是 pcc 打出来的文件、不是 CMake 编译目标，CMake 不跟踪它。把路径写进
# CACHE（子目录里的普通变量传不到父作用域），下游工程不必自己拼路径。
set(AISETUP_INSTALLER_EXE ${AISETUP_EXE} CACHE FILEPATH
    "AiSetup.exe 的路径，供 aiinstaller_add_package 使用" FORCE)



