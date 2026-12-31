// Win32 窗口后端：建窗口、翻译消息、设置外框。
//
// ── 这个文件只管「窗口」，不管「画」 ──
//
// 绘制（`Canvas`、离屏位图、字体、PNG 解码）全在 `native_gdiplus.cpp`。这里
// 出现 `HDC` / `HBITMAP` / `Gdiplus::` 就说明职责又漏回来了——那些东西属于
// 图形 API，不属于 HWND 与消息循环。
//
// ── 无标题栏 ≠ 无边框 ──
//
// 这是本文件最容易被误解的一处，也是踩过的坑：
//
//   `system_frame = True`   系统标题栏（显示标题与系统按钮）
//   `system_frame = False`  隐藏**标题栏**，保留**边框**
//   `edgeless = True`       真的无边框（WS_POPUP）
//
// 三者完全正交。默认样式保留 `WS_CAPTION | WS_THICKFRAME`——DWM 靠它给
// 投影、系统圆角、贴边吸附，窗口过程靠它拿到八向缩放的非客户区。**隐藏
// 标题栏的做法是在 `WM_NCCALCSIZE` 里让客户区顶边对齐窗口顶边**，不是删
// 样式位。删了样式位，投影与圆角一起消失，而那正是用户对「一个窗口」的
// 全部肌肉记忆。
//
// 样板是 AiUI / PyUI 的 `adjustClient`：先让 `DefWindowProc` 按样式算出默认
// 客户区（四边已扣掉边框），再把顶边抬到窗口顶。左右与底部仍是非客户区，
// 所以缩放、光标、阴影一个都不用自己实现。
#include "platform/native.h"

#include "aipy/fsutil.h"

#include <algorithm>
#include <cctype>
#include <new>
#include <string>
#include <vector>

#if defined(_WIN32)

#include <windows.h>
#include <windowsx.h>
// DragAcceptFiles / DragQueryFileW / DragFinish。它们声明在 shellapi.h，
// 不在 windows.h 里——漏了这个 include 的症状是「HDROP 未知类型」。
#include <shellapi.h>
// 往外拖出要用 OLE 拖放（IDataObject / IDropSource / DoDragDrop），
// 它不在 windows.h 里。
#include <objidl.h>
#include <oleidl.h>
#include <ole2.h>
#include <shlobj.h>
// `timeBeginPeriod` / `timeEndPeriod` 在 `<timeapi.h>` 里，而 `WIN32_LEAN_AND_MEAN`
// 把它从 `<windows.h>` 里剔掉了。少了这个 include 的症状是「C3861: 找不到
// timeBeginPeriod」——像是没链接 winmm，实际上是没声明。
#include <timeapi.h>
// 输入法：`ImmGetContext` / `ImmSetCompositionWindow` / `ImmSetCandidateWindow`
// 在 `<imm.h>` 里，而 `WIN32_LEAN_AND_MEAN` 也把它从 `<windows.h>` 里剔掉了。
// 少了这个 include 的症状是「C3861: 找不到 ImmGetContext」——一看像没链接
// imm32，实际上是没声明。
#include <imm.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
// `timeBeginPeriod` / `timeEndPeriod` 在 winmm 里。AiUI 的窗口层也链接过它，
// 理由见 `setTimer` 那段：默认定时器粒度 15.6ms 会把 30ms 的帧拉成 31/46ms。
#pragma comment(lib, "winmm.lib")
// 输入法（IMM32）。不链接的症状是 LNK2019 一串 `ImmSetCompositionWindow`，
// 而源码里明明已经 include 了 `<imm.h>`——那正是「声明在头、实现在库」。
#pragma comment(lib, "imm32.lib")

namespace aipy {
namespace ui {
namespace native {
namespace {

constexpr const wchar_t* kWindowClass = L"AiPyUiWindow";
constexpr const wchar_t* kStateProp = L"AiPyUiState";

// ── 时钟粒度 ──
//
// 已经为多少个短周期定时器开了高精度。用计数而不是布尔：同时有两个窗口各
// 排一个动画时，先结束的那个不能把时钟整体还回去。
//
// `timeBeginPeriod(1)` 把时钟提到 1ms，帧间隔才与请求值一致。它必须成对：
// 常开会让整机更费电（所有进程都按 1ms 唤醒），所以只在真的有短周期定时器
// 时开，最后一个短周期定时器消失时立刻还回去。
int g_highResTimers = 0;

void raiseTimerResolution(bool on) {
  if (on) {
    if (g_highResTimers++ == 0) timeBeginPeriod(1);
  } else if (g_highResTimers > 0) {
    if (--g_highResTimers == 0) timeEndPeriod(1);
  }
}

// ── UTF-8 ⇄ UTF-16 ──
//
// 脚本里的文本是 UTF-8，而 ANSI 版 API（CreateWindowExA 等）按系统代码页
// 解释，中文用户名、中文标题都会失败或乱码。所以这里一律 W 版。
bool offscreenMode() {
  static int cached = -1;
  if (cached < 0) {
    char value[16] = {};
    const DWORD length = GetEnvironmentVariableA(
        "AIPY_UI_OFFSCREEN", value, static_cast<DWORD>(sizeof(value)));
    cached = (length > 0 && length < sizeof(value) && value[0] != '0' &&
              value[0] != '\0')
                 ? 1
                 : 0;
  }
  return cached == 1;
}

std::wstring toWide(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                         static_cast<int>(utf8.size()), nullptr, 0);
  if (needed <= 0) return std::wstring();
  std::wstring wide(static_cast<std::size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                      &wide[0], needed);
  return wide;
}

int scaleFor(int dpi) { return dpi <= 0 ? 96 : dpi; }
int px(int design, int dpi) {
  return static_cast<int>(static_cast<long long>(design) * scaleFor(dpi) / 96);
}

// 窗口还没建出来时的 DPI：问**鼠标所在显示器**，而不是系统 DPI。
//
// 建窗口之前没有 HWND，`GetDpiForWindow` 无从问起。可用的三个来源里：
//   * `GetDeviceCaps(hdcScreen, LOGPIXELSX)` 在感知进程里仍返回系统 DPI
//     （主屏那条），副屏 150% 时给出 96；
//   * `GetDpiForSystem` 同样是系统级；
//   * `MonitorFromPoint(光标)` + `GetDpiForMonitor` 才是「用户此刻在哪块屏上」。
//
// 用光标所在屏是因为新窗口的 `CW_USEDEFAULT` 也会落在那一块——两边的判断
// 基准一致，初始尺寸才等于用户期待的「按这块屏的缩放画出来那么大」。
//
// 取不到时退回系统 DPI，再取不到退回 96。
int creationDpi() {
  HMODULE user32 = GetModuleHandleW(L"user32.dll");
  if (user32 != nullptr) {
    using GetDpiForSystemFn = UINT(WINAPI*)();
    const auto getSystem = reinterpret_cast<GetDpiForSystemFn>(
        GetProcAddress(user32, "GetDpiForSystem"));
    POINT cursor{};
    if (GetCursorPos(&cursor)) {
      // GetDpiForMonitor 在 shcore 里；这里只借它拿「某块显示器」的 DPI。
      HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
      if (monitor != nullptr) {
        using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        HMODULE shcore = LoadLibraryW(L"shcore.dll");
        if (shcore != nullptr) {
          const auto getMonitor = reinterpret_cast<GetDpiForMonitorFn>(
              GetProcAddress(shcore, "GetDpiForMonitor"));
          if (getMonitor != nullptr) {
            UINT x = 0, y = 0;
            // 0 = MDT_EFFECTIVE_DPI：真正用于缩放的 DPI（不是硬件的那个）。
            if (SUCCEEDED(getMonitor(monitor, 0, &x, &y)) && x > 0) {
              return static_cast<int>(x);
            }
          }
        }
      }
    }
    if (getSystem != nullptr) {
      const UINT system = getSystem();
      if (system > 0) return static_cast<int>(system);
    }
  }
  HDC screen = GetDC(nullptr);
  if (screen != nullptr) {
    const int dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr, screen);
    if (dpi > 0) return dpi;
  }
  return 96;
}

// 排帧线程的消息号。取 `WM_APP + 0x3FFF`：脚本的定时器 id 从 1 开始、走
// `WM_TIMER` 的 wparam，两者本不冲突；用一个远离 `WM_APP` 起点的值只是为了让
// 「这条消息不是脚本的」一眼看得出来。
constexpr UINT kFrameTickMessage = WM_APP + 0x3FFF;

// 多短的间隔算「排帧」（而不是普通延时任务）。判据与后面定时器一节同源：
// 那个量级的抖动肉眼看得出来，更长的定时器本来就容得下 15ms 误差。
constexpr int kFrameTickCeiling = 60;

// ── 窗口状态 ──

struct WindowState {
  Window* window = nullptr;
  HWND handle = nullptr;
  Offscreen* offscreen = nullptr;
  int width = 0;
  int height = 0;
  bool running = true;
  // 消息循环是否正在跑。`close()` 可能从回调里被调用，那时状态**还不能删**：
  // `runLoop` 还在用它（`state->running` 就在循环条件里）。等到循环退出再收尾。
  bool looping = false;
  // 这个句柄是不是「消息循环的锚点」（`runLoop` 拿到的那个）。
  //
  // ── 为什么需要它 ──
  // 一个线程只有一个消息队列、一条 `runLoop`。可以同时存在多个窗口（主窗 +
  // 弹出的对话框），但只有锚点窗口销毁时才该结束整个循环。早先 `WM_DESTROY`
  // 无条件 `PostQuitMessage`，于是关掉一个对话框会把主窗口一起带走——用户点
  // 对话框的「取消」，整个程序就退出了。
  bool loopAnchor = false;
  // 连续几拍没有待触发的帧。见 `kFrameTickMessage` 里「不能立刻停时钟」。
  int idleFrameTicks = 0;
  // 最大化按钮的按下状态。WM_NCLBUTTONDOWN 记下、WM_NCLBUTTONUP 消费，中间
  // 不交给 DefWindowProc——它会把按钮画成一个系统按下态（看起来像多出一个丑
  // 按钮），而且不会真的最大化。
  bool maxButtonDown = false;
  // 刚刚是不是我们自己 `ReleaseCapture` 的。
  //
  // `ReleaseCapture` 会**同步**派发一条 `WM_CAPTURECHANGED`，而那条消息按
  // 「捕获被抢走」处理（`mouseLeave`：清手势、收起滚动条）。正常松手时它也
  // 会来，于是每次点一下列表项，滚动条都跟着闪一下——手势明明已经干净结束，
  // 却被当成「指针跑了」。
  //
  // 置位 → `ReleaseCapture` → 在 `WM_CAPTURECHANGED` 里消费并清零。
  bool releasingCapture = false;
  // 当前窗口图标。换图标时先设新的、再销毁旧的，所以两个指针分开。
  void* icon = nullptr;
  // 这个窗口是否有短周期定时器（= 在排帧）。
  //
  // 用「按窗口」的布尔而不是「按定时器」的计数：脚本的动画是每帧排一个
  // **一次性** 定时器（`after` 回调里再调 `after`），所以每一帧都会先
  // `KillTimer` 再 `SetTimer`。按定时器计数时，那个空隙会把粒度还回 15.6ms，
  // 于是下一帧的 `SetTimer` 又是在粗粒度下排的——降了又升，等于白做。
  bool frameHighRes = false;
  // 排帧用的高精度定时器线程（见 `setTimer` 的注释）。
  //
  // 为什么不是 `SetTimer` + `timeBeginPeriod(1)`：实测在这台机器上那条路
  // 完全无效。请求 16ms 的 `SetTimer` 实际间隔是 25ms，`timeBeginPeriod(1)`
  // 之后仍然是 25ms（15ms 与 31ms 各占一半，正好是两个系统 tick）。原因是
  // `WM_TIMER` 由系统按 tick 合并派发，而 tick 粒度不受本进程的
  // `timeBeginPeriod` 影响。
  //
  // 换成「一个线程等 `CreateWaitableTimerExW(HIGH_RESOLUTION)`，到点就
  // PostMessage(WM_APP+n)」，同一台机器上 16ms 请求的实际间隔是 16.24ms、
  // 40 次里 40 次都落在 16ms 桶里。脚本侧完全不用改：它仍然只调 `after`。
  HANDLE frameTimer = nullptr;
  HANDLE frameTimerStop = nullptr;
  HANDLE frameTimerThread = nullptr;
  // 排帧线程要派发的消息号（比 `WM_APP` 往后放，不与脚本可见的定时器 id 撞）。
  unsigned frameTimerMessage = 0;
  // 这一帧请求的间隔（毫秒）。脚本每帧重新 `after(16)`，间隔恒定，所以这里
  // 只在值真的变了时才通知线程。
  int frameTimerPeriod = 0;
  // 输入法的候选/组字窗口要贴着光标出现。窗口层只记「最近一次告诉我的
  // 焦点矩形」，真正下发给 IMM 的时机有两个：
  //   * `WM_IME_STARTCOMPOSITION`（开一次组字）
  //   * 光标移动（`setImeCaret`）
  //
  // 为什么不能只在 `setImeCaret` 里下发：中文输入法在**按下第一个键**时才
  // 开组字窗口，那时 IMM 会按自己的默认位置（常常是屏幕左上角）放候选框。
  // 必须在 `WM_IME_STARTCOMPOSITION` 那一刻再下发一次，否则用户找不到
  // 自己在打的字。
  RECT imeRect = {0, 0, 0, 0};
  bool imeRectKnown = false;

  // 宿主是否已经把尺寸、DPI 与布局都准备好了。
  //
  // ── 为什么必须有这个闸门 ──
  //
  // `CreateWindowExW` 之后紧跟的 `ShowWindow` 会触发一次 `WM_PAINT`，那时
  // `Window::create()` 还没执行完——`impl_->dpi` 还是默认的 96、宽高还是 0。
  // 那一次重画就按 96 DPI 排一遍、画一遍；紧接着 `create()` 读到真实的 144，
  // 下一帧整窗重排重画。用户看到的是「文字先小、刷一下变大」。
  //
  // 判据必须由宿主侧给出（`markReady`），不能在这里猜「尺寸不为 0 就算好」：
  // 宽高在 `WM_SIZE` 里就会变成真实值，而 DPI 要等 `clientSize` 才写回，
  // 两者不同步的时间窗口正是那个闪烁。
  bool ready = false;

  // 窗口正在被销毁，但**回调还没返回**。
  //
  // ── 为什么必须延后释放 ──
  // 点击「确定」的调用链是：`WM_LBUTTONUP` → `Window::mouseUp` → 脚本回调 →
  // `app.hide_dialog()` → `window->close()` → `DestroyWindow`。销毁完成后控制流
  // 还要回到 `WM_LBUTTONUP` 那个分支，而它接着要读写 `state`（`releasingCapture`、
  // `repaint`）。在那里 `delete state` 就是「返回之后再用已释放内存」。
  //
  // 症状是随机的：有时什么都不发生（内存还没被复用），有时是 WER 崩溃框，
  // 有时是下一次重画画到一张已经销毁的位图上。弹窗放在主窗口里时不会触发
  // ——那条路只是把视图挂上去，窗口本身不销毁。
  bool destroying = false;

  // 最后一个消息（`WM_NCDESTROY`）已经处理完。此刻窗口与其属性都没了，
  // 这份状态是唯一剩下的东西，可以自由释放。
  //
  // 为什么不用 `destroying` 判断：`WM_DESTROY` 与 `WM_NCDESTROY` 是**两次
  // 独立的派发**，中间没有嵌套关系。在 `WM_DESTROY` 返回时释放，紧接着的
  // `WM_NCDESTROY` 就会拿到一份已释放的状态。
  bool destroyed = false;

