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
// 宿主准备好之后才显示窗口并画第一帧。
//
// 为什么显示要由宿主触发，而不是 `createWindow` 自己做完：建窗口之后宿主
// 还要读真实客户区尺寸、把 DPI 写回 `Window`、按这个 DPI 排版。在那之前
// 画的任何一帧都是按 96 DPI 排的——用户看到的就是「文字先小、刷一下变大」。
void markReady(void* handle);
int runLoop(void* handle);
void closeWindow(void* handle);

void clientSize(void* handle, int* width, int* height, int* dpi);
// 非客户区内边距（左、上、右、下）。这是**系统真的扣掉了多少**的直接答案：
// 边框还在时左/右/下有值，隐藏标题栏时上为 0。`hit_test` 看不到它——那条
// 路只走视图树——所以验证「无标题栏 ≠ 无边框」只能问这个。
void frameInsets(void* handle, int* left, int* top, int* right, int* bottom);
// 把窗口改挂到另一个窗口下面（owned window）。
//
// ── 为什么是建窗之后再改，而不是建窗时一次定死 ──
// 脚本写的是 `win.owner = other`，两行可能在不同时刻。允许事后改也覆盖
// 「运行时换宿主」，而「建窗时读一次」不能。
void setOwner(void* handle, void* ownerHandle);
// 这个句柄此刻是不是可见（`IsWindowVisible`）。判据必须是真实状态，所以
// 由平台层问系统，而不是由 `Window` 记一个布尔。
bool isWindowVisible(void* handle);
// 把窗口摆到它所在显示器的**工作区**中央（工作区 = 屏幕减去任务栏）。
//
// ── 为什么按工作区而不是整块屏幕 ──
// 按整屏居中时，只要任务栏在底部，窗口的视觉中心就会偏上一点点——那正是
// 用户说「没居中」时看到的东西。工作区才是「用户觉得可用的那块」。
//
// 取 `MonitorFromWindow(MONITOR_DEFAULTTONEAREST)` 而不是主显示器：多屏时
// 弹窗应该出现在主窗口所在的那块屏上，摆到主屏去会让它看起来凭空跳到别的
// 显示器。
void centerOnScreen(void* handle);
void setTitle(void* handle, const std::string& utf8Title);
void invalidate(void* handle);
// 只把一块区域挂成待重画。矩形为空 ⇒ 整窗（与 `invalidate` 相同）。
//
// ── 为什么需要分块 ──
// 局部重绘时 `repaint` 只贴脏区、也只认掉那一块；如果 `invalidate` 仍然
// 每次都把整窗标脏，剩下的部分立刻又挂上一个待重画区，下一轮 `WM_PAINT`
// 会把整窗重画一遍——脏区优化当场失效（实测每帧两遍）。
//
// 名字带 `Area` 而不是 `invalidateRect`：`Window` 已经有同名成员函数，
// 同名会让人以为是同一件事（一个是「记下脏区」，一个是「告诉系统」）。
void invalidateArea(void* handle, int left, int top, int right, int bottom);

// 处理当前排队的窗口消息，不阻塞。
//
// ── 为什么需要它 ──
// 解压/压缩这类长任务是**同步**跑的：脚本在回调里阻塞，消息循环根本轮不到
// 派发 `WM_PAINT`，于是进度框连"显示出来"都做不到——更别说进度条在动。
// 每推进一轮就调一次这里，把 `WM_PAINT` 与取消按钮的点击消化掉。
//
// ── 为什么不是"跑到 WM_QUIT" ──
// 那是 `runLoop`。这里必须**立即返回**，否则阻塞任务永远回不到自己的循环。
void processMessages(void* handle);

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

// 启用/禁用整个窗口（模态弹窗打开时禁用主窗口）。
//
// ── 为什么不用 `MessageBox` 那种系统模态 ──
// 系统模态要靠 `DialogBox` 或自己跑一个嵌套消息循环。嵌套循环与本库「一条
// 循环」的前提冲突（定时器、排帧、`process_messages` 都会在里面打架）。
// `EnableWindow(false)` 达到的效果一样：主窗口收不到输入、标题栏变灰，而
// 消息循环仍然是同一条。弹窗关掉时再启用回来。
void setEnabled(void* handle, bool enabled);

