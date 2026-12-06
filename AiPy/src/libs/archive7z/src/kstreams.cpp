// 流对象与密码提供者的实现。
#include "kstreams.h"

#include "kutil.h"

namespace kcore {
namespace {

// 7-Zip 的 Seek 起点常量（STREAM_SEEK_*）与 Win32 的 FILE_* 一一对应。
DWORD SeekFromOrigin(z7::UInt32 origin) {
  switch (origin) {
    case 1:
      return FILE_CURRENT;
    case 2:
      return FILE_END;
    default:
      return FILE_BEGIN;
  }
}

}  // namespace

// ───────────────────────── 口令 ─────────────────────────

HRESULT PasswordProvider2::QueryInterface(REFIID riid, void** ppv) {
  if (ppv == nullptr) return E_POINTER;
  *ppv = nullptr;
  if (riid == IID_IUnknown || riid == z7::MakeIfaceGuid(5, 0x11)) {
    *ppv = static_cast<z7::ICryptoGetTextPassword2*>(this);
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

ULONG PasswordProvider2::Release() {
  const LONG n = --refs_;
  if (n == 0) delete this;
  return static_cast<ULONG>(n);
}

HRESULT PasswordProvider2::CryptoGetTextPassword2(z7::Int32* isDefined, BSTR* password) {
  if (password == nullptr) return E_POINTER;
  *password = nullptr;
  const std::wstring& pwd = src_->Get();
  if (pwd.empty()) {
    if (isDefined != nullptr) *isDefined = 0;
    return S_OK;
  }
  if (isDefined != nullptr) *isDefined = 1;
  *password = ::SysAllocString(pwd.c_str());
  return S_OK;
}

HRESULT PasswordProvider1::QueryInterface(REFIID riid, void** ppv) {
  if (ppv == nullptr) return E_POINTER;
  *ppv = nullptr;
  if (riid == IID_IUnknown || riid == z7::MakeIfaceGuid(5, 0x10)) {
    *ppv = static_cast<z7::IUnknown7*>(this);
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

ULONG PasswordProvider1::Release() {
  const LONG n = --refs_;
  if (n == 0) delete this;
  return static_cast<ULONG>(n);
}

HRESULT PasswordProvider1::CryptoGetTextPassword(BSTR* password) {
  if (password == nullptr) return E_POINTER;
  *password = nullptr;
  const std::wstring& pwd = src_->Get();
  if (pwd.empty()) return S_OK;
  *password = ::SysAllocString(pwd.c_str());
  return S_OK;
}

PasswordSource::PasswordSource(std::wstring initial)
    : pwd2_(new PasswordProvider2(&state_)), pwd1_(new PasswordProvider1(&state_)) {
  state_.password = std::move(initial);
}

PasswordSource::~PasswordSource() {
  pwd2_->Release();
  pwd1_->Release();
}

bool PasswordSource::QueryPasswordInterface(REFIID riid, void** ppv) {
  if (riid == z7::MakeIfaceGuid(5, 0x11)) {
    *ppv = static_cast<z7::ICryptoGetTextPassword2*>(pwd2_);
    pwd2_->AddRef();
    return true;
  }
  if (riid == z7::MakeIfaceGuid(5, 0x10)) {
    *ppv = static_cast<z7::IUnknown7*>(pwd1_);
    pwd1_->AddRef();
    return true;
  }
  return false;
}

// ───────────────────────── 输入流 ─────────────────────────

FileInStream::~FileInStream() { CloseHandleNow(); }

HRESULT FileInStream::QueryInterface(REFIID riid, void** ppv) {
  if (ppv == nullptr) return E_POINTER;
  *ppv = nullptr;
  // 第 3 组：流接口。7-Zip 会分别要 IInStream 与基类 ISequentialInStream，
  // 两个都得给，否则压缩端拿不到「能不能 Seek」的答案。
  if (riid == IID_IUnknown || riid == z7::MakeIfaceGuid(3, 0x03)) {
    *ppv = static_cast<z7::IInStream*>(this);
    AddRef();
    return S_OK;
  }
  if (riid == z7::MakeIfaceGuid(3, 0x01)) {
    *ppv = static_cast<z7::ISequentialInStream*>(this);
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

ULONG FileInStream::Release() {
  const LONG n = --refs_;
  if (n == 0) delete this;
  return static_cast<ULONG>(n);
}

HRESULT FileInStream::Read(void* data, z7::UInt32 size, z7::UInt32* processed) {
  if (processed != nullptr) *processed = 0;
  if (handle_ == INVALID_HANDLE_VALUE) return E_FAIL;
  DWORD read = 0;
  if (!::ReadFile(handle_, data, size, &read, nullptr)) return E_FAIL;
  if (processed != nullptr) *processed = read;
  // 必须始终返回 S_OK：7-Zip 把 S_FALSE 当作「流坏了」。读到 0 字节时它
  // 靠 *processed == 0 判断 EOF，而不是靠返回值。
  return S_OK;
}

HRESULT FileInStream::Seek(z7::Int64 offset, z7::UInt32 origin, z7::UInt64* newPos) {
  if (handle_ == INVALID_HANDLE_VALUE) return E_FAIL;
  LARGE_INTEGER distance;
  distance.QuadPart = offset;
  LARGE_INTEGER result;
  if (!::SetFilePointerEx(handle_, distance, &result, SeekFromOrigin(origin))) return E_FAIL;
  if (newPos != nullptr) *newPos = static_cast<z7::UInt64>(result.QuadPart);
  return S_OK;
}

void FileInStream::CloseHandleNow() {
  if (handle_ != INVALID_HANDLE_VALUE) {
    ::CloseHandle(handle_);
    handle_ = INVALID_HANDLE_VALUE;
  }
}

// ───────────────────────── 输出流 ─────────────────────────

FileOutStream::~FileOutStream() { CloseHandleNow(); }

HRESULT FileOutStream::QueryInterface(REFIID riid, void** ppv) {
  if (ppv == nullptr) return E_POINTER;
  *ppv = nullptr;
  if (riid == IID_IUnknown || riid == z7::MakeIfaceGuid(3, 0x04)) {
    *ppv = static_cast<z7::IOutStream*>(this);
    AddRef();
    return S_OK;
  }
  if (riid == z7::MakeIfaceGuid(3, 0x02)) {
    *ppv = static_cast<z7::ISequentialOutStream*>(this);
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

ULONG FileOutStream::Release() {
  const LONG n = --refs_;
  if (n == 0) delete this;
  return static_cast<ULONG>(n);
}

HRESULT FileOutStream::Write(const void* data, z7::UInt32 size, z7::UInt32* processed) {
  if (processed != nullptr) *processed = 0;
  if (handle_ == INVALID_HANDLE_VALUE) return S_FALSE;
  DWORD written = 0;
  if (!::WriteFile(handle_, data, size, &written, nullptr)) return E_FAIL;
  if (processed != nullptr) *processed = written;
  return written == size ? S_OK : E_FAIL;
}

HRESULT FileOutStream::Seek(z7::Int64 offset, z7::UInt32 origin, z7::UInt64* newPos) {
  if (handle_ == INVALID_HANDLE_VALUE) return E_FAIL;
  LARGE_INTEGER distance;
  distance.QuadPart = offset;
  LARGE_INTEGER result;
  if (!::SetFilePointerEx(handle_, distance, &result, SeekFromOrigin(origin))) return E_FAIL;
  if (newPos != nullptr) *newPos = static_cast<z7::UInt64>(result.QuadPart);
  return S_OK;
}

HRESULT FileOutStream::SetSize(z7::UInt64 newSize) {
  if (handle_ == INVALID_HANDLE_VALUE) return E_FAIL;
  // 先定位再截断：SetEndOfFile 截到当前位置。
  LARGE_INTEGER distance;
  distance.QuadPart = static_cast<LONGLONG>(newSize);
  if (!::SetFilePointerEx(handle_, distance, nullptr, FILE_BEGIN)) return E_FAIL;
  return ::SetEndOfFile(handle_) ? S_OK : E_FAIL;
}

void FileOutStream::CloseHandleNow() {
  if (handle_ != INVALID_HANDLE_VALUE) {
    ::CloseHandle(handle_);
    handle_ = INVALID_HANDLE_VALUE;
  }
}

z7::IInStream* OpenInStream(const std::wstring& path) {
  HANDLE handle =
      ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return nullptr;
  return new FileInStream(handle);
}

z7::IOutStream* OpenOutStream(const std::wstring& path) {
  HANDLE handle = ::CreateFileW(path.c_str(), GENERIC_WRITE | GENERIC_READ, 0, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return nullptr;
  return new FileOutStream(handle);
}

// ───────────────────────── 分卷 ─────────────────────────

std::wstring VolumePath(const std::wstring& basePath, int index) {
  wchar_t suffix[16] = {};
  ::swprintf_s(suffix, L".%03d", index);
  return basePath + suffix;
}

void RemoveVolumes(const std::wstring& basePath) {
  // 卷号不设上限：旧包可能有任意多个，逐个试到连续两次不存在为止。
  int misses = 0;
  for (int i = 1; misses < 2 && i < 100000; ++i) {
    const std::wstring path = VolumePath(basePath, i);
    if (kutil::PathExists(path)) {
      kutil::DeleteFile(path);
      misses = 0;
    } else {
      ++misses;
    }
  }
}

std::vector<std::wstring> CollectVolumes(const std::wstring& filePath) {
  std::vector<std::wstring> out;
  const std::wstring ext = kutil::FileExtension(filePath);
  std::wstring base;
  int start = 0;
  // 传进来的是首卷（xxx.001）时从 1 数起；否则探测 base.001 是否存在。
  if (ext.size() == 4 && ext[1] == L'0' && ext[2] == L'0') {
    base = filePath.substr(0, filePath.size() - 4);
    start = 1;
  } else {
    base = filePath;
    if (!kutil::PathExists(VolumePath(base, 1))) {
      out.push_back(filePath);
      return out;
    }
    start = 1;
  }
  int misses = 0;
  for (int i = start; misses < 2 && i < 100000; ++i) {
    const std::wstring path = VolumePath(base, i);
    if (kutil::PathExists(path)) {
      out.push_back(path);
      misses = 0;
    } else {
      ++misses;
    }
  }
  return out;
}

SplitOutStream::SplitOutStream(std::wstring basePath, uint64_t volumeSize)
    : basePath_(std::move(basePath)), volumeSize_(volumeSize) {}

SplitOutStream::~SplitOutStream() { CloseAll(); }

HRESULT SplitOutStream::QueryInterface(REFIID riid, void** ppv) {
  if (ppv == nullptr) return E_POINTER;
  *ppv = nullptr;
  if (riid == IID_IUnknown || riid == z7::MakeIfaceGuid(3, 0x04)) {
    *ppv = static_cast<z7::IOutStream*>(this);
    AddRef();
    return S_OK;
  }
  if (riid == z7::MakeIfaceGuid(3, 0x02)) {
    *ppv = static_cast<z7::ISequentialOutStream*>(this);
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

ULONG SplitOutStream::Release() {
  const LONG n = --refs_;
  if (n == 0) delete this;
  return static_cast<ULONG>(n);
}

HANDLE SplitOutStream::VolumeAt(int index) {
  if (index < 0) return INVALID_HANDLE_VALUE;
  while (static_cast<int>(volumes_.size()) <= index) {
    const int next = static_cast<int>(volumes_.size());
    const std::wstring path = VolumePath(basePath_, next + 1);
    HANDLE handle = ::CreateFileW(path.c_str(), GENERIC_WRITE | GENERIC_READ, 0, nullptr,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return INVALID_HANDLE_VALUE;
    volumes_.push_back(handle);
  }
  return volumes_[static_cast<size_t>(index)];
}

void SplitOutStream::DropAfter(int index) {
  // 从尾部删：先关句柄再删文件，否则 Windows 上删不掉。
  while (static_cast<int>(volumes_.size()) > index + 1) {
    const int next = static_cast<int>(volumes_.size());
    ::CloseHandle(volumes_.back());
    volumes_.pop_back();
    kutil::DeleteFile(VolumePath(basePath_, next));
  }
}

void SplitOutStream::CloseAll() {
  for (HANDLE handle : volumes_) {
    if (handle != INVALID_HANDLE_VALUE) ::CloseHandle(handle);
  }
  volumes_.clear();
}

HRESULT SplitOutStream::Write(const void* data, z7::UInt32 size, z7::UInt32* processed) {
  if (processed != nullptr) *processed = 0;
  const auto* bytes = static_cast<const char*>(data);
  z7::UInt32 written = 0;

  while (written < size) {
    const int index = static_cast<int>(pos_ / volumeSize_);
    HANDLE handle = VolumeAt(index);
    if (handle == INVALID_HANDLE_VALUE) return E_FAIL;

    // 单次写入不跨卷：只写到当前卷末尾，下一轮换卷。
    const uint64_t offsetInVolume = pos_ % volumeSize_;
    const uint64_t room = volumeSize_ - offsetInVolume;
    const uint64_t chunk = std::min<uint64_t>(room, size - written);

    LARGE_INTEGER distance;
    distance.QuadPart = static_cast<LONGLONG>(offsetInVolume);
    if (!::SetFilePointerEx(handle, distance, nullptr, FILE_BEGIN)) return E_FAIL;

    DWORD put = 0;
    if (!::WriteFile(handle, bytes + written, static_cast<DWORD>(chunk), &put, nullptr)) {
      return E_FAIL;
    }
    if (put == 0) return E_FAIL;
    written += put;
    pos_ += put;
    if (pos_ > total_) total_ = pos_;
  }

  if (processed != nullptr) *processed = written;
  return S_OK;
}

HRESULT SplitOutStream::Seek(z7::Int64 offset, z7::UInt32 origin, z7::UInt64* newPos) {
  int64_t target = 0;
  if (origin == 0) {
    target = offset;
  } else if (origin == 1) {
    target = static_cast<int64_t>(pos_) + offset;
  } else if (origin == 2) {
    target = static_cast<int64_t>(total_) + offset;
  } else {
    return E_INVALIDARG;
  }
  if (target < 0) return E_INVALIDARG;

  // 只移动逻辑位置：7-Zip 会先跳到很靠后才回头填内容（zip 的中央目录），
  // 真正落盘仍由 Write 触发并按需补齐中间卷。
  pos_ = static_cast<uint64_t>(target);
  if (pos_ > total_) total_ = pos_;
  if (newPos != nullptr) *newPos = pos_;
  return S_OK;
}

HRESULT SplitOutStream::SetSize(z7::UInt64 newSize) {
  total_ = newSize;
  if (pos_ > newSize) pos_ = newSize;

  const int keep = static_cast<int>((newSize + volumeSize_ - 1) / volumeSize_);
  DropAfter(keep - 1);
  if (keep <= 0) return S_OK;

  HANDLE last = VolumeAt(keep - 1);
  if (last == INVALID_HANDLE_VALUE) return E_FAIL;
  // 末卷长度由虚拟总长决定，多出来的部分截掉。
  const uint64_t lastSize = newSize - static_cast<uint64_t>(keep - 1) * volumeSize_;
  LARGE_INTEGER distance;
  distance.QuadPart = static_cast<LONGLONG>(lastSize);
  if (!::SetFilePointerEx(last, distance, nullptr, FILE_BEGIN)) return E_FAIL;
  return ::SetEndOfFile(last) ? S_OK : E_FAIL;
}

MultiVolumeInStream::MultiVolumeInStream(std::vector<HANDLE> handles,
                                         std::vector<uint64_t> sizes)
    : handles_(std::move(handles)), sizes_(std::move(sizes)) {
  starts_.reserve(sizes_.size());
  for (uint64_t size : sizes_) {
    starts_.push_back(total_);
    total_ += size;
  }
}

MultiVolumeInStream::~MultiVolumeInStream() {
  for (HANDLE handle : handles_) {
    if (handle != INVALID_HANDLE_VALUE) ::CloseHandle(handle);
  }
}

HRESULT MultiVolumeInStream::QueryInterface(REFIID riid, void** ppv) {
  if (ppv == nullptr) return E_POINTER;
  *ppv = nullptr;
  if (riid == IID_IUnknown || riid == z7::MakeIfaceGuid(3, 0x03)) {
    *ppv = static_cast<z7::IInStream*>(this);
    AddRef();
    return S_OK;
  }
  if (riid == z7::MakeIfaceGuid(3, 0x01)) {
    *ppv = static_cast<z7::ISequentialInStream*>(this);
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

ULONG MultiVolumeInStream::Release() {
  const LONG n = --refs_;
  if (n == 0) delete this;
  return static_cast<ULONG>(n);
}

HRESULT MultiVolumeInStream::Read(void* data, z7::UInt32 size, z7::UInt32* processed) {
  if (processed != nullptr) *processed = 0;
  if (pos_ >= total_) return S_FALSE;

  auto* bytes = static_cast<char*>(data);
  z7::UInt32 done = 0;
  while (done < size && pos_ < total_) {
    // 定位到 pos_ 落在哪一卷、卷内偏移多少。
    size_t index = 0;
    while (index + 1 < starts_.size() && pos_ >= starts_[index + 1]) ++index;
    const uint64_t offsetInVolume = pos_ - starts_[index];
    const uint64_t roomInVolume = sizes_[index] - offsetInVolume;
    const z7::UInt32 chunk =
        static_cast<z7::UInt32>(std::min<uint64_t>(roomInVolume, size - done));

    if (chunk == 0) break;
    LARGE_INTEGER distance;
    distance.QuadPart = static_cast<LONGLONG>(offsetInVolume);
    if (!::SetFilePointerEx(handles_[index], distance, nullptr, FILE_BEGIN)) return E_FAIL;

    DWORD read = 0;
    if (!::ReadFile(handles_[index], bytes + done, chunk, &read, nullptr)) return E_FAIL;
    if (read == 0) break;
    done += read;
    pos_ += read;
  }
  if (processed != nullptr) *processed = done;
  return S_OK;
}

HRESULT MultiVolumeInStream::Seek(z7::Int64 offset, z7::UInt32 origin, z7::UInt64* newPos) {
  int64_t base = 0;
  if (origin == 1) {
    base = static_cast<int64_t>(pos_);
  } else if (origin == 2) {
    base = static_cast<int64_t>(total_);
  }
  int64_t target = base + offset;
  if (target < 0) target = 0;
  pos_ = static_cast<uint64_t>(target);
  if (newPos != nullptr) *newPos = pos_;
  return S_OK;
}

}  // namespace kcore
