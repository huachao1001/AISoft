# 7-Zip 源码（完整树）

这是 [7-Zip](https://www.7-zip.org/) 的**完整源码树**（26.05），不是 SDK 的
裁剪版。

## 谁在用

| 使用者 | 用到的部分 | 怎么编 |
|---|---|---|
| `pcc`（AiPy 打包器） | deflate **解码器**（6 个文件） | 本目录的 `CMakeLists.txt` 定义 `aipy_deflate` |
| `AiZip/kernel` | **完整** 7-Zip（ZIP/7Z/TAR/GZ/RAR/ISO/WIM） | 那边的 `CMakeLists.txt` 指向本目录，用 `build-cmake/sources.cmake` |

两份 `CMakeLists` 指向**同一份源码**。这是刻意的：以前这里是一份 37 文件的
裁剪版、AiZip 那边是完整版，两份的文件逐字节相同但各自维护——升级时漏改
一处，症状是「同一个压缩包，pcc 能读、AiZip 却解不开」。

## 为什么源码跟着 `archive` 走

它是 `src/libs/archive` 的源码依赖，不是语言运行时的依赖。核心 VM 连文件
都不认识（见 `AiPy/AGENTS.md` 铁律一），把 7-Zip 放在顶层 `third_party/`
会让它看起来像「语言本身需要压缩库」。

## 为什么保持原目录结构

7-Zip 源码里的 include 是相对路径（`../../Common/Common.h`），
挪动位置就编不过。所以 `CPP/`、`C/`、`Asm/` 三层原样保留。

## 目录速览

| 目录 | 内容 |
|---|---|
| `C/` | C 运行时（`Alloc.c`、`LzmaDec.c`、类型头） |
| `CPP/Common/` | 字符串、CRC、XML、类型基础 |
| `CPP/7zip/Compress/` | 各编解码器（deflate / LZMA / BZip2 / PPMd / …） |
| `CPP/7zip/Archive/` | 各格式的读写器 |
| `CPP/Windows/` | 文件、注册表、进程等 Win32 包装 |
| `Asm/` | LZMA 解码的 MASM 加速 |
| `build-cmake/sources.cmake` | 官方 `7z.dll` 的对象清单（由 `Tools/gen_sources.ps1` 生成） |

## 升级方式

从新版 7-Zip 的 `CPP/7zip/Bundles/Format7zF/` 重新生成对象清单，然后整棵树
覆盖本目录。`CMakeLists.txt` 与 `README.md` 是**本仓库自己的**（不在上游
树里），覆盖时保留。

## 许可

7-Zip 主体是 GNU LGPL。见 `LICENSE-7zip.txt`（原样保留）。另注意 7-Zip
含 unRAR 代码，其许可限制「不能用它实现 RAR 压缩器」——本仓库只做解压，
不涉及。
