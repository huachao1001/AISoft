// 音频声波峰值：固定桶数、等间距采样。WAV 按桶跳读，压缩格式经 ffmpeg 流式
// 解码成低采样率单声道后边读边累加，避免把超大文件整份读进内存或落盘。
#include "aipy/pylib.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace {

const int kDecodeRate = 8000;
const int kBucketWindow = 256;
const std::size_t kCacheLimit = 32;

struct WavFormat {
  int format = 1;
  int channels = 0;
  int sampleRate = 0;
  int blockAlign = 0;
  int bitsPerSample = 0;
};

std::wstring utf8ToWide(const std::string& value) {
  if (value.empty()) return std::wstring();
  const int count = MultiByteToWideChar(CP_UTF8, 0, value.data(),
                                        static_cast<int>(value.size()), nullptr, 0);
  if (count <= 0) return std::wstring();
  std::wstring out(static_cast<std::size_t>(count), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                      out.data(), count);
  return out;
}

std::string wideToUtf8(const std::wstring& value) {
  if (value.empty()) return std::string();
  const int count = WideCharToMultiByte(CP_UTF8, 0, value.data(),
                                        static_cast<int>(value.size()),
                                        nullptr, 0, nullptr, nullptr);
  if (count <= 0) return std::string();
  std::string out(static_cast<std::size_t>(count), '\0');
  WideCharToMultiByte(CP_UTF8, 0, value.data(),
                      static_cast<int>(value.size()), out.data(), count,
                      nullptr, nullptr);
  return out;
}

double decodeSample(const unsigned char* p, int format, int bits) {
  if (format == 3) {
    if (bits == 32) {
      float value = 0.0f;
      std::memcpy(&value, p, sizeof(value));
      return value;
    }
    if (bits == 64) {
      double value = 0.0;
      std::memcpy(&value, p, sizeof(value));
      return value;
    }
    return 0.0;
  }
  if (format != 1) return 0.0;
  switch (bits) {
    case 8:
      return (static_cast<int>(p[0]) - 128) / 128.0;
    case 16: {
      int v = static_cast<int>(p[0]) | (static_cast<int>(p[1]) << 8);
      if (v & 0x8000) v |= ~0xFFFF;
      return v / 32768.0;
    }
    case 24: {
      int v = static_cast<int>(p[0]) | (static_cast<int>(p[1]) << 8) |
              (static_cast<int>(p[2]) << 16);
      if (v & 0x800000) v |= ~0xFFFFFF;
      return v / 8388608.0;
    }
    case 32: {
      std::uint32_t raw = static_cast<std::uint32_t>(p[0]) |
                          (static_cast<std::uint32_t>(p[1]) << 8) |
                          (static_cast<std::uint32_t>(p[2]) << 16) |
                          (static_cast<std::uint32_t>(p[3]) << 24);
      int v = static_cast<int>(raw);
      return v / 2147483648.0;
    }
    default:
      return 0.0;
  }
}

std::uint16_t readU16(const unsigned char* p) {
  return static_cast<std::uint16_t>(p[0]) |
         static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8);
}

std::uint32_t readU32(const unsigned char* p) {
  return static_cast<std::uint32_t>(p[0]) |
         (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) |
         (static_cast<std::uint32_t>(p[3]) << 24);
}

