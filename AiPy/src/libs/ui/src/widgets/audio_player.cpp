#include "aipy/ui/ui.h"
#include "core/view_kit.h"
#include "platform/native.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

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

// 亮色界面下的浅色波形面板配色，保留绿色波形与橙色起始位置标线。
const Color kAudioBg = 0xFFF7FAF8;
const Color kAudioBorder = 0xFF2ECC71;
const Color kAudioGrid = 0xFFDDE8E0;
const Color kAudioAxis = 0xFF6E8477;
const Color kAudioTitle = 0xFF1F2A24;
const Color kAudioMuted = 0xFF6F8377;
const Color kAudioPlayed = 0xFF1FB85A;
const Color kAudioIdle = 0xFFC9D2CB;
const Color kAudioStart = 0xFFF97316;
const Color kAudioBubbleBg = 0xFFFFFFFF;
const Color kAudioBubbleText = 0xFFC2410C;
const Color kAudioHover = 0xFF16A34A;
const Color kAudioPlay = 0xFF22C55E;
const Color kAudioPlayHover = 0xFF34D979;
const Color kAudioChipBg = 0xFFF0F4F1;
const Color kAudioChipBorder = 0xFFD7E3DA;
const Color kAudioChipText = 0xFF4F6458;
const Color kAudioChipActiveBg = 0xFFEAF9EF;
const Color kAudioChipActiveText = 0xFF1FB85A;

const int kChannelPresets[] = {1, 2, 4, 6, 8};
const int kRatePresets[] = {8000, 16000, 22050, 32000, 44100, 48000, 96000};

std::string formatAudioTime(int ms) {
  if (ms < 0) ms = 0;
  const int totalSeconds = ms / 1000;
  const int hours = totalSeconds / 3600;
  const int minutes = (totalSeconds % 3600) / 60;
  const int seconds = totalSeconds % 60;
  std::string out;
  if (hours > 0) {
    out += std::to_string(hours);
    out += ":";
  }
  out += (minutes < 10 ? "0" : "") + std::to_string(minutes);
  out += ":";
  out += (seconds < 10 ? "0" : "") + std::to_string(seconds);
  return out;
}

// 顶部时间显示到毫秒：0:01.245。
std::string formatAudioPrecise(int ms) {
  if (ms < 0) ms = 0;
  const int totalSeconds = ms / 1000;
  const int hours = totalSeconds / 3600;
  const int minutes = (totalSeconds % 3600) / 60;
  const int seconds = totalSeconds % 60;
  const int millis = ms % 1000;
  std::string out;
  if (hours > 0) {
    out += std::to_string(hours);
    out += ":";
  }
  if (hours > 0 || minutes >= 10) {
    if (minutes < 10) out += "0";
  }
  out += std::to_string(minutes);
  out += ":";
  if (seconds < 10) out += "0";
  out += std::to_string(seconds);
  out += ".";
  if (millis < 100) out += "0";
  if (millis < 10) out += "0";
  out += std::to_string(millis);
  return out;
}

double niceTimeStep(double durationSeconds) {
  static const double kSteps[] = {
      0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0,
      60.0, 120.0, 300.0, 600.0, 900.0, 1800.0, 3600.0};
  const double target = durationSeconds / 10.0;
  for (double step : kSteps) {
    if (step >= target) return step;
  }
  return kSteps[sizeof(kSteps) / sizeof(kSteps[0]) - 1];
}

std::string formatAxisTime(double seconds, double step) {
  if (step < 1.0) {
    char buffer[32] = {};
    std::snprintf(buffer, sizeof(buffer), "%.1f", seconds);
    return buffer;
  }
  return formatAudioTime(static_cast<int>(seconds * 1000.0 + 0.5));
}

std::string formatChannels(int channels) {
  return std::to_string(channels) + "ch";
}

std::string formatSampleRate(int rate) {
  const int khz = rate / 1000;
  const int rem = rate % 1000;
  if (rem == 0) return std::to_string(khz) + " kHz";
  if (rem % 100 == 0) {
    return std::to_string(khz) + "." + std::to_string(rem / 100) + " kHz";
  }
  return std::to_string(khz) + "." + std::to_string(rem / 100) +
         std::to_string((rem / 10) % 10) + " kHz";
}

void drawDashedH(Canvas& canvas, int x1, int x2, int y, int dash, int gap,
                 int thickness, Color color) {
  if (dash < 1) dash = 1;
  if (gap < 1) gap = 1;
  for (int x = x1; x <= x2; x += dash + gap) {
    const int end = std::min(x + dash - 1, x2);
    canvas.drawLine(x, y, end, y, thickness, color);
  }
}