  // 当前嵌套了多少层消息派发（`windowProc` 的栈帧深度）。
  //
  // 用计数而不是布尔：`WM_DESTROY` / `WM_NCDESTROY` 是嵌套在 `DestroyWindow`
  // 调用里的，而 `DestroyWindow` 又可能从外层某条消息的回调里发出。只有计到
  // 0 才说明所有栈帧都退干净了。
  int dispatchDepth = 0;

  // 这份状态已经释放过。`closeWindow` 与 `runLoop` 都可能收尾，且顺序不固定
  // （窗口可能从任意回调里关掉），所以必须有一个显式标记挡住第二次 delete。
  bool released = false;
};

// ── 往外拖出（OLE 文件拖放）──
//
// 拖出没有 `WM_DROPFILES` 的反向消息：应用必须自己实现 `IDataObject` 与
// `IDropSource`，再用 `DoDragDrop` 把鼠标交给系统。目标程序（资源管理器、
// 桌面）按自己需要的格式来问，我们只提供 `CF_HDROP`（一串磁盘绝对路径）。
//
// 为什么不给 `CF_UNICODETEXT` 等其它格式：多给一种，某些目标程序就会把
// 纯文本路径当成内容插进去——用户得到的是一段文字，不是文件。

// 拖拽数据对象：只提供 CF_HDROP 一种格式。
class FileDataObject final : public IDataObject {
 public:
  explicit FileDataObject(std::vector<std::wstring> paths)
      : paths_(std::move(paths)) {}

  IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == IID_IDataObject) {
      *ppv = static_cast<IDataObject*>(this);
      AddRef();
      return S_OK;
    }
    return E_NOINTERFACE;
  }
  IFACEMETHODIMP_(ULONG) AddRef() override {
    return ::InterlockedIncrement(&refs_);
  }
  IFACEMETHODIMP_(ULONG) Release() override {
    const LONG n = ::InterlockedDecrement(&refs_);
    if (n == 0) delete this;
    return n;
  }

  IFACEMETHODIMP GetData(FORMATETC* format, STGMEDIUM* medium) override {
    if (!format || !medium) return E_INVALIDARG;
    if (!isDropFiles(*format)) return DV_E_FORMATETC;
    const HGLOBAL memory = buildDropFiles(paths_);
    if (!memory) return E_OUTOFMEMORY;
    medium->tymed = TYMED_HGLOBAL;
    medium->hGlobal = memory;
    // pUnkForRelease 为空：接收方用完自己 ReleaseStgMedium 释放 hGlobal。
    medium->pUnkForRelease = nullptr;
    return S_OK;
  }
  IFACEMETHODIMP GetDataHere(FORMATETC*, STGMEDIUM*) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP QueryGetData(FORMATETC* format) override {
    if (!format) return E_INVALIDARG;
    return isDropFiles(*format) ? S_OK : DV_E_FORMATETC;
  }
  IFACEMETHODIMP GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override {
    if (out) out->ptd = nullptr;
    return E_NOTIMPL;
  }
  IFACEMETHODIMP SetData(FORMATETC*, STGMEDIUM*, BOOL) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) override {
    if (!out) return E_INVALIDARG;
    *out = nullptr;
    if (direction != DATADIR_GET) return E_NOTIMPL;
    FORMATETC format = dropFilesFormat();
    return ::SHCreateStdEnumFmtEtc(1, &format, out);
  }
  IFACEMETHODIMP DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override {
    return OLE_E_ADVISENOTSUPPORTED;
  }
  IFACEMETHODIMP DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
  IFACEMETHODIMP EnumDAdvise(IEnumSTATDATA**) override {
    return OLE_E_ADVISENOTSUPPORTED;
  }

 private:
  static FORMATETC dropFilesFormat() {
    FORMATETC format = {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    return format;
  }
  static bool isDropFiles(const FORMATETC& format) {
    return format.cfFormat == CF_HDROP && format.dwAspect == DVASPECT_CONTENT &&
           (format.tymed & TYMED_HGLOBAL) != 0 &&
           // CF_HDROP 没有「第几份」，别的 lindex 说明目标程序问错了。
           format.lindex == -1;
  }
  // 按 DROPFILES 结构打包：头部 + 一串以 '\0' 分隔、以 '\0\0' 结尾的路径。
  static HGLOBAL buildDropFiles(const std::vector<std::wstring>& paths) {
    size_t chars = 0;
    for (const auto& p : paths) chars += p.size() + 1;
    chars += 1;
    const size_t bytes = sizeof(DROPFILES) + chars * sizeof(wchar_t);
    HGLOBAL memory = ::GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!memory) return nullptr;
    auto* drop = static_cast<DROPFILES*>(::GlobalLock(memory));
    if (!drop) {
      ::GlobalFree(memory);
      return nullptr;
    }
    drop->pFiles = sizeof(DROPFILES);
    // 宽字符路径：中文与超长路径都不能靠 ANSI 代码页。
    drop->fWide = TRUE;
    auto* cursor = reinterpret_cast<wchar_t*>(
        reinterpret_cast<BYTE*>(drop) + sizeof(DROPFILES));
    for (const auto& p : paths) {
      ::memcpy(cursor, p.c_str(), (p.size() + 1) * sizeof(wchar_t));
      cursor += p.size() + 1;
    }
    *cursor = L'\0';
    ::GlobalUnlock(memory);
    return memory;
  }

  std::vector<std::wstring> paths_;
  LONG refs_ = 1;
};

// 拖拽源：只允许复制。拖出来的是临时副本，被「移动」走会破坏发起方的
// 镜像/预览目录；从压缩包里往外拖的语义本来也是导出，不是搬走包内内容。
class FileDropSource final : public IDropSource {
 public:
  FileDropSource() = default;
  IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == IID_IDropSource) {
      *ppv = static_cast<IDropSource*>(this);
      AddRef();
      return S_OK;
    }
    return E_NOINTERFACE;
  }
  IFACEMETHODIMP_(ULONG) AddRef() override {
    return ::InterlockedIncrement(&refs_);
  }
  IFACEMETHODIMP_(ULONG) Release() override {
    const LONG n = ::InterlockedDecrement(&refs_);
    if (n == 0) delete this;
    return n;
  }
  IFACEMETHODIMP QueryContinueDrag(BOOL escapePressed, DWORD keyState) override {
    if (escapePressed) return DRAGDROP_S_CANCEL;
    if ((keyState & MK_LBUTTON) == 0) return DRAGDROP_S_DROP;
    return S_OK;
  }
  IFACEMETHODIMP GiveFeedback(DWORD) override {
    return DRAGDROP_S_USEDEFAULTCURSORS;
  }

 private:
  LONG refs_ = 1;
};

// OLE 要求线程初始化过 OLE（单线程套间）。绘制后端启动时已经按 STA 调过
// CoInitializeEx，这里 OleInitialize 沿用同套间；只调一次。
// RPC_E_CHANGED_MODE 说明别处按别的套间初始化了，只能沿用，继续尝试拖放。
bool ensureOle() {
  static const HRESULT hr = ::OleInitialize(nullptr);
  return hr == S_OK || hr == S_FALSE || hr == RPC_E_CHANGED_MODE;
}

// 从 HWND 取回 WindowState。用 SetProp 而不是全局 map：窗口销毁时属性自动
// 清掉，没有「忘了 erase」导致的悬垂指针。
WindowState* stateOf(HWND handle) {
  return static_cast<WindowState*>(GetPropW(handle, kStateProp));
}

// 释放一份窗口状态。只由「窗口已经销毁、消息循环也已经退出」的两处调用，
// 所以不做 RemovePropW：窗口销毁时系统已经把属性摘掉了，而此刻那个 HWND 值
// 理论上可能被复用给别的窗口，再去摘会摘错人。
DWORD WINAPI frameClockThread(LPVOID param) {
  auto* state = static_cast<WindowState*>(param);
  if (state == nullptr) return 0;

  HANDLE timer = CreateWaitableTimerExW(
      nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  if (timer == nullptr) {
    // 老系统（Win10 1803 之前）没有高精度标志。退回普通可等待定时器：精度
    // 差一点，但仍然比 `WM_TIMER` 的合并派发好。
    timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
  }
  if (timer == nullptr) return 0;
  state->frameTimer = timer;

  HANDLE waits[2] = {state->frameTimerStop, timer};
  for (;;) {
    const int period = state->frameTimerPeriod;
    if (period <= 0) break;
    LARGE_INTEGER due;
    due.QuadPart = -static_cast<LONGLONG>(period) * 10000LL;  // 100ns 单位
    // 重复周期必须给 0（一次性），不能也给 `period`。
    //
    // 给了重复周期之后，定时器每 `period` 自己触发一次，而这里每次循环又
    // 重新 `SetWaitableTimer` 重置相位——两次计时叠在一起，实测 16ms 的
    // 请求量出来是 28ms（帧率掉到 36fps，滚轮跟随明显一顿一顿）。
    if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) == FALSE) {
      break;
    }
    const DWORD wait = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
    if (wait == WAIT_OBJECT_0) break;  // 被要求退出
    if (wait != WAIT_OBJECT_0 + 1) break;
    // 窗口已经销毁：`frameTimerStop` 会在 destroyState 里置位，但那一帧可能
    // 已经过去了，所以这里再查一次 HWND 还活着。
    if (!IsWindow(state->handle)) break;
    PostMessageW(state->handle, kFrameTickMessage, 0, 0);
  }
  return 0;
}

// 确保排帧线程在跑，并把周期设成 `milliseconds`。
void startFrameClock(WindowState* state, int milliseconds) {
  if (state == nullptr || milliseconds <= 0) return;
  state->frameTimerPeriod = milliseconds;
  if (state->frameTimerThread != nullptr) {
    // 线程已在跑：周期由它每轮重新读，这里改值就够了。
    return;
  }
  state->frameTimerStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (state->frameTimerStop == nullptr) return;
  state->frameTimerThread = CreateThread(nullptr, 0, frameClockThread, state, 0,
                                         nullptr);
  if (state->frameTimerThread == nullptr) {
    CloseHandle(state->frameTimerStop);
    state->frameTimerStop = nullptr;
  }
}

void stopFrameClock(WindowState* state) {
  if (state == nullptr) return;
  state->frameTimerPeriod = 0;
  if (state->frameTimerStop != nullptr) SetEvent(state->frameTimerStop);
  if (state->frameTimerThread != nullptr) {
    WaitForSingleObject(state->frameTimerThread, 2000);
    CloseHandle(state->frameTimerThread);
    state->frameTimerThread = nullptr;
  }
  if (state->frameTimer != nullptr) {
    CloseHandle(state->frameTimer);
    state->frameTimer = nullptr;
  }
  if (state->frameTimerStop != nullptr) {
    CloseHandle(state->frameTimerStop);
    state->frameTimerStop = nullptr;
  }
}

void destroyState(WindowState* state) {
  if (state == nullptr) return;
  // 幂等：`closeWindow` 与 `runLoop` 都可能走到这里（一个是关窗口的那一刻，
  // 一个是消息循环退出），而且顺序不固定。已经收尾过的直接返回——重复
  // `destroyOffscreen` 会 double free。
  if (state->released) return;
  state->released = true;
  // 先把排帧线程停掉：它持有 `state` 指针（`frameClockThread` 的入参），
  // 而下面就要 delete 了。顺序反了是「用已释放内存」，症状是退出时随机崩。
  stopFrameClock(state);
  // 把这一窗口提上去的时钟粒度还回去。窗口一关，那些定时器随 HWND 一起
  // 消失（不必再 `KillTimer`），但进程级的时钟粒度不会自己恢复。
  if (state->frameHighRes) {
    raiseTimerResolution(false);
    state->frameHighRes = false;
  }
  if (state->window != nullptr) state->window->setNativeHandle(nullptr);
  state->window = nullptr;
  destroyOffscreen(state->offscreen);
  state->offscreen = nullptr;
  if (state->icon != nullptr) destroyPlatformIcon(state->icon);
  state->icon = nullptr;
  delete state;
}

// 把组字窗口/候选框贴到光标处。`rect` 是客户区坐标里的光标矩形（只有左上
// 角有意义，宽高给 1 也就够了）。
//
// 三个调用都得做，缺一个就是用户报的那类缺陷：
//   * `COMPOSITIONFORM` + `CFS_POINT` —— 组字串（下划线那几个拼音字母）画在哪
//   * `CANDIDATEFORM` + `CFS_EXCLUDE` —— 候选字列表跟到哪
//   * 上面两条之外还要 `ImmSetCompositionWindow` 与 `ImmSetCandidateWindow`
//     各自下发，它们不是同一个设置
//
// 早先只做了 `COMPOSITIONFORM`，而且只在焦点变化时下发一次，所以中文输入时
// 候选框留在窗口外——用户的原话是「输入法没识别到当前是输入框，正确情况下
// 输入法会总在输入框下面显示候选字」。
void applyImeCaret(HWND handle, WindowState* state, const RECT& caret) {
  if (state != nullptr) {
    state->imeRect = caret;
    state->imeRectKnown = true;
  }
  HIMC context = ImmGetContext(handle);
  if (context == nullptr) return;

  COMPOSITIONFORM composition{};
  composition.dwStyle = CFS_POINT;
  composition.ptCurrentPos.x = caret.left;
  composition.ptCurrentPos.y = caret.top;
  ImmSetCompositionWindow(context, &composition);

  // 候选框：FS_EXCLUDE 表示「别挡住这一块」，IMM 会把列表放到它下方。
  // 给一整个行高而不是一个点，否则有些输入法会把列表压在那行字上。
  CANDIDATEFORM candidate{};
  candidate.dwIndex = 0;
  candidate.dwStyle = CFS_EXCLUDE;
  candidate.ptCurrentPos.x = caret.left;
  candidate.ptCurrentPos.y = caret.top;
  candidate.rcArea = caret;
  ImmSetCandidateWindow(context, &candidate);
  ImmReleaseContext(handle, context);
}

