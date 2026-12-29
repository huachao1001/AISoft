// 统一滚动条部件：ScrollView / CodeEditor 等所有可滚动控件共用一套几何、
// 命中、拖拽换算与绘制。外观由 ScrollBarStyle 决定（浮层式、悬停加粗）。
#pragma once

#include "aipy/ui/ui.h"
#include "platform/native.h"

#include <algorithm>

namespace aipy {
namespace ui {

struct ScrollBarState {
  bool vHot = false;
  bool hHot = false;
  int drag = 0;  // 0 无，1 竖，2 横

  bool updateHot(bool vertical, bool horizontal = false) {
    if (vertical == vHot && horizontal == hHot) return false;
    vHot = vertical;
    hHot = horizontal;
    return true;
  }
};

inline int scrollBarPx(int design, int dpi) {
  return static_cast<int>(static_cast<long long>(design) * dpi / 96);
}

inline int scrollBarCapRadius(int thickness) {
  return std::max(1, thickness / 2);
}

inline Rect scrollBarVTrack(const Rect& area, int dpi, const ScrollBarStyle& s,
                            bool hScrollable) {
  const int margin = scrollBarPx(s.margin, dpi);
  const int bar = scrollBarPx(s.width, dpi);
  const int bottom =
      area.bottom - (hScrollable ? scrollBarPx(s.width + s.margin, dpi) : 0);
  if (bar <= 0) return Rect{};
  return Rect{area.right - margin - bar, area.top, area.right - margin, bottom};
}

inline Rect scrollBarHTrack(const Rect& area, int dpi, const ScrollBarStyle& s,
                            bool vScrollable) {
  const int margin = scrollBarPx(s.margin, dpi);
  const int bar = scrollBarPx(s.width, dpi);
  const int right =
      area.right - (vScrollable ? scrollBarPx(s.width + s.margin, dpi) : 0);
  if (bar <= 0) return Rect{};
  return Rect{area.left, area.bottom - margin - bar, right,
              area.bottom - margin};
}

// 滑块向内加粗，外沿始终贴着轨道的右边或底边。
inline int scrollBarRatio(int extent, int position, int range) {
  if (range <= 0) return 0;
  return static_cast<int>(static_cast<long long>(extent) *
                          std::clamp(position, 0, range) / range);
}

inline Rect scrollBarVThumb(const Rect& track, int dpi,
                            const ScrollBarStyle& s, bool hot, bool scrollable,
                            int viewportH, int contentH, int maxScroll,
                            int scroll) {
  if (!scrollable || track.isEmpty()) return Rect{};
  const int thickness =
      scrollBarPx(hot ? s.hotThumbWidth : s.thumbWidth, dpi);
  const int length = std::min(track.height(), std::max(
      scrollBarPx(s.minThumbLength, dpi),
      scrollBarRatio(track.height(), viewportH, contentH)));
  const int top = track.top + scrollBarRatio(track.height() - length, scroll, maxScroll);
  return Rect{track.right - thickness, top, track.right, top + length};
}

inline Rect scrollBarHThumb(const Rect& track, int dpi,
                            const ScrollBarStyle& s, bool hot, bool scrollable,
                            int viewportW, int contentW, int maxScroll,
                            int scroll) {
  if (!scrollable || track.isEmpty()) return Rect{};
  const int thickness =
      scrollBarPx(hot ? s.hotThumbWidth : s.thumbWidth, dpi);
  const int length = std::min(track.width(), std::max(
      scrollBarPx(s.minThumbLength, dpi),
      scrollBarRatio(track.width(), viewportW, contentW)));
  const int left = track.left + scrollBarRatio(track.width() - length, scroll, maxScroll);
  return Rect{left, track.bottom - thickness, left + length, track.bottom};
}

inline int scrollBarScrollFromV(const Rect& track, const Rect& thumb,
                                int maxScroll, int thumbTop) {
  return scrollBarRatio(maxScroll, thumbTop - track.top, track.height() - thumb.height());
}

inline int scrollBarScrollFromH(const Rect& track, const Rect& thumb,
                                int maxScroll, int thumbLeft) {
  return scrollBarRatio(maxScroll, thumbLeft - track.left, track.width() - thumb.width());
}

inline bool scrollBarHitThumb(const Rect& thumb, int dpi, Point local,
                              bool vertical) {
  if (thumb.isEmpty()) return false;
  const int pad = scrollBarPx(2, dpi);
  return vertical ? thumb.inflated(pad, 0).contains(local.x, local.y)
                  : thumb.inflated(0, pad).contains(local.x, local.y);
}

// 指针是否落在滚动条区域（整条轨道都算，含滑块，边缘放宽 2px）。
// 光标统一由这里判定：落在条上返回 true，调用方把光标切成箭头。
inline bool scrollBarPointerHit(const Rect& viewport, int dpi,
                                const ScrollBarStyle& style,
                                bool vScrollable, bool hScrollable,
                                Point local) {
  const int pad = scrollBarPx(2, dpi);
  if (vScrollable) {
    const Rect track = scrollBarVTrack(viewport, dpi, style, hScrollable);
    if (!track.isEmpty() &&
        track.inflated(pad, 0).contains(local.x, local.y)) {
      return true;
    }
  }
  if (hScrollable) {
    const Rect track = scrollBarHTrack(viewport, dpi, style, vScrollable);
    if (!track.isEmpty() &&
        track.inflated(0, pad).contains(local.x, local.y)) {
      return true;
    }
  }
  return false;
}

// 代码视图的脚本接口返回局部坐标 [x, y, 宽, 高]，单位为设计像素。
inline Value scrollBarThumbValue(const Rect& thumb, int dpi) {
  Value::List out;
  for (int pixel : {thumb.left, thumb.top, thumb.width(), thumb.height()}) {
    out.emplace_back((static_cast<long long>(pixel) * 96 + dpi / 2) / dpi);
  }
  return Value::list(std::move(out));
}

// 一个视图同时只挂一个定时器。滚动事件仅顺延截止时间，停下后局部重绘一次。
// 定时器持有截止时间，窗口取消定时器时，视图中的弱引用也随之失效。
inline void waitForScrollEnd(View& view, const std::shared_ptr<int64_t>& deadline,
                             int delay) {
  view.window()->after(delay, [guard = view.weak_from_this(), deadline](const Value&) {
    const auto owner = guard.lock();
    if (!owner || !owner->window()) return;
    const auto remaining = *deadline - native::monotonicMillis();
    if (remaining > 0) {
      waitForScrollEnd(*owner, deadline, static_cast<int>(remaining));
    } else if (owner->visible && !owner->hovered) {
      owner->window()->invalidateRect(owner->absoluteBounds());
    }
  });
}

inline void ScrollBarVisibility::showFor(View& view, int milliseconds) {
  if (milliseconds <= 0 || !view.visible || !view.window()) return;
  const int64_t until = native::monotonicMillis() + milliseconds;
  if (auto deadline = deadline_.lock()) {
    *deadline = std::max(*deadline, until);
    return;
  }
  auto deadline = std::make_shared<int64_t>(until);
  deadline_ = deadline;
  waitForScrollEnd(view, deadline, milliseconds);
}

inline bool ScrollBarVisibility::shown(const View& view) const {
  if (!view.visible) return false;
  if (view.hovered) return true;
  const auto deadline = deadline_.lock();
  return deadline && native::monotonicMillis() < *deadline;
}

// 直接绘制命中测试用的滑块，避免内边距改变轨道后绘制长度与拖动行程不一致。
inline void scrollBarDraw(Canvas& canvas, const Rect& viewport, int dpi,
                          const ScrollBarStyle& style, const ScrollBarState& state,
                          const Rect& vertical, const Rect& horizontal,
                          Color thumbColor, Color hotColor) {
  if (viewport.isEmpty() || (vertical.isEmpty() && horizontal.isEmpty())) return;
  canvas.pushClip(viewport);
  auto draw = [&](const Rect& track, const Rect& thumb, int thickness, bool hot) {
    if (style.track != kNoColor && !track.isEmpty()) {
      const int bar = scrollBarPx(style.width, dpi);
      canvas.fillRoundRect(track, style.rounded ? scrollBarCapRadius(bar) : 0,
                           style.track);
    }
    canvas.fillRoundRect(thumb, style.rounded ? scrollBarCapRadius(thickness) : 0,
                         hot ? hotColor : thumbColor);
  };
  if (!vertical.isEmpty()) {
    draw(scrollBarVTrack(viewport, dpi, style, !horizontal.isEmpty()),
         vertical, vertical.width(), state.vHot || state.drag == 1);
  }
  if (!horizontal.isEmpty()) {
    draw(scrollBarHTrack(viewport, dpi, style, !vertical.isEmpty()),
         horizontal, horizontal.height(), state.hHot || state.drag == 2);
  }
  canvas.popClip();
}

}  // namespace ui
}  // namespace aipy
