// `PhotoView`：可缩放、平移、旋转的看图控件。
//
// ── 这是从 AiUI 的 `photo_view.cpp` 移植来的 ──
//
// 为什么移植而不是在脚本里画：脚本每帧算几何、再发上千次 `fill_rect`，
// 每一次都是跨语言调用。像素网格那种一屏上万格的场景实测掉到个位数帧率。
// 移过来之后一帧的全部工作是一次 C++ 遍历，脚本只剩接线。
//
// 移植时只换了绘制与事件的原语（GDI+ Canvas 的 `drawImageRegion` /
// `fillCheckerboard`、`Value` 属性表），**几何与动画的公式一个字没改**——
// 那些是调过的：缩放锚点、平移上限、跟随收敛、网格淡入，改动任何一处都会
// 让「滚轮放大的位置」或「动画的节奏」与原版不一致。
//
// ── 只有两个坐标系 ──
//
//   - 图像坐标：解码后的原图，左上 (0,0)，宽高 sourceSize_
//   - 视图坐标：控件客户区（**设备像素**），左上 (0,0)
//
// 绘制链固定是「图像 × zoom，居中，再绕视图中心旋转，再平移」：
//
//   V = C + pan + Rot(图像坐标 × zoom − WH/2)
//
// WH 是原图宽高（不是旋转后的）：旋转是在画完之后整幅转的，所以图像在
// 「旋转前」的空间里永远是原始朝向。这一点决定了所有裁剪与网格都该在原图
// 坐标里算，只有最后一步才套 Rot。
//
// ── 全部单位是设备像素 ──
//
// 与前一条注释里的 `Painter` 相反：这里**不**做设计值换算。理由是这个控件
// 的输入（鼠标事件坐标）与输出（绘制矩形）都在设备像素里，中间那一层换算
// 只会让「锚点像素钉住」在 150% 屏上差半个像素。`dpi()` 只用在两处：
// 笔画宽度、棋盘格尺寸。
#include "aipy/ui/ui.h"