// 整窗重画。绘制本身全在绘制后端，这里只负责「什么时候画」。
//
// ── 画完必须 ValidateRect，否则同一帧会画两遍 ──
//
// 这里的调用者是消息处理（定时器、按键、鼠标），而它前面通常刚发生过一次
// `invalidate()`——也就是 `InvalidateRect` 挂了一个「待重画区」。那个区域
// 要等系统派发 `WM_PAINT` 才消费，于是：
//
//   1. 定时器到点 → `invalidate()` 挂脏区 → `repaint()` 直接画一遍
//   2. 消息派发返回 → 系统看见脏区 → `WM_PAINT` → `repaint()` 再画一遍
//
// 实测 dashboard：61.5fps 的动画对应 **124 次/秒**的整窗绘制，正好是两倍。
// 每帧白画一遍的成本在鼠标移动时最明显——鼠标消息本身又带一轮重画，两股
// 重画叠在一起，动画就被挤成一卡一卡的（平均帧间隔从 16.2ms 涨到 22ms+）。
//
// `ValidateRect` 把那个待重画区直接认掉：内容刚刚已经整窗画过了，确实没有
// 脏的地方。安全性来自单线程——绘制期间不可能有别的消息进来再挂一个脏区。
void repaint(HWND handle, WindowState* state) {
  if (state == nullptr || state->window == nullptr) return;
  // 就绪之前不画：见 `WindowState::ready`。这里只把脏区销掉，否则那一帧
  // 会一直挂着，等 `markReady` 之后被系统再触发一次。
  if (!state->ready) {
    ValidateRect(handle, nullptr);
    return;
  }
  // ── 只认掉「真的画过」的那一块 ──
  //
  // `presentOffscreen` 在局部重绘时只画并只贴 `dirty` 那一块，内存位图其余
  // 部分沿用上一帧。于是这里**不能** `ValidateRect(nullptr)`：那等于向系统
  // 宣称「整窗都是新的」，而系统自己挂的脏区（窗口被遮挡后复原、拖动、DPI
  // 变化）可能落在图片区之外——它们会被无声吞掉，症状是「缩放时左侧的图片
  // 列表消失了」：那块停在内存位图里的旧内容，屏幕上却是系统刚擦过的。
  //
  // 整窗绘制时 `dirty` 为空，认掉全部；局部重绘时只认那一块，其余仍挂着，
  // 下一轮 `WM_PAINT` 会拿到完整脏区再画一遍。
  const Rect dirty = state->window->dirtyAreaForPresent();
  presentOffscreen(state->offscreen, handle, state->window);
  if (dirty.isEmpty()) {
    ValidateRect(handle, nullptr);
    return;
  }
  RECT box{dirty.left, dirty.top, dirty.right, dirty.bottom};
  ValidateRect(handle, &box);
}

// ── 窗口样式 ──
//
// 三个开关组合成样式位。抽成函数是因为它有两处调用：建窗口时，以及脚本改
// `system_frame` / `edgeless` 之后重设时。两处各写一遍必然有一处漏掉某个位。
DWORD windowStyle(const Window* window) {
  if (window->edgeless) {
    DWORD style = WS_POPUP | WS_CLIPCHILDREN;
    if (window->resizable) style |= WS_THICKFRAME;
    if (window->minimizable) style |= WS_MINIMIZEBOX;
    if (window->maximizable) style |= WS_MAXIMIZEBOX;
    if (window->maximizable || window->minimizable) style |= WS_SYSMENU;
    return style;
  }
  // WS_CAPTION 必须保留：它是 DWM 提供投影与系统圆角的**依据**，也是
  // WM_NCCALCSIZE 让位的前提。隐藏标题栏靠让位，不靠删样式位。
  DWORD style = WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
  if (window->resizable) style |= WS_THICKFRAME;
  if (window->minimizable) style |= WS_MINIMIZEBOX;
  if (window->maximizable) style |= WS_MAXIMIZEBOX;
  return style;
}

// ── DWM 亚克力内容透明 ──
//
// 内容透明只影响客户区绘制，不改变窗口样式、标题栏与非客户区——系统边框、
// 四边缩放、投影与去标题栏仍完全走 AiPy 原本的 `system_frame` / `edgeless`
// 路径。这里用未公开的 SetWindowCompositionAttribute 让 DWM 在窗口背后铺
// 一层 Acrylic 模糊，再由逐像素 alpha 的客户区内容与它合成。
//
// `AccentFlags` 必须是 0：Windows 11 在 flags=2 时会忽略 `gradientColor` 的
// alpha 字节，把着色压成接近不透明的浅灰（深色背景实测 187，几乎看不出
// 透明）；flags=0 才会按 alpha 正常合成，`Window::background` 的 alpha
// 因此成为真正的透明度旋钮。
struct AccentPolicy {
  int accentState;
  int accentFlags;
  DWORD gradientColor;
  DWORD animationId;
};

struct WindowCompositionAttributeData {
  int attribute;
  void* data;
  SIZE_T sizeOfData;
};

constexpr int kAccentDisabled = 0;
constexpr int kAccentEnableAcrylicBlurBehind = 4;
constexpr int kWindowCompositionAttributeAccentPolicy = 19;

using SetWindowCompositionAttributeFn = BOOL(WINAPI*)(
    HWND, WindowCompositionAttributeData*);

SetWindowCompositionAttributeFn setWindowCompositionAttribute() {
  static const auto function = []() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 == nullptr) user32 = LoadLibraryW(L"user32.dll");
    if (user32 == nullptr) {
      return static_cast<SetWindowCompositionAttributeFn>(nullptr);
    }
    return reinterpret_cast<SetWindowCompositionAttributeFn>(
        GetProcAddress(user32, "SetWindowCompositionAttribute"));
  }();
  return function;
}

DWORD acrylicTint(Color color) {
  // Window::background 是 0xAARRGGBB；GradientColor 要 0xAABBGGRR。
  const DWORD alpha = (color >> 24) & 0xFFu;
  const DWORD red = (color >> 16) & 0xFFu;
  const DWORD green = (color >> 8) & 0xFFu;
  const DWORD blue = color & 0xFFu;
  return (alpha << 24) | (blue << 16) | (green << 8) | red;
}

void applyBackdrop(HWND handle, const Window* window) {
  const auto setComposition = setWindowCompositionAttribute();
  if (setComposition == nullptr) return;
  AccentPolicy policy{};
  policy.accentState =
      window->transparent ? kAccentEnableAcrylicBlurBehind : kAccentDisabled;
  policy.accentFlags = 0;
  policy.gradientColor =
      window->transparent ? acrylicTint(window->background) : 0;
  WindowCompositionAttributeData data{};
  data.attribute = kWindowCompositionAttributeAccentPolicy;
  data.data = &policy;
  data.sizeOfData = sizeof(policy);
  setComposition(handle, &data);
}

LRESULT hitCode(Hit hit) {
  switch (hit) {
    case Hit::kCaption: return HTCAPTION;
    case Hit::kLeft: return HTLEFT;
    case Hit::kRight: return HTRIGHT;
    case Hit::kTop: return HTTOP;
    case Hit::kBottom: return HTBOTTOM;
    case Hit::kTopLeft: return HTTOPLEFT;
    case Hit::kTopRight: return HTTOPRIGHT;
    case Hit::kBottomLeft: return HTBOTTOMLEFT;
    case Hit::kBottomRight: return HTBOTTOMRIGHT;
    case Hit::kMaximizeButton: return HTMAXBUTTON;
    case Hit::kClient: break;
  }
  return HTCLIENT;
}

// ── WM_NCCALCSIZE 的实现 ──
//
// 标准做法：先让系统按 WS_CAPTION 算出默认客户区（四边已扣掉边框），再把
// 顶部整条（边框 + 标题栏）收回给自绘。左右与底部边框仍由系统绘制，所以
// 投影、圆角、左右下三条边的缩放都不变。
//
// **这是「无标题栏 ≠ 无边框」的唯一实现点。** 早先这里写的是
// `if (wparam == TRUE) return 0;`——那直接把客户区设成整个窗口，边框一起
// 吃掉，看起来像无边框窗口（投影、圆角全没）。

// 顶部缩放带：标题栏在顶上，缩放带因此落在内侧，比其它三边宽。
//
// 为什么需要它：系统给的四条边缩放带在**非客户区**，而隐藏标题栏之后那条
// 非客户区被划进了客户区。不补的话顶部恰好是「最想拖动的 8px」，用户会
// 发现自己抓不到上边缘——而那与「窗口坏了」是同一感受。
int topResizeWidth(const Window* window, int dpi) {
  if (!window->resizable) return 0;
  return px(8, dpi);
}

// 顶部缩放带**端头**的宽度：`HTTOPLEFT` / `HTTOPRIGHT` 那两小段。
//
// AiUI 的 `WindowStyle::borderResizeWidth` 默认 4，与 `topResizeWidth` 的
// 8 是两个值：上边缘要宽（那是最想抓的一条），而两个角只有斜向缩放时才需要，
// 用 8 会让角上出现一块「贴着屏幕边缘的巨大三角」。
int borderResizeWidth(int dpi) { return px(4, dpi); }

// 单边缩放 → 按窗口的四个角补成双边。
//
// 视图只知道自己声明了哪条边，不知道自己在窗口的哪个角落；窗口层知道。
// 判据用**客户区**的角而不是视图的角：一块在窗口中间、声明 `resize="left"`
// 的竖条不该因为靠近某个视图的角就变成斜向。
Hit promoteCorner(Hit declared, const POINT& client, const RECT& clientRect,
                  int corner) {
  const bool nearLeft = client.x < corner;
  const bool nearRight = client.x >= clientRect.right - corner;
  const bool nearTop = client.y < corner;
  const bool nearBottom = client.y >= clientRect.bottom - corner;

  switch (declared) {
    case Hit::kTop:
      if (nearLeft) return Hit::kTopLeft;
      if (nearRight) return Hit::kTopRight;
      break;
    case Hit::kBottom:
      if (nearLeft) return Hit::kBottomLeft;
      if (nearRight) return Hit::kBottomRight;
      break;
    case Hit::kLeft:
      if (nearTop) return Hit::kTopLeft;
      if (nearBottom) return Hit::kBottomLeft;
      break;
    case Hit::kRight:
      if (nearTop) return Hit::kTopRight;
      if (nearBottom) return Hit::kBottomRight;
      break;
    default:
      break;
  }
  // `kClient` 让调用方继续走原来的路径（wantsPointer 否决 / HTCLIENT）。
  return Hit::kClient;
}

// WM_NCCALCSIZE 的共用实现（wparam 为 TRUE/FALSE 两种形状都要它）。
//
// 顺序是这一段唯一重要的事：**先 DefWindowProc，再改顶边**。系统要按
// WS_CAPTION | WS_THICKFRAME 算出「四边都扣掉边框」的客户区，我们只把
// 顶边抬到窗口顶。自己算边框厚度会在「可缩放 / 固定尺寸」「有无 WS_EX_*」
// 的组合上全部错一遍。
void adjustClient(HWND handle, RECT* client, const RECT& windowRect) {
  if (client == nullptr) return;
  // 最大化时窗口被外扩到屏幕外（每边 -8），客户区要对齐工作区，
  // 否则自绘标题栏会被裁掉一条。
  if (IsZoomed(handle)) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST),
                        &info)) {
      *client = info.rcWork;
    }
    return;
  }
  // 隐藏标题栏：客户区顶对齐窗口顶。左右与底部保持系统算出来的值。
  client->top = windowRect.top;
}

