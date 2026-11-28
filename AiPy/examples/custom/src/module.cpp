// 第三方自定义 pylib 的完整示例：给脚本提供 `custom` 模块。
//
// ── 为什么 examples/ 里会出现 C++ ──
//
// 铁律八说「examples/ 下只放 .py」，那条约束的是**应用开发**：AiPy 的用户
// 模型是「写 .py，打成 exe」，不该有人以为要先写 main.cpp。这个目录演示的
// 不是应用开发，而是**库作者**那条路——它天然必须有 C++，否则无以为例。
//
// 所以豁免只开给这一个目录，且判据落在 `aipy_custom_pylib`（真的编译它、
// 打包它、运行它）。其余 examples/ 下仍然只许有 .py。
//
// ── 三步 ──
//
// 1. 一个文件声明模块（本文件）：
//
//        AIPY_PYLIB_MODULE(custom);
//
// 2. 每个导出函数**单独一个** `.cpp`，一行注册：
//
//        AIPY_PYLIB_FUNCTION(custom, greet, greetImpl);
//
// 3. 编成静态库、打包成 `custom.pylib`，放进 `--lib-dir` 指的目录。
//    构建脚本见同目录 README.md。
//
// ── 为什么每个函数必须单独一个编译单元 ──
//
// 静态库的抽取粒度是 `.obj`。把 `greet` 与 `repeat` 写在同一个 `.cpp` 里，
// 脚本只调 `custom.greet` 时 `/INCLUDE:aipy_custom_fn_greet` 会把装着
// `repeat` 的那个 obj 整个拉进来——函数级按需就失效了，而产物变大不会报错。
//
// 这条是本项目对库作者的**唯一**额外要求，也是对 pybind11 的唯一差别：
// pybind11 的 `m.def()` 写在模块块里没事，因为整个模块是一个 `.so`。
//
// ── 边界：库可以碰平台，核心不行 ──
//
// `src/` 下的语言层不认识任何具体能力（见 AGENTS.md 铁律一），而**库**正是
// 那些能力的落点。所以你的库要调 Win32 就直接 `#include <windows.h>`，
// 不必绕道；要读文件就调平台 API，不必请求 VM 开一个口子。
#include "aipy/pylib.h"

AIPY_PYLIB_MODULE(custom);