#include "platform/native.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace aipy {
namespace ui {
namespace {

// 缩放下限：再小整张图只剩一个点。上限给到 256 倍：一个像素能铺满半屏。
constexpr double kMinZoom = 0.002;
constexpr double kMaxZoom = 256.0;
// 图像短边不得小于这个尺寸（设备像素）：再小就看不出这是张图了。
constexpr int kMinImageSidePx = 30;
// 一格滚轮的倍数步进
constexpr double kWheelStep = 1.15;
// 动画帧间隔
constexpr int kFrameMs = 16;
// 网格线太密会糊成一片灰，低于这个格边长不画线
constexpr double kGridLineMinCell = 5.0;
// 格子里 RGB 数字的 em 像素上限
constexpr int kCellTextMaxPx = 30;
// 显示数字的格边长区间（设备像素）：低于它三行数字挤成一团
constexpr double kCellValueMinCell = 28.0;
constexpr double kCellValueFullCell = 40.0;
// 网格/锐化的淡入淡出时长
constexpr int kFadeMs = 140;
// 滚轮跟随的时间常数（毫秒）：每过这么久，剩余距离衰减到约 37%
constexpr double kFollowTauMs = 90.0;
// 缩放比浮层的尺寸（96 DPI 设计值，绘制时按 DPI 放大）
constexpr int kBadgeTextPx = 26;
constexpr int kBadgePadX = 18;
constexpr int kBadgePadY = 8;
constexpr std::uint8_t kBadgeBgAlpha = 0x99;
constexpr int kBadgeFadeMs = 120;

// 缓动：两端都收住，中间才快。
//
// 原版用过 easeOutCubic，它起步就有 24% 的行程——大幅缩放时第一帧直接弹
// 过去一大块，然后剩下一百多毫秒只是慢慢挪，观感是「先猛跳一下，再磨蹭」。
// smoothstep 的全程速度连续，没有哪一帧的位移明显大于邻居。
double easeInOut(double t) {
  if (t <= 0.0) return 0.0;
  if (t >= 1.0) return 1.0;
  return t * t * (3.0 - 2.0 * t);
}

double lerp(double a, double b, double t) { return a + (b - a) * t; }

// 格子里数字与逐格填充的可见程度：格子太小时三行数字会糊成一团
double cellValueFade(double cell) {
  if (cell <= kCellValueMinCell) return 0.0;
  if (cell >= kCellValueFullCell) return 1.0;
  return (cell - kCellValueMinCell) / (kCellValueFullCell - kCellValueMinCell);
}

// 平移上限（返回「平移量绝对值最多多少」）。
//
// 两条约束在这里打架：
//   · 图比视图大时不露白 → 上限 (drawn − view) / 2
//   · 锚点缩放要求光标下的像素钉住 → 小图必须允许把图心推离视图中心
//
// 按「drawn > view」一刀切成两段会在刚好铺满处不连续——余量从 view/2 直接
// 掉到 0，滚轮一跨过那一格整幅图就横跳几十像素。取两者的较大值在
// drawn == view 处两边都等于 view/2，函数连续。
double panLimit(double drawn, double view) {
  if (view <= 0.0) return 0.0;
  return (std::max)(view * 0.5, (drawn - view) * 0.5);
}

Size rotatedSizeOf(Size size, int turns) {
  if ((((turns % 4) + 4) % 4) % 2 != 0) return Size{size.height, size.width};
  return size;
}

int normalizeTurns(int turns) { return ((turns % 4) + 4) % 4; }

// 有向格数取近路：转 270° 与倒转 90° 结果相同，但用户按的是「左旋」，
// 就该看到那 90°，不是往反方向绕三格。range 落在 -1..2。
int shortestTurns(int turns) {
  const int t = normalizeTurns(turns);
  return t > 2 ? t - 4 : t;
}

// 90° 倍数旋转在「y 轴向下」的屏幕坐标里就是整数换序，直接用查表，
// 不用三角函数——三角函数带浮点误差，网格线与像素边界会差一个像素。
void rotateOffset90(double x, double y, int turns, double* outX, double* outY) {
  switch (normalizeTurns(turns)) {
    case 1: *outX = -y; *outY = x; break;
    case 2: *outX = -x; *outY = -y; break;
    case 3: *outX = y; *outY = -x; break;
    default: *outX = x; *outY = y; break;
  }
}

// 逆变换：视图偏移 → 图像偏移
void unrotateOffset90(double x, double y, int turns, double* outX,
                      double* outY) {
  switch (normalizeTurns(turns)) {
    case 1: *outX = y; *outY = -x; break;
    case 2: *outX = -x; *outY = -y; break;
    case 3: *outX = -y; *outY = x; break;
    default: *outX = x; *outY = y; break;
  }
}

int iround(double v) {
  return static_cast<int>(v >= 0.0 ? std::floor(v + 0.5) : std::ceil(v - 0.5));
}

}  // namespace

// ───────────────────────── 构造 / 析构 ─────────────────────────

PhotoView::PhotoView() {
  // 看图控件一定撑满可用区域：尺寸由宿主布局决定，不跟图像大小走
  minWidth = 0;
  minHeight = 0;
  // 悬停保持箭头：只有真的按住拖拽才换成手型。这里不设 `cursor`，
  // 与 AiUI 一致——满屏手掌太吵。
}

PhotoView::~PhotoView() = default;

int64_t PhotoView::nowMs() const { return native::monotonicMillis(); }

// ───────────────────────── 加载 ─────────────────────────

bool PhotoView::loadBytes(const std::string& bytes) {
  if (bytes.empty()) {
    clearImage();
    return false;
  }
  return loadBitmap(native::loadImage(bytes.data(), bytes.size()));
}

bool PhotoView::loadBitmap(std::shared_ptr<Image> loaded) {
  if (loaded == nullptr) {
    clearImage();
    return false;
  }
  const Size size = native::imageSize(loaded.get());
  if (size.width <= 0 || size.height <= 0) {
    clearImage();
    return false;
  }

  image_ = std::move(loaded);
  sourceSize_ = size;
  // alpha 查一次：半透明图要在下面铺棋盘格，否则透明处看到的是一块死白，
  // 用户会以为图本身有白块。逐像素扫一遍只在新图加载时做一次，不在绘制里。
  hasAlpha_ = native::imageHasTransparency(image_.get());

  rotation_ = 0;
  displayAngle_ = 0.0;
  panX_ = 0.0;
  panY_ = 0.0;
  hasLastMouse_ = false;
  animKind_ = AnimKind::kNone;
  dropPixelCache();
  applyFitNow();
  invalidateSelf();
  notifyChanged();
  return true;
}

void PhotoView::clearImage() {
  image_.reset();
  sourceSize_ = Size{};
  hasAlpha_ = false;
  zoom_ = 1.0;
  fitToWindow_ = false;
  rotation_ = 0;
  displayAngle_ = 0.0;
  panX_ = 0.0;
  panY_ = 0.0;
  animKind_ = AnimKind::kNone;
  hasLastMouse_ = false;
  dragging_ = false;
  dropPixelCache();
  invalidateSelf();
  notifyChanged();
}

void PhotoView::dropPixelCache() {
  pixelCache_.clear();
  pixelCacheW_ = 0;
  pixelCacheH_ = 0;
  pixelCacheRect_ = Rect{};
}

// ───────────────────────── 缩放 ─────────────────────────

float PhotoView::zoomAnchorX() const {
  // 工具栏按钮也走这里：鼠标停在画布空白处时以它当锚点会把图推走，
  // 所以只认「落在图上的」鼠标位置，否则退到视图中心。
  if (hasLastMouse_ && isOnImage(static_cast<int>(lastMouseX_),
                                 static_cast<int>(lastMouseY_))) {
    return static_cast<float>(lastMouseX_);
  }
  return static_cast<float>(bounds().width()) * 0.5f;
}

float PhotoView::zoomAnchorY() const {
  if (hasLastMouse_ && isOnImage(static_cast<int>(lastMouseX_),
                                 static_cast<int>(lastMouseY_))) {
    return static_cast<float>(lastMouseY_);
  }
  return static_cast<float>(bounds().height()) * 0.5f;
}

void PhotoView::setZoom(double zoom) {
  setZoomAt(zoom, static_cast<int>(zoomAnchorX()),
            static_cast<int>(zoomAnchorY()));
}

void PhotoView::setZoomNow(double zoom) {
  const double clamped = clampZoom(zoom);
  fitToWindow_ = false;
  if (zoom_ <= 0.0) zoom_ = 1.0;
  const double ratio = clamped / zoom_;
  const double cx = static_cast<double>(localRect().width()) * 0.5;
  const double cy = static_cast<double>(localRect().height()) * 0.5;
  const double ax = static_cast<double>(zoomAnchorX()) - cx;
  const double ay = static_cast<double>(zoomAnchorY()) - cy;
  const double dx = ax - panX_;
  const double dy = ay - panY_;
  zoom_ = clamped;
  panX_ = ax - dx * ratio;
  panY_ = ay - dy * ratio;
  displayAngle_ = static_cast<double>(rotation_ * 90);
  animKind_ = AnimKind::kNone;
  clampPan();
  dropPixelCache();
  updateGridFade();
  invalidateSelf();
  notifyChanged();
}

void PhotoView::setZoomAt(double zoom, int anchorX, int anchorY) {
  const double clamped = clampZoom(zoom);
  // 用户自己定了倍数就不再「跟随窗口」：窗口一变就改回去等于无视他的操作
  fitToWindow_ = false;
  beginZoomTo(clamped, static_cast<double>(anchorX),
              static_cast<double>(anchorY), animMs_, false, false);
}

void PhotoView::zoomBy(double factor) {
  if (factor <= 0.0 || sourceSize_.width <= 0) return;
  // 从「目标倍数」而不是「此刻倍数」乘：动画进行中 zoom_ 只是中途值，
  // 拿它乘出来的目标会比「上一格的目标 × factor」少一截，连续滚轮就越滚
  // 越不跟手。
  const double base =
      animKind_ != AnimKind::kNone ? animToZoom_ : zoom_;
  setZoomAt(base * factor, static_cast<int>(zoomAnchorX()),
            static_cast<int>(zoomAnchorY()));
}

double PhotoView::clampZoom(double zoom) const {
  return (std::min)(maxZoom_, (std::max)(minZoom(), zoom));
}

void PhotoView::setMaxZoom(double zoom) {
  // 上限必须高于下限，否则 clampZoom 里 min(上限, max(下限, x)) 会恒等于上限，
  // 而那时下限大于上限——脚本会看到「缩放被锁死在一个比下限还小的值」。
  const double floor = minZoom();
  if (zoom < floor) zoom = floor;
  if (zoom < kMinZoom) zoom = kMinZoom;
  if (maxZoom_ == zoom) return;
  maxZoom_ = zoom;
  // 当前倍数已经超过新上限时立刻收进界内：否则「设了上限却还停在 300 倍」
  // 这种事只能等用户下一次滚轮才纠正，而那时画面已经不在合法范围内。
  if (zoom_ > maxZoom_) {
    setZoomNow(maxZoom_);
  }
}

// 最低倍数由「图像短边至少 kMinImageSidePx」反推：
//   zoom * minSide >= 30  →  zoom >= 30 / minSide
double PhotoView::minZoom() const {
  const Size rotated = rotatedSizeOf(sourceSize_, rotation_);
  const int minSide = (std::min)(rotated.width, rotated.height);
  if (minSide <= 0) return kMinZoom;
  const double bySide =
      static_cast<double>(kMinImageSidePx) / static_cast<double>(minSide);
  return (std::max)(kMinZoom, bySide);
}

double PhotoView::fitZoomFor(int rotation) const {
  const Rect rc = localRect();
  const Size rotated = rotatedSizeOf(sourceSize_, rotation);
  if (rotated.width <= 0 || rotated.height <= 0 || rc.isEmpty()) return 1.0;
  const double sx =
      static_cast<double>(rc.width()) / static_cast<double>(rotated.width);
  const double sy =
      static_cast<double>(rc.height()) / static_cast<double>(rotated.height);
  // 适应窗口通常不放大：小图放大到铺满整屏会糊，也让人误以为原图就那么大。
  // 但短边不足 30px 时仍要放大到那个尺寸，否则一打开就是一小撮点。
  const double minSide = minZoom();
  const double fill = (std::max)(minSide, (std::min)(sx, sy));
  return fitAllowsUpscale_ ? fill : (std::min)((std::max)(minSide, 1.0), fill);
}

void PhotoView::applyFitNow() {
  animKind_ = AnimKind::kNone;
  zoom_ = fitZoomFor(rotation_);
  fitToWindow_ = true;
  displayAngle_ = static_cast<double>(rotation_ * 90);
  panX_ = 0.0;
  panY_ = 0.0;
  dropPixelCache();
}

void PhotoView::applyZoomAt(double zoom, double anchorX, double anchorY) {
  if (zoom_ <= 0.0) zoom_ = 1.0;
  const double ratio = zoom / zoom_;

  // 反解 pan，让锚点下的那个图像像素在缩放前后重合：
  //   缩放前 A = C + pan + Rot(P·zoom − WH/2)
  //   缩放后要求 A = C + pan' + Rot(P·zoom' − WH/2)
  // 两式相减，Rot 是线性的，约掉之后：
  //   pan' = (A − C) − (A − C − pan) · (zoom'/zoom)
  // 这里不出现 rotation_：旋转作用在同一个「图像 × zoom」向量上，缩放前后
  // 它不变，所以锚点锚定与当前转到多少度无关。
  const double cx = static_cast<double>(bounds().width()) * 0.5;
  const double cy = static_cast<double>(bounds().height()) * 0.5;
  const double ax = anchorX - cx;
  const double ay = anchorY - cy;
  const double dx = ax - panX_;
  const double dy = ay - panY_;

  zoom_ = zoom;
  // 保留小数：这里取整会让整幅图每帧抖 1 像素，放大后很明显
  panX_ = ax - dx * ratio;
  panY_ = ay - dy * ratio;

  clampPan();
  dropPixelCache();
}

void PhotoView::zoomToFit() {
  const Rect rc = localRect();
  if (sourceSize_.width <= 0 || rc.isEmpty()) {
    zoom_ = 1.0;
    fitToWindow_ = false;
    panX_ = 0.0;
    panY_ = 0.0;
    invalidateSelf();
    return;
  }

  const double target = fitZoomFor(rotation_);
  const bool alreadyThere =
      std::fabs(target - zoom_) < 0.0005 && std::fabs(panX_) < 0.01 &&
      std::fabs(panY_) < 0.01 &&
      std::fabs(displayAngle_ - static_cast<double>(rotation_ * 90)) < 0.001;
  // 锁定（投影演示）时不走动画：翻页后画面要从一张直接换到下一张，中间那段
  // 缩放滑动在投影上就是明显的抖一下
  if (animMs_ <= 0 || alreadyThere || !interactive_) {
    applyFitNow();
    invalidateSelf();
    notifyChanged();
    return;
  }

  // 以视图中心为锚往目标倍数走；落位后 refit 会按当时的尺寸再算一次，
  // 这样动画期间窗口又变过也不会停在一个过时的倍数上。
  beginZoomTo(target, static_cast<double>(rc.width()) * 0.5,
              static_cast<double>(rc.height()) * 0.5, animMs_, true, false);
}

void PhotoView::zoomToActual() {
  setZoomAt(1.0, static_cast<int>(zoomAnchorX()),
            static_cast<int>(zoomAnchorY()));
}

// ───────────────────────── 旋转 ─────────────────────────

void PhotoView::rotate(int quarterTurns) {
  if (sourceSize_.width <= 0 || quarterTurns == 0) return;
  // 用有向格数而不是 normalizeTurns 的结果：左旋是 -1，归一化后成了 3，
  // 动画就会顺时针绕 270° 而不是逆时针转 90°
  const int turns = shortestTurns(quarterTurns);
  if (turns == 0) return;
  beginRotate(turns);
}

void PhotoView::beginRotate(int turns) {
  // 上一段动画先落位：两个动画共用 zoom_/pan_/displayAngle_，
  // 叠加着跑会让目标值互相污染。
  finishAnimation();
  rotation_ = normalizeTurns(rotation_ + turns);

  if (animMs_ <= 0) {
    displayAngle_ = static_cast<double>(rotation_ * 90);
    panX_ = 0.0;
    panY_ = 0.0;
    if (fitToWindow_) applyFitNow();
    dropPixelCache();
    invalidateSelf();
    notifyChanged();
    return;
  }

  beginAnimation(AnimKind::kRotate, animMs_, zoom_, zoom_, displayAngle_,
                 // 只往用户按的那个方向转，不能从 270° 一路倒回 −90°
                 displayAngle_ + static_cast<double>(turns * 90), panX_, panY_,
                 // 宽高对调后旧平移量没有意义，转到一半就回中
                 0.0, 0.0,
                 // 适应窗口状态下，转完要按新宽高重算倍数
                 fitToWindow_, false);
}

int PhotoView::panX() const { return iround(panX_); }
int PhotoView::panY() const { return iround(panY_); }

void PhotoView::setPan(int px, int py) {
  panX_ = static_cast<double>(px);
  panY_ = static_cast<double>(py);
  clampPan();
  dropPixelCache();
  invalidateSelf();
  notifyChanged();
}

// ───────────────────────── 动画 ─────────────────────────

void PhotoView::beginZoomTo(double zoom, double anchorX, double anchorY,
                            int durationMs, bool refit, bool follow) {
  // 不调用 finishAnimation：那会把画面直接弹到上一段动画的目标位置，
  // 连续滚轮时每一格都弹一下，看起来就是「突变」。这里只清掉动画、
  // 保留当前这一帧的 zoom_/pan_ 当起点，位置因此是连续的。
  animKind_ = AnimKind::kNone;

  const double clamped = clampZoom(zoom);
  const double cx = static_cast<double>(bounds().width()) * 0.5;
  const double cy = static_cast<double>(bounds().height()) * 0.5;
  const double ax = anchorX - cx;
  const double ay = anchorY - cy;

  if (zoom_ <= 0.0) zoom_ = 1.0;
  const double ratio = clamped / zoom_;
  // d = 锚点相对图像中心的视图偏移 − 当前平移
  const double dx = ax - panX_;
  const double dy = ay - panY_;
  const double targetPanX = ax - dx * ratio;
  const double targetPanY = ay - dy * ratio;

  if (durationMs <= 0 || std::fabs(clamped - zoom_) < 0.0001) {
    // 倍数没变也可能是平移量该变，仍按目标落一次位
    zoom_ = clamped;
    panX_ = targetPanX;
    panY_ = targetPanY;
    displayAngle_ = static_cast<double>(rotation_ * 90);
    clampPan();
    dropPixelCache();
    // 没有动画时也要在这里对齐网格目标，否则只能等下一次绘制
    updateGridFade();
    invalidateSelf();
    notifyChanged();
    return;
  }

  beginAnimation(AnimKind::kZoom, durationMs, zoom_, clamped, displayAngle_,
                 displayAngle_, panX_, panY_, targetPanX, targetPanY, refit,
                 follow);
  // 缩放动画靠逐帧反解 pan，这两组值仅供 follow 模式与调试参考
  animAnchorX_ = ax;
  animAnchorY_ = ay;
  animDeltaX_ = dx;
  animDeltaY_ = dy;
}

void PhotoView::beginAnimation(AnimKind kind, int durationMs, double fromZoom,
                               double toZoom, double fromAngle, double toAngle,
                               double fromPanX, double fromPanY, double toPanX,
                               double toPanY, bool refit, bool follow) {
  animKind_ = kind;
  animStartMs_ = nowMs();
  animLastTickMs_ = animStartMs_;
  animDurationMs_ = durationMs;
  animFromZoom_ = fromZoom;
  animToZoom_ = toZoom;
  animFromAngle_ = fromAngle;
  animToAngle_ = toAngle;
  animFromPanX_ = fromPanX;
  animFromPanY_ = fromPanY;
  animToPanX_ = toPanX;
  animToPanY_ = toPanY;
  animRefit_ = refit;
  animFollow_ = follow;
  // 动画的 kind 可能刚变（进入旋转要立刻关网格），先把网格目标对齐
  updateGridFade();
  scheduleFrame();
  invalidateSelf();
  notifyChanged();
}

// 一帧一帧往后排。`Window::after` 是一次性定时器，回调里再排下一帧。
//
// 为什么要 `framePending_`：一次重绘路径里可能有好几个入口调到这里
// （动画 tick、网格淡入、浮层淡入），每个都排一帧就会在同一时刻堆出多条
// 并行的帧链，收敛速度翻倍，感觉一下变急。
void PhotoView::scheduleFrame() {
  if (framePending_) return;
  Window* host = window();
  if (host == nullptr) return;
  framePending_ = true;
  // 抓 weak_ptr 而不是 this：定时器可能在视图销毁之后才醒来。
  // `Window::after` 没有取消入口，所以回调自己确认对象还活着。
  std::weak_ptr<View> guard = weak_from_this();
  host->after(kFrameMs, [guard](const Value&) {
    std::shared_ptr<View> alive = guard.lock();
    if (!alive) return;
    static_cast<PhotoView*>(alive.get())->framePending_ = false;
    static_cast<PhotoView*>(alive.get())->tickAnimation();
  });
}

void PhotoView::tickAnimation() {
  if (animKind_ != AnimKind::kNone) {
    if (animFollow_) {
      tickFollow();
    } else {
      const int64_t elapsed = nowMs() - animStartMs_;
      const double raw = animDurationMs_ > 0
                             ? static_cast<double>(elapsed) /
                                   static_cast<double>(animDurationMs_)
                             : 1.0;
      if (raw >= 1.0) {
        finishAnimation();
        return;
      }
      const double t = easeInOut(raw);
      zoom_ = lerp(animFromZoom_, animToZoom_, t);
      displayAngle_ = lerp(animFromAngle_, animToAngle_, t);

      if (animKind_ == AnimKind::kZoom) {
        // 逐帧按「锚点下的像素不动」反解 pan：直接反解才与最终状态严格一致，
        // 而且中途每一次重绘都自然满足锚定，不需要额外修正。保留小数是因为
        // 取整会让整幅图逐帧抖 ±1 像素，放大后非常明显。
        const double ratio = animFromZoom_ > 0.0 ? zoom_ / animFromZoom_ : 1.0;
        panX_ = animAnchorX_ - animDeltaX_ * ratio;
        panY_ = animAnchorY_ - animDeltaY_ * ratio;
      } else {
        panX_ = lerp(animFromPanX_, animToPanX_, t);
        panY_ = lerp(animFromPanY_, animToPanY_, t);
      }

      // 倍数一跨过网格阈值就启动淡入。放在这里而不是等动画结束：
      // 否则网格要等缩放完全停住才整层冒出来，那一下最刺眼。
      updateGridFade();
      tickGridFade();

      dropPixelCache();
      invalidateSelf();
      scheduleFrame();
      return;
    }
  }

  // 动画结束后淡入可能还没走完：继续按帧推进，直到它停下
  bool more = false;
  if (tickGridFade()) more = true;
  if (tickBadgeFade()) more = true;
  if (more) {
    invalidateSelf();
    scheduleFrame();
  }
}

// 滚轮的逐帧跟随：每帧把「剩余的距离」按指数衰减走掉一部分。
//
// 与固定时长动画的根本区别是「剩余距离」的定义：固定时长动画插值一条早就
// 定好的 from→to 线段，连续滚动时每格都要丢弃旧线段、从当前点重新起一段，
// 速度于是每格归零再拉起，形成一串加速—刹车的锯齿，这就是顿挫感的来源。
//
// 这里只认「当前倍数」与「目标倍数」两个值：目标随滚轮不断前移，每帧朝它
// 收敛固定比例。连续滚动时剩余距离持续变大，速度自然跟着变大；手一停目标
// 不再动，剩余距离按同一条指数曲线衰减，于是收尾自动出现。
void PhotoView::tickFollow() {
  const int64_t now = nowMs();
  const int64_t elapsed =
      animLastTickMs_ > 0 ? now - animLastTickMs_ : kFrameMs;
  animLastTickMs_ = now;

  // 夹住 dt：窗口消息卡顿时一帧走完会跳；太小则几乎不动。
  const double dt = static_cast<double>((std::max)(int64_t{1},
                                                   (std::min)(elapsed, int64_t{64})));
  const double alpha = 1.0 - std::exp(-dt / kFollowTauMs);

  // 在对数倍数上收敛：滚轮一格是乘法，对数空间里等距收敛让放大/缩小的
  // 快慢观感一致（线性收敛时缩小那一侧会显得拖沓）。
  const double fromLog = std::log(zoom_ > 0.0 ? zoom_ : minZoom());
  const double toLog = std::log(animToZoom_);
  const double nextLog = fromLog + (toLog - fromLog) * alpha;
  zoom_ = std::exp(nextLog);

  // 锚定不变式：当前倍数下锚点底下的像素必须钉住。每帧用「此刻的 pan」反解，
  // 而不是累乘一个历史 delta——累乘会把每帧的浮点误差叠成可见漂移。
  const double ratio = animFromZoom_ > 0.0 ? zoom_ / animFromZoom_ : 1.0;
  panX_ = animAnchorX_ - animDeltaX_ * ratio;
  panY_ = animAnchorY_ - animDeltaY_ * ratio;

  // 剩余量小到看不出来就落位：继续排帧只是空耗一次重绘。
  //
  // 阈值必须是 0.0005，与原版一致：这是**对数**倍数上的差，0.0005 只相当于
  // 0.05%。早先写成 0.005（0.5%）时，滚轮刚停手就多跑十来帧——用户看到
  // 的就是「滚完了还自己动一下」。放大到 1000% 以上时 0.5% 是可见的位移。
  if (std::fabs(toLog - nextLog) < 0.0005) {
    finishAnimation();
    return;
  }

  updateGridFade();
  tickGridFade();
  dropPixelCache();
  // 这里**不** `notifyChanged()`：脚本层收到通知要跑一遍状态栏刷新
  // （读 13 个属性、拼字符串、写三个 Label），实测 20ms 左右——比绘制本身
  // 还贵，而它换来的只是「状态栏在动画中也逐帧跳数字」。原版（AiUI 的
  // PhotoView）同样只在起手与落位时通知。
  invalidateSelf();
  scheduleFrame();
}

void PhotoView::finishAnimation() {
  if (animKind_ == AnimKind::kNone) return;

  const bool follow = animFollow_;
  zoom_ = animToZoom_;
  displayAngle_ = animToAngle_;
  // 跟随模式的 toPan 只是「开这一格时的估算」，连续滚动后早已过时；
  // 落位时用同一套锚定不变式重算，否则收尾这一帧画面会平移一下。
  if (follow) {
    const double ratio =
        animFromZoom_ > 0.0 ? animToZoom_ / animFromZoom_ : 1.0;
    panX_ = animAnchorX_ - animDeltaX_ * ratio;
    panY_ = animAnchorY_ - animDeltaY_ * ratio;
  } else {
    panX_ = animToPanX_;
    panY_ = animToPanY_;
  }
  const bool refit = animRefit_;
  animKind_ = AnimKind::kNone;

  // 角度必须落回 90° 的整数倍：命中与像素格都按 rotation_ 算，
  // 停在 87° 会让之后每次判断都偏一点。
  displayAngle_ = static_cast<double>(rotation_ * 90);
  if (refit) {
    zoom_ = fitZoomFor(rotation_);
    panX_ = 0.0;
    panY_ = 0.0;
    fitToWindow_ = true;
  }
  dropPixelCache();
  clampPan();
  // 落位后网格的目标可能变了（比如刚跨过阈值），从这里接着淡入
  updateGridFade();
  tickGridFade();
  invalidateSelf();
  notifyChanged();
}

// ───────────────────────── 几何 ─────────────────────────

void PhotoView::clampPan() {
  const Rect rc = localRect();
  if (rc.isEmpty()) return;
  const Size rotated = rotatedSize();
  const double drawnW = static_cast<double>(rotated.width) * zoom_;
  const double drawnH = static_cast<double>(rotated.height) * zoom_;
  const double limitX = panLimit(drawnW, static_cast<double>(rc.width()));
  const double limitY = panLimit(drawnH, static_cast<double>(rc.height()));
  panX_ = (std::max)(-limitX, (std::min)(limitX, panX_));
  panY_ = (std::max)(-limitY, (std::min)(limitY, panY_));
}

Size PhotoView::rotatedSize() const {
  return rotatedSizeOf(sourceSize_, rotation_);
}

void PhotoView::centerPixel(int* outX, int* outY) const {
  int px = 0;
  int py = 0;
  if (sourceSize_.width > 0 && zoom_ > 0.0) {
    // 视图中心 → 图像坐标：先反旋转、去掉平移，再除掉缩放并加回图像中心
    double lx = 0.0;
    double ly = 0.0;
    unrotateOffset90(-panX_, -panY_, rotation_, &lx, &ly);
    const double ix = static_cast<double>(sourceSize_.width) * 0.5 + lx / zoom_;
    const double iy = static_cast<double>(sourceSize_.height) * 0.5 + ly / zoom_;
    px = static_cast<int>(std::floor(ix));
    py = static_cast<int>(std::floor(iy));
  }
  if (outX != nullptr) *outX = px;
  if (outY != nullptr) *outY = py;
}

bool PhotoView::sourcePixelAt(int localX, int localY, int* px, int* py) const {
  if (sourceSize_.width <= 0 || sourceSize_.height <= 0 || zoom_ <= 0.0) {
    return false;
  }
  // 与 visibleSourceRectAt 同一套反解：视图点 → 图像坐标。
  // 绘制用的是整数平移（Canvas 的变换只收整数），这里也用同一个取整，
  // 否则图边缘那半个像素上会出现「看着在图上、却判成图外」的不一致。
  const double cx = static_cast<double>(bounds().width()) * 0.5;
  const double cy = static_cast<double>(bounds().height()) * 0.5;
  const double ox = static_cast<double>(localX) -
                    static_cast<double>(iround(cx + panX_));
  const double oy = static_cast<double>(localY) -
                    static_cast<double>(iround(cy + panY_));
  double lx = 0.0;
  double ly = 0.0;
  unrotateOffset90(ox, oy, rotation_, &lx, &ly);
  const double ix = lx / zoom_ + static_cast<double>(sourceSize_.width) * 0.5;
  const double iy = ly / zoom_ + static_cast<double>(sourceSize_.height) * 0.5;
  if (ix < 0.0 || iy < 0.0 || ix >= static_cast<double>(sourceSize_.width) ||
      iy >= static_cast<double>(sourceSize_.height)) {
    return false;
  }
  if (px != nullptr) *px = static_cast<int>(std::floor(ix));
  if (py != nullptr) *py = static_cast<int>(std::floor(iy));
  return true;
}

bool PhotoView::isOnImage(int localX, int localY) const {
  return sourcePixelAt(localX, localY, nullptr, nullptr);
}

bool PhotoView::mousePixel(int* outX, int* outY) const {
  // 光标没进过控件、或已经从控件里出去：没有「指着哪个像素」可言
  if (!hasLastMouse_) return false;
  return sourcePixelAt(static_cast<int>(lastMouseX_),
                       static_cast<int>(lastMouseY_), outX, outY);
}

Rect PhotoView::visibleSourceRectAt(const Rect& view, double angleDeg) const {
  if (sourceSize_.width <= 0 || sourceSize_.height <= 0 || zoom_ <= 0.0) {
    return Rect{};
  }

  const double cx = static_cast<double>(view.width()) * 0.5 + panX_;
  const double cy = static_cast<double>(view.height()) * 0.5 + panY_;

  // 反解绘制链 V = C + pan + R(角度)·(P·zoom − WH/2)：
  // 先把视图四角平移到图像原点，反旋，再除缩放并加回图像中心。
  // 用连续的 sin/cos 而不是 90° 查表：动画中途角度不是整倍数，
  // 查表会把可见区域算歪，裁出来的块就不够覆盖屏幕。
  double s = 0.0;
  double c = 1.0;
  if (std::fabs(angleDeg) > 0.001) {
    const double rad = -angleDeg * 3.14159265358979323846 / 180.0;
    s = std::sin(rad);
    c = std::cos(rad);
  }

  double minX = 0.0;
  double minY = 0.0;
  double maxX = 0.0;
  double maxY = 0.0;
  bool first = true;
  const int corners[4][2] = {{view.left, view.top},
                             {view.right, view.top},
                             {view.left, view.bottom},
                             {view.right, view.bottom}};
  for (int i = 0; i < 4; ++i) {
    const double ox = static_cast<double>(corners[i][0]) - cx;
    const double oy = static_cast<double>(corners[i][1]) - cy;
    const double lx = ox * c - oy * s;
    const double ly = ox * s + oy * c;
    const double ix = lx / zoom_ + static_cast<double>(sourceSize_.width) * 0.5;
    const double iy = ly / zoom_ + static_cast<double>(sourceSize_.height) * 0.5;
    if (first) {
      minX = maxX = ix;
      minY = maxY = iy;
      first = false;
    } else {
      minX = (std::min)(minX, ix);
      maxX = (std::max)(maxX, ix);
      minY = (std::min)(minY, iy);
      maxY = (std::max)(maxY, iy);
    }
  }

  // 多留一格：半像素落在边界上时不会因为取整被切掉一条
  const Rect rough{static_cast<int>(std::floor(minX)) - 1,
                   static_cast<int>(std::floor(minY)) - 1,
                   static_cast<int>(std::ceil(maxX)) + 1,
                   static_cast<int>(std::ceil(maxY)) + 1};
  return rough.intersect(Rect{0, 0, sourceSize_.width, sourceSize_.height});
}

// ───────────────────────── 网格 / 浮层淡入 ─────────────────────────

bool PhotoView::pixelGridVisible() const {
  return sourceSize_.width > 0 && zoom_ >= gridZoom_ &&
         animKind_ != AnimKind::kRotate;
}

bool PhotoView::nearest() const { return gridFade() > 0.5; }

double PhotoView::gridFade() const {
  // 网格该不该显示只由 zoom_ 与旋转动画决定，看到的值由「跨越时刻过了多久」
  // 解析算出：目标在阈值处就翻到 1，所以 1000% 一到就是满格，而不是半透明。
  if (!gridFading_) return gridAlphaTo_;

  const int64_t elapsed = nowMs() - gridFadeStartMs_;
  const double raw = kFadeMs > 0 ? static_cast<double>(elapsed) /
                                       static_cast<double>(kFadeMs)
                                 : 1.0;
  if (raw >= 1.0) return gridAlphaTo_;
  // 与缩放动画同一条缓动曲线：两者同时在跑时观感才是统一的
  return lerp(gridAlphaFrom_, gridAlphaTo_, easeInOut(raw));
}

void PhotoView::updateGridFade() {
  // 旋转动画期间一律关掉：网格按 rotation_ 的 ×90° 算坐标，而那时图像是按
  // displayAngle_ 画的，两者不同步，网格会整体错位。
  if (animKind_ == AnimKind::kRotate) {
    gridAlphaFrom_ = 0.0;
    gridAlphaTo_ = 0.0;
    gridFading_ = false;
    return;
  }

  const bool want = sourceSize_.width > 0 && zoom_ >= gridZoom_;
  const double target = want ? 1.0 : 0.0;
  // 目标没变就什么都不做。注意不能拿 gridFade() 当「当前值」判等：它随时间
  // 在动，每帧都不同，会被当成新目标反复重启动。
  if (std::fabs(target - gridAlphaTo_) < 0.0001) return;

  // 起点取「此刻的值」而不是 0：连续滚轮时目标反复翻转，
  // 从当前值接着走才是连续的。
  gridAlphaFrom_ = gridFade();
  gridAlphaTo_ = target;
  gridFadeStartMs_ = nowMs();
  if (gridFading_) return;  // 已经在逐帧推进，改起点就够了
  gridFading_ = true;
  scheduleFrame();
}

bool PhotoView::tickGridFade() {
  if (!gridFading_) return false;
  // 到点就收尾，把状态定死，之后 gridFade() 直接返回目标值
  if (nowMs() - gridFadeStartMs_ >= kFadeMs) {
    gridFading_ = false;
    return false;
  }
  return true;
}

double PhotoView::badgeFade() const {
  if (!badgeFading_) return badgeAlphaTo_;
  const int64_t elapsed = nowMs() - badgeFadeStartMs_;
  const double raw = kBadgeFadeMs > 0 ? static_cast<double>(elapsed) /
                                            static_cast<double>(kBadgeFadeMs)
                                      : 1.0;
  if (raw >= 1.0) return badgeAlphaTo_;
  return lerp(badgeAlphaFrom_, badgeAlphaTo_, easeInOut(raw));
}

void PhotoView::updateBadgeFade() {
  // 缩放进行中才显示：静止时的倍数状态栏已经有了，屏幕上再挂一块只是噪音。
  // 锁定（投影演示）时也不显示。
  const bool want = interactive_ && badgeVisible_ && sourceSize_.width > 0 &&
                    animKind_ == AnimKind::kZoom;
  const double target = want ? 1.0 : 0.0;
  if (std::fabs(target - badgeAlphaTo_) < 0.0001) return;

  badgeAlphaFrom_ = badgeFade();
  badgeAlphaTo_ = target;
  badgeFadeStartMs_ = nowMs();
  if (badgeFading_) return;
  badgeFading_ = true;
  scheduleFrame();
}

bool PhotoView::tickBadgeFade() {
  if (!badgeFading_) return false;
  if (nowMs() - badgeFadeStartMs_ >= kBadgeFadeMs) {
    badgeFading_ = false;
    return false;
  }
  return true;
}

void PhotoView::setZoomBadgeVisible(bool show) {
  if (badgeVisible_ == show) return;
  badgeVisible_ = show;
  if (!show) {
    badgeAlphaFrom_ = 0.0;
    badgeAlphaTo_ = 0.0;
    badgeFading_ = false;
  }
  invalidateSelf();
}

// ───────────────────────── 交互开关 ─────────────────────────

void PhotoView::setInteractive(bool interactive) {
  if (interactive_ == interactive) return;
  interactive_ = interactive;
  // 锁定后不能再有动画在跑：进场时那次「适应窗口」若还没落位，投影出去的
  // 就是一个走到一半的倍数。锁的是画面，那就得是终态。
  if (!interactive_) {
    finishAnimation();
    // 缩放浮层同理：它是「正在缩放」的临时提示，锁定期间不该留在投影上。
    badgeAlphaFrom_ = 0.0;
    badgeAlphaTo_ = 0.0;
    badgeFading_ = false;
    // 正在拖动时被关掉：不主动收尾的话，光标会一直停在「握起的手」，
    // 而且下一次移出控件才会松开捕获
    if (dragging_) {
      dragging_ = false;
      clampPan();
      notifyChanged();
    }
  }
  invalidateSelf();
}

// ───────────────────────── 绘制 ─────────────────────────

Size PhotoView::measureSelf(const Size& available) {
  // 看图控件永远撑满可用区域：尺寸由宿主布局决定，不跟图像大小走
  (void)available;
  return available;
}

void PhotoView::layout(const Rect& rect) {
  View::layout(rect);
  // 「适应窗口」要在窗口变大变小时重算：用户点了适应窗口之后拖大窗口，
  // 图停在原来那个倍数上会显得很小，还得再点一次。
  if (!fitToWindow_ || animKind_ != AnimKind::kNone) return;
  if (sourceSize_.width <= 0 || rect.width() <= 0 || rect.height() <= 0) return;
  const double target = fitZoomFor(rotation_);
  if (std::fabs(target - zoom_) < 0.0005 && std::fabs(panX_) < 0.01 &&
      std::fabs(panY_) < 0.01) {
    return;
  }
  applyFitNow();
  invalidateSelf();
  notifyChanged();
}

void PhotoView::drawSelf(Canvas& canvas) {
  const Rect view = localRect();
  if (view.isEmpty()) return;

  // 画布底色比窗口略深一点：白图在浅色主题下才看得出边界
  canvas.fillRect(view, blendColor(theme().body, theme().ink, 0.04f));

  // 网格的目标状态每次绘制前对齐一次：缩放、旋转、换图都从这里过，
  // 比在每个改状态的地方各补一句可靠（漏一处就会出现网格不跟着变）。
  updateGridFade();
  updateBadgeFade();

  if (image_ == nullptr || sourceSize_.width <= 0) {
    // 空状态也画个小图标，免得整块区域纯色一片让人以为没加载出来
    const int side = (std::min)(48, (std::min)(view.width(), view.height()));
    if (side > 0) {
      const int ix = view.left + (view.width() - side) / 2;
      const int iy = view.top + (view.height() - side) / 2;
      const Rect box{ix, iy, ix + side, iy + side};
      IconPtr glyph = Icon::builtin("image");
      if (glyph) glyph->drawInto(canvas, box, theme().textFaint);
    }
    return;
  }

  const double angle = displayAngle_;
  // 源矩形：按可见区域裁，巨图只让后端处理屏幕内那一块。动画期间也必须裁：
  // 此时整幅图被放大到几百万像素宽，照整张画会让后端收到一个几百万元素的
  // dst 矩形，直接画不出东西。
  Rect source{0, 0, sourceSize_.width, sourceSize_.height};
  const Rect visibleSrc = visibleSourceRectAt(view, angle);
  if (!visibleSrc.isEmpty()) source = visibleSrc;

  const double cx = static_cast<double>(view.width()) * 0.5;
  const double cy = static_cast<double>(view.height()) * 0.5;

  // 取整基准必须与网格线/格子文字同源（都是 iround(center+pan+off)）。
  // 这里先算 tx/ty，源子矩形换算成「相对 tx/ty」的 dst，与画布的 translate
  // 配合后，边界落在同一个整数上。
  const int tx = iround(cx + panX_);
  const int ty = iround(cy + panY_);

  // 源子矩形在整幅图里的位置。直接把它拉伸到整幅 dst 上是错的——那会把
  // 一小块放大成整张。ratio 恒为 1（没有代理位图），所以换算就是
  // `imageX * zoom - fullW/2`。
  const double fullW = static_cast<double>(sourceSize_.width) * zoom_;
  const double fullH = static_cast<double>(sourceSize_.height) * zoom_;
  const int dstLeft =
      iround(cx + panX_ + (static_cast<double>(source.left) * zoom_ - fullW * 0.5)) - tx;
  const int dstTop =
      iround(cy + panY_ + (static_cast<double>(source.top) * zoom_ - fullH * 0.5)) - ty;
  const int dstRight = iround(cx + panX_ +
                              (static_cast<double>(source.right) * zoom_ - fullW * 0.5)) -
                       tx;
  const int dstBottom = iround(cy + panY_ +
                               (static_cast<double>(source.bottom) * zoom_ - fullH * 0.5)) -
                        ty;
  const Rect dstSub{dstLeft, dstTop, dstRight, dstBottom};

  // 半透明图像先铺棋盘格底纹，图片再叠上去，透明像素处才看得到它。
  // 底纹锚在视图坐标系（拖动时格子不动），但只覆盖图片占的那块。
  // 旋转动画中途不铺：那一刻图片朝向是斜的，按轴对齐框铺会在四角露出底纹。
  if (hasAlpha_) {
    const double quarter = displayAngle_ / 90.0;
    if (std::fabs(quarter - static_cast<double>(iround(quarter))) < 0.01) {
      // ── 框必须与图片用**同一套**几何 ──
      //
      // 早先这里重新算了一遍 `rotatedSizeOf(...) * zoom_`，而图片那边用的是
      // `fullW/fullH`（= sourceSize * zoom_）加 `tx/ty` 取整。两套算式在
      // 非整数倍、以及动画中途 `zoom_` 与 `panX_` 由一个锚定公式耦合时
      // **对不上**：实测缩放动画的第一帧棋盘格面积是后续帧的 2.2 倍，用户
      // 看到的就是「缩放时闪一下棋盘格」。
      //
      // 现在直接用 `fullW/fullH`：它与 `dstSub` 的换算同源，画出来的框与图片
      // 边界严丝合缝。整图框是 `tx/ty` 为心的 fullW×fullH，按当前旋转角
      // 交换宽高即可（90°/270° 时宽高互换）。
      const bool swapped = (rotation_ % 2) != 0;
      const double boxWf = swapped ? fullH : fullW;
      const double boxHf = swapped ? fullW : fullH;
      const int boxW = iround(boxWf);
      const int boxH = iround(boxHf);
      const Rect imageBox{tx - boxW / 2, ty - boxH / 2, tx - boxW / 2 + boxW,
                          ty - boxH / 2 + boxH};
      if (!imageBox.intersect(view).isEmpty()) {
        paintAlphaBackdrop(canvas, imageBox.intersect(view));
      }
    }
  }

  // ── 画图片：平滑与最近邻按 fade 交叉淡化 ──
  //
  // 两种采样之间不能硬切——同一帧里锐度会跳一下。过渡带里两层叠着画：
  // 平滑版按 (1−fade)、最近邻版按 fade。
  const double fade = gridFade();
  const float angleF = static_cast<float>(angle);
  canvas.translate(tx, ty);
  if (fade <= 0.0) {
    canvas.drawImageRegion(*image_, source, dstSub, angleF, false, 1.0f);
  } else if (fade >= 1.0) {
    canvas.drawImageRegion(*image_, source, dstSub, angleF, true, 1.0f);
  } else {
    canvas.drawImageRegion(*image_, source, dstSub, angleF, false,
                           static_cast<float>(1.0 - fade));
    canvas.drawImageRegion(*image_, source, dstSub, angleF, true,
                           static_cast<float>(fade));
  }
  canvas.translate(-tx, -ty);

  // 像素格与 RGB 值叠在图之上：只在静止且放大够多时画，跨阈值时淡入
  const double grid = gridFade();
  if (grid > 0.0) paintPixelGrid(canvas, view, grid);

  // 缩放比浮层压在最上层：它是临时的读数，不该被任何内容挡住
  paintZoomBadge(canvas, view);
}

void PhotoView::paintAlphaBackdrop(Canvas& canvas, const Rect& view) {
  // 棋盘格尺寸按屏幕密度取：96 DPI 下 12px，150% 屏就是 18px。
  // 太小会糊成灰雾，太大又像马赛克。
  const int dpi = (std::max)(96, this->dpi());
  int cell = (12 * dpi + 48) / 96;
  if (cell < 6) cell = 6;

  // 配色取业界惯例的「白 + 浅灰」，不用纯黑：深色棋盘格会与暗色图片糊成
  // 一片，也容易让人误以为图片本身有黑块。
  const Color light = makeColor(0xff, 0xff, 0xff);
  const Color dark = makeColor(0xcc, 0xcc, 0xcc);

  // 相位锚在视图原点：拖动图片时格子不动，观感是「放大镜在固定纸面上移动」。
  canvas.fillCheckerboard(view, light, dark, cell, 0, 0);
}

void PhotoView::paintPixelGrid(Canvas& canvas, const Rect& view, double alpha) {
  if (sourceSize_.width <= 0 || alpha <= 0.0) return;
  const double cell = zoom_;
  if (cell < kGridLineMinCell) return;

  // 只取可见的那一块像素：一屏可能只覆盖几十个像素，为此解出整张巨图没意义
  const Rect region = visibleSourceRectAt(view, static_cast<double>(rotation_ * 90));
  if (region.isEmpty()) return;
  const bool cacheStale =
      pixelCacheRect_.left != region.left || pixelCacheRect_.top != region.top ||
      pixelCacheRect_.right != region.right ||
      pixelCacheRect_.bottom != region.bottom;
  if (cacheStale || pixelCacheW_ <= 0 || pixelCacheH_ <= 0) {
    std::vector<std::uint32_t> got;
    if (!native::imagePixels(image_.get(), region.left, region.top,
                             region.width(), region.height(), &got)) {
      dropPixelCache();
      return;
    }
    // 缓存矩形必须按「实际拿到的尺寸」记，不能直接记请求的 region：
    // `imagePixels` 会把 region 裁到图片边界内，返回的块可能比请求的小。
    // 两者一旦不一致，下面的下标就会越界，表现正是「一部分格子有字、
    // 一部分没有」。
    //
    // `imagePixels` 只裁高度、宽度保持不变（见它的实现），所以行数由
    // 像素总数除以请求宽度得到。
    const int count = static_cast<int>(got.size());
    const int actualW = region.width();
    const int actualH = actualW > 0 ? count / actualW : 0;
    if (actualW <= 0 || actualH <= 0) {
      dropPixelCache();
      return;
    }
    pixelCache_ = std::move(got);
    pixelCacheW_ = actualW;
    pixelCacheH_ = actualH;
    pixelCacheRect_ =
        Rect{region.left, region.top, region.left + actualW,
             region.top + actualH};
  }
  if (pixelCacheW_ <= 0 || pixelCacheH_ <= 0) return;

  const double cx = static_cast<double>(iround(
      static_cast<double>(view.width()) * 0.5 + panX_));
  const double cy = static_cast<double>(iround(
      static_cast<double>(view.height()) * 0.5 + panY_));
  const double halfW = static_cast<double>(sourceSize_.width) * cell * 0.5;
  const double halfH = static_cast<double>(sourceSize_.height) * cell * 0.5;
  const int turns = normalizeTurns(rotation_);

  // 图像坐标 (x, y)（已乘 zoom）→ 视图坐标
  auto toView = [&](double sx, double sy, int* outX, int* outY) {
    double rx = 0.0;
    double ry = 0.0;
    rotateOffset90(sx * cell - halfW, sy * cell - halfH, turns, &rx, &ry);
    *outX = iround(cx + rx);
    *outY = iround(cy + ry);
  };

  // 格子底色：逐格填实。
  //
  // 不能指望上面那张缩放位图与网格线对齐：后端拿到的是整数 dst 矩形，非整数
  // 倍时内部步长是 dstW/srcW，格内边界与 toView() 的取整最多差 1 像素。
  // 逐格填色与网格线共用同一套 toView()，边界严丝合缝。
  const double valueFade = cellValueFade(cell);
  if (valueFade > 0.0) {
    const std::uint8_t cellAlpha = static_cast<std::uint8_t>(
        alpha * valueFade * 255.0 + 0.5);
    for (int gy = pixelCacheRect_.top; gy < pixelCacheRect_.bottom; ++gy) {
      for (int gx = pixelCacheRect_.left; gx < pixelCacheRect_.right; ++gx) {
        int x0 = 0;
        int y0 = 0;
        int x1 = 0;
        int y1 = 0;
        toView(static_cast<double>(gx), static_cast<double>(gy), &x0, &y0);
        toView(static_cast<double>(gx + 1), static_cast<double>(gy + 1), &x1, &y1);
        const Rect rc{(std::min)(x0, x1), (std::min)(y0, y1),
                      (std::max)(x0, x1), (std::max)(y0, y1)};
        if (rc.isEmpty() || rc.intersect(view).isEmpty()) continue;

        const std::size_t at =
            static_cast<std::size_t>(gy - pixelCacheRect_.top) *
                static_cast<std::size_t>(pixelCacheW_) +
            static_cast<std::size_t>(gx - pixelCacheRect_.left);
        if (at >= pixelCache_.size()) continue;
        const Color px = pixelCache_[at];
        // 只重填全不透明的格子。半透明的那些，下面那张缩放位图已经把
        // 「像素 + 棋盘格」合成好了；这里再按 alpha 填一遍就是混合两次。
        if (colorAlpha(px) < 255) continue;
        canvas.fillRect(rc, makeColor(colorRed(px), colorGreen(px),
                                      colorBlue(px), cellAlpha));
      }
    }
  }

  // 网格线：只在格边长够大时画，太密会糊成一片灰。半透明黑压在任意像素上
  // 都看得见，不必按图片明暗换色。线的长度必须夹在「图像在视图里占的那一块」
  // 之内：整行整列地画到 view 边界会让线跑出图片，铺到画布背景上。
  const Color lineColor =
      makeColor(0x10, 0x10, 0x10, static_cast<std::uint8_t>(0x66 * alpha + 0.5));
  for (int gx = region.left; gx <= region.right; ++gx) {
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    toView(static_cast<double>(gx), static_cast<double>(region.top), &x0, &y0);
    toView(static_cast<double>(gx), static_cast<double>(region.bottom), &x1, &y1);
    if (x0 == x1) {
      if (x0 < view.left || x0 >= view.right) continue;
      const int top = (std::max)(view.top, (std::min)(y0, y1));
      const int bottom = (std::min)(view.bottom, (std::max)(y0, y1));
      if (bottom > top) canvas.drawLine(x0, top, x0, bottom, 1, lineColor);
    } else {
      if (y0 < view.top || y0 >= view.bottom) continue;
      const int left = (std::max)(view.left, (std::min)(x0, x1));
      const int right = (std::min)(view.right, (std::max)(x0, x1));
      if (right > left) canvas.drawLine(left, y0, right, y0, 1, lineColor);
    }
  }
  for (int gy = region.top; gy <= region.bottom; ++gy) {
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    toView(static_cast<double>(region.left), static_cast<double>(gy), &x0, &y0);
    toView(static_cast<double>(region.right), static_cast<double>(gy), &x1, &y1);
    if (y0 == y1) {
      if (y0 < view.top || y0 >= view.bottom) continue;
      const int left = (std::max)(view.left, (std::min)(x0, x1));
      const int right = (std::min)(view.right, (std::max)(x0, x1));
      if (right > left) canvas.drawLine(left, y0, right, y0, 1, lineColor);
    } else {
      if (x0 < view.left || x0 >= view.right) continue;
      const int top = (std::max)(view.top, (std::min)(y0, y1));
      const int bottom = (std::min)(view.bottom, (std::max)(y0, y1));
      if (bottom > top) canvas.drawLine(x0, top, x0, bottom, 1, lineColor);
    }
  }

  // 格子里的 RGB 值：三行竖直排（R、G、B），字号跟着格子大小走。
  // 为什么不横排成 "255,255,255"：横向要六七十像素，而格子在 1000% 时只有
  // 十来个像素宽，永远放不进去。
  paintCellValues(canvas, view, alpha);
}

void PhotoView::paintCellValues(Canvas& canvas, const Rect& view, double alpha) {
  if (pixelCacheW_ <= 0 || pixelCacheH_ <= 0 || alpha <= 0.0) return;

  const double cell = zoom_;
  // 格子不够大就不画数字：三行各占一格的三分之一，格子十来个像素时 em 只有
  // 三四个像素，糊成一片灰点，读不出任何值。
  const double valueFade = cellValueFade(cell);
  if (valueFade <= 0.0) return;

  const double cx = static_cast<double>(iround(
      static_cast<double>(view.width()) * 0.5 + panX_));
  const double cy = static_cast<double>(iround(
      static_cast<double>(view.height()) * 0.5 + panY_));
  const double halfW = static_cast<double>(sourceSize_.width) * cell * 0.5;
  const double halfH = static_cast<double>(sourceSize_.height) * cell * 0.5;
  const int turns = normalizeTurns(rotation_);

  auto toView = [&](double sx, double sy, int* outX, int* outY) {
    double rx = 0.0;
    double ry = 0.0;
    rotateOffset90(sx * cell - halfW, sy * cell - halfH, turns, &rx, &ry);
    *outX = iround(cx + rx);
    *outY = iround(cy + ry);
  };

  // 字号与行距：格子竖着放三行数字。行距不能直接用 cell/3：数字的可见字高
  // 只有约 0.7em，按 1em 行距排下来行与行之间空出 0.3em，三行读不成一个
  // 三元组。取 0.86em 让行间只留一条窄缝。
  int textPx = static_cast<int>(cell / 3.0);
  textPx = (std::min)(kCellTextMaxPx, textPx);
  if (textPx <= 0) return;
  const int pitch = (std::max)(1, iround(static_cast<double>(textPx) * 0.86));
  const int blockHeight = pitch * 3;
  // 行框内后端按「行高（含降部）」居中，而数字没有降部，字形整体偏上约
  // 0.07em。三行叠起来视觉重心就偏离格心，按字号补回去。
  const int visualShift = iround(static_cast<double>(textPx) * 0.07);

  for (int gy = pixelCacheRect_.top; gy < pixelCacheRect_.bottom; ++gy) {
    for (int gx = pixelCacheRect_.left; gx < pixelCacheRect_.right; ++gx) {
      int x0 = 0;
      int y0 = 0;
      int x1 = 0;
      int y1 = 0;
      toView(static_cast<double>(gx), static_cast<double>(gy), &x0, &y0);
      toView(static_cast<double>(gx + 1), static_cast<double>(gy + 1), &x1, &y1);
      const Rect cellRect{(std::min)(x0, x1), (std::min)(y0, y1),
                          (std::max)(x0, x1), (std::max)(y0, y1)};
      // 整格落在视图外就跳过，避免画到边界外的无效文字
      if (cellRect.intersect(view).isEmpty()) continue;

      const std::size_t at =
          static_cast<std::size_t>(gy - pixelCacheRect_.top) *
              static_cast<std::size_t>(pixelCacheW_) +
          static_cast<std::size_t>(gx - pixelCacheRect_.left);
      if (at >= pixelCache_.size()) continue;
      const Color px = pixelCache_[at];

      // 亮像素用深字、暗像素用浅字：否则总有一半格子读不出来。文字跟着
      // alpha 淡入，与网格线同步，不会出现「线到了字没到」。
      const int luma = (colorRed(px) * 299 + colorGreen(px) * 587 +
                        colorBlue(px) * 114) /
                       1000;
      const Color base = luma > 140 ? makeColor(0x12, 0x12, 0x12)
                                    : makeColor(0xf6, 0xf6, 0xf6);
      const std::uint8_t inkAlpha = static_cast<std::uint8_t>(
          static_cast<double>(colorAlpha(base)) * alpha * valueFade + 0.5);
      const Color ink = makeColor(colorRed(base), colorGreen(base),
                                  colorBlue(base), inkAlpha);

      // 三行按固定行距竖直排，整块在格内居中。行框高 = 行距，
      // 后端在行框里垂直居中字形，所以每条数字都落在自己的行距格中央。
      const int rows[3] = {colorRed(px), colorGreen(px), colorBlue(px)};
      const int blockTop =
          cellRect.top + (cellRect.height() - blockHeight) / 2 + visualShift;
      for (int i = 0; i < 3; ++i) {
        const int top = blockTop + pitch * i;
        const Rect line{cellRect.left, top, cellRect.right, top + pitch};
        if (line.isEmpty()) continue;
        canvas.drawText(std::to_string(rows[i]), line, ink, textPx, false, 1);
      }
    }
  }
}

void PhotoView::paintZoomBadge(Canvas& canvas, const Rect& view) {
  const double alpha = badgeFade();
  if (alpha <= 0.0) return;

  // 倍数文本：与状态栏一样按百分比。缩放中途值每帧都变，所以每帧重算，
  // 不做缓存——这里只有一次整数格式化和一次绘制，代价可以忽略。
  const int percent = static_cast<int>(zoom_ * 100.0 + 0.5);
  const std::string badgeText = std::to_string(percent) + "%";

  const int dpi = (std::max)(96, this->dpi());
  auto px = [dpi](int designPx) { return designPx * dpi / 96; };

  const int textPx = px(kBadgeTextPx);
  // 跑道形：左右圆角半径取高度的一半，两端就是半圆。用文本长度估宽度，
  // 再留出左右内边距——文本只有 3~5 个字符，估宽足够。
  const int padX = px(kBadgePadX);
  const int padY = px(kBadgePadY);
  const int textWidth =
      static_cast<int>(badgeText.size()) * textPx * 65 / 100;
  const int boxW = textWidth + padX * 2;
  const int boxH = textPx + padY * 2;
  if (boxW <= 0 || boxH <= 0) return;

  const int centerX = view.width() / 2;
  const int centerY = view.height() / 2;
  const Rect box{centerX - boxW / 2, centerY - boxH / 2,
                 centerX - boxW / 2 + boxW, centerY - boxH / 2 + boxH};
  const int radius = boxH / 2;

  const std::uint8_t bgAlpha =
      static_cast<std::uint8_t>(kBadgeBgAlpha * alpha + 0.5);
  canvas.fillRoundRect(box, radius, makeColor(0, 0, 0, bgAlpha));
  canvas.drawText(badgeText, box, makeColor(0xff, 0xff, 0xff,
                                       static_cast<std::uint8_t>(255 * alpha + 0.5)),
                  textPx, false, 1);
}

// ───────────────────────── 鼠标 ─────────────────────────

bool PhotoView::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;

  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if ((*it)->dispatchMouseDown(windowX, windowY)) return true;
  }

  if (!interactive_ || image_ == nullptr) return false;
  const int lx = windowX - abs.left;
  const int ly = windowY - abs.top;
  // 拖动与动画抢同一份状态：按下就先把动画落位，否则拖到一半会被动画拉回去
  finishAnimation();

  // 不放大也能拖：拖拽是看图的默认动作，不需要先滚轮放大才「解锁」。
  // 图比视图小时 clampPan 会把平移夹回 0，所以这里不必判断倍数。
  dragging_ = true;
  dragOriginX_ = static_cast<double>(lx);
  dragOriginY_ = static_cast<double>(ly);
  dragStartPanX_ = panX_;
  dragStartPanY_ = panY_;
  lastMouseX_ = static_cast<double>(lx);
  lastMouseY_ = static_cast<double>(ly);
  hasLastMouse_ = true;
  pressed = true;
  invalidateSelf();
  return true;
}