// 命中测试与系统之间的桥。三条属性各自映射成系统的命中码：
//
//   dragable = True            → HTCAPTION（拖动、双击最大化、系统菜单）
//   resize = "left"            → HTLEFT（边缘缩放）
//   role = "maximize"          → HTMAXBUTTON（悬停弹贴靠浮层）
//
// 三者都不是「某类控件」的专利，任何一个 View 都能声明。
LRESULT hitTest(HWND handle, WindowState* state, LPARAM lparam) {
  POINT screen{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
  POINT client = screen;
  ScreenToClient(handle, &client);
  Window* window = state->window;

  RECT clientRect{};
  GetClientRect(handle, &clientRect);
  // 客户区之外一律交给系统：边框、四角、标题栏外沿都是非客户区，系统
  // 会给出正确的 HTLEFT/HTBOTTOM 之类，连阴影都不用我们管。
  if (!PtInRect(&clientRect, client)) {
    state->maxButtonDown = false;
    return DefWindowProcW(handle, WM_NCHITTEST, 0, lparam);
  }

  // 1) 先问视图树：它声明了什么系统行为。
  //
  // 顺序很关键：最大化按钮在标题栏区域内，必须**先**问视图树，否则顶部
  // 缩放带会把它吃掉，贴靠浮层永远弹不出来。
  const Hit declared = window->hitTest(client.x, client.y);

  // 2) 顶部缩放带。
  //
  // 系统标题栏被收进客户区之后，顶上那一条原本属于非客户区、由系统提供缩放
  // 的区域就没了。不补的话用户抓不到上边缘——而「最想抓的 8px 抓不动」与
  // 「窗口坏了」是同一感受。
  //
  // ── 必须在 `kCaption` 的提前返回之前 ──
  //
  // 早先这段排在第 1 步之后，判据是 `declared == kClient`。而标题栏容器本身
  // 就是 `dragable`，视图树对顶上那一条回答 `caption`（拖动窗口），第 1 步
  // 于是直接把它返回成 `HTCAPTION`——缩放带那段代码**一次都没执行过**。
  // 用户报的「鼠标移到顶部没有触发拉伸图标」正是这条，而且它不能靠改判据
  // 修好：`caption` 的返回发生在更早的位置。
  //
  // 现在缩放带先于角色判定执行，只否决「视图明确声明过的系统行为」。显式的
  // `resize`（第 3 步）仍然更精确，`kMaximizeButton` 也仍要留给贴靠浮层。
  //
  // ── 为什么要两层（窗口的 8px + 视图的 `resize_padding`）──
  //
  // 视图层那一层是**有意声明**的：`resize="top"` + `resize_padding="8"` 精确
  // 说出「贴着上边 8px 归缩放，其余拖动」。窗口这一层是兜底：不是每个标题栏
  // 都会记得声明它，而上边缘抓不到是「窗口坏了」级别的缺陷。兜底只在视图
  // 什么都没声明时生效，所以声明过的细粒度不会被盖掉。
  const bool freeTop = declared == Hit::kClient || declared == Hit::kCaption;
  if (!window->systemFrame && window->resizable && freeTop) {
    const int band = topResizeWidth(window, window->dpi());
    if (band > 0 && client.y >= 0 && client.y < band) {
      // 左右两角窄一些，与 Windows 自己的边框厚度一致——用 8px 的话斜向
      // 缩放区域宽得像一块角贴片（AiUI 的 `borderResizeWidth` 默认 4）。
      const int corner = borderResizeWidth(window->dpi());
      if (client.x < corner) return HTTOPLEFT;
      if (client.x >= clientRect.right - corner) return HTTOPRIGHT;
      return HTTOP;
    }
  }

  if (declared != Hit::kClient) {
    // 最大化按钮是唯一**必须**交给系统的：`HTMAXBUTTON` 是贴靠浮层
    // （Snap Layouts）唯一的前置条件。早先这里和别的角色共用一条
    // `wantsPointer` 否决——而 `Button::takesPress()` 恒为真，于是
    // `wantsPointer` 恒为真，这一格永远落到 `HTCLIENT`：按钮看着还在、
    // 点了也能最大化，但**悬停不再弹贴靠浮层**。用户报的正是这个回归。
    //
    // 为什么其它角色仍要那条否决：close / minimize 是**客户区**按钮，
    // 声明成非客户区会让它们自己收不到点击；而 maximize 的点击我们本来就
    // 在 `WM_NCLBUTTONDOWN/UP` 里自己接（见下面那段）。
    if (declared == Hit::kMaximizeButton) return hitCode(declared);
    // ── 单边缩放要补成斜向 ──
    //
    // 视图只能声明「这条边归缩放」，它不知道自己在窗口的哪个角落。于是标题栏
    // 写 `resize="top"` 之后，**左上角**那几像素也回答 `top`——斜着拖就没法
    // 缩了，而那正是技巧熟练的用户第一件会做的事（Windows 原生标题栏的角上
    // 就是斜向箭头）。
    //
    // 所以这里按窗口自己的四个角把单边补成双边：视图说 `top`、而这一点又落在
    // 客户端左上角的那一小块里，就变成 `top-left`。判据用**客户区**的角而不是
    // 视图的角：一块在窗口中间、声明 `resize="left"` 的竖条不该因为自己靠近
    // 某个角就变成斜向。
    const Hit promoted = promoteCorner(declared, client, clientRect,
                                       borderResizeWidth(window->dpi()));
    if (promoted != Hit::kClient) return hitCode(promoted);
    // 声明了系统行为，但若那一点上有要交互的控件，仍要留成客户区——否则
    // 按钮点不动（整个标题栏会把它吃掉）。
    if (!window->wantsPointer(client.x, client.y)) return hitCode(declared);
  }
  return HTCLIENT;
}

// 鼠标离开消息发出时，指针是否仍在本窗口上（含自己的非客户区）。
//
// 从最小化/关闭（客户区按钮）划到最大化（HTMAXBUTTON，非客户区）时，系统
// 会补一条客户区的 WM_MOUSELEAVE；反向移动会补 WM_NCMOUSELEAVE。若在
// 这两条消息里无条件清 hover，刚由另一个鼠标消息设上的按钮就会被抹掉，
// 表现为「从一个标题栏按钮直接划到另一个，后一个不变色，要再动一下才有」。
// 所以仍在窗口上时按当前坐标补发一次 mouseMove，真正移出窗口才清空。
bool cursorStaysOnWindow(HWND handle, POINT* client) {
  POINT point{};
  if (!GetCursorPos(&point)) return false;
  HWND hit = WindowFromPoint(point);
  if (hit == nullptr || GetAncestor(hit, GA_ROOT) != handle) return false;
  if (client != nullptr) {
    *client = point;
    ScreenToClient(handle, client);
  }
  return true;
}

// ── 窗口过程 ──

// 派发计数守卫：进入窗口过程 +1、返回 -1，退到 0 且窗口已销毁时才释放状态。
//
// 为什么用 RAII：`windowProc` 里有几十个 `return 0`，在每个出口手写一遍既
// 容易漏（漏了就泄漏），也容易写错时机（写错就是用已释放内存）。
namespace {

struct DispatchDepthGuard {
  WindowState* state;
  explicit DispatchDepthGuard(WindowState* target) : state(target) {
    if (state != nullptr) ++state->dispatchDepth;
  }
  ~DispatchDepthGuard() {
    if (state == nullptr) return;
    --state->dispatchDepth;
    // 所有栈帧都退干净、窗口也确实没了，此刻释放才安全。
    // 消息循环在跑时不能删：`runLoop` 的循环条件还在读 `state->running`。
    if (state->dispatchDepth == 0 && state->destroyed && !state->looping) {
      destroyState(state);
    }
  }
};

}  // namespace

LRESULT CALLBACK windowProc(HWND handle, UINT message, WPARAM wparam,
                            LPARAM lparam) {
  WindowState* state = stateOf(handle);
  if (state == nullptr) {
    return DefWindowProcW(handle, message, wparam, lparam);
  }
  DispatchDepthGuard guard(state);

  // ── 销毁路径必须在 `state->window` 为空时仍然能处理 ──
  //
  // `closeWindow()` 会先把 `state->window` 置空再 `DestroyWindow`（理由见那里）。
  // 于是 WM_DESTROY 到达时窗口对象已经不在了——如果这里对 `window == nullptr`
  // 一律走 DefWindowProc，`running` 就永远不会被清，`runLoop` 的 `GetMessage`
  // 会一直阻塞：现象是「窗口关掉了，进程还在」。
  switch (message) {
    case WM_DESTROY:
      // 只有锚点窗口（`runLoop` 拿到的那个）销毁才结束整个循环。别的窗口
      // （弹出的对话框）只是自己关掉，主窗口继续跑。
      if (state->loopAnchor) {
        state->running = false;
        PostQuitMessage(0);
      }
      return 0;
    case WM_NCDESTROY:
      // 最后一个消息。窗口销毁后系统的属性已经摘掉，这里不能再用 stateOf。
      state->handle = nullptr;
      // 到这一步窗口真正没了。若没人在跑消息循环，`closeWindow` 会在这条
      // 消息派发返回之后释放状态（见那里）。
      state->destroyed = true;
      break;
    default:
      break;
  }

  if (state->window == nullptr) {
    return DefWindowProcW(handle, message, wparam, lparam);
  }
  Window* window = state->window;
  // 脚本可能在按钮回调中关闭对话框并释放最后一个窗口引用。派发守卫只保护
  // WindowState，这里还需保留窗口和控件树，直到点击或键盘事件完全返回。
  const auto keepAlive = window->weak_from_this().lock();

  switch (message) {
    // 把标题栏那一条划进客户区（只在隐藏系统标题栏时），其余边框保持原样。
    //
    // edgeless 走 WS_POPUP，系统本来就没有标题栏与边框，这条消息不需要
    // 干预——所以两个开关的条件是不同的，不能合成一个。
    case WM_NCCALCSIZE: {
      if (window->edgeless || window->systemFrame) break;
      if (wparam == TRUE) {
        auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam);
        const RECT windowRect = params->rgrc[0];
        // 先让系统算出「四边都扣掉边框」的客户区
        DefWindowProcW(handle, message, wparam, lparam);
        adjustClient(handle, &params->rgrc[0], windowRect);
        return 0;
      }
      auto* rect = reinterpret_cast<RECT*>(lparam);
      if (rect != nullptr) {
        const RECT windowRect = *rect;
        DefWindowProcW(handle, message, wparam, lparam);
        adjustClient(handle, rect, windowRect);
        return 0;
      }
      break;
    }

    // 激活/失活时系统会把标题栏重画一遍（经典蓝框就是这么冒出来的）。
    // 只在「标题栏归我们画」时接管：系统标题栏还在时必须交给 DefWindowProc，
    // 否则标题文字不会跟着焦点变灰。
    case WM_NCACTIVATE:
      if (!window->systemFrame && !window->edgeless) {
        if (lparam != -1) {
          RedrawWindow(handle, nullptr, nullptr,
                       RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN);
        }
        return TRUE;
      }
      break;

    // 亚克力策略在窗口真正显示后再确认一次：部分系统版本会忽略建窗阶段
    // （窗口尚未显示时）的分层属性调用。
    case WM_SHOWWINDOW:
      if (wparam != FALSE && window->transparent) {
        applyBackdrop(handle, window);
      }
      break;

    case WM_NCHITTEST:
      return hitTest(handle, state, lparam);

    // HTMAXBUTTON 只为了让系统在悬停时弹出贴靠浮层。点击不能交给
    // DefWindowProc（见 WindowState::maxButtonDown 的说明），自己接住。
    case WM_NCLBUTTONDOWN:
      if (wparam == HTMAXBUTTON) {
        state->maxButtonDown = true;
        return 0;
      }
      break;

    case WM_NCLBUTTONUP:
      if (wparam == HTMAXBUTTON) {
        const bool clicked = state->maxButtonDown;
        state->maxButtonDown = false;
        if (clicked) window->toggleMaximize();
        return 0;
      }
      break;

    case WM_GETMINMAXINFO: {
      auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
      const int dpi = window->dpi();
      if (window->minWidth > 0) info->ptMinTrackSize.x = px(window->minWidth, dpi);
      if (window->minHeight > 0) info->ptMinTrackSize.y = px(window->minHeight, dpi);
      return 0;
    }

    case WM_SIZE: {
      const int width = LOWORD(lparam);
      const int height = HIWORD(lparam);
      if (width > 0 && height > 0) {
        state->width = width;
        state->height = height;
        resizeOffscreen(state->offscreen, handle, width, height);
        window->dispatchResize(width, height);
        // 尺寸变了：上一帧的脏区毫无意义（客户区坐标已经变了），必须整窗重画。
        // 不清的话这一帧会只贴旧尺寸下的一小块，其余区域停在空白——症状是
        // 「拉大窗口之后工具栏、状态栏不见了」。
        window->clearDirtyArea();
        repaint(handle, state);
      }
      return 0;
    }

    case WM_DPICHANGED: {
      // 拖到另一块不同缩放的屏幕上：按系统给的新矩形重设，再重排。
      //
      // ── 必须先把新 DPI 传下去 ──
      //
      // `WM_DPICHANGED` 的 wparam 低 16 位就是新 DPI。不读它的话，窗口尺寸
      // 会按新比例变（`SetWindowPos` 用系统建议的矩形），而所有设计值仍按
      // 旧比例换算——症状是「窗口换到 150% 屏幕上变大了，字还是原来的大小」。
      // 比整窗拉伸更糟：大小对不上了，内容却没跟上。
      //
      // 顺序也有讲究：先更新 DPI、再 `SetWindowPos`。那条调用会同步发一次
      // `WM_SIZE`，而 `WM_SIZE` 里要重建离屏位图并按新尺寸重排——那时 DPI
      // 必须已经是新值，否则这一次重排用的是旧比例，要等下一次重画才修正。
      window->dispatchDpi(static_cast<int>(LOWORD(wparam)));
      const RECT* suggested = reinterpret_cast<const RECT*>(lparam);
      SetWindowPos(handle, nullptr, suggested->left, suggested->top,
                   suggested->right - suggested->left,
                   suggested->bottom - suggested->top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }

    // ── 输入法：组字一开始就把候选框贴到光标处 ──
    //
    // 中文输入法在按下第一个键时才开组字窗口，那一刻 IMM 用自己记的位置
    // 放候选列表（常常是上次的位置，或者屏幕左上角）。所以这里必须再下发
    // 一次光标位置——只靠 `setImeCaret`（它在光标移动时调）不够，因为
    // 「开组字」这件事可能发生在光标不动的情况下（连打第二个字）。
    case WM_IME_STARTCOMPOSITION: {
      if (state != nullptr && state->imeRectKnown) {
        applyImeCaret(handle, state, state->imeRect);
      }
      // 不 return：让 DefWindowProc 继续处理，否则输入法自身的候选窗口
      // 可能不显示。
      break;
    }

    // ── 输入法：读出上屏结果 ──
    //
    // **这条是中文输入能不能用的分界线。** 早先完全没有处理它，于是：
    // 用户切到中文输入法、敲拼音，输入法组字完成后把结果放在 IMM 上下文里，
    // 而本窗口从不去取——画面上什么都不会出现，看起来就是「输入法没识别到
    // 当前是输入框」。
    //
    // `GCS_RESULTSTR` 是「已经上屏的最终字符」（例如「中文」），
    // `GCS_COMPSTR` 是「还在组字中的拼音」（例如「zhong」）。前者必须取，
    // 后者交给输入法自己画（微软拼音、搜狗都会自己画那条下划线）。
    //
    // 为什么用 `ImmGetCompositionStringW` + 手工转 UTF-8 而不是拿 `WM_CHAR`：
    // 输入法上屏时并不会补发 `WM_CHAR`，那条路只对键盘直输有效。
    case WM_IME_COMPOSITION: {
      if ((lparam & GCS_RESULTSTR) == 0) break;
      HIMC context = ImmGetContext(handle);
      if (context == nullptr) break;
      // 先问长度，再取内容。`ImmGetCompositionStringW` 的返回是**字节数**，
      // 传 nullptr 时给的就是所需的字节数。
      const LONG bytes =
          ImmGetCompositionStringW(context, GCS_RESULTSTR, nullptr, 0);
      if (bytes > 0) {
        std::wstring wide(static_cast<std::size_t>(bytes) / sizeof(wchar_t), L'\0');
        ImmGetCompositionStringW(context, GCS_RESULTSTR, &wide[0], bytes);
        // UTF-16 → UTF-8。与 `WM_CHAR` 那条路同一个转换方式，脚本拿到的
        // 都是 UTF-8——两条路的编码必须一致，否则「键盘输入的中文」与
        // 「输入法上屏的中文」在脚本里是两种东西。
        const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                               static_cast<int>(wide.size()),
                                               nullptr, 0, nullptr, nullptr);
        if (needed > 0) {
          std::string utf8(static_cast<std::size_t>(needed), '\0');
          WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                              static_cast<int>(wide.size()), &utf8[0], needed,
                              nullptr, nullptr);
          if (window->textInput(utf8)) repaint(handle, state);
        }
      }
      ImmReleaseContext(handle, context);
      return 0;
    }

    // 组字结束：候选框该收起来了，把焦点矩形还留着给下一次用。
    case WM_IME_ENDCOMPOSITION:
      return 0;

    // ── 告诉输入法「这个窗口要文字」──
    //
    // `DefWindowProc` 对自绘窗口返回 0，等于「我不处理字符」。输入法据此
    // 判断这个窗口不需要输入法，于是中文输入法根本不激活——用户看到的正是
    // 「输入法没识别到当前是输入框」。
    //
    // `DLGC_WANTALLKEYS` 让输入法把按键给自己（组字期间方向键、空格、回车
    // 都归它），`DLGC_WANTCHARS` 说明「上屏的字符要送到我这里」。
    case WM_GETDLGCODE:
      return DLGC_WANTALLKEYS | DLGC_WANTCHARS;

    // ── 焦点：输入法要跟着走 ──
    //
    // 失焦时必须取消组字串：不取消的话，焦点切回来还是上一次没上屏的拼音。
    // 另外 Win32 的一个坑——窗口**获得焦点时**输入法不一定已经关联好
    // IME 上下文，`ImmGetContext` 那一刻可能返回空，所以这里重试下发一次。
    case WM_SETFOCUS:
      if (state != nullptr && state->imeRectKnown) {
        applyImeCaret(handle, state, state->imeRect);
      }
      break;

    case WM_KILLFOCUS: {
      HIMC context = ImmGetContext(handle);
      if (context != nullptr) {
        ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
        ImmReleaseContext(handle, context);
      }
      break;
    }

    case WM_ERASEBKGND:
      // 返回 1 表示「已擦除」：双缓冲负责铺底。这里什么都不做，否则会先刷
      // 一次系统背景色再被盖住，拖动时看得见闪。
      return 1;

    // ── 指针形状 ──
    //
    // 这条消息是形状能生效的唯一入口。`WM_LBUTTONDOWN` 里调一次 `SetCursor`
    // 之后，系统在每次鼠标移动时都会按窗口类的 `hCursor`（注册时是箭头）
    // 重设——用户看到的就是「进去变了一下，马上又变回箭头」。
    //
    // 所以必须在 `WM_SETCURSOR` 里**每次都回答**：按指针底下那个视图声明的
    // `cursor` 给形状。`HTCLIENT` 之外（标题栏、边框）交回 `DefWindowProc`，
    // 那里系统有自己的形状（缩放箭头、箭头），不该被我们盖掉。
    case WM_SETCURSOR: {
      if (LOWORD(lparam) != HTCLIENT) break;
      POINT point{};
      if (!GetCursorPos(&point) || !ScreenToClient(handle, &point)) break;
      window->applyCursor(point.x, point.y);
      return TRUE;
    }

    case WM_PAINT: {
      PAINTSTRUCT paint{};
      BeginPaint(handle, &paint);
      // 只重画系统要求的那一块？**不**。绘制后端是一张整窗离屏位图，
      // 它的内容始终完整；这里整窗重画一次成本很低（DIB + Font 缓存之后
      // dashboard 一帧 ~7ms），而脏区优化写错的症状是「某个角落停在旧画面
      // 上」——只在特定悬停路径出现，极难复现。先要正确。
      repaint(handle, state);
      EndPaint(handle, &paint);
      return 0;
    }

    case WM_MOUSEMOVE: {
      // 离开事件只在第一次进入时挂 TrackMouseEvent：不挂就永远收不到
      // WM_MOUSELEAVE，悬停态会卡住。
      TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, handle, 0};
      TrackMouseEvent(&track);
      // ── 拖拽中要自己判「还在不在窗口里」 ──
      //
      // 用户的原话是「鼠标移动出软件界面时，等价于鼠标移出当前控件」。拖动
      // 期间我们抓着鼠标（`SetCapture`），而**抓鼠标会让系统抑制
      // `WM_MOUSELEAVE`**：指针出了客户区，`TME_LEAVE` 那条却不一定发。于是
      // 「移出去」这一步在库里完全不可见，`selecting_` / `dragging_` 继续为
      // 真——用户把指针移回来一拖，选区还在继续长。
      //
      // 所以拖动期间按坐标自己判：出了客户区就立刻结束手势（与悬停一起清）。
      // 这正是「等价于移出当前控件」的实现——一离开就中断，不必等松开。
      const int x = GET_X_LPARAM(lparam);
      const int y = GET_Y_LPARAM(lparam);
      if (GetCapture() == handle) {
        RECT client{};
        GetClientRect(handle, &client);
        POINT here{x, y};
        if (!PtInRect(&client, here)) {
          // 列表行按下后快速一甩，第一次 move 就可能已经在客户区外。
          // 先让「按下等拖出」的视图看到这次移动，阈值才判得到；否则
          // 用户看到的是「怎么拖都拖不出窗口」。
          if (window->hasArmedDrag()) {
            window->mouseMove(x, y);
            if (!window->hasArmedDrag()) {
              window->mouseLeave();
            }
            repaint(handle, state);
            return 0;
          }
          // 文本拖选、滚动条/滑块拖动等需要跨窗口持续；此时继续派发移动事件，
          // 由控件自己按边界夹取（拖出窗口仍有选区/滚动）。
          if (window->continuesGestureOutsideWindow()) {
            window->mouseMove(x, y);
            repaint(handle, state);
            return 0;
          }
          window->mouseLeave();
          repaint(handle, state);
          return 0;
        }
      }
      window->mouseMove(x, y);
      return 0;
    }

    // ── 非客户区的移动也要送到视图树 ──
    //
    // 最大化按钮返回 `HTMAXBUTTON`（为了系统的贴靠浮层），而 `WM_NCHITTEST`
    // 一旦给出非客户区命中码，Windows 之后发的是 `WM_NCMOUSEMOVE` 而不是
    // `WM_MOUSEMOVE`——那条消息不处理，悬停态就永远不亮：鼠标划过最大化
    // 按钮毫无反应，看起来像控件坏了。
    //
    // 这里自己转成客户区坐标交给视图树（标题栏那一条已经在客户区里了，
    // 所以换算就是减去窗口原点）。只做 hover，不接点击——点击由
    // WM_NCLBUTTONDOWN/UP 与系统的 HTCAPTION 各自处理。
    //
    // **`TME_NONCLIENT` 不能省。** 早先这里照抄了客户区那段
    // `TrackMouseEvent({TME_LEAVE})`，而 `TME_LEAVE` 监听的是「离开**客户区**」。
    // 最大化按钮在命中测试里是 `HTMAXBUTTON`（非客户区），所以挂上它的下一条
    // 消息就是 `WM_MOUSELEAVE`——刚设上的 hover 立刻被清掉。症状正是用户报的
    // 「最大化按钮移上去背景不变色」，而最小化/关闭按钮（客户区里的）是好的。
    case WM_NCMOUSEMOVE: {
      POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
      ScreenToClient(handle, &point);
      TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE | TME_NONCLIENT,
                            handle, 0};
      TrackMouseEvent(&track);
      window->mouseMove(point.x, point.y);
      return 0;
    }

    // 跨客户区 / 非客户区移动时，旧的跟踪区会补一条离开消息；但指针可能
    // 仍在窗口上（比如从最大化划到关闭）。先按当前坐标刷新 hover，只有
    // 真正离开本窗口才清掉，否则后一个按钮的悬停会被误抹。
    case WM_NCMOUSELEAVE:
    case WM_MOUSELEAVE:
    {
      POINT point{};
      if (cursorStaysOnWindow(handle, &point)) {
        window->mouseMove(point.x, point.y);
      } else {
        window->pointerLeftWindow();
      }
      return 0;
    }

    // 滚轮：`WHEEL_DELTA` 是 120 一格，但要按实际值传——高精度触控板会把
    // 一格拆成好几次小增量，取符号就丢掉那部分，滚动会一顿一顿。
    //
    // **坐标在 `lparam` 里，`delta` 在 `wparam` 的高位。** 两者都是「高低字
    // 打包」，很容易记串：从 `wparam` 取坐标读到的是键状态（0 或几个修饰位），
    // 换算成一个离谱的点，命中链永远落空——症状就是「滚轮完全没反应」，而
    // 脚本调 `win.wheel()` 却是好的（那条路不经过这里）。
    //
    // 坐标是**屏幕坐标**，必须 `ScreenToClient`：不转换的话指针在窗口右下角时
    // 算出来的点会落在 (0,0) 附近，滚的永远是最上面那个控件。
    //
    // 没有视图消费时**不返回 0**：让消息继续走 `DefWindowProc`，否则系统的
    // 「滚轮在手外面也滚当前窗口」那套行为被我们吞掉，看起来像滚不动。
    case WM_MOUSEWHEEL: {
      POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
      ScreenToClient(handle, &point);
      const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
      if (window->wheel(point.x, point.y, delta)) {
        // **不在这里同步 repaint**。
        //
        // 连续滚动时系统会连发多条 `WM_MOUSEWHEEL`，每条都同步画一帧意味着
        // 「滚 6 格 = 6 次 21ms 的同步绘制」。手一快，消息队列就积压，
        // 后面几格的响应被拖到 100ms 以上——那正是「不够灵敏」的来源。
        //
        // 滚轮该做的只是**改状态并标脏**（`dispatchWheel` 里已经做了）。
        // 绘制交给帧循环统一调度：动画本来每 16ms 就有一帧，滚轮推进的目标
        // 会在下一帧被画出来。合并之后，滚 6 格只画 1 帧，而不是 6 帧。
        return 0;
      }
      break;
    }

    case WM_LBUTTONDOWN: {
      SetFocus(handle);
      // 抓住鼠标：「按下 → 拖动 → 在窗口外松手」这一串里，`WM_LBUTTONUP` 是
      // 送给**捕获者**的。不抓的话它送给指针底下的那个窗口，我们永远收不到，
      // 于是 `selecting_` / `dragging_` 一直是 true——用户看到的正是「拖出
      // 界面、在外面松手、再移回来还能继续拖」。
      //
      // 也不要指望 `WM_MOUSELEAVE`：拖动期间指针虽然出了客户区，但只要还在
      // 屏幕内，`TME_LEAVE` 就不一定发（它在拖动中常被抑制）。抓鼠标是系统
      // 为这个场景准备的唯一可靠机制——所有原生控件（EDIT / 滚动条 / 列表）
      // 都这么做。
      SetCapture(handle);
      const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
      window->mouseDown(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), shift);
      // 立刻重画：否则按下去没有反馈，观感像卡住。
      repaint(handle, state);
      return 0;
    }

    case WM_LBUTTONUP: {
      // 坐标可能落在窗口外（捕获期间指针拖到了别处）：客户区坐标是负的或
      // 超出宽高，视图层自己会按边界夹，正是「拖过头再拖回来」要的行为。
      //
      // 先派发再释放捕获：`ReleaseCapture` 会**同步**发一条 `WM_CAPTURECHANGED`，
      // 那条消息按「捕获被抢走」处理（结束手势）。顺序反了的话每次正常松手
      // 都会先被当成异常中断——滑块松手收不到 `dispatchMouseUp`，按钮的
      // 点击判定也会丢。
      window->mouseUp(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
      if (state->destroying || state->destroyed) return 0;
      // 标记「这次释放是我们自己发起的」：`ReleaseCapture` 同步发的
      // `WM_CAPTURECHANGED` 不该被当成「捕获被抢走」。
      if (state != nullptr) state->releasingCapture = true;
      ReleaseCapture();
      if (state != nullptr) state->releasingCapture = false;
      repaint(handle, state);
      return 0;
    }

    // 捕获被别人抢走（Alt+Tab、弹出别的窗口、`ReleaseCapture`）时，手势同样
    // 必须结束：那条 `WM_LBUTTONUP` 再也不会送到本窗口了。
    //
    // 正常松手时这条也会来（`ReleaseCapture` 同步派发），但那时 `mouseUp`
    // 已经跑过、`pressed` 已经清空，`cancelGestures` 什么都不做——所以它不
    // 会抢掉一次合法点击。
    case WM_CAPTURECHANGED:
      // 正常松手时这条也会来（上面 `ReleaseCapture` 同步派发），但那时手势
      // 已经干净结束。再走一遍 `mouseLeave` 的后果是：清掉悬停态、收起滚动条
      // ——用户点一下列表项，条子闪一下。所以按「谁发起的」分流。
      //
      // 真的被抢走（Alt+Tab、弹窗）时 `releasingCapture` 是 false，照旧中断。
      if (state != nullptr && state->releasingCapture) return 0;
      if (state != nullptr && window != nullptr) window->mouseLeave();
      return 0;

    case WM_RBUTTONUP: {
      window->rightClick(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
      if (state->destroying || state->destroyed) return 0;
      repaint(handle, state);
      return 0;
    }

    case WM_CHAR: {
      // wparam 已是 UTF-16 码元；转成 UTF-8 交给脚本。代理对（emoji）会分两次
      // 到达，这里按单个码元转——拼起来是调用方的事。
      const wchar_t unit = static_cast<wchar_t>(wparam);
      if (unit >= 0x20 || unit == L'\t') {
        const std::wstring one(1, unit);
        const int needed = WideCharToMultiByte(CP_UTF8, 0, one.c_str(), 1,
                                              nullptr, 0, nullptr, nullptr);
        if (needed > 0) {
          std::string utf8(static_cast<std::size_t>(needed), '\0');
          WideCharToMultiByte(CP_UTF8, 0, one.c_str(), 1, &utf8[0], needed,
                              nullptr, nullptr);
          if (window->textInput(utf8)) repaint(handle, state);
        }
      }
      return 0;
    }

    case WM_KEYDOWN: {
      const bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
      const bool shiftDown = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

      const char* name = nullptr;
      switch (wparam) {
        case VK_BACK: name = "Backspace"; break;
        case VK_RETURN: name = "Return"; break;
        case VK_ESCAPE: name = "Escape"; break;
        case VK_TAB: name = "Tab"; break;
        case VK_DELETE: name = "Delete"; break;
        case VK_HOME: name = "Home"; break;
        case VK_END: name = "End"; break;
        case VK_LEFT: name = "Left"; break;
        case VK_RIGHT: name = "Right"; break;
        case VK_UP: name = "Up"; break;
        case VK_DOWN: name = "Down"; break;
        // Ctrl+A / C / X / V：字母键在 WM_KEYDOWN 里只给虚拟码，真正的字符
        // 走 WM_CHAR——而带 Ctrl 时 WM_CHAR 送来的是控制字符（0x01 等），
        // 输入框会把它们当不可打印字符丢掉。所以这几条必须在按下时转成
        // 「带修饰键的键名」，否则复制粘贴永远没有入口。
        //
        // **只在真的按着 Ctrl 时才算**：不加这个条件，普通打字也会先走一趟
        // `keyDown("A")`，脚本的 `on_key` 就会为每个字母各触发一次——那是
        // 一个只在绑了 on_key 的窗口上才看得见的回归。
        case 'A': if (ctrlDown) name = "A"; break;
        case 'C': if (ctrlDown) name = "C"; break;
        case 'X': if (ctrlDown) name = "X"; break;
        case 'V': if (ctrlDown) name = "V"; break;
        default: break;
      }
      if (name != nullptr) {
        // 修饰键写成前缀（`"Ctrl+C"` / `"Shift+Left"`）。视图那边只认字符串，
        // 不认 VK 码——那层不该知道 Win32 的键码，也不该被它绑死。
        std::string key;
        if (ctrlDown) key += "Ctrl+";
        if (shiftDown) key += "Shift+";
        key += name;
        // 返回 true 表示有人消费了：那样才重画（否则给了普通键也重画一次，
        // 白白多一帧）。
        if (window->keyDown(key)) repaint(handle, state);
        return 0;
      }
      break;
    }

    // 双击：输入框用它全选（与所有编辑器一致）。系统只有在窗口类带
    // `CS_DBLCLKS` 时才发这条消息，注册类时已经带上。
    case WM_LBUTTONDBLCLK: {
      SetFocus(handle);
      window->doubleClick(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
      repaint(handle, state);
      return 0;
    }

    case WM_TIMER:
      // 闪烁定时器的 id 由窗口层保留（0xFFFF），不走脚本的 `after` 表。
      if (state != nullptr && wparam == 0xFFFF) {
        state->window->caretBlinkTick();
        repaint(handle, state);
        return 0;
      }
      window->timerFired(static_cast<unsigned>(wparam));
      repaint(handle, state);
      return 0;

    case WM_DROPFILES: {
      // ── hDrop 必须在返回前交给 DragFinish ──
      //
      // 它是系统为这一次拖放临时分配的一块内存；不交还就泄漏。而且
      // DragQueryFileW 只能在 DragFinish 之前调——反过来读会崩。
      const HDROP drop = reinterpret_cast<HDROP>(wparam);
      const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
      std::vector<std::string> paths;
      paths.reserve(count);
      for (UINT i = 0; i < count; ++i) {
        // 先问长度再分配：DragQueryFileW 在缓冲区不够时返回所需字符数
        // （不含结尾 0），按它开正好。
        const UINT length = DragQueryFileW(drop, i, nullptr, 0);
        if (length == 0) continue;
        std::vector<wchar_t> buffer(static_cast<std::size_t>(length) + 1, L'\0');
        const UINT copied = DragQueryFileW(drop, i, buffer.data(), length + 1);
        if (copied == 0) continue;
        paths.push_back(aipy::fsutil::toNativeUtf8(buffer.data()));
      }
      DragFinish(drop);
      window->dropFiles(paths);
      return 0;
    }

    // 排帧定时器到点（见 `setTimer`）。它派发的是**最早的**那个一次性定时器：
    // 脚本每帧只排一个 16ms 定时器，而 `Window::timerFired` 从表头找第一个匹配
    // 的 id，所以这里只要「叫一次下一帧」就够。具体派给谁由窗口层决定——
    // 那里才知道哪个定时器是最早的。
    case kFrameTickMessage:
      if (state != nullptr) {
        // 没有待触发的帧就停掉时钟 —— 但**不能立刻停**。
        //
        // `frameTick` 是「先摘定时器、再调回调」，而回调里才会排下一帧。
        // 如果这一拍恰好在 `framePending_` 为真的窗口里（同一帧里已经有
        // 别人排过了），表就会短暂为空。立刻停时钟意味着下一帧要重建线程、
        // 重置高精度定时器的相位——实测帧间隔从 16ms 变成 28ms，正好是
        // 「每两拍才真正画一次」的观感。
        //
        // 所以攒够 3 次连续空拍才停：动画里最多多跑 48ms 的空消息（不重绘），
        // 而脚本的 `after(60)` 进度轮询仍然会停下来。
        if (!window->hasFrameTimer()) {
          if (++state->idleFrameTicks >= 3) {
            state->idleFrameTicks = 0;
            stopFrameClock(state);
          }
          return 0;
        }
        state->idleFrameTicks = 0;
        window->frameTick();
        // 只让 `frameTick` 改状态并标脏区，绘制交给 `WM_PAINT`。
        //
        // ── 为什么不能在这里直接画 ──
        // 内存位图只在 `WM_SIZE` 时重建（那一刻全黑）。如果这一拍在
        // `WM_SIZE` 之后、首次整窗重画之前拿到一个局部脏区，`repaint` 就只
        // 贴那一块——工具栏与状态栏于是停在黑色上。实测症状是「滚一下就
        // 只剩下侧栏和图片」。
        //
        // `WM_PAINT` 由系统合并，连续滚动时同一帧内的多次脏区会合成一次，
        // 而 `repaint` 末尾的 `ValidateRect` 保证一帧只画一次。
      }
      return 0;

    case WM_CLOSE:
      window->dispatchClose();
      return 0;

    // WM_DESTROY 在上面（`state->window` 为空时也要处理），这里不再重复。

    default:
      break;
  }
  return DefWindowProcW(handle, message, wparam, lparam);
}

// 注册窗口类。第二次建窗口时类已存在，那是可以接受的成功。
bool registerClass(HINSTANCE instance) {
  WNDCLASSEXW klass = {};
  klass.cbSize = sizeof(klass);
  // CS_DBLCLKS：双击标题栏最大化要靠它，否则系统不产生 DBLCLK 消息。
  // CS_HREDRAW/CS_VREDRAW：尺寸变化时整窗重画（我们本来也整帧重画）。
  klass.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
  klass.lpfnWndProc = &windowProc;
  klass.hInstance = instance;
  klass.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
  klass.lpszClassName = kWindowClass;
  if (RegisterClassExW(&klass) != 0) return true;
  return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

}  // namespace

// ── 对外接口 ──

// 发起一次系统文件拖拽。阻塞到用户松手；返回是否正常开始并结束。
bool startFileDrag(void* handle, const std::vector<std::string>& paths) {
  if (handle == nullptr || paths.empty()) return false;
  if (!ensureOle()) return false;
  std::vector<std::wstring> wide;
  wide.reserve(paths.size());
  for (const std::string& path : paths) {
    std::wstring w = toWide(path);
    if (!w.empty()) wide.push_back(std::move(w));
  }
  if (wide.empty()) return false;

  HWND hwnd = static_cast<HWND>(handle);
  // 拖拽开始前先放掉我们自己的鼠标捕获：OLE 自己会接管鼠标。置
  // releasingCapture 挡住 `WM_CAPTURECHANGED` 把这次主动释放误当成
  // 「捕获被抢走」而去清手势。
  WindowState* state = stateOf(hwnd);
  if (::GetCapture() == hwnd) {
    if (state != nullptr) state->releasingCapture = true;
    ::ReleaseCapture();
    if (state != nullptr) state->releasingCapture = false;
  }

  auto* data = new (std::nothrow) FileDataObject(std::move(wide));
  auto* source = new (std::nothrow) FileDropSource();
  if (data == nullptr || source == nullptr) {
    if (data != nullptr) data->Release();
    if (source != nullptr) source->Release();
    return false;
  }
  DWORD effect = DROPEFFECT_NONE;
  const HRESULT hr = ::DoDragDrop(data, source, DROPEFFECT_COPY, &effect);
  data->Release();
  source->Release();
  // DRAGDROP_S_DROP / DRAGDROP_S_CANCEL 都算正常结束；只有真出错才返回 false。
  return hr == DRAGDROP_S_DROP || hr == DRAGDROP_S_CANCEL || SUCCEEDED(hr);
}

bool createWindow(Window* window) {
  // 绘制后端要先起来：文本度量与位图都在它那边。
  if (!ensureRuntime()) return false;

  HINSTANCE instance = GetModuleHandleW(nullptr);
  if (!registerClass(instance)) return false;

  const DWORD style = windowStyle(window);

  // 初始尺寸按**当前显示器**的 DPI 换算。
  //
  // 早先这里写死 96，等于 `px()` 恒等——窗口永远是 96 DPI 那个大小，在 150%
  // 的屏幕上开出来只有预期的三分之二，而之后布局按真实 DPI 排，内容就被
  // 挤在窗口左上角。
  const int dpi = creationDpi();
  RECT rect{0, 0, px(window->initialWidth, dpi), px(window->initialHeight, dpi)};
  AdjustWindowRectEx(&rect, style, FALSE, 0);
  const int width = rect.right - rect.left;
  const int height = rect.bottom - rect.top;

  const std::wstring title = toWide(window->title);
  const bool offscreen = offscreenMode();
  const int initialX = offscreen ? -32000 : CW_USEDEFAULT;
  const int initialY = offscreen ? -32000 : CW_USEDEFAULT;
  const DWORD exStyle = offscreen ? WS_EX_TOOLWINDOW : 0;
  HWND handle = CreateWindowExW(exStyle, kWindowClass, title.c_str(), style,
                                initialX, initialY, width, height,
                                nullptr, nullptr, instance, nullptr);
  if (handle == nullptr) return false;

  auto* state = new (std::nothrow) WindowState();
  if (state == nullptr) {
    DestroyWindow(handle);
    return false;
  }
  state->window = window;
  state->handle = handle;
  SetPropW(handle, kStateProp, state);

  // ── 接受文件拖放 ──
  //
  // 只有调过 DragAcceptFiles 的窗口才会收到 WM_DROPFILES。它是按窗口开关，
  // 不是全局设置——所以每个窗口都要单独开，而不是在类注册时开一次。
  DragAcceptFiles(handle, TRUE);

  RECT client{};
  GetClientRect(handle, &client);
  state->width = client.right - client.left;
  state->height = client.bottom - client.top;

  state->offscreen = createOffscreen(handle);
  resizeOffscreen(state->offscreen, handle, state->width, state->height);

  window->setNativeHandle(handle);
  applyFrame(handle, window);
  // ── 隐藏系统标题栏时，把「多出来的那一条」收回去 ──
  //
  // `AdjustWindowRectEx` 是按样式位算的：样式里有 `WS_CAPTION`，它就给窗口
  // 多留一条标题栏的高度。而 `system_frame = False` 的窗口在
  // `WM_NCCALCSIZE` 里又把标题栏那条还给了客户区——两边叠加，客户区比设计值
  // 高出一条标题栏（实测设计 176、真实 207），内容被压在偏上的位置、底下
  // 多出一片空白。
  //
  // 这里在窗口建好、边框已生效**之后**量一次真实差额，再把窗口缩回去。用
  // `frameInsets` 而不是自己减 `SM_CYCAPTION`：左右下三条边在不同 DPI、
  // 有无 `WS_THICKFRAME` 时厚度不同，只有问系统才准。
  if (!window->systemFrame && !window->edgeless) {
    int left = 0, top = 0, right = 0, bottom = 0;
    frameInsets(handle, &left, &top, &right, &bottom);
    // 边框实扣 = 左右(横) + 上下(纵)；客户区应当正好是设计值。
    const int wantWidth = px(window->initialWidth, dpi);
    const int wantHeight = px(window->initialHeight, dpi);
    RECT current{};
    GetWindowRect(handle, &current);
    const int nowWidth = (current.right - current.left);
    const int nowHeight = (current.bottom - current.top);
    const int targetWidth = wantWidth + left + right;
    const int targetHeight = wantHeight + top + bottom;
    if (nowWidth != targetWidth || nowHeight != targetHeight) {
      SetWindowPos(handle, nullptr, 0, 0, targetWidth, targetHeight,
                   SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
      GetClientRect(handle, &client);
      state->width = client.right - client.left;
      state->height = client.bottom - client.top;
      resizeOffscreen(state->offscreen, handle, state->width, state->height);
    }
  }
  // 在真实边框和显示器 DPI 确定后限制外框，避免高缩放时底部落到任务栏外。
  if (window->fitWorkArea && !offscreen) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    RECT frame{};
    if (GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &info) &&
        GetWindowRect(handle, &frame)) {
      const auto& area = info.rcWork;
      const auto w = (std::min)(frame.right - frame.left, area.right - area.left);
      const auto h = (std::min)(frame.bottom - frame.top, area.bottom - area.top);
      if (w < frame.right - frame.left || h < frame.bottom - frame.top) {
        SetWindowPos(handle, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
      }
    }
  }
  // 图标要在显示之前设好：否则任务栏会先用 exe 的嵌入图标画一下，再换成
  // 我们这张，看得出闪。
  if (window->icon) setWindowIcon(handle, window->icon->platformHandle());

  // ── 居中放在最后 ──
  //
  // 位置必须在**尺寸定下来之后**算：上面那段「无标题栏时按客户区反推窗口
  // 尺寸」会改窗口大小，先居中再改尺寸就是按旧宽度算的中心，弹窗会偏左。
  if (window->centerOnScreen) centerOnScreen(handle);

  // ── 这里**不**显示窗口，也不画 ──
  //
  // 早先这里 `ShowWindow` + `UpdateWindow` + `repaint`，结果是：`UpdateWindow`
  // 同步触发一次 `WM_PAINT`，而此刻 `Window::create()` 还没读到真实 DPI，
  // `impl_->dpi` 仍是 96。那一帧按 96 DPI 排版绘制，紧接着 `create()` 读到
  // 144 又整窗重排重画——用户看到「文字先小、刷一下变大」。
  //
  // 现在把「显示 + 首帧」交给宿主的 `markReady()`：它会在拿到尺寸与 DPI、
  // 完成排版之后才显示。外界实际看到的第一个像素因此就是最终形态。
  return true;
}

void markReady(void* handle) {
  WindowState* state = stateOf(static_cast<HWND>(handle));
  if (state == nullptr) return;
  if (state->ready) return;
  state->ready = true;
  // 顺序：先显示（此时已排版好，内容正确），再画首帧。
  //
  // `ShowWindow` 本身会让系统挂一个 WM_PAINT；紧跟这里的 `repaint` 把它
  // 画完并销掉脏区，所以不会出现「显示出来还是空白」的中间态。
  ShowWindow(static_cast<HWND>(handle),
             offscreenMode() ? SW_SHOWNOACTIVATE : SW_SHOW);
  // 首帧必须整窗画：在此之前任何一次 `invalidateSelf`（例如看图区的布局）
  // 都留下过一个局部脏区，而这块内存位图还是全黑的。只贴那一块的话，
  // 工具栏、状态栏会一直是黑的——症状是「窗口里只有侧栏和图片」。
  state->window->clearDirtyArea();
  repaint(static_cast<HWND>(handle), state);
}

int runLoop(void* handle) {
  HWND window = static_cast<HWND>(handle);
  WindowState* state = stateOf(window);
  if (state == nullptr) return 1;

  // 从这一刻起这个窗口是循环的锚点：它关掉之前循环不退出。多窗口时其它
  // 窗口的 `WM_DESTROY` 不能清 `running`、也不能 `PostQuitMessage`。
  state->loopAnchor = true;
  state->looping = true;
  MSG message;
  while (state->running && GetMessageW(&message, nullptr, 0, 0) > 0) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  // WM_QUIT 之后可能还压着几条消息（PostQuitMessage 之后仍能 Dispatch）。
  // 把它们消化掉，否则下一次 GetMessage 会立刻返回 0，而窗口已经没了。
  while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  state->looping = false;

  // 收尾：位图与 DC 在窗口销毁之后释放——销毁期间系统可能补一次 WM_PAINT，
  // 那时它们还在用。到这里窗口一定已经销毁了（`running` 由 WM_DESTROY 清）。
  //
  // 但 `closeWindow` 也可能已经放过了（比如窗口是从某个回调里关掉的，
  // 而那一刻 `looping` 已经被清）。`destroyState` 自己带 `released` 判据，
  // 所以这里直接调是安全的。
  destroyState(state);
  return 0;
}

void closeWindow(void* handle) {
  if (handle == nullptr) return;
  HWND window = static_cast<HWND>(handle);
  WindowState* state = stateOf(window);

  // 先把窗口对象摘掉再销毁：DestroyWindow 会**同步**派发 WM_DESTROY，
  // 那时窗口过程还在查 state->window。
  if (state != nullptr) {
    state->window = nullptr;
    state->destroying = true;
  }
  DestroyWindow(window);

  // ── 什么时候可以真的释放 ──
  //
  // 只有「窗口已经真正销毁（`WM_NCDESTROY` 处理过）、所有派发栈帧都退干净、
  // 也没人在跑消息循环」这三条同时成立时才删。缺任何一条都会让某处继续用它：
  //   * `runLoop` 的循环条件读 `state->running`；
  //   * 点「确定」关弹窗时，`DestroyWindow` 发生在 `WM_LBUTTONUP` 分支里，
  //     它返回后还要读写 `state`（`releasingCapture` / `repaint`）。
  if (state != nullptr && !state->looping && state->destroyed &&
      state->dispatchDepth == 0) {
    destroyState(state);
  }
}

void setOwner(void* handle, void* ownerHandle) {
  if (handle == nullptr) return;
  HWND window = static_cast<HWND>(handle);
  HWND owner = static_cast<HWND>(ownerHandle);
  // GWLP_HWNDPARENT 这个名字骗人：对顶层窗口来说它就是**owner**（不是
  // parent）。`SetWindowLongPtr` 走这条比 `SetParent` 安全——后者会把窗口
  // 变成子窗口、去掉任务栏项并重新算坐标。
  SetWindowLongPtrW(window, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
  // 已经在显示的话，要重新挂一次才生效：owner 关系是在 `ShowWindow` 时
  // 结算的。没显示时这一步无害。
  if (IsWindowVisible(window)) {
    ShowWindow(window, SW_HIDE);
    ShowWindow(window, SW_SHOWNA);
  }
}

void setEnabled(void* handle, bool enabled) {
  if (handle == nullptr) return;
  EnableWindow(static_cast<HWND>(handle), enabled ? TRUE : FALSE);
}

bool isWindowVisible(void* handle) {
  if (handle == nullptr) return false;
  return ::IsWindowVisible(static_cast<HWND>(handle)) != 0;
}

void centerOnScreen(void* handle) {
  if (handle == nullptr) return;
  if (offscreenMode()) return;
  HWND hwnd = static_cast<HWND>(handle);

  // 窗口自己那块屏：多屏时弹窗应当出现在主窗口所在的显示器上。
  // `MONITOR_DEFAULTTONEAREST` 保证句柄无效时也总能拿到一块。
  MONITORINFO info{};
  info.cbSize = sizeof(info);
  HMONITOR monitor = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
  if (monitor == nullptr ||
      !::GetMonitorInfoW(monitor, &info)) {
    return;
  }

  const RECT& work = info.rcWork;
  RECT current{};
  if (!::GetWindowRect(hwnd, &current)) return;
  const int width = current.right - current.left;
  const int height = current.bottom - current.top;

  // 按**工作区**居中：任务栏占掉的那一条不算可用区域，按整屏居中会让视觉
  // 中心偏上一点——那正是「看起来没居中」的来源。
  int x = work.left + ((work.right - work.left) - width) / 2;
  int y = work.top + ((work.bottom - work.top) - height) / 2;

  // 窗口比工作区还大时（小屏 + 高 DPI），居中会算出负数让它露到屏幕外。
  // 夹回工作区左上角，至少标题栏还够得着。
  if (x < work.left) x = work.left;
  if (y < work.top) y = work.top;

  ::SetWindowPos(hwnd, nullptr, x, y, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// 按字段重算样式。为什么需要它：`win.system_frame = False` 写在一行里，而
// 它的效果必须在一行之后可见——否则脚本得把设置挪到 show() 之前，那是
// **顺序依赖**，而顺序依赖正是属性驱动要消灭的东西。
void applyFrame(void* handle, Window* window) {
  if (handle == nullptr || window == nullptr) return;
  HWND hwnd = static_cast<HWND>(handle);
  const DWORD style = windowStyle(window);
  const DWORD current = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
  if (current != style) {
    SetWindowLongPtrW(hwnd, GWL_STYLE, static_cast<LONG_PTR>(style));
  }
  // ── 必须无条件发一次 SWP_FRAMECHANGED ──
  //
  // 早先这里写的是「样式相同就 return」。而 `system_frame = False` 通常在
  // `createHidden()` 之前就设好了，`createWindow` 建窗时用的已经是无标题栏
  // 的样式——于是这里判「没变」直接返回，`WM_NCCALCSIZE` 一次都没派发，
  // 标题栏那条**没有被归还给客户区**。
  //
  // 症状：设了 `system_frame = False`，屏幕上却仍然顶着一条系统标题栏，
  // 客户区高度恰好多出标题栏那么多（实测设计 176、实际 207）。只看样式位
  // 看不出来——它确实是「无标题栏」的样式，问题在于系统还没按它重算一次。
  //
  // 代价是一次多余的 SetWindowPos：只在 setProperty/建窗时跑，可以接受。
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
               SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                   SWP_NOACTIVATE);
  applyBackdrop(hwnd, window);
  RECT client{};
  GetClientRect(hwnd, &client);
  WindowState* state = stateOf(hwnd);
  if (state != nullptr) {
    state->width = client.right - client.left;
    state->height = client.bottom - client.top;
    resizeOffscreen(state->offscreen, hwnd, state->width, state->height);
  }
  repaint(hwnd, stateOf(hwnd));
}

void setWindowIcon(void* handle, void* platformIconHandle) {
  if (handle == nullptr) return;
  HWND hwnd = static_cast<HWND>(handle);
  WindowState* state = stateOf(hwnd);
  // 先设新的（大图标给 Alt+Tab，小图标给标题栏），再销毁旧的：顺序反了会
  // 让窗口瞬间持有已销毁的 HICON。
  if (platformIconHandle != nullptr) {
    SendMessageW(hwnd, WM_SETICON, ICON_BIG,
                 reinterpret_cast<LPARAM>(platformIconHandle));
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL,
                 reinterpret_cast<LPARAM>(platformIconHandle));
  }
  if (state != nullptr) {
    if (state->icon != nullptr) destroyPlatformIcon(state->icon);
    state->icon = platformIconHandle;
  }
}

void clientSize(void* handle, int* width, int* height, int* dpi) {
  HWND window = static_cast<HWND>(handle);
  RECT client{};
  GetClientRect(window, &client);
  if (width != nullptr) *width = client.right - client.left;
  if (height != nullptr) *height = client.bottom - client.top;
  if (dpi != nullptr) {
    // ── 优先问窗口自己，`GetDeviceCaps` 只在老系统上兜底 ──
    //
    // `GetDeviceCaps(hdc, LOGPIXELSY)` 返回的是**系统** DPI，而不是这个窗口
    // 所在显示器的 DPI。感知进程在多显示器、不同缩放的机器上，两者会不一致：
    // 窗口在 150% 的副屏上，这里读出 96，于是所有设计值按 100% 换算——
    // 内容比窗口小一圈。
    //
    // `GetDpiForWindow` 才是「这个窗口现在该按多少缩放」的答案。它只有
    // Win10 1607+ 才有，所以用 `GetProcAddress` 探测，老系统退回系统 DPI。
    UINT value = 96;
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    static const GetDpiForWindowFn getDpi = reinterpret_cast<GetDpiForWindowFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    if (getDpi != nullptr) {
      value = getDpi(window);
    }
    if (value == 0) {
      HDC screen = GetDC(window);
      if (screen != nullptr) {
        value = static_cast<UINT>(GetDeviceCaps(screen, LOGPIXELSY));
        ReleaseDC(window, screen);
      }
    }
    *dpi = static_cast<int>(value > 0 ? value : 96);
  }
}

void setTitle(void* handle, const std::string& utf8Title) {
  SetWindowTextW(static_cast<HWND>(handle), toWide(utf8Title).c_str());
}

// 非客户区内边距。为什么自己算而不是问 `GetClientRect` 与窗口矩形之差：
// 那两者之差包含了「最大化时外扩到屏幕外」的那 8 像素，算出来的不是边框。
// 这里用 `WM_NCCALCSIZE` 的**同一条消息**问系统「你会扣多少」——它给出的
// 答案与真正生效的那次调用一致，包括 DWM 在 150% DPI 上补的那一位。
void frameInsets(void* handle, int* left, int* top, int* right, int* bottom) {
  int l = 0, t = 0, r = 0, b = 0;
  HWND hwnd = static_cast<HWND>(handle);
  if (hwnd != nullptr) {
    // 以窗口矩形为基准问系统「客户区会从哪开始」。最大化时窗口外扩到屏幕外，
    // 那时客户区等于工作区，四条边都会算出 8——所以先还原成正常尺寸再问，
    // 否则「最大化窗口的边框」这个读数没有意义。
    RECT window{};
    GetWindowRect(hwnd, &window);
    RECT client = window;
    if (SendMessageW(hwnd, WM_NCCALCSIZE, FALSE,
                     reinterpret_cast<LPARAM>(&client)) == 0) {
      l = client.left - window.left;
      t = client.top - window.top;
      r = window.right - client.right;
      b = window.bottom - client.bottom;
    }
  }
  if (left != nullptr) *left = l;
  if (top != nullptr) *top = t;
  if (right != nullptr) *right = r;
  if (bottom != nullptr) *bottom = b;
}

void invalidate(void* handle) {
  InvalidateRect(static_cast<HWND>(handle), nullptr, FALSE);
}

void invalidateArea(void* handle, int left, int top, int right, int bottom) {
  if (right <= left || bottom <= top) {
    invalidate(handle);
    return;
  }
  RECT box{left, top, right, bottom};
  InvalidateRect(static_cast<HWND>(handle), &box, FALSE);
}

void processMessages(void* handle) {
  if (handle == nullptr) return;
  HWND window = static_cast<HWND>(handle);
  WindowState* state = stateOf(window);
  if (state == nullptr || !state->running) return;

  // `PM_REMOVE` + 有界：只消化当前已经排队的那些。不写成 `while` 直到队列
  // 空——取消按钮按住时点击会源源不断，那样会把这个调用变成第二个消息
  // 循环，阻塞任务反而推进不了。
  //
  // 只过滤本窗口的消息做不到：`WM_PAINT` 是投给窗口的，但定时器与后续消息
  // 混在同一条队列里。所以按整条队列取，用 `IsDialogMessage` 之外的默认
  // 派发——与 `runLoop` 完全同一条路，只是不等待。
  MSG message;
  int budget = 64;
  while (budget > 0 && state->running &&
         PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
    --budget;
  }
  // `invalidate()` 只挂脏区，真正的绘制在 `WM_PAINT` 里。上面那一轮可能
  // 已经把脏区销掉了；但如果这一轮什么都没取到（消息还没投递过来），
  // 进度条就一格都不动。所以这里再同步画一次——与 `WM_PAINT` 同一条
  // `repaint`，代价是一帧（约 7ms），而它只在进度回调里被调用。
  if (state->running) repaint(window, state);
}

void toggleMaximize(void* handle) {
  HWND window = static_cast<HWND>(handle);
  ShowWindow(window, IsZoomed(window) ? SW_RESTORE : SW_MAXIMIZE);
}

void minimize(void* handle) {
  ShowWindow(static_cast<HWND>(handle), SW_MINIMIZE);
}

bool isMaximized(void* handle) {
  if (handle == nullptr) return false;
  return IsZoomed(static_cast<HWND>(handle)) != FALSE;
}

// ── 定时器 ──
//
// ── 为什么要把时钟粒度提到 1ms ──
//
// `SetTimer` 的精度受系统时钟中断周期限制，默认约 15.6ms。请求 30ms 的帧
// 会被拉成 31ms 或 46ms，请求 16ms 会稳定变成 31ms——**帧间隔忽长忽短**。
//
// 症状正是用户报的「进度条动画卡顿不流畅」：相位每帧加一个固定步长，而帧
// 间隔在 30/46/62ms 之间跳，于是色带一阵快一阵慢。固定步长把定时器抖动
// 原样放大成了速度抖动。
//
// ── 排帧定时器 ──
//
// ── 为什么短周期定时器不走 `SetTimer` ──
//
// 脚本的动画是「`after(16)` 回调里再 `after(16)`」，所以一帧就是一个 16ms 的
// 一次性定时器。`SetTimer` 的实现是**按系统 tick 合并**的：请求 16ms 时，
// 系统只能在自己的时钟中断上派发，于是实际间隔在两个 tick 之间跳。
//
// 实测（同一台机器，40 次采样，桶按毫秒）：
//
//   SetTimer(16)                      avg=25.4ms  15ms=7 16ms=2 31ms=6 32ms=3 ...
//   SetTimer(16) + timeBeginPeriod(1) avg=25.0ms  15ms=14 30ms=6 31ms=16
//   可等待定时器线程（下面这套）       avg=16.2ms  16ms=40
//
// 第二行是关键：**`timeBeginPeriod(1)` 对 `WM_TIMER` 无效**。早先以为问题在
// 时钟粒度、于是加了 `timeBeginPeriod`（见 git 历史与 AGENTS.md 的那一节），
// 但实测它在 `WM_TIMER` 上一点用都没有——帧率仍然是 25ms，也就是 40fps。
// 用户报的「进度条动画一卡一卡的」正来自这个 15/31ms 交替。
//
// 所以短周期定时器改走「一个线程等高精度可等待定时器、到点 PostMessage」。
// 脚本侧不用改：它仍然只调 `after`，收到的仍然是到点回调。
//
// `kFrameTickCeiling` 与 `kFrameTickMessage` 定义在文件顶部（窗口过程要用）。
void setTimer(void* handle, unsigned id, int milliseconds) {
  HWND hwnd = static_cast<HWND>(handle);
  WindowState* state = stateOf(hwnd);
  // 短周期定时器 = 排帧，交给排帧线程（见 `kFrameTickCeiling` 上方的注释）。
  if (milliseconds > 0 && milliseconds <= kFrameTickCeiling && state != nullptr) {
    if (!state->frameHighRes) {
      state->frameHighRes = true;
      raiseTimerResolution(true);
    }
    startFrameClock(state, milliseconds);
    return;
  }
  SetTimer(hwnd, static_cast<UINT_PTR>(id), static_cast<UINT>(milliseconds),
           nullptr);
}

void killTimer(void* handle, unsigned id) {
  HWND hwnd = static_cast<HWND>(handle);
  WindowState* state = stateOf(hwnd);
  // 一次性定时器每帧都会先杀再排，所以短周期那类**不**在这里停线程：
  // 停+建一个线程每帧一次，代价比直接等一个大得多。
  if (state != nullptr && state->frameHighRes) return;
  KillTimer(hwnd, static_cast<UINT_PTR>(id));
}

void setImeCaret(void* handle, int x, int y, int height) {
  HWND hwnd = static_cast<HWND>(handle);
  if (hwnd == nullptr) return;
  RECT caret{x, y, x + 1, y + (height > 0 ? height : 1)};
  applyImeCaret(hwnd, stateOf(hwnd), caret);
}

// ── 单调时钟 ──
//
// `QueryPerformanceCounter` 的频率是开机时定下来的，除法只在第一次做。
// 不用 `GetTickCount64`：它的精度是 15.6ms（系统时钟中断周期），而动画帧
// 间隔是 16ms——量出来的 dt 会在 0 与 31 之间跳，滚轮跟随的指数衰减会因此
// 忽快忽慢。用户看到的就是「滚一下快、滚一下慢」。
int64_t monotonicMillis() {
  static const double kTicksPerMs = [] {
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    if (frequency.QuadPart <= 0) return 1.0;
    return static_cast<double>(frequency.QuadPart) / 1000.0;
  }();
  LARGE_INTEGER counter{};
  QueryPerformanceCounter(&counter);
  return static_cast<int64_t>(static_cast<double>(counter.QuadPart) / kTicksPerMs);
}

// ── 剪贴板 ──
//
// 两条都返回 bool 而不是 void：`OpenClipboard` 会因为「别的进程正拿着」而
// 失败，那是正常竞态（用户同时复制别的东西），不该让它看起来像成功。
//
// 重试一次而不是循环：`OpenClipboard` 失败几乎都是毫秒级占用，一次退让就够；
// 真被长期占着时死等会让界面卡住，那比复制失败更糟。
bool clipboardText(std::string* out) {
  if (out == nullptr) return false;
  out->clear();
  bool opened = false;
  for (int attempt = 0; attempt < 2 && !opened; ++attempt) {
    opened = OpenClipboard(nullptr) != FALSE;
    if (!opened) Sleep(1);
  }
  if (!opened) return false;

  bool ok = false;
  HANDLE data = GetClipboardData(CF_UNICODETEXT);
  if (data != nullptr) {
    const auto* wide = static_cast<const wchar_t*>(GlobalLock(data));
    if (wide != nullptr) {
      const int size = static_cast<int>(wcslen(wide));
      const int needed = WideCharToMultiByte(CP_UTF8, 0, wide, size, nullptr, 0,
                                             nullptr, nullptr);
      if (needed >= 0) {
        // `needed == 0` 是「剪贴板里是空串」，那是一个成功的结果，不该当成
        // 失败——否则 Ctrl+V 到空剪贴板会看起来像快捷键坏了。
        out->assign(static_cast<std::size_t>(needed), '\0');
        if (needed > 0) {
          WideCharToMultiByte(CP_UTF8, 0, wide, size, &(*out)[0], needed,
                              nullptr, nullptr);
        }
        ok = true;
      }
      GlobalUnlock(data);
    }
  }
  CloseClipboard();
  return ok;
}

bool setClipboardText(const std::string& utf8) {
  const std::wstring wide = toWide(utf8);
  bool opened = false;
  for (int attempt = 0; attempt < 2 && !opened; ++attempt) {
    opened = OpenClipboard(nullptr) != FALSE;
    if (!opened) Sleep(1);
  }
  if (!opened) return false;

  bool ok = false;
  if (EmptyClipboard()) {
    // 系统要求这块内存由 GlobalAlloc 分配：剪贴板接管所有权，之后由系统
    // 释放。用 `new` 分配会在这里静默失败（SetClipboardData 不认非 GMEM 的
    // 指针，返回 NULL）。
    const std::size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory != nullptr) {
      void* target = GlobalLock(memory);
      if (target != nullptr) {
        memcpy(target, wide.c_str(), bytes);
        GlobalUnlock(memory);
        if (SetClipboardData(CF_UNICODETEXT, memory) != nullptr) {
          ok = true;
        } else {
          // 交给系统之后就不能再释放了；只有失败时才归我们。
          GlobalFree(memory);
        }
      } else {
        GlobalFree(memory);
      }
    }
  }
  CloseClipboard();
  return ok;
}

bool openExternalUrl(const std::string& url) {
  if (url.empty()) return false;
  std::string lower;
  lower.reserve(16);
  for (std::size_t i = 0; i < url.size() && i < 16; ++i) {
    lower.push_back(static_cast<char>(
        std::tolower(static_cast<unsigned char>(url[i]))));
  }
  const bool allowed =
      lower.compare(0, 7, "http://") == 0 ||
      lower.compare(0, 8, "https://") == 0 ||
      lower.compare(0, 7, "mailto:") == 0;
  if (!allowed) return false;
  const std::wstring wide = toWide(url);
  if (wide.empty()) return false;
  const HINSTANCE result = ShellExecuteW(nullptr, L"open", wide.c_str(),
                                         nullptr, nullptr, SW_SHOWNORMAL);
  return reinterpret_cast<INT_PTR>(result) > 32;
}


// ── 指针形状 ──
//
// `SetCursor` 只在**此刻**生效，而系统会在每次鼠标移动后按窗口类的
// `hCursor` 重设——所以还必须回 `WM_SETCURSOR`（见窗口过程），否则形状只
// 闪一下就被箭头盖掉。两处都要做：一处设、一处挡。
void setCursor(void* handle, const std::string& shape) {
  (void)handle;
  // `IDC_*` 是 `MAKEINTRESOURCE` 宏（`(LPWSTR)数字`），不是宽字符串——
  // 声明成 `LPCWSTR` 会在 /W4 下报「无法从 LPSTR 转换」。`LoadCursorW`
  // 收的就是 `LPCWSTR`，所以显式转一次。
  LPCWSTR name = reinterpret_cast<LPCWSTR>(IDC_ARROW);
  if (shape == "text") {
    name = reinterpret_cast<LPCWSTR>(IDC_IBEAM);
  } else if (shape == "hand") {
    name = reinterpret_cast<LPCWSTR>(IDC_HAND);
  } else if (shape == "size_h" || shape == "ew-resize" ||
             shape == "col-resize") {
    name = reinterpret_cast<LPCWSTR>(IDC_SIZEWE);
  } else if (shape == "size_v" || shape == "ns-resize" ||
             shape == "row-resize") {
    name = reinterpret_cast<LPCWSTR>(IDC_SIZENS);
  }
  SetCursor(LoadCursorW(nullptr, name));
}

// 读自己。`GetModuleFileNameW` 是内核记录的真实映像路径——argv[0] 可能是
// 相对路径、可能没有扩展名、从快捷方式启动时还可能是别的东西。
bool readSelfImage(std::vector<std::uint8_t>* out) {
  if (out == nullptr) return false;
  out->clear();

  std::vector<wchar_t> path(MAX_PATH);
  for (;;) {
    const DWORD length = GetModuleFileNameW(nullptr, path.data(),
                                            static_cast<DWORD>(path.size()));
    if (length == 0) return false;
    // 返回值等于缓冲区大小：路径被截断了，换个大一倍的再问。
    // 注意**不要** resize 到 length——那样会把结尾的 L'\0' 也截掉，
    // 后面 CreateFileW 读到的就不是一个字符串了。
    if (static_cast<std::size_t>(length) < path.size()) break;
    path.resize(path.size() * 2);
  }

  HANDLE file = CreateFileW(path.data(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size = {};
  if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0) {
    CloseHandle(file);
    return false;
  }
  out->resize(static_cast<std::size_t>(size.QuadPart));
  std::size_t done = 0;
  while (done < out->size()) {
    DWORD got = 0;
    const DWORD want = static_cast<DWORD>(
        (out->size() - done) > 0x10000000 ? 0x10000000 : (out->size() - done));
    if (!ReadFile(file, out->data() + done, want, &got, nullptr) || got == 0) {
      CloseHandle(file);
      out->clear();
      return false;
    }
    done += got;
  }
  CloseHandle(file);
  return true;
}

namespace {

std::wstring findGitExecutable() {
  std::vector<wchar_t> paths(32768), buf(32768);
  DWORD n = GetEnvironmentVariableW(L"PATH", paths.data(), static_cast<DWORD>(paths.size()));
  if (!n || n >= paths.size()) return {};
  n = SearchPathW(paths.data(), L"git.exe", nullptr,
                  static_cast<DWORD>(buf.size()), buf.data(), nullptr);
  if (!n || n >= buf.size()) return {};
  return std::wstring(buf.data(), n);
}

// 仅运行固定的 Git 子命令，以参数传入路径，不经过命令解释器。
// 输出管道只继承写端，避免把应用其他可继承的句柄交给子进程。
bool runGit(const std::wstring& exe, const std::wstring& cwd,
            const std::wstring& args, std::string* output,
            std::size_t limit = 64u * 1024 * 1024) {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE readEnd = nullptr, writeEnd = nullptr;
  if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) return false;
  SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
  HANDLE nullFile = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  STARTUPINFOEXW info{};
  info.StartupInfo.cb = sizeof(info);
  info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  info.StartupInfo.hStdInput = info.StartupInfo.hStdError = nullFile;
  info.StartupInfo.hStdOutput = writeEnd;
  SIZE_T bytes = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
  std::vector<unsigned char> storage(bytes);
  info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  PROCESS_INFORMATION process{};
  bool started = false;
  if (nullFile != INVALID_HANDLE_VALUE &&
      InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &bytes)) {
    HANDLE inherit[] = {writeEnd, nullFile};
    std::wstring cmd = L"\"" + exe + L"\" --no-pager --literal-pathspecs "
                        L"-c core.fsmonitor=false " + args;
    started = UpdateProcThreadAttribute(info.lpAttributeList, 0,
                  PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof(inherit), nullptr, nullptr) &&
              CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                  CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                  cwd.c_str(), &info.StartupInfo, &process);
    DeleteProcThreadAttributeList(info.lpAttributeList);
  }
  CloseHandle(writeEnd);
  if (nullFile != INVALID_HANDLE_VALUE) CloseHandle(nullFile);
  if (!started) {
    CloseHandle(readEnd);
    return false;
  }
  CloseHandle(process.hThread);
  output->clear();
  const ULONGLONG start = GetTickCount64();
  bool done = false;
  while (GetTickCount64() - start < 10000) {
    DWORD available = 0;
    if (!PeekNamedPipe(readEnd, nullptr, 0, nullptr, &available, nullptr)) {
      done = GetLastError() == ERROR_BROKEN_PIPE;
      break;
    }
    if (!available) {
      WaitForSingleObject(process.hProcess, 2);
      continue;
    }
    char buffer[16384];
    DWORD got = 0;
    if (!ReadFile(readEnd, buffer, sizeof(buffer), &got, nullptr) || !got ||
        output->size() + got > limit) break;
    output->append(buffer, got);
  }
  CloseHandle(readEnd);
  DWORD exitCode = 1;
  if (!done || WaitForSingleObject(process.hProcess, 1000) != WAIT_OBJECT_0) {
    TerminateProcess(process.hProcess, 1);
  } else {
    GetExitCodeProcess(process.hProcess, &exitCode);
  }
  CloseHandle(process.hProcess);
  return exitCode == 0;
}

}  // namespace

