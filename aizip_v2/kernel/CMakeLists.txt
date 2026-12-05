cmake_minimum_required(VERSION 3.20)
project(aizip_kernel CXX C ASM_MASM)

# AiZipKernel.dll：7-Zip 内核 + AiZip 的扁平 C ABI。
#
# ── 为什么是 DLL 而不是静态库 ──
#
# AiPy 的打包链路（pcc --exe）按函数点名 `/INCLUDE`，不支持 `/WHOLEARCHIVE`；
# 而 7-Zip 每个格式靠 `*Register.cpp` 里的全局对象在静态初始化阶段注册自己，
# 这些对象没有任何外部引用。静态库链接时它们会被整体丢弃，结果是格式列表
# 为空——能打开文件、却一个格式都不认。
#
# 做成 DLL 之后，所有源文件是**同一个链接单元的成员**（不是从 .lib 里抽），
# 注册对象自然保留，不需要任何 whole-archive 技巧。
#
# ── 为什么 7z 源码放在 `third_party/7z`（本仓库内）──
#
# 它原本指向 `../../AiZip/third_party/7z`——那是上一代 AiZip（AiZip/ 目录）
# 的源码树，而该目录已经废弃删除。第三方源码必须在**本仓库里**有一份：
# 指向一个随时可能被删掉的兄弟目录，等于让「能不能构建」依赖仓库外的状态。
#
# 升级 7-Zip 时直接替换 `third_party/7z` 这一整棵树。仓库内只有这一处引用，
# 不会再出现「两个程序对同一个包的行为不同」。
if(NOT MSVC)
  message(FATAL_ERROR "AiZipKernel only builds with MSVC")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 静态链接 CRT：与 AiPy 的 launcher 一致。两套 /MD 与 /MT 混用会引入两个堆，
# 而这个 DLL 的句柄与字符串都只在内部产生与释放，边界上不传所有权。
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

set(AIZIP_7Z_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/7z)
if(NOT EXISTS ${AIZIP_7Z_DIR}/build-cmake/sources.cmake)
  message(FATAL_ERROR "找不到 7-Zip 源码：${AIZIP_7Z_DIR}")
endif()

# 官方 dll 配方（Format7zF/Arc.mak）的对象清单。
include(${AIZIP_7Z_DIR}/build-cmake/sources.cmake)

# 7-Zip 源码用官方旗标：/Gr 默认 __fastcall、/GR- 关 RTTI、/Gy /GF 体积优化。
# 上游有大量旧式转换，不开 /W4 /permissive-。
set(CMAKE_CXX_FLAGS "/DWIN32 /D_WINDOWS /nologo")
set(CMAKE_C_FLAGS "/DWIN32 /D_WINDOWS /nologo")

add_library(aizip_kernel SHARED
  src/aizip_kernel.cpp
  src/kstreams.cpp
  src/kutil.cpp
  src/z7api.cpp
  # 7-Zip 的入口（与官方 7z.dll 导出同名）与编解码器导出表
  ${AIZIP_7Z_DIR}/CPP/7zip/Archive/Z7StaticExports.cpp
  ${AIZIP_7Z_DIR}/CPP/7zip/Archive/ArchiveExports.cpp
  ${AIZIP_7Z_DIR}/CPP/7zip/Compress/CodecExports.cpp
)

# 所有格式与编解码器都作为**同一个 target 的源文件**编进来：注册对象因此
# 不会被当作「无人引用」丢弃，这正是静态库版需要 /WHOLEARCHIVE 的那件事。
foreach(_f IN LISTS Z7_CPP_SOURCES)
  target_sources(aizip_kernel PRIVATE ${AIZIP_7Z_DIR}/${_f})
endforeach()
foreach(_f IN LISTS Z7_C_SOURCES)
  target_sources(aizip_kernel PRIVATE ${AIZIP_7Z_DIR}/${_f})
endforeach()

