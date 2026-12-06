// `archive7z` 模块注册。
//
// ── 为什么它与 `archive` 是两个库，而不是一个 ──
//
// `archive` 提供的是「一块字节压小 / 还原」+「小端定长整数」——一个几 KB
// 的通用库，任何产物带上它都无所谓。
//
// `archive7z` 提供的是**完整 7-Zip**（ZIP/7Z/TAR/GZ/RAR/ISO/WIM + LZMA）。
// 它的格式注册对象靠静态初始化，而静态库的 `.obj` 没被引用就会被链接器
// 丢掉——所以它必须用 `/WHOLEARCHIVE` 整库链接（实测：只 /INCLUDE 时
// `aizip_open` 返回 0，整库链接才返回 1）。
//
// 整库链接是按**库文件**生效的，不能只作用于其中几个 `.obj`。所以两者
// 一旦合进同一个 `.pylib`：
//
//   * 任何 `import archive` 的程序都会带上 1.56 MB 的 7-Zip；
//   * 更糟的是 `/WHOLEARCHIVE` 会拉进**整个** `system_pylib.lib`，
//     连 `ui`、`os.tray` 都不再按函数裁剪。
//
// 分开之后，`archive7z.pylib` 自己一个 `.lib`，整库链接的作用范围就停在
// 它身上。不用它的产物一个字节都不多。
#include "aipy/pylib.h"

AIPY_PYLIB_MODULE(archive7z);