void drawDashedV(Canvas& canvas, int x, int y1, int y2, int dash, int gap,
                 int thickness, Color color) {
  if (dash < 1) dash = 1;
  if (gap < 1) gap = 1;
  for (int y = y1; y <= y2; y += dash + gap) {
    const int end = std::min(y + dash - 1, y2);
    canvas.drawLine(x, y, x, end, thickness, color);
  }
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

const wchar_t* kAudioAlias = L"aipy_audio_player";

bool mciCommand(const std::wstring& command) {
  return mciSendStringW(command.c_str(), nullptr, 0, nullptr) == 0;
}
#endif

unsigned long long audioNowMs() {
  return static_cast<unsigned long long>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

}  // namespace

AudioPlayer::AudioPlayer() {
  minWidth = 320;
  minHeight = 190;
  backgroundRole = &Theme::pane;
  title_ = "音频文件";
}

AudioPlayer::~AudioPlayer() { stop(); }

Rect AudioPlayer::panelRect() const {
  const Rect all = localRect();
  return Rect{0, scale(34), all.width(), all.height() - scale(2)};
}

Rect AudioPlayer::waveRect() const {
  const Rect panel = panelRect();
  const int left = scale(48);
  const int right = std::max(left + scale(20), panel.right - scale(104));
  const int top = panel.top + scale(16);
  const int bottom = std::max(top + scale(20), panel.bottom - scale(28));
  return Rect{left, top, right, bottom};
}

std::string AudioPlayer::infoLabel() const {
  std::string info;
  if (channels_ > 0) info += std::to_string(channels_) + "ch";
  if (sampleRate_ > 0) {
    if (!info.empty()) info += " · ";
    info += formatSampleRate(sampleRate_);
  }
  if (info.empty()) {
    const std::size_t slash = source_.find_last_of("/\\");
    const std::size_t dot = source_.find_last_of('.');
    if (dot != std::string::npos &&
        (slash == std::string::npos || dot > slash)) {
      info = source_.substr(dot + 1);
      for (char& ch : info) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 32);
      }
    }
  }
  return info;
}

Rect AudioPlayer::normalizeRect() const {
  const int font = scale(10);
  const int pad = scale(4);
  int left = pad;
  if (pcmMode_) {
    const std::string chText = formatChannels(pcmChannels_) + " ▾";
    left += native::advanceText(chText, font, false) + scale(16);
    left += scale(6);
    const std::string rateText = formatSampleRate(pcmSampleRate_) + " ▾";
    left += native::advanceText(rateText, font, false) + scale(16);
    left += scale(6);
  } else {
    const std::string info = infoLabel();
    if (!info.empty()) {
      left += native::advanceText(info, font, false) + scale(16) + scale(6);
    }
  }
  const int width = native::advanceText("归一化", font, false) + scale(16);
  return Rect{left, scale(5), left + width, scale(29)};
}

int AudioPlayer::seekTargetAt(int localX) const {
  const Rect wave = waveRect();
  if (wave.width() <= 0 || duration_ <= 0) return 0;
  const float ratio = std::clamp(
      static_cast<float>(localX - wave.left) /
          static_cast<float>(wave.width()),
      0.0f, 1.0f);
  return static_cast<int>(ratio * static_cast<float>(duration_) + 0.5f);
}

int AudioPlayer::buttonAt(int localX, int localY) const {
  const Rect all = localRect();
  const Rect panel = panelRect();
  const Rect wave = waveRect();
  const int playR = scale(34);
  const int playCx = all.width() - scale(52);
  const int playCy = (wave.top + wave.bottom) / 2;
  const int dx = localX - playCx;
  const int dy = localY - playCy;
  if (dx * dx + dy * dy <= playR * playR) return 1;

  if (normalizeRect().contains(localX, localY)) return 5;
  if (pcmMode_) {
    const int font = scale(10);
    int left = scale(4);
    const std::string chText = formatChannels(pcmChannels_) + " ▾";
    const int chW = native::advanceText(chText, font, false) + scale(16);
    const Rect chRect{left, scale(5), left + chW, scale(29)};
    if (chRect.contains(localX, localY)) return 6;
    left += chW + scale(6);
    const std::string rateText = formatSampleRate(pcmSampleRate_) + " ▾";
    const int rateW = native::advanceText(rateText, font, false) + scale(16);
    const Rect rateRect{left, scale(5), left + rateW, scale(29)};
    if (rateRect.contains(localX, localY)) return 7;
  }
  return 0;
}

void AudioPlayer::closeMci() {
#if defined(_WIN32)
  if (mciOpened_) {
    mciCommand(std::wstring(L"stop ") + kAudioAlias);
    mciCommand(std::wstring(L"close ") + kAudioAlias);
    mciOpened_ = false;
  }
#endif
}

void AudioPlayer::ensureOpened() {
#if defined(_WIN32)
  if (source_.empty() || mciOpened_) return;
  const std::wstring path = audioWide(source_);
  if (path.empty()) return;
  const std::wstring alias = kAudioAlias;
  std::vector<std::wstring> commands;
  commands.push_back(L"open \"" + path + L"\" alias " + alias);
  commands.push_back(L"open \"" + path + L"\" type mpegvideo alias " + alias);
  commands.push_back(L"open \"" + path + L"\" type waveaudio alias " + alias);
  for (const std::wstring& command : commands) {
    if (mciSendStringW(command.c_str(), nullptr, 0, nullptr) == 0) {
      mciOpened_ = true;
      mciCommand(std::wstring(L"set ") + alias + L" time format milliseconds");
      if (duration_ <= 0) {
        wchar_t buffer[64] = {};
        const std::wstring status = std::wstring(L"status ") + alias + L" length";
        if (mciSendStringW(status.c_str(), buffer, 64, nullptr) == 0) {
          duration_ = std::max(0, _wtoi(buffer));
        }
      }
      return;
    }
  }
#endif
}