bool PhotoView::dispatchMouseUp(int windowX, int windowY) {
  if (!visible) return false;
  const Rect abs = absoluteBounds();
  const bool inside = abs.contains(windowX, windowY) && enabled;

  bool consumed = false;
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if ((*it)->dispatchMouseUp(windowX, windowY)) {
      consumed = true;
      break;
    }
  }

  const bool wasPressed = pressed;
  pressed = false;
  if (!dragging_) return consumed;
  dragging_ = false;
  // 拖动过程不夹，松手补一次：既保住手感，又不让图被留在画面外
  clampPan();
  invalidateSelf();
  notifyChanged();
  return wasPressed && inside ? true : consumed;
}

void PhotoView::dispatchMouseMove(int windowX, int windowY) {
  if (!visible) return;
  const Rect abs = absoluteBounds();
  const bool inside = abs.contains(windowX, windowY);
  if (inside != hovered) {
    hovered = inside;
    invalidateSelf();
  }
  for (const ViewPtr& child : children_) {
    child->dispatchMouseMove(windowX, windowY);
  }

  const int lx = windowX - abs.left;
  const int ly = windowY - abs.top;
  // 随时记鼠标位置：工具栏的放大按钮也以它为中心。
  // 状态栏显示的是「指针下的像素」，所以位置真的变了就要通知宿主刷新。
  const bool moved =
      !hasLastMouse_ || static_cast<int>(lastMouseX_) != lx ||
      static_cast<int>(lastMouseY_) != ly;
  lastMouseX_ = static_cast<double>(lx);
  lastMouseY_ = static_cast<double>(ly);
  hasLastMouse_ = true;

  if (!dragging_) {
    if (moved) notifyChanged();
    return;
  }
  panX_ = dragStartPanX_ + (lastMouseX_ - dragOriginX_);
  panY_ = dragStartPanY_ + (lastMouseY_ - dragOriginY_);
  // 拖动过程中不做 clamp：一旦夹住，用户往回拖时要等鼠标走完这一段才动，
  // 手感像卡住。松手时再夹。
  dropPixelCache();
  invalidateSelf();
  notifyChanged();
}