// 定时器：id 由 Window 分配（单调递增），到点由平台层调 window->timerFired(id)。
void setTimer(void* handle, unsigned id, int milliseconds);
void killTimer(void* handle, unsigned id);

// 单调时钟（毫秒）。动画与滚轮跟随都按**真实帧间隔**推进，不能用帧计数：
// 定时器精度不足时帧间隔会抖，按固定步长推进会让轨迹忽快忽慢，那正是
// 「不丝滑」的来源之一。
//
// 为什么单调而不是系统时间：用户改一次系统时钟，`GetSystemTime` 会跳，
// 动画要么瞬间走完、要么停住。`QueryPerformanceCounter` 不受影响。
int64_t monotonicMillis();

// 光标在客户区里的矩形（`Input` 聚焦时每帧更新）。输入法的组字窗口与候选
// 列表都贴它出现——不给的话候选框会留在窗口外，中文输入时用户找不到自己在
// 打什么。`height` 用来告诉输入法「这一行别挡住」。
void setImeCaret(void* handle, int x, int y, int height);

// 发起一次系统文件拖拽（OLE `DoDragDrop` + `CF_HDROP`），阻塞到用户松手。
// paths 是 UTF-8 绝对路径（必须已经在磁盘上）。返回是否正常发起并结束。
bool startFileDrag(void* windowHandle, const std::vector<std::string>& paths);

// ── 剪贴板 ──
//
// 文本是 UTF-8（脚本与 VM 里唯一的编码），平台层自己转成系统要的 UTF-16。
// 为什么不让脚本自己拼这层：脚本侧没有 `ctypes`，而「复制」是输入框的基本
// 能力，不是可选扩展。
//
// 两个都返回 bool：剪贴板是**全局共享**资源，被别的进程占着时 `OpenClipboard`
// 会失败。静默失败会让用户以为快捷键没生效，所以调用方至少要拿到这个信号
// （当前 UI 层不弹错误框，但保留判断能力）。
bool clipboardText(std::string* out);
bool setClipboardText(const std::string& utf8);
// 交给系统默认程序打开网址（http/https/mailto）。成功返回 true。
bool openExternalUrl(const std::string& url);

// 设置当前指针形状。`shape` 取值与 `View::cursor` 一致："" / "arrow" /
// "text" / "hand"。平台层自己映射到系统光标（`IDC_ARROW` / `IDC_IBEAM` /
// `IDC_HAND`）。
//
// 为什么窗口层要提供这个而不是让控件自己调 `SetCursor`：`WM_SETCURSOR`
// 会在每次鼠标移动时被系统重设，控件自己设的那一次立刻被覆盖。唯一有效的
// 做法是在消息循环里按「指针底下是谁」回答，所以形状必须由 `View` 声明、
// 由窗口层统一应用。
void setCursor(void* handle, const std::string& shape);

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
// 单行文字的视觉垂直居中补偿（像素）：编辑类文本路径（drawRun*）把排版框
// 整体上移这么多，让拉丁小写与中文的视觉重心都落在框中心；行内装饰线等
// 与文字共位的图形使用同一个值。
int textOpticalBias(int pixelSize);

// ── 编辑类文本的排版辅助 ──

// 每个码点边界的 x（相对排版原点）：长度 = 码点数 + 1，[0] 恒为 0，单调不减。
// 插入点就取这些值。后端给不出可用边界时返回空，调用方退回逐前缀测量
// （advanceText）。
//
// 为什么不直接用 Canvas 的同名方法：`view.cpp` 在**没有画布**时也要算插入点
// ——点进来定位、删字后校正滚动量都发生在绘制之外。所以按「字 + 字号」问
// 一次，与是否正在绘制无关。
std::vector<int> runOffsets(const std::string& utf8, int pixelSize, bool bold,
                            bool mono = false);