bool gitStatus(const std::string& path, std::string* prefix, std::string* records) {
  if (path.empty() || path.find('\0') != std::string::npos) return false;
  const auto git = findGitExecutable();
  const auto cwd = toWide(path);
  if (git.empty() || cwd.empty() ||
      !runGit(git, cwd, L"rev-parse --show-prefix", prefix, 128 * 1024)) return false;
  while (!prefix->empty() && (prefix->back() == '\n' || prefix->back() == '\r')) {
    prefix->pop_back();
  }
  // 限定所选项目，不刷新索引，也不递归列出未跟踪目录中的每个文件。
  return runGit(git, cwd, L"--no-optional-locks status --porcelain=v1 -z "
                          L"--untracked-files=normal --ignored=matching --renames -- .", records);
}

bool gitFileDiff(const std::string& path, std::string* before, std::string* after,
                 std::string* patch, std::string* error, std::size_t limit,
                 const std::string* baseBlob, const std::string* nextBlob) {
  limit = (std::min)(limit, std::size_t{64u * 1024 * 1024});
  auto fail = [&](const char* message) { *error = message; return false; };
  if (path.empty() || path.find_first_of("\"\r\n") != std::string::npos ||
      path.find('\0') != std::string::npos) return fail("文件路径无效");
  const auto git = findGitExecutable();
  if (git.empty()) return fail("在 PATH 中找不到 git.exe");
  std::vector<wchar_t> buf(32768);
  DWORD n = GetFullPathNameW(toWide(path).c_str(), static_cast<DWORD>(buf.size()), buf.data(), nullptr);
  if (!n || n >= buf.size()) return fail("文件路径无效");
  const std::wstring full(buf.data());
  const DWORD attr = GetFileAttributesW(full.c_str());
  const DWORD err = GetLastError();
  const bool exists = attr != INVALID_FILE_ATTRIBUTES;
  if ((exists && (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) ||
      (!exists && err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND)) {
    return fail("请选择可读取的普通文本文件");
  }
  // 文件或其父目录已被删除时，从最近仍存在的父目录定位仓库。
  std::size_t pos = full.find_last_of(L'\\');
  while (pos != std::wstring::npos && pos > 2 &&
         GetFileAttributesW(full.substr(0, pos).c_str()) == INVALID_FILE_ATTRIBUTES) {
    pos = full.find_last_of(L'\\', pos - 1);
  }
  if (pos == std::wstring::npos) return fail("无法定位文件目录");
  const std::wstring cwd = full.substr(0, pos + 1);
  std::wstring file = full.substr(pos + 1);
  for (auto& c : file) if (c == L'\\') c = L'/';
  const std::wstring arg = L" -- \"" + file + L"\"";
  // 短状态提供完整的对象 ID。空串代表该版本不存在，空指针表示读取工作区。
  // 只接受完整十六进制对象 ID，不把任意修订表达式传给 Git。
  if (baseBlob) {
    auto readBlob = [&](const std::string& id, std::string* text) {
      if (id.empty()) return true;
      if ((id.size() != 40 && id.size() != 64) ||
          id.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
      if (!runGit(git, cwd, L"cat-file blob " + toWide(id), text, limit)) return false;
      if (text->compare(0, 3, "\xEF\xBB\xBF") == 0) text->erase(0, 3);
      return text->find('\0') == std::string::npos;
    };
    if (!readBlob(*baseBlob, before)) return fail("无法读取原始版本");
    if (nextBlob) {
      if (!readBlob(*nextBlob, after)) return fail("无法读取目标版本");
    } else if (exists && (!readTextFile(path, after) || after->size() > limit ||
                          after->find('\0') != std::string::npos)) {
      return fail("无法读取工作区文本文件");
    }
    // 暂存区按对象比较，工作区按文件比较。纯新增、删除和重命名无需区段。
    if (!baseBlob->empty() && (nextBlob ? !nextBlob->empty() : exists)) {
      std::wstring diff = L"diff --no-ext-diff --no-textconv --no-color --unified=0 ";
      diff += nextBlob ? toWide(*baseBlob) + L" " + toWide(*nextBlob) : arg;
      if (!runGit(git, cwd, diff, patch)) patch->clear();
    }
    return true;
  }
  std::string entry;
  if (!runGit(git, cwd, L"ls-tree -z HEAD" + arg, &entry)) {
    return fail("无法读取 Git HEAD，请确认文件位于已有提交的仓库中");
  }
  if (entry.empty() && !exists) return fail("HEAD 和工作区中都没有该文件");
  if (!entry.empty()) {
    if (entry.compare(0, 3, "100") != 0 ||
        !runGit(git, cwd, L"cat-file blob \"HEAD:./" + file + L"\"", before, limit)) {
      return fail("无法读取 HEAD 中的文本文件");
    }
    if (before->compare(0, 3, "\xEF\xBB\xBF") == 0) before->erase(0, 3);
  }
  if (exists && (!readTextFile(path, after) || after->size() > limit)) {
    return fail("无法读取工作区文件或文件超过预览上限");
  }
  if (before->find('\0') != std::string::npos || after->find('\0') != std::string::npos) {
    return fail("不支持二进制文件");
  }
  if (!entry.empty() && exists &&
      !runGit(git, cwd, L"diff --no-ext-diff --no-textconv --no-renames --no-color "
                         L"--unified=0 HEAD" + arg, patch)) {
    return fail("Git 差异读取失败");
  }
  return true;
}

bool readTextFile(const std::string& path, std::string* out) {
  if (out == nullptr) return false;
  out->clear();
  const std::wstring wide = toWide(path);
  HANDLE file = CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size = {};
  if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 ||
      size.QuadPart > 64LL * 1024 * 1024) {
    CloseHandle(file);
    return false;
  }
  out->resize(static_cast<std::size_t>(size.QuadPart));
  std::size_t done = 0;
  while (done < out->size()) {
    DWORD got = 0;
    const DWORD want = static_cast<DWORD>(
        (out->size() - done) > 0x10000000 ? 0x10000000 : (out->size() - done));
    if (!ReadFile(file, out->data() + done, want, &got, nullptr) || got == 0) {
      CloseHandle(file);
      out->clear();
      return false;
    }
    done += got;
  }
  CloseHandle(file);
  if (out->size() >= 3 &&
      static_cast<unsigned char>((*out)[0]) == 0xEF &&
      static_cast<unsigned char>((*out)[1]) == 0xBB &&
      static_cast<unsigned char>((*out)[2]) == 0xBF) {
    out->erase(0, 3);
  }
  return true;
}

}  // namespace native
}  // namespace ui
}  // namespace aipy