bool parseWavHeader(const std::string& path, WavFormat* fmt,
                    std::uint64_t* dataOffset, std::uint64_t* dataSize) {
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) return false;
  in.seekg(0, std::ios::end);
  const std::streamoff endPos = in.tellg();
  if (endPos < 12) return false;
  const std::uint64_t fileSize = static_cast<std::uint64_t>(endPos);
  in.seekg(0, std::ios::beg);
  unsigned char header[12] = {};
  in.read(reinterpret_cast<char*>(header), 12);
  if (std::memcmp(header, "RIFF", 4) != 0 ||
      std::memcmp(header + 8, "WAVE", 4) != 0) {
    return false;
  }
  std::uint64_t offset = 12;
  bool gotFmt = false;
  bool gotData = false;
  while (offset + 8 <= fileSize) {
    in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    unsigned char chunk[8] = {};
    in.read(reinterpret_cast<char*>(chunk), 8);
    const std::uint32_t size = readU32(chunk + 4);
    offset += 8;
    if (std::memcmp(chunk, "fmt ", 4) == 0 && size >= 16) {
      const std::size_t take = std::min<std::size_t>(size, 40);
      unsigned char body[40] = {};
      in.read(reinterpret_cast<char*>(body), static_cast<std::streamsize>(take));
      fmt->format = readU16(body);
      fmt->channels = readU16(body + 2);
      fmt->sampleRate = static_cast<int>(readU32(body + 4));
      fmt->blockAlign = readU16(body + 12);
      fmt->bitsPerSample = readU16(body + 14);
      if (fmt->format == 0xfffe && take >= 26) {
        fmt->format = readU16(body + 24);
      }
      gotFmt = true;
    } else if (std::memcmp(chunk, "data", 4) == 0) {
      *dataOffset = offset;
      *dataSize = (size == 0xFFFFFFFFu || offset + size > fileSize)
                      ? fileSize - offset
                      : size;
      gotData = true;
      break;
    }
    offset += size + (size & 1u);
  }
  return gotFmt && gotData && fmt->channels > 0 && fmt->sampleRate > 0;
}

aipy::Value makeResult(const std::vector<float>& peaks, long long durationMs,
                       int channels, int sampleRate) {
  aipy::Value::List peakList;
  peakList.reserve(peaks.size());
  for (float peak : peaks) {
    peakList.push_back(aipy::Value(static_cast<double>(peak)));
  }
  aipy::Value::List result;
  result.push_back(aipy::Value::list(std::move(peakList)));
  result.push_back(aipy::Value(static_cast<long long>(durationMs)));
  result.push_back(aipy::Value(static_cast<long long>(channels)));
  result.push_back(aipy::Value(static_cast<long long>(sampleRate)));
  return aipy::Value::list(std::move(result));
}

// WAV 每桶只读开头固定窗口，总 I/O 与文件长度无关，适合超大文件。
aipy::Value wavPeaks(const std::string& path, int buckets) {
  WavFormat fmt;
  std::uint64_t dataOffset = 0;
  std::uint64_t dataSize = 0;
  if (!parseWavHeader(path, &fmt, &dataOffset, &dataSize)) return aipy::Value();
  const int bytesPerSample = (fmt.bitsPerSample + 7) / 8;
  const int blockAlign =
      fmt.blockAlign > 0 ? fmt.blockAlign : fmt.channels * bytesPerSample;
  if (blockAlign <= 0 || fmt.bitsPerSample <= 0) return aipy::Value();
  if (fmt.format != 1 && fmt.format != 3) return aipy::Value();
  const std::uint64_t totalFrames = dataSize / static_cast<std::uint64_t>(blockAlign);
  if (totalFrames == 0) return aipy::Value();
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) return aipy::Value();
  std::vector<float> peaks(static_cast<std::size_t>(buckets), 0.0f);
  for (int b = 0; b < buckets; ++b) {
    const std::uint64_t start =
        static_cast<std::uint64_t>(b) * totalFrames /
        static_cast<std::uint64_t>(buckets);
    std::uint64_t next =
        (static_cast<std::uint64_t>(b + 1) * totalFrames) /
        static_cast<std::uint64_t>(buckets);
    if (next <= start) next = start + 1;
    if (next > totalFrames) next = totalFrames;
    const std::uint64_t window =
        std::min<std::uint64_t>(kBucketWindow, next - start);
    if (start >= totalFrames || window == 0) break;
    std::vector<unsigned char> buffer(
        static_cast<std::size_t>(window) * static_cast<std::size_t>(blockAlign));
    in.seekg(static_cast<std::streamoff>(
                 dataOffset +
                 start * static_cast<std::uint64_t>(blockAlign)),
             std::ios::beg);
    in.read(reinterpret_cast<char*>(buffer.data()),
            static_cast<std::streamsize>(buffer.size()));
    const std::size_t got = static_cast<std::size_t>(in.gcount());
    const std::size_t frames = got / static_cast<std::size_t>(blockAlign);
    float peak = 0.0f;
    for (std::size_t f = 0; f < frames; ++f) {
      const unsigned char* frame =
          buffer.data() + f * static_cast<std::size_t>(blockAlign);
      for (int c = 0; c < fmt.channels; ++c) {
        const unsigned char* sample =
            frame + static_cast<std::size_t>(c * bytesPerSample);
        const double value =
            std::fabs(decodeSample(sample, fmt.format, fmt.bitsPerSample));
        peak = std::max(peak, static_cast<float>(std::min(1.0, value)));
      }
    }
    peaks[static_cast<std::size_t>(b)] = peak;
  }
  const long long durationMs = static_cast<long long>(
      totalFrames * 1000ull / static_cast<std::uint64_t>(fmt.sampleRate));
  return makeResult(peaks, durationMs, fmt.channels, fmt.sampleRate);
}

