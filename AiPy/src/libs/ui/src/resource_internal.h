// 进程自己映像的内部入口。
//
// ── 为什么单开一个头 ──
//
// 「读自己的 exe」有两处在用：`resource.cpp`（取布局 XML）与
// `icon_resource.cpp`（取 PNG/SVG 图标）。读一次几百 KB 并把整份映像缓存在
// 进程里，缓存的正确性只有一份实现才对——两处各缓存一份会让「加载图标之后
// 布局加载变慢一倍」这种问题重新出现。
//
// 数据指针指向进程级的静态缓冲，生命周期等于进程，调用方**不得释放**。
#pragma once

#include <cstdint>
#include <cstddef>

namespace aipy {
namespace ui {

// 读自己的映像。失败（裸 launcher、非 Windows 平台）返回 false。
bool selfImageBytes(const std::uint8_t** data, std::size_t* size);

}  // namespace ui
}  // namespace aipy