void PhotoView::dispatchMouseLeave() {
  const bool wasInside = hasLastMouse_;
  hasLastMouse_ = false;
  if (hovered) {
    hovered = false;
    invalidateSelf();
  }
  if (dragging_) {
    dragging_ = false;
    clampPan();
    invalidateSelf();
    notifyChanged();
  } else if (wasInside) {
    // 指针离开后状态栏不该继续显示最后那个像素：那是已经不再指着的位置
    notifyChanged();
  }
  for (const ViewPtr& child : children_) child->dispatchMouseLeave();
}

void PhotoView::cancelGesture() {
  if (dragging_) {
    dragging_ = false;
    clampPan();
    invalidateSelf();
    notifyChanged();
  }
  if (pressed) {
    pressed = false;
    invalidateSelf();
  }
}

bool PhotoView::dispatchWheel(int windowX, int windowY, int delta) {
  if (!visible) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if ((*it)->dispatchWheel(windowX, windowY, delta)) return true;
  }
  if (!interactive_ || image_ == nullptr || delta == 0) return false;

  const int lx = windowX - abs.left;
  const int ly = windowY - abs.top;
  // 光标在画布空白处时不动：锚点在图上才有「放大哪一点」可言，拿空白处当
  // 锚点只会把图整块推出视野，看起来就像位置突变。
  if (!isOnImage(lx, ly)) return false;

  // 锚在光标位置：滚轮放大时那个像素必须留在原地
  lastMouseX_ = static_cast<double>(lx);
  lastMouseY_ = static_cast<double>(ly);
  hasLastMouse_ = true;

  const double steps = static_cast<double>(delta) / 120.0;
  const double factor = std::pow(wheelStep_, steps);
  // 滚轮专用路径：逐帧朝目标收敛，连续滚动时速度连续，不会每格归零再拉起
  const double target = clampZoom(
      (animKind_ != AnimKind::kNone ? animToZoom_ : zoom_) * factor);
  fitToWindow_ = false;

  // 已经在这条跟随链上时不要重开：重开会把速度清零，正是「顿挫」的来源。
  // 只把目标往前推，当前倍数与速度都留着，下一帧自然加速过去。
  if (animKind_ == AnimKind::kZoom && animFollow_) {
    const double ax = static_cast<double>(lx) -
                      static_cast<double>(abs.width()) * 0.5;
    const double ay = static_cast<double>(ly) -
                      static_cast<double>(abs.height()) * 0.5;
    animToZoom_ = target;
    animAnchorX_ = ax;
    animAnchorY_ = ay;
    animDeltaX_ = ax - panX_;
    animDeltaY_ = ay - panY_;
    animFromZoom_ = zoom_;
    animStartMs_ = nowMs();
    notifyChanged();
    // 目标前移了就该立刻重画一帧：不标的话要等下一个 16ms 定时器，
    // 而连续滚动时那半拍延迟正是「跟手度」的全部差别。
    invalidateSelf();
    return true;
  }

  beginZoomTo(target, static_cast<double>(lx), static_cast<double>(ly),
              animMs_, false, true);
  animAnchorX_ = static_cast<double>(lx) -
                 static_cast<double>(abs.width()) * 0.5;
  animAnchorY_ = static_cast<double>(ly) -
                 static_cast<double>(abs.height()) * 0.5;
  animDeltaX_ = animAnchorX_ - panX_;
  animDeltaY_ = animAnchorY_ - panY_;
  return true;
}