// 裸 PCM：默认单通道 16kHz / 16bit 小端，按桶随机跳读，总 I/O 与文件长度无关。
aipy::Value pcmPeaks(const std::string& path, int buckets, int channels,
                     int sampleRate) {
  channels = std::clamp(channels, 1, 8);
  sampleRate = std::clamp(sampleRate, 1000, 384000);
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) return aipy::Value();
  in.seekg(0, std::ios::end);
  const std::streamoff endPos = in.tellg();
  if (endPos <= 0) return aipy::Value();
  const int blockAlign = channels * 2;
  const std::uint64_t totalFrames =
      static_cast<std::uint64_t>(endPos) / static_cast<std::uint64_t>(blockAlign);
  if (totalFrames == 0) return aipy::Value();
  std::vector<float> peaks(static_cast<std::size_t>(buckets), 0.0f);
  for (int b = 0; b < buckets; ++b) {
    const std::uint64_t start =
        static_cast<std::uint64_t>(b) * totalFrames /
        static_cast<std::uint64_t>(buckets);
    std::uint64_t next =
        (static_cast<std::uint64_t>(b + 1) * totalFrames) /
        static_cast<std::uint64_t>(buckets);
    if (next <= start) next = start + 1;
    if (next > totalFrames) next = totalFrames;
    const std::uint64_t window =
        std::min<std::uint64_t>(kBucketWindow, next - start);
    if (start >= totalFrames || window == 0) break;
    std::vector<unsigned char> buffer(
        static_cast<std::size_t>(window) * static_cast<std::size_t>(blockAlign));
    in.seekg(static_cast<std::streamoff>(
                 start * static_cast<std::uint64_t>(blockAlign)),
             std::ios::beg);
    in.read(reinterpret_cast<char*>(buffer.data()),
            static_cast<std::streamsize>(buffer.size()));
    const std::size_t got = static_cast<std::size_t>(in.gcount());
    const std::size_t frames = got / static_cast<std::size_t>(blockAlign);
    float peak = 0.0f;
    for (std::size_t f = 0; f < frames; ++f) {
      const unsigned char* frame =
          buffer.data() + f * static_cast<std::size_t>(blockAlign);
      for (int c = 0; c < channels; ++c) {
        const unsigned char* sample =
            frame + static_cast<std::size_t>(c * 2);
        int v = static_cast<int>(sample[0]) |
                (static_cast<int>(sample[1]) << 8);
        if (v & 0x8000) v |= ~0xFFFF;
        const float value = std::fabs(static_cast<float>(v)) / 32768.0f;
        peak = std::max(peak, std::min(1.0f, value));
      }
    }
    peaks[static_cast<std::size_t>(b)] = peak;
  }
  const long long durationMs = static_cast<long long>(
      totalFrames * 1000ull / static_cast<std::uint64_t>(sampleRate));
  return makeResult(peaks, durationMs, channels, sampleRate);
}

