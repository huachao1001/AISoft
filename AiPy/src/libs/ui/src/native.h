// 平台层接口：window.cpp / view.cpp / objects.cpp 只通过这里碰操作系统。
//
// ── 为什么分成两组入口 ──
//
// 「窗口」与「绘制」是两种不同的平台能力，换平台时**不一定一起换**：
//
//   窗口层（`createWindow` / `runLoop` / `setTitle` …）
//       Windows 是 HWND + 消息循环，Linux 是 X11 / Wayland。
//   绘制层（`Offscreen` / `Canvas` / `measureText` / `Image` …）
//       Windows 是 GDI+，Linux 可以是 Cairo / Skia。
//
// 所以一个平台 = 两个文件：`native_win32.cpp`（窗口）+ `native_gdiplus.cpp`
// （绘制）。接 macOS 时只需要新写 `native_cocoa.cpp` + `native_coregraphics.cpp`，
// `view.cpp` / `window.cpp` 一行不动——它们只认 `Canvas`（`ui.h` 里的抽象）
// 与下面这组函数。
//
// 把两组塞进一个文件也能跑，代价是「换绘制后端」看起来像「换整个平台」，
// 而那正是最容易让人放弃移植的错觉。
//
// ── 命名 ──
//
// 全是 `动词 + 名词`，且只出现在 src/ 内部——脚本看不到这些名字，它们不是
// pylib 的导出面。
#pragma once

#include "aipy/ui/ui.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aipy {
namespace ui {

// 一张解好码的位图（GDI+ 里是 `Bitmap`）。**声明在这里而不是 `native` 里**：
// 它是 `Canvas::drawImage` 的参数类型，而 `Canvas` 是 `ui` 的契约。放在
// `native` 会让「绘制接口依赖平台子命名空间」——正是这层抽象要消除的方向。
// 定义在绘制后端（`native_gdiplus.cpp`），所以这里只有前向声明。
struct Image;

namespace native {

// 绘制运行时的初始化（GDI+）。createWindow 会自己调一次，重复调用是幂等的；
// 进程退出时由 atexit 收尾，所以库不必关心计数。
bool ensureRuntime();

// ── 窗口层（每个平台一份）──

bool createWindow(Window* window);
int runLoop(void* handle);
void closeWindow(void* handle);

void clientSize(void* handle, int* width, int* height, int* dpi);
// 非客户区内边距（左、上、右、下）。这是**系统真的扣掉了多少**的直接答案：
// 边框还在时左/右/下有值，隐藏标题栏时上为 0。`hit_test` 看不到它——那条
// 路只走视图树——所以验证「无标题栏 ≠ 无边框」只能问这个。
void frameInsets(void* handle, int* left, int* top, int* right, int* bottom);
void setTitle(void* handle, const std::string& utf8Title);
void invalidate(void* handle);

// 窗口动作
void toggleMaximize(void* handle);
void minimize(void* handle);
// 是否已最大化。`role="maximize"` 的按钮据它换图标（方框 ↔ 叠层方框）：
// 那不是「点击时切一次」能覆盖的——用户还能双击标题栏、拖到屏幕顶、按
// Win+↑，每一条都会改这个状态，而按钮必须跟着变。
bool isMaximized(void* handle);

// 按 `Window` 的字段重算窗口样式（system_frame / resizable / minimizable /
// maximizable）。建窗口时调一次；脚本改 `system_frame` 之后再调一次。
//
// 为什么它比「只对之后的窗口生效」好：`win.system_frame = False` 写在一行
// 里，而它的效果必须在一行之后可见——否则脚本得把设置挪到 `show()` 之前，
// 那是**顺序依赖**，而顺序依赖正是属性驱动要消灭的东西。
void applyFrame(void* handle, Window* window);

// 窗口图标（任务栏 / Alt+Tab）。`platformIcon` 由 `platformIcon()` 造，
// 生命周期归调用方（换图标时先设新的再销毁旧的）。
void setWindowIcon(void* handle, void* platformIcon);

// 定时器：id 由 Window 分配（单调递增），到点由平台层调 window->timerFired(id)。
void setTimer(void* handle, unsigned id, int milliseconds);
void killTimer(void* handle, unsigned id);

// ── 绘制层（每个图形 API 一份）──
//
// 一帧的**离屏目标**。窗口层只知道「这块东西要重画」，绘制层知道它是一张
// 位图、一个图层、还是一个纹理。抽出来之后 `native_win32.cpp` 里就不再出现
// `HDC` / `HBITMAP` / `Graphics`——那些全在 `native_gdiplus.cpp`。
//
// 为什么不做成「每次重画建一份」（无状态）：GDI+ 的 `Graphics` 绑在内存 DC
// 上，而内存 DC 与位图要在尺寸变化时重建、在窗口销毁后释放。把这段生命周期
// 藏进一个对象，窗口层就不必记住「什么时候该 DeleteObject」。
struct Offscreen;

Offscreen* createOffscreen(void* windowHandle);
void destroyOffscreen(Offscreen* offscreen);
// 客户区尺寸变了：按新尺寸重建内部位图。
void resizeOffscreen(Offscreen* offscreen, void* windowHandle, int width,
                     int height);
// 建 Canvas → window->paintInto(canvas) → 贴到窗口上。
void presentOffscreen(Offscreen* offscreen, void* windowHandle, Window* window);

// 文本度量（布局用；不是脚本可见的能力）
Size measureText(const std::string& utf8, int pixelSize, bool bold);
int lineHeight(int pixelSize, bool bold);

// 解码一段图片字节。返回 shared_ptr 而不是裸指针，是因为 `Image` 在这个头里
// 是不完整类型，`shared_ptr` 的删除器必须由**定义它的那个编译单元**生成——
// 否则 `icon.cpp`（不认识 `Gdiplus::Bitmap`）没法安全地销毁它。
std::shared_ptr<Image> loadImage(const void* bytes, std::size_t size);
Size imageSize(const Image* image);

// 位图 → 平台图标句柄（Win32 是 HICON）。失败返回 nullptr。
void* platformIcon(const Image& image);
// 任意图标（字形 / 矢量 / 位图）→ 平台图标句柄。内部先渲成一张位图，
// 因为窗口图标只能是位图。
void* rasterizeIcon(const Icon& icon);
void destroyPlatformIcon(void* icon);

// ── 自身映像 ──
//
// `ui.load("main")` 要读的是**本进程 exe 里的资源区**，而资源区在映像尾部。
// 读自己这条能力属于平台层：`GetModuleFileNameW` 是 Windows 的答案，别的
// 平台各有各的（Linux 读 /proc/self/exe）。
//
// 为什么不让脚本自己 `open(sys.executable())` 去读：那要把整个 exe 读进
// 内存（几百 KB）并暴露「资源区在文件哪个偏移」这种格式细节给脚本层。
// 一次读、缓存住，是这里该做的事。
bool readSelfImage(std::vector<std::uint8_t>* out);

}  // namespace native
}  // namespace ui
}  // namespace aipy