void AudioPlayer::scheduleTick() {
  if (tickScheduled_) return;
  Window* host = window();
  if (host == nullptr) return;
  tickScheduled_ = true;
  std::weak_ptr<View> guard = weak_from_this();
  // 约 140fps 刷新，当前播放位置按时间外推，避免依赖 MCI 查询粒度。
  host->after(7, [guard](const Value&) {
    auto self = std::dynamic_pointer_cast<AudioPlayer>(guard.lock());
    if (!self) return;
    self->tickScheduled_ = false;
    self->syncPosition();
    if (self->playing_) self->scheduleTick();
  });
}

void AudioPlayer::syncPosition() {
  if (!playing_) return;
#if defined(_WIN32)
  if (mciOpened_) {
    const unsigned long long now = audioNowMs();
    double estimated = static_cast<double>(anchorPosition_) +
                       static_cast<double>(now - anchorTime_);
    bool reachedEnd =
        duration_ > 0 && estimated >= static_cast<double>(duration_) - 20.0;
    if (++pollCounter_ >= 16) {
      pollCounter_ = 0;
      wchar_t buffer[64] = {};
      const std::wstring status =
          std::wstring(L"status ") + kAudioAlias + L" position";
      if (mciSendStringW(status.c_str(), buffer, 64, nullptr) == 0) {
        const int actual = std::max(0, _wtoi(buffer));
        if (duration_ > 0 && actual >= duration_ - 20) reachedEnd = true;
      }
    }
    if (reachedEnd) {
      position_ = duration_;
      lastDrawnPosition_ = duration_;
      playing_ = false;
      mciCommand(std::wstring(L"stop ") + kAudioAlias);
      mciCommand(std::wstring(L"seek ") + kAudioAlias + L" to 0");
      invalidateSelf();
      return;
    }
    int next = static_cast<int>(estimated + 0.5);
    next = std::max(position_, next);
    next = std::max(0, next);
    if (duration_ > 0) next = std::min(next, duration_);
    if (next != position_) {
      position_ = next;
      ++tickCounter_;
      const Rect all = localRect();
      const Rect panel = panelRect();
      const Rect wave = waveRect();
      // 顶部时间框每 6 帧更新一次，其余帧只重绘当前播放位置附近窄带。
      if (tickCounter_ % 6 == 0) {
        const std::string cur = formatAudioPrecise(position_);
        const std::string total = formatAudioPrecise(duration_);
        const int font = scale(11);
        const int width = native::advanceText(cur, font, false) +
                          native::advanceText(" / ", font, false) +
                          native::advanceText(total, font, false) +
                          scale(30);
        const int boxW = std::max(width, scale(150));
        const int left = std::max(scale(4), all.width() - scale(4) - boxW);
        invalidateSelf(Rect{left, scale(3), -scale(2),
                            scale(32) - all.height()});
      }
      if (next != lastDrawnPosition_) {
        const int width = std::max(1, wave.width());
        const float oldRatio = duration_ > 0
            ? std::clamp(static_cast<float>(lastDrawnPosition_) /
                             static_cast<float>(duration_),
                         0.0f, 1.0f)
            : 0.0f;
        const float newRatio = duration_ > 0
            ? std::clamp(static_cast<float>(next) /
                             static_cast<float>(duration_),
                         0.0f, 1.0f)
            : 0.0f;
        const int oldX = wave.left + static_cast<int>(
            static_cast<float>(width) * oldRatio + 0.5f);
        const int newX = wave.left + static_cast<int>(
            static_cast<float>(width) * newRatio + 0.5f);
        const int pad = scale(8);
        const int left = std::max(0, std::min(oldX, newX) - pad);
        const int right = std::min(all.width(), std::max(oldX, newX) + pad);
        if (right > left) {
          invalidateSelf(Rect{left, panel.top, right - all.width(),
                              panel.bottom - all.height()});
        } else {
          invalidateSelf();
        }
        lastDrawnPosition_ = next;
      }
    }
    return;
  }
#endif
  invalidateSelf();
}

void AudioPlayer::play() {
  // 每次开始播放都从橙色标定的起始位置开始。
  playFrom(startPosition_);
}