// 把裸 PCM 包成临时 WAV，供 MCI 播放；只播放时由后台线程调用。
aipy::Value pcmToWavImpl(const aipy::Value* args, int count) {
  if (count < 3) return aipy::Value();
  const std::string path = args[0].toString();
  int channels = std::clamp(static_cast<int>(args[1].toInt()), 1, 8);
  int sampleRate = std::clamp(static_cast<int>(args[2].toInt()), 1000, 384000);
  if (path.empty()) return aipy::Value();
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) return aipy::Value();
  in.seekg(0, std::ios::end);
  const std::streamoff endPos = in.tellg();
  if (endPos < 0) return aipy::Value();
  const std::uint64_t dataSize = static_cast<std::uint64_t>(endPos);
  in.seekg(0, std::ios::beg);

  wchar_t tempDir[MAX_PATH] = {};
  if (GetTempPathW(MAX_PATH, tempDir) == 0) return aipy::Value();
  std::wstring outPath;
  HANDLE out = INVALID_HANDLE_VALUE;
  const DWORD pid = GetCurrentProcessId();
  const unsigned long long stamp = GetTickCount64();
  for (int attempt = 0; attempt < 200; ++attempt) {
    outPath = std::wstring(tempDir) + L"agentclient_pcm_" +
              std::to_wstring(pid) + L"_" + std::to_wstring(stamp) + L"_" +
              std::to_wstring(attempt) + L".wav";
    out = CreateFileW(outPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                      FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (out != INVALID_HANDLE_VALUE) break;
  }
  if (out == INVALID_HANDLE_VALUE) return aipy::Value();

  const std::uint32_t data32 =
      dataSize > 0xFFFFFF00ull ? 0xFFFFFF00u
                               : static_cast<std::uint32_t>(dataSize);
  const std::uint32_t riffSize = 36u + data32;
  const std::uint32_t byteRate =
      static_cast<std::uint32_t>(sampleRate) *
      static_cast<std::uint32_t>(channels) * 2u;
  const std::uint16_t blockAlign =
      static_cast<std::uint16_t>(channels * 2);
  unsigned char header[44] = {};
  std::memcpy(header, "RIFF", 4);
  header[4] = static_cast<unsigned char>(riffSize & 0xFF);
  header[5] = static_cast<unsigned char>((riffSize >> 8) & 0xFF);
  header[6] = static_cast<unsigned char>((riffSize >> 16) & 0xFF);
  header[7] = static_cast<unsigned char>((riffSize >> 24) & 0xFF);
  std::memcpy(header + 8, "WAVEfmt ", 8);
  header[16] = 16;
  header[20] = 1;  // PCM
  header[22] = static_cast<unsigned char>(channels & 0xFF);
  header[24] = static_cast<unsigned char>(sampleRate & 0xFF);
  header[25] = static_cast<unsigned char>((sampleRate >> 8) & 0xFF);
  header[26] = static_cast<unsigned char>((sampleRate >> 16) & 0xFF);
  header[27] = static_cast<unsigned char>((sampleRate >> 24) & 0xFF);
  header[28] = static_cast<unsigned char>(byteRate & 0xFF);
  header[29] = static_cast<unsigned char>((byteRate >> 8) & 0xFF);
  header[30] = static_cast<unsigned char>((byteRate >> 16) & 0xFF);
  header[31] = static_cast<unsigned char>((byteRate >> 24) & 0xFF);
  header[32] = static_cast<unsigned char>(blockAlign & 0xFF);
  header[33] = static_cast<unsigned char>((blockAlign >> 8) & 0xFF);
  header[34] = 16;
  std::memcpy(header + 36, "data", 4);
  header[40] = static_cast<unsigned char>(data32 & 0xFF);
  header[41] = static_cast<unsigned char>((data32 >> 8) & 0xFF);
  header[42] = static_cast<unsigned char>((data32 >> 16) & 0xFF);
  header[43] = static_cast<unsigned char>((data32 >> 24) & 0xFF);

  DWORD written = 0;
  bool ok = WriteFile(out, header, 44, &written, nullptr) != 0 &&
            written == 44;
  std::vector<char> buffer(1024 * 1024);
  std::uint64_t remaining = data32;
  while (ok && remaining > 0) {
    const std::size_t chunk = static_cast<std::size_t>(
        std::min<std::uint64_t>(remaining, buffer.size()));
    in.read(buffer.data(), static_cast<std::streamsize>(chunk));
    const std::streamsize got = in.gcount();
    if (got <= 0) break;
    written = 0;
    if (WriteFile(out, buffer.data(), static_cast<DWORD>(got), &written,
                  nullptr) == 0 ||
        written != static_cast<DWORD>(got)) {
      ok = false;
      break;
    }
    remaining -= static_cast<std::uint64_t>(got);
  }
  CloseHandle(out);
  if (!ok) {
    DeleteFileW(outPath.c_str());
    return aipy::Value();
  }
  return aipy::Value(wideToUtf8(outPath));
}