#else

// 非 Windows：没有窗口实现。所有入口返回失败，调用方报「不支持这个平台」。
#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace aipy {
namespace ui {
namespace native {

bool createWindow(Window*) { return false; }
void markReady(void*) {}
int runLoop(void*) { return 1; }
void closeWindow(void*) {}
void setOwner(void*, void*) {}
void setEnabled(void*, bool) {}
bool isWindowVisible(void*) { return false; }
void centerOnScreen(void*) {}
void applyFrame(void*, Window*) {}
void setWindowIcon(void*, void*) {}
void frameInsets(void*, int* left, int* top, int* right, int* bottom) {
  if (left != nullptr) *left = 0;
  if (top != nullptr) *top = 0;
  if (right != nullptr) *right = 0;
  if (bottom != nullptr) *bottom = 0;
}
void clientSize(void*, int* width, int* height, int* dpi) {
  if (width != nullptr) *width = 0;
  if (height != nullptr) *height = 0;
  if (dpi != nullptr) *dpi = 96;
}
void setTitle(void*, const std::string&) {}
void invalidate(void*) {}
void invalidateArea(void*, int, int, int, int) {}
void processMessages(void*) {}
void toggleMaximize(void*) {}
void minimize(void*) {}
bool isMaximized(void*) { return false; }
void setTimer(void*, unsigned, int) {}
void killTimer(void*, unsigned) {}
void setImeCaret(void*, int, int, int) {}
// 非 Windows 上还没有 OLE 文件拖拽实现。返回 false 让调用方明确知道没有
// 发起，而不是假装拖了。
bool startFileDrag(void*, const std::vector<std::string>&) { return false; }
// 非 Windows 上还没有剪贴板后端。返回 false 让「复制」明确地不成功，
// 而不是静默当作成功——那会让调用方以为数据已经出去了。
bool clipboardText(std::string*) { return false; }
bool setClipboardText(const std::string&) { return false; }
bool openExternalUrl(const std::string&) { return false; }
// 非 Windows 上还没有自读映像的实现。返回 false 让调用方报「找不到资源」，
// 而不是让脚本拿到一份空数据去解析。
bool readSelfImage(std::vector<std::uint8_t>*) { return false; }
bool readTextFile(const std::string&, std::string*) { return false; }
bool gitStatus(const std::string&, std::string*, std::string*) { return false; }
bool gitFileDiff(const std::string&, std::string*, std::string*, std::string*,
                 std::string* error, std::size_t, const std::string*, const std::string*) {
  *error = "当前平台未提供 Git 文件读取";
  return false;
}

}  // namespace native
}  // namespace ui
}  // namespace aipy

#endif