// 整串推进量：末位插入点可以到达的最右位置。与 drawRun / runOffsets 同源。
int advanceText(const std::string& utf8, int pixelSize, bool bold,
                bool mono = false);
// 带自定义字体族与斜体的推进量（MarkdownPreview 自定义样式用）。
int advanceTextStyled(const std::string& utf8, int pixelSize, bool bold,
                      bool mono, bool italic, const std::string& family);

// 解码一段图片字节。返回 shared_ptr 而不是裸指针，是因为 `Image` 在这个头里
// 是不完整类型，`shared_ptr` 的删除器必须由**定义它的那个编译单元**生成——
// 否则 `icon.cpp`（不认识 `Gdiplus::Bitmap`）没法安全地销毁它。
std::shared_ptr<Image> loadImage(const void* bytes, std::size_t size, int maxEdge = 0);
Size imageSize(const Image* image);
// 位图里是否有半透明 / 全透明的像素（alpha < 255）。
//
// 为什么需要它：壳图标从 HICON 转过来时，透明区一度被写成不透光的黑——图上
// 看是「图标贴了一张黑底」，而 `source` 仍然是 `bitmap`、尺寸也对，脚本侧
// 完全看不出。有了这一条，「透明区真的透明」就有了与渲染无关的判据。
bool imageHasTransparency(const Image* image);
// 读一个像素的颜色（ARGB）。越界或不是位图时返回 false。
//
// 存在的理由与 `imageHasTransparency` 同一条：颜色通道错位（红蓝互换）
// 骗得过所有状态位，只有真的读一个像素能证明「读进来的颜色没被改过」。
bool imagePixel(const Image* image, int x, int y, std::uint32_t* color);
// 读一块矩形里的全部像素，按行优先写进 `out`（`width * height` 个 ARGB）。
//
// ── 为什么需要「一块」而不是逐点调 `imagePixel` ──
// 每次 `LockBits` / `UnlockBits` 都是一次位图锁，单点版本一个像素走一遍。
// 像素网格要显示一整屏的 RGB 值（几百到几千格），逐点调用就是一帧几千次锁
// ——实测卡到个位数帧率。一次锁住可见区域、按行拷出来只走一遍。
//
// `out` 会被 `resize` 成 `width * height`；失败返回 false 且 `out` 清空。
bool imagePixels(const Image* image, int x, int y, int width, int height,
                 std::vector<std::uint32_t>* out);
// ── 系统外壳图标 ──
// `folder` 是资源管理器里那个**黄色文件夹**，`file` / `file:<ext>` 是按扩展名
// 关联的文件类型图标（`.py` 与 `.svg` 长得不一样）。它们只能问 shell 要
// （`SHGetFileInfoW`），拿回来是一张位图——字形做不出黄色文件夹，而那种
// 图标恰恰是用户一眼就认得的形状。
//
// `size` 是请求的边长（像素）。shell 只提供 16 / 32 两档再大的档位是它自己
// 放大出来的，所以调用方给一个够大的值、由绘制时再缩。
std::shared_ptr<Image> loadShellIcon(const std::string& kind, int size);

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
// 读取磁盘文本文件（UTF-8），供语言配置等外部数据使用。
bool readTextFile(const std::string& path, std::string* out);
// 获取仓库子目录前缀及按 NUL 分隔的 Git 短状态，调用方按原始路径解析。
bool gitStatus(const std::string& path, std::string* prefix, std::string* records);
// 以 HEAD 为基准读取工作区文件与零上下文的差异区段。失败时给出可显示的原因。
bool gitFileDiff(const std::string& path, std::string* before, std::string* after,
                 std::string* patch, std::string* error,
                 std::size_t limit = 64u * 1024 * 1024,
                 const std::string* baseBlob = nullptr, const std::string* nextBlob = nullptr);

}  // namespace native
}  // namespace ui
}  // namespace aipy