std::wstring findFfmpeg() {
  wchar_t found[MAX_PATH] = {};
  if (SearchPathW(nullptr, L"ffmpeg.exe", nullptr, MAX_PATH, found, nullptr) > 0) {
    return found;
  }
  return L"ffmpeg.exe";
}

// 未知总长的流式峰值累加器：先按 0.25 秒滚动分桶，超限就对半合并，
// 结束时再等间距归并到固定桶数。每桶只扫描固定窗口，扫描量与总长无关。
class StreamPeaks {
 public:
  StreamPeaks(int outBuckets, int sampleRate)
      : outBuckets_(outBuckets),
        sampleRate_(sampleRate),
        bucketFrames_(std::max<std::int64_t>(1, sampleRate / 4)),
        hardCap_(static_cast<std::size_t>(outBuckets) * 12) {}

  void push(const std::int16_t* frames, std::size_t count) {
    if (count == 0) return;
    const std::int64_t g0 = framePos_;
    const std::int64_t g1 = g0 + static_cast<std::int64_t>(count);
    for (std::int64_t b = g0 / bucketFrames_;
         b * bucketFrames_ < g1; ++b) {
      const std::int64_t bucketStart = b * bucketFrames_;
      const std::int64_t scanStart = std::max(g0, bucketStart);
      const std::int64_t scanEnd =
          std::min(g1, bucketStart + kBucketWindow);
      if (scanEnd <= scanStart) continue;
      ensureBucket(b);
      float peak = peaks_[static_cast<std::size_t>(b)];
      for (std::int64_t f = scanStart; f < scanEnd; ++f) {
        const float value =
            std::fabs(static_cast<float>(frames[f - g0])) / 32768.0f;
        if (value > peak) peak = value;
      }
      peaks_[static_cast<std::size_t>(b)] = std::min(1.0f, peak);
    }
    framePos_ = g1;
    if (peaks_.size() > hardCap_) coalesce();
  }

