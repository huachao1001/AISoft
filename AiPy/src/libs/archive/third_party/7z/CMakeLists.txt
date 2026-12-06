# 7-Zip 源码（完整树）。
#
# ── 为什么这份源码在 src/libs/archive/third_party 而不是顶层 third_party ──
#
# 它是 `archive` 这个库的源码依赖，不是整个语言运行时的依赖：
#
#   * `pcc` 读 `.pylib` 要 **deflate 解码**（ZIP 用 deflate）；
#   * 将来的 `7z.pylib` 要 **完整 7-Zip**（ZIP/7Z/TAR/GZ/RAR/ISO/WIM）。
#
# 两件事的服务对象都是 archive，所以源码跟着库走。放在顶层
# `third_party/` 会让它看起来像「语言本身需要 7-Zip」——而核心 VM 连
# 文件都不认识（见 AGENTS.md 铁律一）。
#
# ── 为什么是完整树，而不是原来那份 37 文件的裁剪 ──
#
# 原先这里只有 37 个文件（deflate 解码器）。裁剪版的每个文件都与完整树
# **逐字节相同**——它是从完整树里挑出来的子集。两份并存的代价是升级时要
# 同步改两处，而漏改一处的症状是「同一个压缩包，pcc 能读、AiZip 解不开」。
#
# 现在只有一份：完整树。`aipy_deflate` 只从它里面**挑 6 个文件**编，所以
# pcc 的体积与原来一样（按需链接的粒度是目标，不是源码树大小）。
#
# ── 为什么完整树不在这里编成一个库 ──
#
# 完整 7-Zip 需要 MASM 汇编、几十个格式注册对象，还有一套官方的对象清单
# （`build-cmake/sources.cmake`）。把它编进每一次 AiPy 构建会让「改一行
# 脚本」等上几分钟，而绝大多数产物一行 7-Zip 都用不到。
#
# 所以这里只编 `aipy_deflate`（pcc 真正需要的部分）。完整内核由消费方
# 按需编（`AiZip/kernel/CMakeLists.txt` 指向本目录，或未来打 `7z.pylib`
# 时用同一份 `sources.cmake`）。
#
# ── 升级方式 ──
#
# 直接替换本目录这一整棵树。仓库内只有这一处引用，不会再出现「两个程序
# 对同一个包的行为不同」。
#
# ── 为什么必须重置目录级定义 ──
#
# 顶层 CMakeLists 全局加了 WIN32_LEAN_AND_MEAN。它会把 OLE 相关声明排除掉，
# 而 7-Zip 的 IUnknown / PROPVARIANT 依赖它们——症状是一屏「STDMETHOD 缺少
# 返回类型」。目录属性在这里显式重置，比在命令行上加 /U 干净：后者会和
# /D 冲突并触发 D9025。
enable_language(C)

get_directory_property(_aipy_inherited_defs COMPILE_DEFINITIONS)
if(_aipy_inherited_defs)
  list(REMOVE_ITEM _aipy_inherited_defs WIN32_LEAN_AND_MEAN)
  set_directory_properties(PROPERTIES COMPILE_DEFINITIONS "${_aipy_inherited_defs}")
endif()

set(AIPY_7Z_DIR ${CMAKE_CURRENT_LIST_DIR} CACHE INTERNAL "7-Zip 源码根目录")

# ── 把上游的源码清单交回父目录 ──
#
# `sources.cmake` 里的 set() 写进的是**本子目录**的作用域。父目录
# （`aipy_pylib_archive7z` 在那里）要拿这三份清单把完整内核编进来，所以
# 在这里显式 PARENT_SCOPE 出去。
#
# 不改 `sources.cmake` 本身：它是上游 `Tools/gen_sources.ps1` 生成的，
# 每次升级 7-Zip 都会被覆盖，改它等于让「能不能构建」依赖一份会被冲掉的
# 本地补丁。
include(${AIPY_7Z_DIR}/build-cmake/sources.cmake)
set(Z7_CPP_SOURCES ${Z7_CPP_SOURCES} PARENT_SCOPE)
set(Z7_C_SOURCES ${Z7_C_SOURCES} PARENT_SCOPE)
set(Z7_ASM_SOURCES ${Z7_ASM_SOURCES} PARENT_SCOPE)

# ── pcc 用的 deflate 解码器（最小裁剪，从完整树里挑）──
#
# 只做**解压**：`.pylib` 是 ZIP，用户机器上要读它；而写包发生在构建期
# （那时有 Python 的 zipfile）。所以这里不需要 7-Zip 的编码器。
add_library(aipy_deflate STATIC
  ${AIPY_7Z_DIR}/CPP/7zip/Compress/DeflateDecoder.cpp
  ${AIPY_7Z_DIR}/CPP/7zip/Compress/BitlDecoder.cpp
  ${AIPY_7Z_DIR}/CPP/7zip/Compress/LzOutWindow.cpp
  ${AIPY_7Z_DIR}/CPP/7zip/Common/InBuffer.cpp
  ${AIPY_7Z_DIR}/CPP/7zip/Common/OutBuffer.cpp
  ${AIPY_7Z_DIR}/C/Alloc.c
)

target_include_directories(aipy_deflate PUBLIC
  ${AIPY_7Z_DIR}/CPP
  ${AIPY_7Z_DIR}/CPP/7zip
  ${AIPY_7Z_DIR}/C)

if(MSVC)
  # 上游代码是旧式 C++，/W4 + /permissive- 会刷满警告（AiZip 侧也是降到 /W1）。
  #
  # 不能直接传 /W1：它会覆盖目录级的 /W4 并触发 D9025「重写选项」告警。
  # 改成按编号关掉上游代码确实会碰到的那些。
  target_compile_options(aipy_deflate PRIVATE
    $<$<COMPILE_LANGUAGE:C,CXX>:/WX->)
  target_compile_options(aipy_deflate PRIVATE
    $<$<COMPILE_LANGUAGE:C,CXX>:/wd4996 /wd4244 /wd4267 /wd4100 /wd4189>)
  target_compile_options(aipy_deflate PRIVATE
    $<$<COMPILE_LANGUAGE:C,CXX>:/wd4701 /wd4702 /wd4706 /wd4310 /wd4464>)
  # 分发出的库必须关 /GL：/GL 产物链接期要 c2.dll，用户机器上只有 link.exe。
  target_compile_options(aipy_deflate PRIVATE $<$<CONFIG:Release>:/GL->)
endif()