bool PhotoView::dispatchDoubleClick(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
    if ((*it)->dispatchDoubleClick(windowX, windowY)) return true;
  }
  if (!interactive_ || image_ == nullptr) return false;

  const int lx = windowX - abs.left;
  const int ly = windowY - abs.top;
  // 双击空白处不该缩放
  if (!isOnImage(lx, ly)) return false;
  lastMouseX_ = static_cast<double>(lx);
  lastMouseY_ = static_cast<double>(ly);
  hasLastMouse_ = true;
  // 双击在「整图」与「原始大小」之间切换：这两个是所有看图软件的共同预期
  if (zoom_ < 0.999) {
    zoomToActual();
    return true;
  }
  zoomToFit();
  return true;
}

// ───────────────────────── 属性 / 通知 ─────────────────────────

void PhotoView::notifyChanged() {
  if (onChange) onChange(Value());
}

bool PhotoView::setProperty(const std::string& name, const Value& value) {
  // 缩放 / 平移 / 旋转这类「改一处就要重算」的属性不在这里直接写字段，
  // 走与工具栏按钮同一条路径：`zoom` 会带动画、`rotation` 会转 90°、
  // `fit` 会重算适应窗口。直接赋字段会让「脚本设了和按钮点」表现不一致。
  if (name == "zoom") {
    setZoom(value.toFloat());
    return true;
  }
  if (name == "rotation") {
    const int target = static_cast<int>(value.toInt());
    // 写的是绝对角度（0/90/180/270），换算成「还差几格」再走 rotate
    const int current = rotation_ * 90;
    int diff = ((target % 360) + 360) % 360 - current;
    if (diff > 180) diff -= 360;
    if (diff < -180) diff += 360;
    if (diff != 0) rotate(diff / 90);
    return true;
  }
  if (name == "fit") {
    if (value.toBool()) {
      zoomToFit();
    } else {
      fitToWindow_ = false;
    }
    return true;
  }
  if (name == "pan_x") {
    setPan(static_cast<int>(value.toInt()), panY());
    return true;
  }
  if (name == "pan_y") {
    setPan(panX(), static_cast<int>(value.toInt()));
    return true;
  }
  if (name == "interactive") {
    setInteractive(value.toBool());
    return true;
  }
  if (name == "zoom_badge") {
    setZoomBadgeVisible(value.toBool());
    return true;
  }
  if (name == "fit_upscale") {
    fitAllowsUpscale_ = value.toBool();
    return true;
  }
  if (name == "max_zoom") {
    setMaxZoom(value.toFloat());
    return true;
  }
  if (name == "grid_zoom") {
    gridZoom_ = value.toFloat() > 1.0 ? value.toFloat() : 10.0;
    invalidateSelf();
    return true;
  }
  if (name == "animation_ms") {
    animMs_ = static_cast<int>(value.toInt());
    if (animMs_ < 0) animMs_ = 0;
    return true;
  }
  if (name == "wheel_step") {
    const double step = value.toFloat();
    wheelStep_ = step > 1.0 ? step : 1.15;
    return true;
  }
  if (name == "image") {
    // 直接给一段图片字节（`fs.open(p,"rb").read()`）。
    //
    // 为什么收 bytes 而不是路径：读文件是 `fs` 的事，`ui` 不该也认识路径
    // ——与 `ui.picture` 同一条边界。字符串也收：AI 生成的调用可能传 str，
    // 而两者在内存里都是同一段字节，解码器不区分。
    if (value.isNone()) {
      clearImage();
    } else if (IconPtr icon = unwrapIcon(value)) {
      loadBitmap(icon->bitmap());
    } else {
      loadBytes(value.asString());
    }
    return true;
  }
  return View::setProperty(name, value);
}