  bool finish(std::vector<float>* out, long long* durationMs) {
    if (framePos_ <= 0) return false;
    out->assign(static_cast<std::size_t>(outBuckets_), 0.0f);
    const int count = static_cast<int>(peaks_.size());
    if (count > 0) {
      for (int i = 0; i < outBuckets_; ++i) {
        int start = static_cast<int>(
            static_cast<long long>(i) * count / outBuckets_);
        int end = static_cast<int>(
            static_cast<long long>(i + 1) * count / outBuckets_);
        if (end <= start) end = std::min(count, start + 1);
        if (start >= count) break;
        float peak = 0.0f;
        for (int k = start; k < end && k < count; ++k) {
          peak = std::max(peak, peaks_[static_cast<std::size_t>(k)]);
        }
        (*out)[static_cast<std::size_t>(i)] = peak;
      }
    }
    *durationMs = static_cast<long long>(
        framePos_ * 1000 / static_cast<std::int64_t>(sampleRate_));
    return true;
  }

 private:
  void ensureBucket(std::int64_t b) {
    if (static_cast<std::int64_t>(peaks_.size()) <= b) {
      peaks_.resize(static_cast<std::size_t>(b) + 1, 0.0f);
    }
  }

  void coalesce() {
    const std::size_t nextSize = (peaks_.size() + 1) / 2;
    std::vector<float> merged(nextSize, 0.0f);
    for (std::size_t i = 0; i < peaks_.size(); ++i) {
      const std::size_t j = i / 2;
      merged[j] = std::max(merged[j], peaks_[i]);
    }
    peaks_.swap(merged);
    bucketFrames_ *= 2;
  }

  int outBuckets_;
  int sampleRate_;
  std::int64_t bucketFrames_;
  std::size_t hardCap_;
  std::int64_t framePos_ = 0;
  std::vector<float> peaks_;
};

