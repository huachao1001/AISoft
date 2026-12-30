#include "aipy/ui/ui.h"

#include <algorithm>

#if defined(_WIN32)
#include <windows.h>
#include <mmsystem.h>
#include <shellapi.h>
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "shell32.lib")
#endif

namespace aipy {
namespace ui {
namespace {

Color audioColor(const Theme& theme, int amount) {
  return blendColor(theme.body, theme.ink, static_cast<float>(amount) / 100.0f);
}

#if defined(_WIN32)
std::wstring audioWide(const std::string& value) {
  if (value.empty()) return std::wstring();
  const int count = MultiByteToWideChar(CP_UTF8, 0, value.data(),
                                        static_cast<int>(value.size()), nullptr, 0);
  if (count <= 0) return std::wstring();
  std::wstring out(static_cast<std::size_t>(count), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                      out.data(), count);
  return out;
}
#endif

}  // namespace

AudioPlayer::AudioPlayer() {
  minWidth = 220;
  minHeight = 88;
  backgroundRole = &Theme::pane;
  title_ = "音频文件";
}

AudioPlayer::~AudioPlayer() { stop(); }

void AudioPlayer::play() {
  if (source_.empty()) return;
#if defined(_WIN32)
  const std::wstring path = audioWide(source_);
  const std::string lower = source_.size() >= 4
      ? source_.substr(source_.size() - 4) : source_;
  if (lower == ".wav" || lower == ".WAV") {
    PlaySoundW(path.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
  } else {
    // 系统音频组件对 MP3/FLAC 等格式负责解码，控件继续提供统一外观。
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  }
#endif
  playing_ = true;
  invalidateSelf();
}

void AudioPlayer::pause() {
#if defined(_WIN32)
  PlaySoundW(nullptr, nullptr, 0);
#endif
  playing_ = false;
  invalidateSelf();
}

void AudioPlayer::stop() {
#if defined(_WIN32)
  PlaySoundW(nullptr, nullptr, 0);
#endif
  playing_ = false;
  position_ = 0;
  invalidateSelf();
}

Size AudioPlayer::measureSelf(const Size& available) {
  Size out = available;
  if (out.width < minWidth) out.width = minWidth;
  if (out.height < minHeight) out.height = minHeight;
  return out;
}

void AudioPlayer::drawSelf(Canvas& canvas) {
  const Rect all = localRect();
  if (all.isEmpty()) return;
  const Theme& t = theme();
  const int pad = scale(14);
  const int button = scale(34);
  canvas.fillRoundRect(all, scale(10), blendColor(t.body, t.ink, 0.04f));
  canvas.strokeRoundRect(all, scale(10), std::max(1, scale(1)),
                        blendColor(t.body, t.ink, 0.14f));

  const std::string label = title_.empty() ? source_ : title_;
  canvas.drawText(label, Rect{pad, scale(9), all.right - pad, scale(29)},
                  t.text, scale(13), false, 0);

  const int by = scale(37);
  const Color buttonBg = audioColor(t, 10);
  canvas.fillRoundRect(Rect{pad, by, pad + button, by + button}, scale(8), buttonBg);
  canvas.fillRoundRect(Rect{pad + button + scale(8), by,
                           pad + button * 2 + scale(8), by + button},
                       scale(8), buttonBg);
  canvas.fillRoundRect(Rect{pad + button * 2 + scale(16), by,
                           pad + button * 3 + scale(16), by + button},
                       scale(8), buttonBg);
  canvas.drawText(playing_ ? "Ⅱ" : "▶",
                  Rect{pad, by, pad + button, by + button}, t.text, scale(15),
                  false, 1);
  canvas.drawText("■", Rect{pad + button + scale(8), by,
                           pad + button * 2 + scale(8), by + button},
                  t.text, scale(13), false, 1);
  canvas.drawText("↗", Rect{pad + button * 2 + scale(16), by,
                           pad + button * 3 + scale(16), by + button},
                  t.text, scale(13), false, 1);

  const int trackLeft = pad + button * 3 + scale(30);
  const int trackRight = all.right - pad;
  const int trackY = by + button / 2;
  if (trackRight > trackLeft) {
    canvas.drawLine(trackLeft, trackY, trackRight, trackY, scale(4),
                    audioColor(t, 18));
    const int span = trackRight - trackLeft;
    const int current = duration_ > 0
        ? trackLeft + span * std::min(duration_, position_) / duration_
        : trackLeft;
    canvas.drawLine(trackLeft, trackY, current, trackY, scale(4), t.link);
    canvas.fillEllipse(Rect{current - scale(5), trackY - scale(5),
                            current + scale(5), trackY + scale(5)}, t.link);
  }
}

bool AudioPlayer::setProperty(const std::string& name, const Value& value) {
  if (name == "source") {
    source_ = value.toString();
    if (title_.empty()) title_ = source_;
    stop();
    return true;
  }
  if (name == "title") {
    title_ = value.toString();
    return true;
  }
  if (name == "playing") {
    if (value.toBool()) play(); else pause();
    return true;
  }
  if (name == "position") {
    position_ = std::max(0, static_cast<int>(value.toInt()));
    invalidateSelf();
    return true;
  }
  if (name == "duration") {
    duration_ = std::max(0, static_cast<int>(value.toInt()));
    invalidateSelf();
    return true;
  }
  return View::setProperty(name, value);
}

Value AudioPlayer::getProperty(const std::string& name) const {
  if (name == "source") return Value(source_);
  if (name == "title") return Value(title_);
  if (name == "playing") return Value(playing_);
  if (name == "position") return Value(static_cast<long long>(position_));
  if (name == "duration") return Value(static_cast<long long>(duration_));
  return View::getProperty(name);
}

bool AudioPlayer::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  pressed_ = true;
  const int x = windowX - abs.left;
  const int y = windowY - abs.top;
  const int side = scale(14);
  const int button = scale(34);
  pressedAction_ = (y >= scale(37) && y < scale(71))
      ? (x < side + button ? 1 : (x < side + button * 2 + scale(8) ? 2 :
                                  (x < side + button * 3 + scale(16) ? 3 : 0)))
      : 0;
  return true;
}

bool AudioPlayer::dispatchMouseUp(int windowX, int windowY) {
  if (!pressed_) return false;
  const Rect abs = absoluteBounds();
  const int x = windowX - abs.left;
  const int y = windowY - abs.top;
  const int side = scale(14);
  const int button = scale(34);
  const bool inside = abs.contains(windowX, windowY);
  if (inside && y >= scale(37) && y < scale(71)) {
    const int action = x < side + button ? 1 :
        (x < side + button * 2 + scale(8) ? 2 :
         (x < side + button * 3 + scale(16) ? 3 : 0));
    if (action == pressedAction_) activateAt(x, y);
  }
  pressed_ = false;
  pressedAction_ = 0;
  return true;
}

void AudioPlayer::activateAt(int, int) {
  if (pressedAction_ == 1) {
    if (playing_) pause(); else play();
  } else if (pressedAction_ == 2) {
    stop();
  } else if (pressedAction_ == 3) {
#if defined(_WIN32)
    const std::wstring path = audioWide(source_);
    if (!path.empty()) ShellExecuteW(nullptr, L"open", path.c_str(), nullptr,
                                     nullptr, SW_SHOWNORMAL);
#endif
  }
}

}  // namespace ui
}  // namespace aipy