Value PhotoView::getProperty(const std::string& name) const {
  if (name == "zoom") return Value(zoom_);
  if (name == "rotation") return Value(static_cast<long long>(rotation_ * 90));
  if (name == "fit") return Value(fitToWindow_);
  if (name == "pan_x") return Value(static_cast<long long>(panX()));
  if (name == "pan_y") return Value(static_cast<long long>(panY()));
  if (name == "has_image") return Value(image_ != nullptr);
  if (name == "image_width") {
    return Value(static_cast<long long>(sourceSize_.width));
  }
  if (name == "image_height") {
    return Value(static_cast<long long>(sourceSize_.height));
  }
  if (name == "rotated_width") {
    return Value(static_cast<long long>(rotatedSize().width));
  }
  if (name == "rotated_height") {
    return Value(static_cast<long long>(rotatedSize().height));
  }
  if (name == "animating") return Value(isAnimating());
  if (name == "grid_visible") return Value(pixelGridVisible());
  if (name == "grid_alpha") return Value(gridFade());
  if (name == "image_alpha") return Value(hasAlpha_);
  if (name == "interactive") return Value(interactive_);
  if (name == "max_zoom") return Value(maxZoom_);
  if (name == "grid_zoom") return Value(gridZoom_);
  if (name == "animation_ms") {
    return Value(static_cast<long long>(animMs_));
  }
  if (name == "wheel_step") return Value(wheelStep_);
  return View::getProperty(name);
}

}  // namespace ui
}  // namespace aipy