void AudioPlayer::playFrom(int milliseconds) {
  if (source_.empty()) return;
  if (duration_ > 0) {
    milliseconds = std::max(0, std::min(milliseconds, duration_));
  } else {
    milliseconds = std::max(0, milliseconds);
  }
  position_ = milliseconds;
  lastDrawnPosition_ = milliseconds;
  ensureOpened();
  bool started = false;
#if defined(_WIN32)
  if (mciOpened_) {
    const std::wstring positionText = std::to_wstring(position_);
    if (playing_) mciCommand(std::wstring(L"stop ") + kAudioAlias);
    if (position_ > 0) {
      started = mciCommand(std::wstring(L"play ") + kAudioAlias +
                           L" from " + positionText);
    } else {
      started = mciCommand(std::wstring(L"play ") + kAudioAlias);
    }
    if (!started) {
      mciCommand(std::wstring(L"seek ") + kAudioAlias + L" to " +
                 positionText);
      started = mciCommand(std::wstring(L"play ") + kAudioAlias);
    }
  }
  if (!started) {
    const std::wstring path = audioWide(source_);
    const std::string lower = source_.size() >= 4
        ? source_.substr(source_.size() - 4) : source_;
    if (lower == ".wav" || lower == ".WAV") {
      PlaySoundW(path.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
    } else {
      ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    playing_ = false;
    position_ = startPosition_;
    lastDrawnPosition_ = position_;
    invalidateSelf();
    return;
  }
#endif
  playing_ = true;
  anchorPosition_ = position_;
  anchorTime_ = audioNowMs();
  pollCounter_ = 0;
  tickCounter_ = 0;
  scheduleTick();
  invalidateSelf();
}

void AudioPlayer::pause() {
#if defined(_WIN32)
  if (playing_) syncPosition();
  if (mciOpened_) {
    mciCommand(std::wstring(L"pause ") + kAudioAlias);
  } else {
    PlaySoundW(nullptr, nullptr, 0);
  }
#endif
  playing_ = false;
  invalidateSelf();
}

void AudioPlayer::stop() {
#if defined(_WIN32)
  if (mciOpened_) {
    mciCommand(std::wstring(L"stop ") + kAudioAlias);
    mciCommand(std::wstring(L"seek ") + kAudioAlias + L" to 0");
  } else {
    PlaySoundW(nullptr, nullptr, 0);
  }
#endif
  playing_ = false;
  position_ = startPosition_;
  lastDrawnPosition_ = position_;
  anchorPosition_ = position_;
  anchorTime_ = audioNowMs();
  pollCounter_ = 0;
  tickCounter_ = 0;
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
  const Rect panel = panelRect();
  const Rect wave = waveRect();
  const int pad = scale(16);
  const int topFont = scale(10);
  const int waveHeight = std::max(1, wave.height());
  const int waveWidth = std::max(1, wave.width());
  const int centerY = wave.top + waveHeight / 2;
  const int halfHeight = waveHeight / 2;
  const int gridThickness = std::max(1, scale(1));
  const int dash = std::max(2, scale(4));
  const int gap = std::max(2, scale(4));
  const int axisFont = scale(9);
  const int labelH = scale(14);

  // 波形面板背景与绿色描边。
  canvas.fillRoundRect(panel, scale(10), kAudioBg);
  canvas.strokeRoundRect(panel, scale(10), std::max(1, scale(1)),
                         kAudioBorder);

  // 顶部栏左侧：信息 / PCM 通道与采样率下拉 / 归一化开关。
  const auto drawChip = [&](const Rect& rect, const std::string& text,
                            bool active) {
    canvas.fillRoundRect(rect, scale(6),
                         active ? kAudioChipActiveBg : kAudioChipBg);
    canvas.strokeRoundRect(rect, scale(6), std::max(1, scale(1)),
                           active ? kAudioBorder : kAudioChipBorder);
    canvas.drawText(text, rect,
                    active ? kAudioChipActiveText : kAudioChipText, topFont,
                    false, 1);
  };
  if (pcmMode_) {
    int left = scale(4);
    const std::string chText = formatChannels(pcmChannels_) + " ▾";
    const int chW = native::advanceText(chText, topFont, false) + scale(16);
    drawChip(Rect{left, scale(5), left + chW, scale(29)}, chText,
             openMenu_ == 1);
    left += chW + scale(6);
    const std::string rateText = formatSampleRate(pcmSampleRate_) + " ▾";
    const int rateW =
        native::advanceText(rateText, topFont, false) + scale(16);
    drawChip(Rect{left, scale(5), left + rateW, scale(29)}, rateText,
             openMenu_ == 2);
  } else {
    const std::string info = infoLabel();
    if (!info.empty()) {
      const int infoW =
          native::advanceText(info, topFont, false) + scale(16);
      drawChip(Rect{scale(4), scale(5), scale(4) + infoW, scale(29)}, info,
               false);
    }
  }
  drawChip(normalizeRect(), "归一化", normalized_);

  // 顶部右侧：文件名与当前/总时长。
  const std::string curTime = formatAudioPrecise(position_);
  const std::string totalTime = formatAudioPrecise(duration_);
  const int timeFont = scale(11);
  const int slashW = native::advanceText(" / ", timeFont, false);
  const int curW = native::advanceText(curTime, timeFont, false);
  const int totalW = native::advanceText(totalTime, timeFont, false);
  const int timeBoxW =
      std::max(curW + slashW + totalW + scale(30), scale(150));
  const Rect timeBox{all.width() - scale(4) - timeBoxW, scale(5),
                     all.width() - scale(4), scale(29)};
  canvas.fillRoundRect(timeBox, scale(6), 0xFFFFFFFF);
  canvas.strokeRoundRect(timeBox, scale(6), std::max(1, scale(1)),
                         kAudioChipBorder);
  int tx = timeBox.left + scale(11);
  const int textTop = scale(5);
  const int textBottom = scale(29);
  canvas.drawText(curTime,
                  Rect{tx, textTop, tx + curW + scale(4), textBottom},
                  kAudioPlayed, timeFont, false, 0);
  tx += curW;
  canvas.drawText(" / ", Rect{tx, textTop, tx + slashW + scale(4), textBottom},
                  kAudioMuted, timeFont, false, 0);
  tx += slashW;
  canvas.drawText(totalTime,
                  Rect{tx, textTop, tx + totalW + scale(8), textBottom},
                  kAudioMuted, timeFont, false, 0);

  const std::string label = title_.empty() ? source_ : title_;
  const int nameFont = scale(11);
  const int nameLeft = normalizeRect().right + scale(10);
  const int nameRight = timeBox.left - scale(10);
  if (nameRight > nameLeft + scale(20)) {
    const std::string shown =
        ellipsize(label, nameRight - nameLeft, nameFont, false);
    canvas.drawText(shown,
                    Rect{nameLeft, scale(5), nameRight, scale(29)},
                    kAudioPlayed, nameFont, false, 2);
  }

  // 振幅网格与左侧刻度。
  const double levels[5] = {1.0, 0.5, 0.0, -0.5, -1.0};
  const char* levelLabels[5] = {"1.0", "+0.5", "0", "-0.5", "-1.0"};
  for (int i = 0; i < 5; ++i) {
    const int y = centerY - static_cast<int>(levels[i] * halfHeight + 0.5);
    drawDashedH(canvas, wave.left, wave.right, y, dash, gap, gridThickness,
                kAudioGrid);
    canvas.drawText(levelLabels[i],
                    Rect{scale(4), y - labelH / 2, wave.left - scale(8),
                         y + labelH / 2},
                    kAudioAxis, axisFont, false, 2);
  }

  // 时间刻度网格与底部标签。
  if (duration_ > 0) {
    const double durationSec = static_cast<double>(duration_) / 1000.0;
    const double step = niceTimeStep(durationSec);
    for (double t = step; t <= durationSec + 1e-6; t += step) {
      const int x = wave.left + static_cast<int>(
          static_cast<double>(waveWidth) * (t / durationSec) + 0.5);
      drawDashedV(canvas, x, wave.top, wave.bottom, dash, gap, gridThickness,
                  kAudioGrid);
      const std::string axisLabel = formatAxisTime(t, step);
      const int textW = native::advanceText(axisLabel, axisFont, false);
      int lx = x - textW / 2;
      lx = std::max(scale(4), std::min(lx, all.width() - textW - scale(4)));
      canvas.drawText(axisLabel,
                      Rect{lx, wave.bottom + scale(2), lx + textW + scale(2),
                           std::min(all.height() - scale(2),
                                    wave.bottom + scale(2) + labelH)},
                      kAudioAxis, axisFont, false, 0);
    }
  }

  // 波形柱：固定点数等间距铺满，绿色表示已播放到当前位置，浅灰表示未播放。
  if (peaks_.empty()) {
    canvas.drawText(waveFailed_ ? "无法解析声波图" : "正在解析声波图…",
                    Rect{wave.left, wave.top, wave.right, wave.bottom},
                    kAudioAxis, scale(12), false, 1);
  } else {
    float maxRaw = 0.0f;
    for (float peak : peaks_) maxRaw = std::max(maxRaw, peak);
    const float gain =
        normalized_ && maxRaw > 1e-6f ? 1.0f / maxRaw : 1.0f;
    const int barW = std::max(2, scale(2));
    const int barGap = std::max(1, scale(1));
    const int pitch = barW + barGap;
    const int bars = std::max(1, waveWidth / pitch);
    const int maxAmp = std::max(2, halfHeight - scale(2));
    const int count = static_cast<int>(peaks_.size());
    const float progress = duration_ > 0
        ? std::clamp(static_cast<float>(position_) /
                         static_cast<float>(duration_),
                     0.0f, 1.0f)
        : 0.0f;
    for (int i = 0; i < bars; ++i) {
      const int from = static_cast<int>(
          static_cast<long long>(i) * count / bars);
      int to = static_cast<int>(
          static_cast<long long>(i + 1) * count / bars);
      if (to <= from) to = std::min(count, from + 1);
      float rawPeak = 0.0f;
      for (int k = from; k < to && k < count; ++k) {
        rawPeak = std::max(rawPeak, peaks_[static_cast<std::size_t>(k)]);
      }
      const float displayPeak = std::min(1.0f, rawPeak * gain);
      int half =
          static_cast<int>(displayPeak * static_cast<float>(maxAmp) + 0.5f);
      if (half < 1) half = 1;
      half = std::min(half, maxAmp);
      const int x = wave.left + i * pitch;
      const float ratio =
          (static_cast<float>(x) + static_cast<float>(barW) * 0.5f -
           static_cast<float>(wave.left)) /
          static_cast<float>(waveWidth);
      const Color color = ratio <= progress ? kAudioPlayed : kAudioIdle;
      canvas.fillRect(Rect{x, centerY - half, x + barW, centerY + half},
                      color);
    }
  }

  // 悬停指示线：只画细虚线，不额外叠加时间气泡。
  if (hoverActive_ && hoverX_ >= wave.left && hoverX_ <= wave.right &&
      duration_ > 0) {
    const int hx = std::clamp(hoverX_, wave.left, wave.right);
    drawDashedV(canvas, hx, wave.top, wave.bottom, std::max(2, scale(3)),
                std::max(2, scale(3)), std::max(1, scale(1)), kAudioHover);
  }

  // 当前播放位置：绿色细分界线（绿色/灰色波形交界）。
  if (duration_ > 0 && !peaks_.empty() && (position_ > 0 || playing_)) {
    const float ratio = std::clamp(
        static_cast<float>(position_) / static_cast<float>(duration_),
        0.0f, 1.0f);
    const int px = wave.left + static_cast<int>(
        static_cast<float>(waveWidth) * ratio + 0.5f);
    const int lineW = std::max(1, scale(1));
    canvas.fillRect(
        Rect{px - lineW, wave.top, px + lineW, wave.bottom}, kAudioPlayed);
  }

  // 橙色起始位置标线 + 时间气泡（点击波形设置）。
  if (duration_ > 0 && !peaks_.empty()) {
    const float ratio = std::clamp(
        static_cast<float>(startPosition_) / static_cast<float>(duration_),
        0.0f, 1.0f);
    const int sx = wave.left + static_cast<int>(
        static_cast<float>(waveWidth) * ratio + 0.5f);
    const int headW = std::max(1, scale(1));
    canvas.fillRect(
        Rect{sx - headW, wave.top - scale(4), sx + headW,
             wave.bottom + scale(4)},
        kAudioStart);
    const std::string tip = formatAudioPrecise(startPosition_);
    const int tipFont = scale(10);
    const int tipW = native::advanceText(tip, tipFont, false) + scale(12);
    const int tipH = scale(18);
    int bx = sx - tipW / 2;
    bx = std::max(scale(4), std::min(bx, all.width() - tipW - scale(4)));
    int by = wave.bottom + scale(2);
    if (by + tipH > all.height() - scale(2)) {
      by = all.height() - tipH - scale(2);
    }
    canvas.fillRoundRect(Rect{bx, by, bx + tipW, by + tipH}, scale(4),
                         kAudioBubbleBg);
    canvas.strokeRoundRect(Rect{bx, by, bx + tipW, by + tipH}, scale(4),
                           std::max(1, scale(1)), kAudioStart);
    canvas.drawText(tip, Rect{bx, by, bx + tipW, by + tipH},
                    kAudioBubbleText, tipFont, false, 1);
  }

  // 右侧大圆形播放/暂停按钮。
  const int playR = scale(34);
  const int playCx = all.width() - scale(52);
  const int playCy = (wave.top + wave.bottom) / 2;
  const Rect playRect{playCx - playR, playCy - playR, playCx + playR,
                      playCy + playR};
  const Color playFill = hoverButton_ == 1 ? kAudioPlayHover : kAudioPlay;
  canvas.fillEllipse(playRect, playFill);
  const IconPtr& icon = playing_ ? pauseIcon_ : playIcon_;
  if (icon) {
    icon->drawInto(canvas, playRect, 0xFFFFFFFF);
  } else {
    canvas.drawText(playing_ ? "Ⅱ" : "▶", playRect, 0xFFFFFFFF,
                    scale(playing_ ? 18 : 21), false, 1);
  }

  // PCM 通道/采样率下拉菜单。
  if (openMenu_ != 0) {
    const bool channelMenu = openMenu_ == 1;
    const int count = channelMenu
        ? static_cast<int>(sizeof(kChannelPresets) / sizeof(kChannelPresets[0]))
        : static_cast<int>(sizeof(kRatePresets) / sizeof(kRatePresets[0]));
    const int font = scale(10);
    std::string anchorText;
    if (channelMenu) {
      anchorText = formatChannels(pcmChannels_) + " ▾";
    } else {
      anchorText = formatSampleRate(pcmSampleRate_) + " ▾";
    }
    const int anchorW =
        native::advanceText(anchorText, font, false) + scale(16);
    int left = scale(4);
    if (!channelMenu) {
      const std::string chText = formatChannels(pcmChannels_) + " ▾";
      left += native::advanceText(chText, font, false) + scale(16) + scale(6);
    }
    const int rowH = scale(22);
    const int menuW = std::max(anchorW, scale(98));
    int mx = left;
    if (mx + menuW > all.width() - scale(4)) mx = all.width() - scale(4) - menuW;
    mx = std::max(scale(4), mx);
    const int menuTop = scale(32);
    const Rect menu{mx, menuTop, mx + menuW,
                    menuTop + count * rowH + scale(6)};
    canvas.fillRoundRect(menu, scale(8), 0xFFFFFFFF);
    canvas.strokeRoundRect(menu, scale(8), std::max(1, scale(1)),
                           kAudioBorder);
    const int selected = channelMenu
        ? static_cast<int>(pcmChannels_)
        : pcmSampleRate_;
    for (int i = 0; i < count; ++i) {
      const int value =
          channelMenu ? kChannelPresets[i] : kRatePresets[i];
      const Rect row{menu.left + scale(3), menuTop + scale(3) + i * rowH,
                     menu.right - scale(3),
                     menuTop + scale(3) + (i + 1) * rowH};
      if (i == hoverMenuRow_) {
        canvas.fillRoundRect(row, scale(5), 0xFFF0F7F2);
      }
      const std::string text =
          channelMenu ? formatChannels(value) : formatSampleRate(value);
      canvas.drawText(text, row,
                      value == selected ? kAudioChipActiveText : 0xFF34463B,
                      font, value == selected, 1);
    }
  }
}

bool AudioPlayer::setProperty(const std::string& name, const Value& value) {
  if (name == "source") {
    const std::string next = value.toString();
    if (next != source_) {
      closeMci();
      playing_ = false;
      position_ = 0;
      startPosition_ = 0;
      lastDrawnPosition_ = 0;
      anchorPosition_ = 0;
      anchorTime_ = audioNowMs();
      pollCounter_ = 0;
      tickCounter_ = 0;
      duration_ = 0;
      peaks_.clear();
      waveFailed_ = false;
      hoverActive_ = false;
      hoverButton_ = 0;
      hoverMenuRow_ = -1;
      openMenu_ = 0;
      source_ = next;
      invalidateSelf();
    }
    return true;
  }
  if (name == "title") {
    title_ = value.toString();
    invalidateSelf();
    return true;
  }
  if (name == "wave_failed") {
    waveFailed_ = value.toBool();
    invalidateSelf();
    return true;
  }
  if (name == "normalized") {
    const bool next = value.toBool();
    if (next != normalized_) {
      normalized_ = next;
      invalidateSelf();
    }
    return true;
  }
  if (name == "pcm_mode") {
    const bool next = value.toBool();
    if (next != pcmMode_) {
      pcmMode_ = next;
      openMenu_ = 0;
      hoverMenuRow_ = -1;
      invalidateSelf();
    }
    return true;
  }
  if (name == "pcm_channels") {
    const int next = std::clamp(static_cast<int>(value.toInt()), 1, 8);
    if (next != pcmChannels_) {
      pcmChannels_ = next;
      invalidateSelf();
    }
    return true;
  }
  if (name == "pcm_sample_rate") {
    const int next =
        std::clamp(static_cast<int>(value.toInt()), 1000, 384000);
    if (next != pcmSampleRate_) {
      pcmSampleRate_ = next;
      invalidateSelf();
    }
    return true;
  }
  if (name == "play_icon") {
    playIcon_ = unwrapIcon(value);
    invalidateSelf();
    return true;
  }
  if (name == "pause_icon") {
    pauseIcon_ = unwrapIcon(value);
    invalidateSelf();
    return true;
  }
  if (name == "playing") {
    if (value.toBool()) play(); else pause();
    return true;
  }
  if (name == "position") {
    position_ = std::max(0, static_cast<int>(value.toInt()));
    if (duration_ > 0) position_ = std::min(position_, duration_);
    lastDrawnPosition_ = position_;
    anchorPosition_ = position_;
    anchorTime_ = audioNowMs();
    pollCounter_ = 0;
    invalidateSelf();
    return true;
  }
  if (name == "duration") {
    duration_ = std::max(0, static_cast<int>(value.toInt()));
    invalidateSelf();
    return true;
  }
  if (name == "peaks") {
    peaks_.clear();
    if (value.type() == Value::Type::kList) {
      peaks_.reserve(value.asList().size());
      for (const Value& item : value.asList()) {
        const float peak =
            std::clamp(static_cast<float>(item.toFloat()), 0.0f, 1.0f);
        peaks_.push_back(peak);
      }
    }
    invalidateSelf();
    return true;
  }
  if (name == "channels") {
    channels_ = std::max(0, static_cast<int>(value.toInt()));
    invalidateSelf();
    return true;
  }
  if (name == "sample_rate") {
    sampleRate_ = std::max(0, static_cast<int>(value.toInt()));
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
  if (name == "peaks") {
    Value::List out;
    for (float peak : peaks_) out.push_back(Value(static_cast<double>(peak)));
    return Value::list(std::move(out));
  }
  if (name == "channels") return Value(static_cast<long long>(channels_));
  if (name == "sample_rate") return Value(static_cast<long long>(sampleRate_));
  if (name == "wave_failed") return Value(waveFailed_);
  if (name == "normalized") return Value(normalized_);
  if (name == "pcm_mode") return Value(pcmMode_);
  if (name == "pcm_channels") {
    return Value(static_cast<long long>(pcmChannels_));
  }
  if (name == "pcm_sample_rate") {
    return Value(static_cast<long long>(pcmSampleRate_));
  }
  if (name == "play_icon") {
    return playIcon_ ? wrapIcon(playIcon_) : Value();
  }
  if (name == "pause_icon") {
    return pauseIcon_ ? wrapIcon(pauseIcon_) : Value();
  }
  return View::getProperty(name);
}

bool AudioPlayer::dispatchMouseDown(int windowX, int windowY) {
  if (!visible || !enabled) return false;
  const Rect abs = absoluteBounds();
  if (!abs.contains(windowX, windowY)) return false;
  const int x = windowX - abs.left;
  const int y = windowY - abs.top;

  if (openMenu_ != 0) {
    const bool channelMenu = openMenu_ == 1;
    const int count = channelMenu
        ? static_cast<int>(sizeof(kChannelPresets) / sizeof(kChannelPresets[0]))
        : static_cast<int>(sizeof(kRatePresets) / sizeof(kRatePresets[0]));
    const int font = scale(10);
    std::string anchorText = channelMenu
        ? formatChannels(pcmChannels_) + " ▾"
        : formatSampleRate(pcmSampleRate_) + " ▾";
    const int anchorW =
        native::advanceText(anchorText, font, false) + scale(16);
    int left = scale(4);
    if (!channelMenu) {
      const std::string chText = formatChannels(pcmChannels_) + " ▾";
      left += native::advanceText(chText, font, false) + scale(16) + scale(6);
    }
    const int rowH = scale(22);
    const int menuW = std::max(anchorW, scale(98));
    int mx = left;
    if (mx + menuW > abs.width() - scale(4)) {
      mx = abs.width() - scale(4) - menuW;
    }
    mx = std::max(scale(4), mx);
    const int menuTop = scale(32);
    const Rect menu{mx, menuTop, mx + menuW,
                    menuTop + count * rowH + scale(6)};
    if (menu.contains(x, y)) {
      const int row = (y - (menuTop + scale(3))) / rowH;
      if (row >= 0 && row < count) {
        const int value = channelMenu ? kChannelPresets[row]
                                      : kRatePresets[row];
        bool changed = false;
        if (channelMenu) {
          if (value != pcmChannels_) {
            pcmChannels_ = value;
            changed = true;
          }
        } else {
          if (value != pcmSampleRate_) {
            pcmSampleRate_ = value;
            changed = true;
          }
        }
        openMenu_ = 0;
        hoverMenuRow_ = -1;
        invalidateSelf();
        if (changed && onChange) onChange(Value("pcm"));
        return true;
      }
    }
    openMenu_ = 0;
    hoverMenuRow_ = -1;
    invalidateSelf();
    return true;
  }

  const Rect wave = waveRect();
  pressed_ = true;
  pressedAction_ = buttonAt(x, y);
  if (pressedAction_ == 0 && wave.contains(x, y)) {
    pressedAction_ = 4;
    pressedTime_ = seekTargetAt(x);
    startPosition_ = pressedTime_;
    position_ = pressedTime_;
    lastDrawnPosition_ = pressedTime_;
    // 点击波形只标定起始播放位置，不自动播放；若正在播放则停下。
    if (playing_) {
      stop();
    } else {
      invalidateSelf();
    }
  }
  return true;
}

bool AudioPlayer::dispatchMouseUp(int windowX, int windowY) {
  if (!pressed_) return false;
  const Rect abs = absoluteBounds();
  const int x = windowX - abs.left;
  const int y = windowY - abs.top;
  const Rect wave = waveRect();
  const bool inside = abs.contains(windowX, windowY);
  const int action = pressedAction_;
  pressed_ = false;
  pressedAction_ = 0;
  if (inside) {
    if (action == 4 && wave.contains(x, y)) {
      startPosition_ = seekTargetAt(x);
      position_ = startPosition_;
      lastDrawnPosition_ = position_;
      invalidateSelf();
      return true;
    }
    if (action >= 1 && action <= 7 && buttonAt(x, y) == action) {
      activateAt(action);
    }
  }
  return true;
}

void AudioPlayer::dispatchMouseMove(int windowX, int windowY) {
  View::dispatchMouseMove(windowX, windowY);
  if (!visible || !enabled) return;
  const Rect abs = absoluteBounds();
  const int x = windowX - abs.left;
  const int y = windowY - abs.top;
  const bool inside = abs.contains(windowX, windowY);
  if (openMenu_ != 0) {
    const bool channelMenu = openMenu_ == 1;
    const int count = channelMenu
        ? static_cast<int>(sizeof(kChannelPresets) / sizeof(kChannelPresets[0]))
        : static_cast<int>(sizeof(kRatePresets) / sizeof(kRatePresets[0]));
    const int font = scale(10);
    std::string anchorText = channelMenu
        ? formatChannels(pcmChannels_) + " ▾"
        : formatSampleRate(pcmSampleRate_) + " ▾";
    const int anchorW =
        native::advanceText(anchorText, font, false) + scale(16);
    int left = scale(4);
    if (!channelMenu) {
      const std::string chText = formatChannels(pcmChannels_) + " ▾";
      left += native::advanceText(chText, font, false) + scale(16) + scale(6);
    }
    const int rowH = scale(22);
    const int menuW = std::max(anchorW, scale(98));
    int mx = left;
    if (mx + menuW > abs.width() - scale(4)) {
      mx = abs.width() - scale(4) - menuW;
    }
    mx = std::max(scale(4), mx);
    const int menuTop = scale(32);
    const Rect menu{mx, menuTop, mx + menuW,
                    menuTop + count * rowH + scale(6)};
    int row = -1;
    if (inside && menu.contains(x, y)) {
      row = (y - (menuTop + scale(3))) / rowH;
      if (row < 0 || row >= count) row = -1;
    }
    if (row != hoverMenuRow_ || hoverActive_ || hoverButton_ != 0) {
      hoverMenuRow_ = row;
      hoverActive_ = false;
      hoverButton_ = 0;
      invalidateSelf();
    }
    return;
  }
  const Rect wave = waveRect();
  const int button = inside ? buttonAt(x, y) : 0;
  const bool waveHover = inside && button == 0 && wave.contains(x, y);
  if (button != hoverButton_ || waveHover != hoverActive_ ||
      (waveHover && x != hoverX_)) {
    hoverButton_ = button;
    hoverActive_ = waveHover;
    hoverX_ = x;
    invalidateSelf();
  }
}

void AudioPlayer::dispatchMouseLeave() {
  View::dispatchMouseLeave();
  if (hoverActive_ || hoverButton_ != 0 || hoverMenuRow_ != -1) {
    hoverActive_ = false;
    hoverButton_ = 0;
    hoverMenuRow_ = -1;
    invalidateSelf();
  }
}

void AudioPlayer::activateAt(int action) {
  if (action == 1) {
    if (playing_) pause(); else play();
  } else if (action == 5) {
    normalized_ = !normalized_;
    invalidateSelf();
  } else if (action == 6) {
    openMenu_ = openMenu_ == 1 ? 0 : 1;
    hoverMenuRow_ = -1;
    invalidateSelf();
  } else if (action == 7) {
    openMenu_ = openMenu_ == 2 ? 0 : 2;
    hoverMenuRow_ = -1;
    invalidateSelf();
  }
}

}  // namespace ui
}  // namespace aipy