# ── 汇编模块 ──
# MASM 按【当前工作目录】解析相对 include，而 CMake 的 ASM_MASM 规则固定以
# 构建目录为 CWD。所以配置期生成一份把共享宏 include 改成绝对路径的副本。
set(AIZIP_ASM_DIR ${CMAKE_CURRENT_BINARY_DIR}/asmgen)
file(MAKE_DIRECTORY ${AIZIP_ASM_DIR})
file(TO_NATIVE_PATH "${AIZIP_7Z_DIR}/Asm/x86/7zAsm.asm" AIZIP_7Z_ASM_SHARED)

set(AIZIP_ASM_SOURCES_GEN "")
foreach(_f IN LISTS Z7_ASM_SOURCES)
  get_filename_component(_name ${_f} NAME_WE)
  file(READ ${AIZIP_7Z_DIR}/${_f} _text)
  string(REPLACE "include ../../../../Asm/x86/7zAsm.asm"
                 "include ${AIZIP_7Z_ASM_SHARED}" _text "${_text}")
  string(REPLACE "include 7zAsm.asm"
                 "include ${AIZIP_7Z_ASM_SHARED}" _text "${_text}")
  file(WRITE ${AIZIP_ASM_DIR}/${_name}.asm "${_text}")
  list(APPEND AIZIP_ASM_SOURCES_GEN ${AIZIP_ASM_DIR}/${_name}.asm)
endforeach()

set_source_files_properties(${AIZIP_ASM_SOURCES_GEN} PROPERTIES
  LANGUAGE ASM_MASM
  COMPILE_OPTIONS "/c")
target_sources(aizip_kernel PRIVATE ${AIZIP_ASM_SOURCES_GEN})

# LZMA 解码的汇编加速版需要这个宏才会被 LzmaDec.c 调用。
set_source_files_properties(${AIZIP_7Z_DIR}/C/LzmaDec.c PROPERTIES
  COMPILE_DEFINITIONS "Z7_LZMA_DEC_OPT")

target_include_directories(aizip_kernel PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${AIZIP_7Z_DIR}/CPP
  ${AIZIP_7Z_DIR}/CPP/7zip
  ${AIZIP_7Z_DIR}/C)

target_compile_definitions(aizip_kernel PRIVATE
  UNICODE _UNICODE
  # 不能加 WIN32_LEAN_AND_MEAN：它会把 OLE 头排除掉，而 7-Zip 的
  # IUnknown / PROPVARIANT 依赖 <Windows.h> 里的 OLE 声明。
  NOMINMAX _CRT_SECURE_NO_WARNINGS)

target_compile_options(aizip_kernel PRIVATE
  $<$<COMPILE_LANGUAGE:C,CXX>:/O2 /Gy /GF /Gr /GR- /EHsc /utf-8 /W1>
  $<$<COMPILE_LANGUAGE:C,CXX>:/wd4996 /wd4244 /wd4267 /wd4100 /wd4189>
  $<$<COMPILE_LANGUAGE:C,CXX>:/wd4701 /wd4702 /wd4706 /wd4310>)

# 导出表集中一处：改 ABI 时能一眼核对「头文件声明了哪些、实际导出了哪些」。
# 用 .def 而不是只靠 __declspec：7-Zip 的 STDAPI 宏不含 dllexport，
# 改它的头会破坏「第三方源码一字不改」这条约定。
target_sources(aizip_kernel PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/aizip_kernel.def)

target_link_options(aizip_kernel PRIVATE /OPT:REF /OPT:ICF /INCREMENTAL:NO)

target_link_libraries(aizip_kernel PRIVATE oleaut32 ole32 user32 advapi32 shell32)

set_target_properties(aizip_kernel PROPERTIES
  OUTPUT_NAME "AiZipKernel"
  PREFIX ""
  # 产物落在 aizip_v2/dist/，与 exe 同目录——脚本按同目录加载。
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/../dist)

# 顺带产出一份供测试用的命令行工具：不开界面，直接压 / 解，便于端到端校验。
add_executable(aizip_kernel_probe src/probe.cpp)
target_include_directories(aizip_kernel_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(aizip_kernel_probe PRIVATE /O2 /utf-8 /W4 /permissive-)
target_link_libraries(aizip_kernel_probe PRIVATE aizip_kernel)
set_target_properties(aizip_kernel_probe PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