aipy::Value compressedPeaks(const std::string& path, int buckets) {
  const std::wstring source = utf8ToWide(path);
  if (source.empty()) return aipy::Value();
  const std::wstring ffmpeg = findFfmpeg();
  std::wstring command = L"\"" + ffmpeg + L"\" -v error -nostdin -i \"" +
                         source + L"\" -map 0:a:0 -ac 1 -ar " +
                         std::to_wstring(kDecodeRate) +
                         L" -f s16le pipe:1";
  std::vector<wchar_t> mutableCmd(command.begin(), command.end());
  mutableCmd.push_back(L'\0');

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;
  HANDLE readPipe = nullptr;
  HANDLE writePipe = nullptr;
  if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) return aipy::Value();
  SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
  HANDLE nulIn = CreateFileW(L"NUL", GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  HANDLE nulOut = CreateFileW(L"NUL", GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  startup.hStdInput = nulIn;
  startup.hStdOutput = writePipe;
  startup.hStdError = nulOut;
  PROCESS_INFORMATION process{};
  const BOOL launched = CreateProcessW(
      nullptr, mutableCmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
      nullptr, nullptr, &startup, &process);
  CloseHandle(writePipe);
  if (nulIn != INVALID_HANDLE_VALUE && nulIn != nullptr) CloseHandle(nulIn);
  if (nulOut != INVALID_HANDLE_VALUE && nulOut != nullptr) CloseHandle(nulOut);
  if (!launched) {
    CloseHandle(readPipe);
    return aipy::Value();
  }

  StreamPeaks acc(buckets, kDecodeRate);
  unsigned char buffer[16384];
  std::vector<unsigned char> pending;
  pending.reserve(32768);
  for (;;) {
    DWORD read = 0;
    if (ReadFile(readPipe, buffer, static_cast<DWORD>(sizeof(buffer)), &read,
                 nullptr) == 0 ||
        read == 0) {
      break;
    }
    pending.insert(pending.end(), buffer, buffer + read);
    const std::size_t samples = pending.size() / 2;
    if (samples == 0) continue;
    std::vector<std::int16_t> frames(samples);
    for (std::size_t i = 0; i < samples; ++i) {
      const std::uint16_t raw = static_cast<std::uint16_t>(pending[i * 2]) |
                                (static_cast<std::uint16_t>(pending[i * 2 + 1]) << 8);
      frames[i] = static_cast<std::int16_t>(raw);
    }
    acc.push(frames.data(), samples);
    pending.erase(pending.begin(), pending.begin() + samples * 2);
  }
  CloseHandle(readPipe);
  WaitForSingleObject(process.hProcess, INFINITE);
  DWORD exitCode = 1;
  GetExitCodeProcess(process.hProcess, &exitCode);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  if (exitCode != 0) return aipy::Value();

  std::vector<float> peaks;
  long long durationMs = 0;
  if (!acc.finish(&peaks, &durationMs)) return aipy::Value();
  return makeResult(peaks, durationMs, 0, 0);
}

std::mutex gCacheMutex;
std::map<std::string, aipy::Value> gCache;
std::deque<std::string> gCacheOrder;

std::string cacheKey(const std::string& path, int buckets, int pcmChannels,
                     int pcmSampleRate) {
  const std::wstring wide = utf8ToWide(path);
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (wide.empty() ||
      !GetFileAttributesExW(wide.c_str(), GetFileExInfoStandard, &data)) {
    return std::string();
  }
  const std::uint64_t size =
      (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) |
      static_cast<std::uint64_t>(data.nFileSizeLow);
  const std::uint64_t mtime =
      (static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
      static_cast<std::uint64_t>(data.ftLastWriteTime.dwLowDateTime);
  return path + "|" + std::to_string(size) + "|" + std::to_string(mtime) +
         "|" + std::to_string(buckets) + "|" +
         std::to_string(pcmChannels) + "|" + std::to_string(pcmSampleRate);
}

aipy::Value computeWaveform(const std::string& path, int buckets,
                            int pcmChannels, int pcmSampleRate) {
  std::string lower = path;
  for (char& ch : lower) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  const std::size_t slash = lower.find_last_of("/\\");
  const std::size_t dot = lower.find_last_of('.');
  const std::string ext =
      (dot != std::string::npos && (slash == std::string::npos || dot > slash))
          ? lower.substr(dot + 1)
          : std::string();
  if (ext == "pcm") {
    return pcmPeaks(path, buckets, pcmChannels, pcmSampleRate);
  }
  if (ext == "wav" || ext == "wave") {
    aipy::Value wav = wavPeaks(path, buckets);
    if (!wav.isNone()) return wav;
  }
  return compressedPeaks(path, buckets);
}

aipy::Value audioWaveformImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value();
  const std::string path = args[0].toString();
  if (path.empty()) return aipy::Value();
  int buckets = count >= 2 ? static_cast<int>(args[1].toInt()) : 2048;
  buckets = std::clamp(buckets, 64, 8192);
  int pcmChannels = count >= 3 && args[2].toInt() > 0
      ? static_cast<int>(args[2].toInt()) : 1;
  int pcmSampleRate = count >= 4 && args[3].toInt() > 0
      ? static_cast<int>(args[3].toInt()) : 16000;
  pcmChannels = std::clamp(pcmChannels, 1, 8);
  pcmSampleRate = std::clamp(pcmSampleRate, 1000, 384000);

  const std::string key =
      cacheKey(path, buckets, pcmChannels, pcmSampleRate);
  std::lock_guard<std::mutex> lock(gCacheMutex);
  if (!key.empty()) {
    auto it = gCache.find(key);
    if (it != gCache.end()) return it->second;
  }
  aipy::Value result =
      computeWaveform(path, buckets, pcmChannels, pcmSampleRate);
  if (!key.empty() && !result.isNone()) {
    if (gCache.size() >= kCacheLimit && !gCacheOrder.empty()) {
      gCache.erase(gCacheOrder.front());
      gCacheOrder.pop_front();
    }
    gCache[key] = result;
    gCacheOrder.push_back(key);
  }
  return result;
}

}  // namespace

AIPY_PYLIB_FUNCTION(agentui, audio_waveform, audioWaveformImpl);
AIPY_PYLIB_FUNCTION(agentui, pcm_to_wav, pcmToWavImpl);
