// 内核主体：打开 / 枚举 / 解压会话 / 压缩会话，以及 C ABI 导出。
//
// ── 为什么解压与压缩是「后台线程 + 会话」 ──
//
// 7-Zip 的处理是同步的，一次调用要跑完整个包。若在调用方线程里跑，界面就
// 冻结，进度条与「取消」按钮都点不动——而那正是本项目要的东西。
//
// 所以会话自带一个工作线程：`step` 只读快照（已处理字节、当前条目）并
// 返回「还在跑 / 完成 / 失败 / 取消」，调用方每帧问一次。取消只是置一个
// 原子标志，7-Zip 的进度回调看到它就返回 E_ABORT。
//
// ── 为什么错误统一进一个静态缓冲 ──
//
// 跨模块返回 `char*` 要求两边约定「谁分配、谁释放」，两个 CRT 时那是最
// 危险的一步。这里所有失败只置一条消息，`aizip_error()` 把它交出去，调用
// 方不释放——生命周期到下一次内核调用为止。
#include "aipy/archive7z/kernel.h"

#include "kstreams.h"
#include "kutil.h"
#include "z7api.h"

#include <atomic>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr wchar_t kVersion[] = L"1.0.0";

// 每线程一份：脚本可能起线程并行压缩，一条共享消息会让 A 的失败盖住 B 的。
thread_local std::wstring g_error;

void SetError(const std::wstring& message) { g_error = message; }
void ClearError() { g_error.clear(); }

int64_t FileTimeToUnixMillis(const FILETIME& ft) {
  ULARGE_INTEGER value{};
  value.LowPart = ft.dwLowDateTime;
  value.HighPart = ft.dwHighDateTime;
  constexpr uint64_t kEpochDiff = 116444736000000000ULL;
  if (value.QuadPart <= kEpochDiff) return 0;
  return static_cast<int64_t>((value.QuadPart - kEpochDiff) / 10000ULL);
}

FILETIME UnixMillisToFileTime(int64_t millis) {
  FILETIME ft{};
  if (millis <= 0) return ft;
  constexpr uint64_t kEpochDiff = 116444736000000000ULL;
  ULARGE_INTEGER value{};
  value.QuadPart = static_cast<uint64_t>(millis) * 10000ULL + kEpochDiff;
  ft.dwLowDateTime = value.LowPart;
  ft.dwHighDateTime = value.HighPart;
  return ft;
}

// ── 属性读取 ──

std::wstring GetStringProp(z7::IInArchive* archive, uint32_t index, z7::PropId propId) {
  PROPVARIANT value;
  ::PropVariantInit(&value);
  std::wstring out;
  if (archive->GetProperty(index, propId, &value) == S_OK) {
    if (value.vt == VT_BSTR && value.bstrVal != nullptr) out = value.bstrVal;
  }
  ::PropVariantClear(&value);
  return out;
}

bool GetBoolProp(z7::IInArchive* archive, uint32_t index, z7::PropId propId) {
  PROPVARIANT value;
  ::PropVariantInit(&value);
  bool out = false;
  if (archive->GetProperty(index, propId, &value) == S_OK) {
    if (value.vt == VT_BOOL) out = value.boolVal != VARIANT_FALSE;
  }
  ::PropVariantClear(&value);
  return out;
}

bool GetUInt64Prop(z7::IInArchive* archive, uint32_t index, z7::PropId propId, uint64_t* out) {
  PROPVARIANT value;
  ::PropVariantInit(&value);
  bool ok = false;
  if (archive->GetProperty(index, propId, &value) == S_OK) {
    if (value.vt == VT_UI8) {
      *out = value.uhVal.QuadPart;
      ok = true;
    } else if (value.vt == VT_UI4) {
      *out = value.ulVal;
      ok = true;
    }
  }
  ::PropVariantClear(&value);
  return ok;
}

bool GetMTimeProp(z7::IInArchive* archive, uint32_t index, int64_t* outMillis) {
  PROPVARIANT value;
  ::PropVariantInit(&value);
  bool ok = false;
  if (archive->GetProperty(index, z7::kpidMTime, &value) == S_OK) {
    if (value.vt == VT_FILETIME) {
      *outMillis = FileTimeToUnixMillis(value.filetime);
      ok = *outMillis > 0;
    }
  }
  ::PropVariantClear(&value);
  return ok;
}

// 进度快照：工作线程写、调用方线程读，必须过锁。
struct Snapshot {
  uint64_t done = 0;
  uint64_t total = 0;
  std::wstring current;
};

constexpr int32_t kOpWrongPassword = 9;
constexpr uint32_t kNoIndex = 0xFFFFFFFFu;

}  // namespace

// ───────────────────────── 打开的压缩包 ─────────────────────────

struct ArchiveHandle {
  z7::IInArchive* archive = nullptr;
  z7::IInStream* stream = nullptr;
  GUID handlerClsid = {};
  bool hasHandlerClsid = false;
  bool passwordRequested = false;
  std::wstring password;

  struct Entry {
    std::wstring path;
    std::wstring method;
    bool isDir = false;
    bool encrypted = false;
    uint64_t size = 0;
    uint64_t packSize = 0;
    uint32_t crc = 0;
    bool hasCrc = false;
    int64_t modifiedMillis = 0;
    bool hasMtime = false;
  };
  std::vector<Entry> entries;

  ~ArchiveHandle() { Release(); }

  void Release() {
    if (archive != nullptr) {
      archive->Close();
      archive->Release();
      archive = nullptr;
    }
    if (stream != nullptr) {
      stream->Release();
      stream = nullptr;
    }
    entries.clear();
  }
};

namespace {

// ───────── 未标记代码页的条目名：UTF-8 Beta 模式的补救 ─────────
//
// ZIP 只在「名字确实是 UTF-8」时才置 flag 0x800。没置标志的名字，7-Zip 按
// CP_OEMCP 解释。Windows 一旦打开「Beta: 使用 Unicode UTF-8 提供全球语言
// 支持」，CP_OEMCP 就变成 65001——于是 GBK 名字被当成 UTF-8 解，非法字节
// 全部退化成 U+FFFD（用户看到的乱码）。关掉该选项的机器上 CP_OEMCP 是 936，
// 同一份包是正常的。
//
// 不能一律改成 936：那样「资源管理器在 UTF-8 模式下压出来的包」（UTF-8
// 字节、同样没有标志）反而会坏。所以先按默认解一遍，**出现 U+FFFD 才说明
// 默认代码页是错的**，那时再按 locale 的原生 ANSI 代码页重解一次，取坏字符
// 更少的那次。普通机器（CP_OEMCP 本来就是 936）候选为空，行为一点不变。
constexpr wchar_t kNameReplacement = 0xFFFD;

int CountBadNameChars(const std::vector<ArchiveHandle::Entry>& entries) {
  int bad = 0;
  for (const auto& entry : entries) {
    for (wchar_t ch : entry.path) {
      if (ch == kNameReplacement) ++bad;
    }
  }
  return bad;
}

// locale 原生 ANSI 代码页。读注册表数值或 GetACP 都不行：UTF-8 Beta 模式
// 下后者已经被改成 65001，而这里要的正是「没开 Beta 时它该是什么」。
UINT NativeAnsiCodePage() {
  wchar_t buffer[16] = {};
  const int written =
      ::GetLocaleInfoW(LOCALE_USER_DEFAULT, LOCALE_IDEFAULTANSICODEPAGE, buffer, 16);
  if (written <= 0) return 0;
  return static_cast<UINT>(::wcstoul(buffer, nullptr, 10));
}

z7::ISetProperties* QuerySetProperties(z7::IInArchive* archive) {
  z7::ISetProperties* props = nullptr;
  if (archive->QueryInterface(z7::kIidISetProperties,
                              reinterpret_cast<void**>(&props)) != S_OK) {
    return nullptr;
  }
  return props;
}

bool ForceNameCodePage(z7::IInArchive* archive, UINT codePage) {
  z7::ISetProperties* props = QuerySetProperties(archive);
  if (props == nullptr) return false;
  const wchar_t* names[1] = {L"cp"};
  PROPVARIANT value;
  ::PropVariantInit(&value);
  value.vt = VT_UI4;
  value.ulVal = codePage;
  const HRESULT hr = props->SetProperties(names, &value, 1);
  ::PropVariantClear(&value);
  props->Release();
  return hr == S_OK;
}

// 传空属性表即「回到默认」：ZipHandler 的 SetProperties 会先 InitMethodProps()
// 把 _forceCodePage 清回 false，再因为 numProps == 0 直接返回。
void ResetNameCodePage(z7::IInArchive* archive) {
  z7::ISetProperties* props = QuerySetProperties(archive);
  if (props == nullptr) return;
  props->SetProperties(nullptr, nullptr, 0);
  props->Release();
}

// 枚举全部条目，返回名字里 U+FFFD 的个数（0 表示这份代码页看起来是对的）。
int ReadEntries(z7::IInArchive* opened, const std::wstring& fallbackName,
                std::vector<ArchiveHandle::Entry>* out) {
  out->clear();
  uint32_t count = 0;
  if (opened->GetNumberOfItems(&count) != S_OK) return -1;
  out->reserve(count);
  for (uint32_t i = 0; i < count; ++i) {
    ArchiveHandle::Entry entry;
    entry.path = GetStringProp(opened, i, z7::kpidPath);
    if (entry.path.empty()) entry.path = GetStringProp(opened, i, z7::kpidName);
    if (entry.path.empty() && !fallbackName.empty()) entry.path = fallbackName;
    if (entry.path.empty()) continue;
    entry.isDir = GetBoolProp(opened, i, z7::kpidIsDir);
    entry.encrypted = GetBoolProp(opened, i, z7::kpidEncrypted);
    GetUInt64Prop(opened, i, z7::kpidSize, &entry.size);
    GetUInt64Prop(opened, i, z7::kpidPackSize, &entry.packSize);
    entry.hasMtime = GetMTimeProp(opened, i, &entry.modifiedMillis);
    entry.method = GetStringProp(opened, i, z7::kpidMethod);
    uint64_t crc = 0;
    if (GetUInt64Prop(opened, i, z7::kpidCRC, &crc)) {
      entry.crc = static_cast<uint32_t>(crc);
      entry.hasCrc = true;
    }
    out->push_back(std::move(entry));
  }
  return CountBadNameChars(*out);
}

// 打开阶段的回调：只为让 7z 的头部加密能要口令。
class OpenCallback final : public z7::IArchiveOpenCallback {
 public:
  explicit OpenCallback(kcore::PasswordSource* pwd) : pwd_(pwd) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (ppv == nullptr) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == z7::MakeIfaceGuid(6, 0x10) ||
        riid == z7::MakeIfaceGuid(0, 0x05)) {
      *ppv = static_cast<z7::IArchiveOpenCallback*>(this);
      AddRef();
      return S_OK;
    }
    if (pwd_ != nullptr && pwd_->QueryPasswordInterface(riid, ppv)) return S_OK;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(++refs_); }
  ULONG STDMETHODCALLTYPE Release() override {
    const LONG n = --refs_;
    if (n == 0) delete this;
    return static_cast<ULONG>(n);
  }
  HRESULT STDMETHODCALLTYPE SetTotal(const z7::UInt64*, const z7::UInt64*) override {
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetCompleted(const z7::UInt64*, const z7::UInt64*) override {
    return S_OK;
  }

 private:
  kcore::PasswordSource* pwd_;
  LONG refs_ = 1;
};

}  // namespace

// ───────────────────────── 解压会话 ─────────────────────────

class ExtractSession {
 public:
  ExtractSession() = default;
  ~ExtractSession();

  bool Begin(ArchiveHandle* owner, const std::wstring& targetDir,
             const std::vector<uint32_t>& indices, const std::wstring& password);
  int Step(uint64_t* outDone, uint64_t* outTotal, const wchar_t** outCurrent);
  void Cancel();
  void SetOverwritePolicy(int policy);
  int Skipped() const { return skipped_; }
  bool WrongPassword() const { return wrongPassword_ > 0; }

 private:
  class Callback;
  void Run();
  int Finish();
  void ResetCurrent();

  ArchiveHandle* owner_ = nullptr;
  std::wstring targetDir_;
  std::vector<uint32_t> indices_;
  kcore::PasswordSource* password_ = nullptr;
  Callback* callback_ = nullptr;
  std::thread worker_;

  std::atomic<bool> cancelRequested_{false};
  std::atomic<bool> running_{false};
  std::atomic<int> overwritePolicy_{0};
  bool started_ = false;
  bool finished_ = false;
  int status_ = 1;

  mutable std::mutex mutex_;  // 保护 snapshot_
  Snapshot snapshot_;

  int skipped_ = 0;
  int errorCount_ = 0;
  int wrongPassword_ = 0;
  int encryptedFailed_ = 0;
  HRESULT result_ = E_PENDING;

  // 工作线程里 SetError 写不到调用方的 thread_local，所以会话自带一份，
  // 由 Step 在调用方线程上转出去。
  std::wstring error_;

  std::wstring currentTarget_;
  const ArchiveHandle::Entry* currentEntry_ = nullptr;
  z7::IOutStream* outStream_ = nullptr;
  // GetStream 记下的当前条目下标（含测试模式那条路径），SetOperationResult 用。
  uint32_t activeIndex_ = 0xFFFFFFFFu;
};

// 回调满足 7-Zip 的 COM 生命周期（AddRef/Release 由内核调），会话对象由
// 外层持有。两者分开，谁析构谁就清楚了。
class ExtractSession::Callback final : public z7::IArchiveExtractCallback {
 public:
  explicit Callback(ExtractSession* session) : session_(session) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (ppv == nullptr) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == z7::MakeIfaceGuid(6, 0x20) ||
        riid == z7::MakeIfaceGuid(0, 0x05)) {
      *ppv = static_cast<z7::IArchiveExtractCallback*>(this);
      AddRef();
      return S_OK;
    }
    if (session_->password_ != nullptr &&
        session_->password_->QueryPasswordInterface(riid, ppv)) {
      return S_OK;
    }
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(++refs_); }
  ULONG STDMETHODCALLTYPE Release() override {
    const LONG n = --refs_;
    if (n == 0) delete this;
    return static_cast<ULONG>(n);
  }

  HRESULT STDMETHODCALLTYPE SetTotal(z7::UInt64 total) override {
    if (total > 0) {
      std::lock_guard<std::mutex> lock(session_->mutex_);
      session_->snapshot_.total = total;
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE SetCompleted(const z7::UInt64* complete) override {
    if (session_->cancelRequested_) return E_ABORT;
    // 多卷、自解压会分趟从 0 重计，只保留最大值防进度倒退。
    if (complete != nullptr) {
      std::lock_guard<std::mutex> lock(session_->mutex_);
      if (*complete > session_->snapshot_.done) session_->snapshot_.done = *complete;
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE GetStream(z7::UInt32 index, z7::ISequentialOutStream** outStream,
                                      z7::Int32 askMode) override;
  HRESULT STDMETHODCALLTYPE PrepareOperation(z7::Int32) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE SetOperationResult(z7::Int32 result) override;

 private:
  ExtractSession* session_;
  LONG refs_ = 1;
};

void ExtractSession::ResetCurrent() {
  if (outStream_ != nullptr) {
    outStream_->Release();
    outStream_ = nullptr;
  }
  currentTarget_.clear();
  currentEntry_ = nullptr;
}

HRESULT ExtractSession::Callback::GetStream(z7::UInt32 index,
                                            z7::ISequentialOutStream** outStream,
                                            z7::Int32 askMode) {
  if (session_->cancelRequested_) return E_ABORT;
  if (outStream == nullptr) return E_POINTER;
  *outStream = nullptr;
  if (index >= session_->owner_->entries.size()) return E_FAIL;

  // 先记下标再判 askMode：数据坏掉时内核会改用「只测试不落地」（askMode
  // 非 0），那条路径也要认出是哪个条目，才能判断「加密条目全失败 = 口令错」。
  session_->activeIndex_ = index;
  if (askMode != 0) return S_OK;

  const ArchiveHandle::Entry& entry = session_->owner_->entries[index];

  std::wstring rel = entry.path;
  for (auto& c : rel) {
    if (c == L'/') c = L'\\';
  }
  while (!rel.empty() && rel.front() == L'\\') rel.erase(rel.begin());
  if (rel.empty() || rel.find(L"..") != std::wstring::npos) return E_FAIL;

  {
    std::lock_guard<std::mutex> lock(session_->mutex_);
    session_->snapshot_.current = entry.path;
  }
  const std::wstring target = kutil::JoinPath(session_->targetDir_, rel);

  if (entry.isDir) {
    kutil::EnsureDirectory(target);
    return S_OK;
  }

  kutil::EnsureDirectory(kutil::DirName(target));

  if (kutil::PathExists(target) && session_->overwritePolicy_ == 2) {
    ++session_->skipped_;
    return S_OK;
  }
  if (kutil::PathExists(target) && session_->overwritePolicy_ == 0) {
    // 默认直接覆盖：调用方要么事先问过用户，要么就是导出时的重打包。
    kutil::DeleteFile(target);
  }

  z7::IOutStream* stream = kcore::OpenOutStream(target);
  if (stream == nullptr) {
    ++session_->skipped_;
    return S_OK;
  }
  session_->outStream_ = stream;
  session_->currentTarget_ = target;
  session_->currentEntry_ = &entry;
  *outStream = static_cast<z7::ISequentialOutStream*>(stream);
  stream->AddRef();
  return S_OK;
}

HRESULT ExtractSession::Callback::SetOperationResult(z7::Int32 result) {
  // 每个条目结束立刻关写入流，否则最后一个文件的句柄会一直占着。
  if (session_->outStream_ != nullptr) {
    session_->outStream_->Release();
    session_->outStream_ = nullptr;
  }

  if (result == 0 && session_->currentEntry_ != nullptr && session_->currentEntry_->hasMtime &&
      !session_->currentTarget_.empty()) {
    const FILETIME ft = UnixMillisToFileTime(session_->currentEntry_->modifiedMillis);
    HANDLE handle = ::CreateFileW(session_->currentTarget_.c_str(), FILE_WRITE_ATTRIBUTES,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
      ::SetFileTime(handle, nullptr, nullptr, &ft);
      ::CloseHandle(handle);
    }
  }

  if (result != 0) {
    ++session_->errorCount_;
    // 口令错与数据坏都落到错误条目上，只有前者该提示重新输密码。
    if (result == kOpWrongPassword) ++session_->wrongPassword_;
    // 加密条目解不出来是「口令可能不对」的唯一线索：7z 的 AES 不给专门的
    // 错误码，只在 SetOperationResult 报通用失败。
    if (session_->activeIndex_ < session_->owner_->entries.size() &&
        session_->owner_->entries[session_->activeIndex_].encrypted) {
      ++session_->encryptedFailed_;
    }
  }
  session_->activeIndex_ = kNoIndex;
  session_->ResetCurrent();
  return S_OK;
}

bool ExtractSession::Begin(ArchiveHandle* owner, const std::wstring& targetDir,
                           const std::vector<uint32_t>& indices, const std::wstring& password) {
  owner_ = owner;
  targetDir_ = targetDir;
  indices_ = indices;
  if (!kutil::EnsureDirectory(targetDir_)) {
    SetError(L"无法创建目标目录");
    return false;
  }
  password_ = new kcore::PasswordSource(password);
  callback_ = new Callback(this);
  callback_->AddRef();
  return true;
}

void ExtractSession::Run() {
  HRESULT hr;
  if (indices_.empty()) {
    hr = owner_->archive->Extract(nullptr, 0xFFFFFFFF, 0, callback_);
  } else {
    hr = owner_->archive->Extract(indices_.data(), static_cast<uint32_t>(indices_.size()), 0,
                                  callback_);
  }
  result_ = hr;
  running_ = false;
}

int ExtractSession::Finish() {
  // 7z 的 AES 不给「口令错」结果码，只表现为 CRC 失败。选中加密条目全失败
  // 就推断成口令不对——与 zip 一条口径。
  if (wrongPassword_ == 0) {
    int encryptedSelected = 0;
    if (indices_.empty()) {
      for (const auto& entry : owner_->entries) {
        if (entry.encrypted && !entry.isDir) ++encryptedSelected;
      }
    } else {
      for (uint32_t i : indices_) {
        if (i < owner_->entries.size() && owner_->entries[i].encrypted &&
            !owner_->entries[i].isDir) {
          ++encryptedSelected;
        }
      }
    }
    if (encryptedSelected > 0 && encryptedFailed_ >= encryptedSelected) {
      wrongPassword_ = encryptedFailed_;
    }
  }

  if (cancelRequested_) {
    return -2;
  }
  if (wrongPassword_ > 0) {
    error_ = L"密码错误，请重试";
    return -1;
  }
  if (result_ != S_OK) {
    error_ = errorCount_ > 0 ? L"解压过程中出现错误" : L"解压失败（密码错误或数据损坏）";
    return -1;
  }
  if (errorCount_ > 0) {
    error_ = L"部分文件解压失败";
    return -1;
  }
  return 0;
}

int ExtractSession::Step(uint64_t* outDone, uint64_t* outTotal, const wchar_t** outCurrent) {
  if (!started_) {
    started_ = true;
    // 先置位再起线程：反过来的话 Step 会在工作线程跑起来之前读到一个
    // 假的「已结束」，然后 join 把界面卡住。
    running_ = true;
    worker_ = std::thread(&ExtractSession::Run, this);
  }

  if (!running_ && !finished_) {
    if (worker_.joinable()) worker_.join();
    finished_ = true;
    status_ = Finish();
  }

  // 快照里的字符串交出去之后工作线程还会改它，所以复制到本线程的槽里再返回。
  // 这个槽在调用方线程上，下次 step 之前一直有效。
  static thread_local std::wstring currentSlot;
  uint64_t done = 0;
  uint64_t total = 0;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    done = snapshot_.done;
    total = snapshot_.total;
    currentSlot = snapshot_.current;
  }
  if (outDone != nullptr) *outDone = done;
  if (outTotal != nullptr) *outTotal = total;
  if (outCurrent != nullptr) *outCurrent = currentSlot.empty() ? nullptr : currentSlot.c_str();

  if (!finished_) return 1;

  // 失败消息在工作线程里产生，在这里（调用方线程）转出去。
  if (!error_.empty()) SetError(error_);
  return status_;
}

void ExtractSession::Cancel() {
  cancelRequested_ = true;
  if (worker_.joinable()) worker_.join();
}

void ExtractSession::SetOverwritePolicy(int policy) { overwritePolicy_ = policy; }

ExtractSession::~ExtractSession() {
  cancelRequested_ = true;
  if (worker_.joinable()) worker_.join();
  if (callback_ != nullptr) callback_->Release();
  delete password_;
}

// ───────────────────────── 压缩会话 ─────────────────────────

class CompressSession {
 public:
  CompressSession() = default;
  ~CompressSession();

  bool Begin(const std::vector<std::wstring>& sources, const std::wstring& archivePath,
             const std::wstring& password);
  int Step(uint64_t* outDone, uint64_t* outTotal, const wchar_t** outCurrent);
  void Cancel();

  void SetLevel(int level) { level_ = level; }
  void SetSolid(bool solid) { solid_ = solid; }
  void SetFormat(const std::wstring& name) { formatName_ = name; }
  void SetVolume(uint64_t bytes) { volumeBytes_ = bytes; }

 private:
  class Callback;
  void Run();
  int Finish();
  bool RunOnce(const std::vector<kutil::SourceItem>& items, const GUID& cls,
               const std::wstring& outPath, int level, bool solid,
               const std::wstring& password, uint64_t volumeBytes);

  std::vector<kutil::SourceItem> items_;
  std::wstring archivePath_;
  std::wstring password_;
  std::wstring formatName_;
  int level_ = 5;
  bool solid_ = true;
  uint64_t volumeBytes_ = 0;

  std::thread worker_;
  std::atomic<bool> cancelRequested_{false};
  std::atomic<bool> running_{false};
  bool started_ = false;
  bool finished_ = false;
  int status_ = 1;
  int errorCount_ = 0;

  // 与解压同因：工作线程的 SetError 传不回来，会话自带一份。
  std::wstring error_;

  mutable std::mutex mutex_;
  Snapshot snapshot_;
};

class CompressSession::Callback final : public z7::IArchiveUpdateCallback {
 public:
  // items 必须是**本次 RunOnce 实际归档的那份列表**：TAR.GZ 的第二阶段归档
  // 临时 tar 文件，而不是 session 的原始来源列表。传错会让 GetStream 取到
  // 不存在的条目，压缩当场失败。
  Callback(CompressSession* session, const std::vector<kutil::SourceItem>& items,
           kcore::PasswordSource* pwd)
      : session_(session), items_(items), pwd_(pwd) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (ppv == nullptr) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == z7::MakeIfaceGuid(6, 0x80) ||
        riid == z7::MakeIfaceGuid(0, 0x05)) {
      *ppv = static_cast<z7::IArchiveUpdateCallback*>(this);
      AddRef();
      return S_OK;
    }
    if (pwd_ != nullptr && pwd_->QueryPasswordInterface(riid, ppv)) return S_OK;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(++refs_); }
  ULONG STDMETHODCALLTYPE Release() override {
    const LONG n = --refs_;
    if (n == 0) delete this;
    return static_cast<ULONG>(n);
  }

  HRESULT STDMETHODCALLTYPE SetTotal(z7::UInt64 total) override {
    if (total > 0) {
      std::lock_guard<std::mutex> lock(session_->mutex_);
      session_->snapshot_.total = total;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetCompleted(const z7::UInt64* complete) override {
    if (session_->cancelRequested_) return E_ABORT;
    // zip 编码器分多趟：收尾趟把完成量从 0 重计，只许前进不许后退。
    if (complete != nullptr) {
      std::lock_guard<std::mutex> lock(session_->mutex_);
      if (*complete > session_->snapshot_.done) session_->snapshot_.done = *complete;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetUpdateItemInfo(z7::UInt32 index, z7::Int32* newData,
                                              z7::Int32* newProps,
                                              z7::UInt32* indexInArchive) override {
    if (index >= items_.size()) return E_INVALIDARG;
    if (newData != nullptr) *newData = 1;
    if (newProps != nullptr) *newProps = 1;
    if (indexInArchive != nullptr) *indexInArchive = kNoIndex;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetProperty(z7::UInt32 index, z7::PropId propId,
                                        PROPVARIANT* value) override;
  HRESULT STDMETHODCALLTYPE GetStream(z7::UInt32 index,
                                      z7::ISequentialInStream** inStream) override;
  HRESULT STDMETHODCALLTYPE SetOperationResult(z7::Int32 result) override {
    if (result != 0) ++session_->errorCount_;
    return S_OK;
  }

  void CloseInputHandles() {
    if (inStream_ != nullptr) static_cast<kcore::FileInStream*>(inStream_)->CloseHandleNow();
  }

 private:
  CompressSession* session_;
  const std::vector<kutil::SourceItem>& items_;
  kcore::PasswordSource* pwd_;
  z7::IInStream* inStream_ = nullptr;
  LONG refs_ = 1;
};

HRESULT CompressSession::Callback::GetProperty(z7::UInt32 index, z7::PropId propId,
                                               PROPVARIANT* value) {
  if (value == nullptr) return E_POINTER;
  ::PropVariantInit(value);
  if (index >= items_.size()) return E_INVALIDARG;
  const kutil::SourceItem& item = items_[index];

  switch (propId) {
    case z7::kpidPath:
      value->vt = VT_BSTR;
      value->bstrVal = ::SysAllocString(item.relPath.c_str());
      break;
    case z7::kpidIsDir:
      value->vt = VT_BOOL;
      value->boolVal = item.isDir ? VARIANT_TRUE : VARIANT_FALSE;
      break;
    case z7::kpidSize:
      value->vt = VT_UI8;
      value->uhVal.QuadPart = item.size;
      break;
    case z7::kpidAttrib:
      value->vt = VT_UI4;
      value->ulVal = item.attributes;
      break;
    case z7::kpidMTime:
      value->vt = VT_FILETIME;
      value->filetime = UnixMillisToFileTime(item.modifiedMillis);
      break;
    case z7::kpidIsAnti:
      value->vt = VT_BOOL;
      value->boolVal = VARIANT_FALSE;
      break;
    default:
      break;  // 留作 VT_EMPTY
  }
  return S_OK;
}

HRESULT CompressSession::Callback::GetStream(z7::UInt32 index,
                                             z7::ISequentialInStream** inStream) {
  if (inStream == nullptr) return E_POINTER;
  *inStream = nullptr;
  if (index >= items_.size()) return E_INVALIDARG;
  const kutil::SourceItem& item = items_[index];
  if (item.isDir) return S_OK;

  z7::IInStream* stream = kcore::OpenInStream(item.fullPath);
  if (stream == nullptr) return E_FAIL;

  if (inStream_ != nullptr) {
    inStream_->Release();
    inStream_ = nullptr;
  }
  inStream_ = stream;
  *inStream = static_cast<z7::ISequentialInStream*>(stream);
  stream->AddRef();
  {
    std::lock_guard<std::mutex> lock(session_->mutex_);
    session_->snapshot_.current = item.relPath;
  }
  return S_OK;
}

bool CompressSession::Begin(const std::vector<std::wstring>& sources,
                            const std::wstring& archivePath, const std::wstring& password) {
  archivePath_ = archivePath;
  password_ = password;
  kutil::CollectSources(sources, items_);
  if (items_.empty()) {
    SetError(L"没有可压缩的文件");  // begin 在调用方线程上跑，可以直接写
    return false;
  }
  return true;
}

bool CompressSession::RunOnce(const std::vector<kutil::SourceItem>& items, const GUID& cls,
                              const std::wstring& outPath, int level, bool solid,
                              const std::wstring& password, uint64_t volumeBytes) {
  z7::IOutArchive* out = z7::CreateOutArchive(cls);
  if (out == nullptr) {
    error_ = L"无法创建该格式的压缩器";
    return false;
  }

  z7::ISetProperties* setProps = nullptr;
  if (out->QueryInterface(z7::kIidISetProperties, reinterpret_cast<void**>(&setProps)) != S_OK) {
    setProps = nullptr;
  }

  std::vector<std::wstring> nameStore;
  std::vector<PROPVARIANT> valueStore;
  if (setProps != nullptr) {
    auto pushString = [&](const wchar_t* name, const std::wstring& v) {
      nameStore.push_back(name);
      PROPVARIANT pv;
      ::PropVariantInit(&pv);
      pv.vt = VT_BSTR;
      pv.bstrVal = ::SysAllocString(v.c_str());
      valueStore.push_back(pv);
    };
    auto pushU32 = [&](const wchar_t* name, uint32_t v) {
      nameStore.push_back(name);
      PROPVARIANT pv;
      ::PropVariantInit(&pv);
      pv.vt = VT_UI4;
      pv.ulVal = v;
      valueStore.push_back(pv);
    };
    auto pushBool = [&](const wchar_t* name, bool v) {
      nameStore.push_back(name);
      PROPVARIANT pv;
      ::PropVariantInit(&pv);
      pv.vt = VT_BOOL;
      pv.boolVal = v ? VARIANT_TRUE : VARIANT_FALSE;
      valueStore.push_back(pv);
    };

    pushU32(L"x", static_cast<uint32_t>(level));
    if (::IsEqualGUID(cls, z7::kClsid7z)) pushBool(L"s", solid);
    if (!password.empty()) pushString(L"p", password);

    std::vector<const wchar_t*> names;
    names.reserve(nameStore.size());
    for (const auto& name : nameStore) names.push_back(name.c_str());
    setProps->SetProperties(names.data(), valueStore.data(),
                            static_cast<uint32_t>(nameStore.size()));
  }

  kcore::SplitOutStream* split = nullptr;
  // 用 IOutStream 而不是 ISequentialOutStream 持有：7z 与 zip 都会 Seek
  // 回填头部，只给顺序流会让分卷压缩直接失败。
  z7::IOutStream* outStream = nullptr;
  if (volumeBytes > 0) {
    kutil::DeleteFile(outPath);
    kcore::RemoveVolumes(outPath);
    split = new kcore::SplitOutStream(outPath, volumeBytes);
    split->AddRef();
    outStream = split;
  } else {
    // 上次分卷留下的 .001 起始卷要清掉，否则读取端会拼进旧数据。
    kcore::RemoveVolumes(outPath);
    outStream = kcore::OpenOutStream(outPath);
    if (outStream == nullptr) {
      for (auto& pv : valueStore) ::PropVariantClear(&pv);
      if (setProps != nullptr) setProps->Release();
      out->Release();
      error_ = L"无法创建压缩包文件";
      return false;
    }
  }

  auto* pwd = new kcore::PasswordSource(password);
  auto* callback = new Callback(this, items, pwd);
  callback->AddRef();

  const HRESULT hr = out->UpdateItems(outStream, static_cast<uint32_t>(items.size()), callback);
  const int errors = errorCount_;
  const bool canceled = cancelRequested_;

  // 关源文件句柄再 Release：7-Zip 可能没把输入流引用还回来，句柄留着会让
  // 后续删除临时 tar 报共享冲突。
  callback->CloseInputHandles();
  callback->Release();
  delete pwd;
  outStream->Release();
  const int volumes = split != nullptr ? split->VolumeCount() : 0;
  if (split != nullptr) split->Release();
  if (setProps != nullptr) setProps->Release();
  out->Release();
  for (auto& pv : valueStore) ::PropVariantClear(&pv);

  auto discard = [&] {
    if (split != nullptr) {
      for (int i = 1; i <= volumes; ++i) kutil::DeleteFile(kcore::VolumePath(outPath, i));
    } else {
      kutil::DeleteFile(outPath);
    }
  };

  if (canceled) {
    discard();
    return false;
  }
  if (hr != S_OK || errors > 0) {
    discard();
    error_ = L"压缩失败";
    return false;
  }
  return true;
}

void CompressSession::Run() {
  // 格式由调用方指定决定容器，而不是靠扩展名猜。
  const z7::FormatInfo* info = nullptr;
  if (!formatName_.empty()) {
    const int index = z7::FormatIndexByName(formatName_.c_str());
    if (index >= 0) info = &z7::Formats()[index];
  }
  const GUID cls = info != nullptr ? info->clsId
                                   : z7::FormatFromExtension(kutil::FileExtension(archivePath_));

  bool ok = false;
  if (info != nullptr && info->tarWrapped) {
    // TAR.GZ：先打 tar，再整体压一层。
    const std::wstring tarPath = kutil::JoinPath(
        kutil::DirName(archivePath_),
        L"aizip-staging-" +
            std::to_wstring(static_cast<unsigned long long>(::GetTickCount64())) + L".tar");
    ok = RunOnce(items_, z7::kClsidTar, tarPath, 0, false, L"", 0);
    if (ok) {
      std::vector<kutil::SourceItem> one;
      kutil::SourceItem item;
      item.fullPath = tarPath;
      std::wstring innerName = kutil::BaseName(archivePath_);
      const size_t dot = innerName.find(L".tar.");
      item.relPath = dot == std::wstring::npos ? innerName : innerName.substr(0, dot) + L".tar";
      item.size = kutil::FileSize(tarPath);
      item.modifiedMillis = kutil::ModifiedMillis(tarPath);
      one.push_back(item);
      errorCount_ = 0;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot_.done = 0;
      }
      ok = RunOnce(one, cls, archivePath_, level_, false, password_, volumeBytes_);
    }
    // 删临时 tar：句柄可能没关干净，重试几次，别把 GB 级文件留在 temp。
    for (int attempt = 0; attempt < 8; ++attempt) {
      if (kutil::DeleteFile(tarPath)) break;
      ::Sleep(20);
    }
  } else {
    const int level = (info != nullptr && info->maxLevel == 0) ? 0 : level_;
    const bool solid = info != nullptr && info->solidCapable && solid_;
    ok = RunOnce(items_, cls, archivePath_, level, solid, password_, volumeBytes_);
  }

  status_ = cancelRequested_ ? -2 : (ok ? 0 : -1);
  // ── 取消一定不留产物 ──
  //
  // `RunOnce` 自己也会在「工作线程看见取消」时丢弃产物，但有一条它盖不住的
  // 竞态：编码器已经干完、`RunOnce` 返回成功之后用户才按下取消。那一刻
  // `status_` 是 -2（界面说「已取消」），磁盘上却躺着一个完整的包——用户
  // 的下一句话必然是「不是说取消了吗，怎么还是压出来了」。
  //
  // 所以取消的清理放在这里再做一次：`DeleteFile` 对不存在的文件是成功的，
  // 重复删没有代价。
  if (status_ == -2) {
    kcore::RemoveVolumes(archivePath_);
    kutil::DeleteFile(archivePath_);
  }
  running_ = false;
}

int CompressSession::Finish() { return status_; }

int CompressSession::Step(uint64_t* outDone, uint64_t* outTotal, const wchar_t** outCurrent) {
  if (!started_) {
    started_ = true;
    running_ = true;
    worker_ = std::thread(&CompressSession::Run, this);
  }

  if (!running_ && !finished_) {
    if (worker_.joinable()) worker_.join();
    finished_ = true;
  }

  // 同解压：快照字符串复制到本线程再交出去，避免返回悬垂指针。
  static thread_local std::wstring currentSlot;
  uint64_t done = 0;
  uint64_t total = 0;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    done = snapshot_.done;
    total = snapshot_.total;
    currentSlot = snapshot_.current;
  }
  if (outDone != nullptr) *outDone = done;
  if (outTotal != nullptr) *outTotal = total;
  if (outCurrent != nullptr) *outCurrent = currentSlot.empty() ? nullptr : currentSlot.c_str();

  if (!finished_) return 1;

  if (!error_.empty()) SetError(error_);
  return status_;
}

void CompressSession::Cancel() {
  cancelRequested_ = true;
  if (worker_.joinable()) worker_.join();
}

CompressSession::~CompressSession() {
  cancelRequested_ = true;
  if (worker_.joinable()) worker_.join();
}

// ───────────────────────── C ABI ─────────────────────────

extern "C" {

const wchar_t* aizip_error(void) { return g_error.c_str(); }

const wchar_t* aizip_version(void) { return kVersion; }

int aizip_open(const wchar_t* path, const wchar_t* password, void** outArchive) {
  ClearError();
  if (outArchive == nullptr) {
    SetError(L"内部错误：outArchive 为空");
    return 0;
  }
  *outArchive = nullptr;
  if (path == nullptr || path[0] == L'\0') {
    SetError(L"路径为空");
    return 0;
  }

  const std::wstring filePath = path;
  if (!kutil::PathExists(filePath)) {
    SetError(L"无法打开文件");
    return 0;
  }

  auto* handle = new (std::nothrow) ArchiveHandle();
  if (handle == nullptr) {
    SetError(L"内存不足");
    return 0;
  }

  auto* pwd = new kcore::PasswordSource(password != nullptr ? password : L"");
  auto* openCallback = new OpenCallback(pwd);
  openCallback->AddRef();

  // 分卷包（xxx.001）要把各卷拼成一条连续流再交给内核。
  const std::vector<std::wstring> volumePaths = kcore::CollectVolumes(filePath);
  if (volumePaths.size() > 1) {
    std::vector<HANDLE> handles;
    std::vector<uint64_t> sizes;
    for (const std::wstring& volume : volumePaths) {
      HANDLE h = ::CreateFileW(volume.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
      if (h == INVALID_HANDLE_VALUE) {
        for (HANDLE opened : handles) ::CloseHandle(opened);
        openCallback->Release();
        delete pwd;
        delete handle;
        SetError(L"无法打开分卷文件");
        return 0;
      }
      handles.push_back(h);
      sizes.push_back(kutil::FileSize(volume));
    }
    handle->stream = new kcore::MultiVolumeInStream(std::move(handles), std::move(sizes));
  } else {
    handle->stream = kcore::OpenInStream(filePath);
    if (handle->stream == nullptr) {
      openCallback->Release();
      delete pwd;
      delete handle;
      SetError(L"无法打开文件");
      return 0;
    }
  }

  // 按扩展名猜的 handler 打头，其余依次兜底：扩展名不可靠（改名的 zip、
  // .001 分卷），只有真能打开的那个才是事实。
  std::vector<GUID> candidates{z7::FormatFromExtension(kutil::FileExtension(filePath))};
  for (const GUID& guid : z7::kAllHandlers) {
    if (!::IsEqualGUID(guid, candidates[0])) candidates.push_back(guid);
  }

  // ── RAR4 / RAR5 按**文件头**区分，别靠 handler 挨个试 ──
  //
  // 两者签名前 7 字节相同（`Rar!\x1a\x07`），只有第 8 字节不同：RAR4 是
  // `0x00`、RAR5 是 `0x01`。而不论把哪个排在前面，另一个都会白白走一遍
  // `FindSignatureInStream`。
  //
  // 这里直接读那 8 个字节定序。读不到（打不开、文件太短）时保持扩展名的
  // 猜测，让下层给出真正的错误。
  if (candidates[0] == z7::kClsidRar) {
    uint8_t head[8] = {};
    bool isRar5 = false;
    if (handle->stream->Seek(0, STREAM_SEEK_SET, nullptr) == S_OK) {
      uint32_t processed = 0;
      if (handle->stream->Read(head, sizeof(head), &processed) == S_OK &&
          processed == sizeof(head)) {
        isRar5 = (head[7] == 0x01);
      }
    }
    if (isRar5) {
      // 把 RAR5 挪到最前，RAR4 顺延：命中第一个就停下，不再试后者。
      candidates[0] = z7::kClsidRar5;
      for (std::size_t i = 1; i < candidates.size(); ++i) {
        if (candidates[i] == z7::kClsidRar5) {
          candidates[i] = z7::kClsidRar;
          break;
        }
      }
    }
  }

  // ── 签名搜索上限：1 MB，**不是整个文件** ──
  //
  // 这个参数是 `IInArchive::Open` 的 `maxCheckStartPosition`：允许 handler
  // 从文件头往后找多远来定位自己的格式签名。早先传的是文件大小，症状是
  // 「打开 1.4 GB 的 rar 要两三秒」。
  //
  // 机理：认不出签名的 handler 会调 `FindSignatureInStream`，那条循环一直
  // 读到 `limit`——传 1.4 GB 就等于把整个文件读一遍（1 MB 一批）。上面那段
  // 按文件头定序是第一道保险，这里是第二道：任何格式猜错时都不再扫全文件。
  //
  // 7-Zip 自己用的是 `1 << 20`（见 NsisIn 里 `proc > (1 << 20)` 直接放弃），
  // 足够覆盖「文件头前面有一点垃圾」的真实场景。压缩包的签名不可能离文件
  // 头一兆以上——那种文件本来也就不是这个格式。
  const uint64_t maxCheck = 1ull << 20;

  z7::IInArchive* opened = nullptr;
  GUID openedClsid = {};
  for (const GUID& cls : candidates) {
    handle->stream->Seek(0, STREAM_SEEK_SET, nullptr);
    z7::IInArchive* archive = z7::CreateInArchive(cls);
    if (archive == nullptr) continue;
    if (archive->Open(handle->stream, &maxCheck, openCallback) == S_OK) {
      opened = archive;
      openedClsid = cls;
      break;
    }
    archive->Release();
  }

  handle->passwordRequested = pwd->Requested();
  const std::wstring usedPassword = pwd->Used();
  openCallback->Release();
  delete pwd;

  if (opened == nullptr) {
    const bool needed = handle->passwordRequested;
    delete handle;
    // 内核确实来要过口令，才算「需要密码」；否则是格式或数据问题。
    SetError(needed ? L"需要密码" : L"不支持的压缩格式，或文件已损坏");
    return 0;
  }

  handle->archive = opened;
  handle->handlerClsid = openedClsid;
  handle->hasHandlerClsid = true;
  handle->password = usedPassword;

  // 有些格式（bzip2、xz、lzma）本身不保存文件名，条目属性里没有 kpidPath。
  // 官方 7-Zip 用「包主名去扩展名」当文件名，这里保持一致。
  const std::wstring fallbackName = kutil::FileStem(kutil::BaseName(filePath));

  // ── 先按 7-Zip 的默认判断解一遍 ──
  //
  // 这一遍就是修复前的行为：带 UTF-8 标志的包、CP_OEMCP 本来就是 936 的机器
  // 上，它给出的就是正确名字，下面那条补救分支根本不会进入。
  int badChars = ReadEntries(opened, fallbackName, &handle->entries);
  if (badChars < 0) {
    delete handle;
    SetError(L"读取压缩包目录失败");
    return 0;
  }

  // ── 有 U+FFFD 才做代码页补救 ──
  //
  // 只对 ZIP 这类「名字由 handler 现场解码」的容器有效：它们取 kpidPath 时
  // 才调 GetUnicodeString(..., _forceCodePage, _specifiedCodePage)，所以
  // Open 之后再 SetProperties 也来得及。7z 自己的名字是 UTF-16，永远不含
  // U+FFFD，天然跳过。
  if (badChars > 0) {
    const UINT nativeCodePage = NativeAnsiCodePage();
    if (nativeCodePage != 0 && nativeCodePage != CP_UTF8 &&
        ForceNameCodePage(opened, nativeCodePage)) {
      std::vector<ArchiveHandle::Entry> retry;
      const int retryBad = ReadEntries(opened, fallbackName, &retry);
      // 只在「确实变好」时采纳；否则留用默认那一遍，避免把本来只是文件名
      // 里真的带 U+FFFD 的包弄坏。
      if (retryBad >= 0 && retryBad < badChars) {
        handle->entries.swap(retry);
        badChars = retryBad;
      }
      ResetNameCodePage(opened);
    }
  }

  *outArchive = handle;
  return 1;
}

void aizip_close(void* archive) { delete static_cast<ArchiveHandle*>(archive); }

int aizip_needs_password(void) { return g_error == L"需要密码" ? 1 : 0; }

int aizip_entry_count(void* archive) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  return handle == nullptr ? 0 : static_cast<int>(handle->entries.size());
}

int aizip_entry_path(void* archive, int index, const wchar_t** outPath) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || index < 0 || index >= static_cast<int>(handle->entries.size())) {
    return 0;
  }
  if (outPath != nullptr) *outPath = handle->entries[static_cast<size_t>(index)].path.c_str();
  return 1;
}

int aizip_entry_is_dir(void* archive, int index) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || index < 0 || index >= static_cast<int>(handle->entries.size())) {
    return 0;
  }
  return handle->entries[static_cast<size_t>(index)].isDir ? 1 : 0;
}

int aizip_entry_size(void* archive, int index, unsigned long long* outSize) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || index < 0 || index >= static_cast<int>(handle->entries.size())) {
    return 0;
  }
  if (outSize != nullptr) *outSize = handle->entries[static_cast<size_t>(index)].size;
  return 1;
}

int aizip_entry_pack_size(void* archive, int index, unsigned long long* outSize) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || index < 0 || index >= static_cast<int>(handle->entries.size())) {
    return 0;
  }
  if (outSize != nullptr) *outSize = handle->entries[static_cast<size_t>(index)].packSize;
  return 1;
}

int aizip_entry_encrypted(void* archive, int index) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || index < 0 || index >= static_cast<int>(handle->entries.size())) {
    return 0;
  }
  return handle->entries[static_cast<size_t>(index)].encrypted ? 1 : 0;
}

int aizip_entry_mtime(void* archive, int index, long long* outMillis) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || index < 0 || index >= static_cast<int>(handle->entries.size())) {
    return 0;
  }
  const auto& entry = handle->entries[static_cast<size_t>(index)];
  if (outMillis != nullptr) *outMillis = static_cast<long long>(entry.modifiedMillis);
  return entry.hasMtime ? 1 : 0;
}

int aizip_entry_crc(void* archive, int index, unsigned int* outCrc) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || index < 0 || index >= static_cast<int>(handle->entries.size())) {
    return 0;
  }
  if (outCrc != nullptr) *outCrc = handle->entries[static_cast<size_t>(index)].crc;
  return 1;
}

int aizip_entry_has_crc(void* archive, int index) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || index < 0 || index >= static_cast<int>(handle->entries.size())) {
    return 0;
  }
  return handle->entries[static_cast<size_t>(index)].hasCrc ? 1 : 0;
}

int aizip_entry_method(void* archive, int index, const wchar_t** outMethod) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || index < 0 || index >= static_cast<int>(handle->entries.size())) {
    return 0;
  }
  if (outMethod != nullptr) *outMethod = handle->entries[static_cast<size_t>(index)].method.c_str();
  return 1;
}

int aizip_format_name(void* archive, const wchar_t** outName) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || !handle->hasHandlerClsid) return 0;
  const wchar_t* name = z7::FormatNameFromClsid(handle->handlerClsid);
  if (name == nullptr) return 0;

  std::wstring format(name);
  // gzip 只压单个文件：里面装的是 tar 时，用户看到的整体其实是 TAR.GZ。
  if (::IsEqualGUID(handle->handlerClsid, z7::kClsidGZip) && handle->entries.size() == 1 &&
      kutil::FileExtension(handle->entries.front().path) == L".tar") {
    format = L"TAR.GZ";
  }
  // 返回值要活到下次调用：放进一个静态槽，调用方不释放。
  static thread_local std::wstring slot;
  slot = format;
  if (outName != nullptr) *outName = slot.c_str();
  return 1;
}

int aizip_single_top_dir(void* archive, const wchar_t** outDir) {
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || handle->entries.empty()) return 0;

  std::wstring top;
  for (const auto& entry : handle->entries) {
    std::wstring path = entry.path;
    for (wchar_t& c : path) {
      if (c == L'/') c = L'\\';
    }
    while (!path.empty() && path.front() == L'\\') path.erase(path.begin());
    if (path.empty()) continue;
    const size_t sep = path.find(L'\\');
    const std::wstring head = (sep == std::wstring::npos) ? path : path.substr(0, sep);
    if (head.empty()) continue;

    // 顶层是普通文件（没有分隔符且不是目录条目）就说明包内不带公共目录。
    if (sep == std::wstring::npos && !entry.isDir) return 0;
    if (top.empty()) {
      top = head;
    } else if (!kutil::PathEqualsNoCase(top, head)) {
      return 0;
    }
  }
  if (top.empty()) return 0;

  static thread_local std::wstring slot;
  slot = top;
  if (outDir != nullptr) *outDir = slot.c_str();
  return 1;
}

int aizip_is_archive_path(const wchar_t* path) {
  if (path == nullptr) return 0;
  const std::wstring ext = kutil::FileExtension(path);
  static const wchar_t* kExtensions[] = {
      L".zip", L".7z",   L".rar",  L".tar",  L".gz",  L".tgz", L".bz2", L".tbz2",
      L".xz",  L".txz",  L".cab",  L".iso",  L".wim", L".img", L".jar", L".apk",
      L".aar", L".epub", L".lzh",  L".arj",  L".z",   L".001"};
  for (const wchar_t* candidate : kExtensions) {
    if (::CompareStringOrdinal(ext.c_str(), -1, candidate, -1, TRUE) == CSTR_EQUAL) return 1;
  }
  return 0;
}

int aizip_extract_begin(void* archive, const wchar_t* targetDir, const int* indices, int count,
                        const wchar_t* password, void** outSession) {
  ClearError();
  auto* handle = static_cast<ArchiveHandle*>(archive);
  if (handle == nullptr || handle->archive == nullptr) {
    SetError(L"压缩包未打开");
    return 0;
  }
  if (outSession == nullptr) {
    SetError(L"内部错误：outSession 为空");
    return 0;
  }
  *outSession = nullptr;

  std::vector<uint32_t> selection;
  for (int i = 0; i < count; ++i) {
    if (indices[i] >= 0) selection.push_back(static_cast<uint32_t>(indices[i]));
  }

  auto* session = new (std::nothrow) ExtractSession();
  if (session == nullptr) {
    SetError(L"内存不足");
    return 0;
  }
  const std::wstring dir = targetDir != nullptr ? targetDir : L"";
  const std::wstring pwd = password != nullptr ? password : handle->password;
  if (!session->Begin(handle, dir, selection, pwd)) {
    delete session;
    return 0;
  }
  *outSession = session;
  return 1;
}

int aizip_extract_step(void* session, unsigned long long* outDone, unsigned long long* outTotal,
                       const wchar_t** outCurrent) {
  auto* real = static_cast<ExtractSession*>(session);
  if (real == nullptr) {
    SetError(L"会话为空");
    return -1;
  }
  return real->Step(outDone, outTotal, outCurrent);
}

void aizip_extract_cancel(void* session) {
  auto* real = static_cast<ExtractSession*>(session);
  if (real != nullptr) real->Cancel();
}

void aizip_extract_end(void* session) { delete static_cast<ExtractSession*>(session); }

void aizip_extract_set_overwrite(void* session, int policy) {
  auto* real = static_cast<ExtractSession*>(session);
  if (real != nullptr) real->SetOverwritePolicy(policy);
}

int aizip_extract_skipped(void* session) {
  auto* real = static_cast<ExtractSession*>(session);
  return real == nullptr ? 0 : real->Skipped();
}

int aizip_extract_wrong_password(void* session) {
  auto* real = static_cast<ExtractSession*>(session);
  return real != nullptr && real->WrongPassword() ? 1 : 0;
}

int aizip_compress_begin(const wchar_t* const* sources, int count, const wchar_t* archivePath,
                         const wchar_t* password, void** outSession) {
  ClearError();
  if (outSession == nullptr) {
    SetError(L"内部错误：outSession 为空");
    return 0;
  }
  *outSession = nullptr;
  if (archivePath == nullptr || archivePath[0] == L'\0') {
    SetError(L"输出路径为空");
    return 0;
  }

  std::vector<std::wstring> list;
  for (int i = 0; i < count; ++i) {
    if (sources[i] != nullptr) list.emplace_back(sources[i]);
  }

  auto* session = new (std::nothrow) CompressSession();
  if (session == nullptr) {
    SetError(L"内存不足");
    return 0;
  }
  if (!session->Begin(list, archivePath, password != nullptr ? password : L"")) {
    delete session;
    return 0;
  }
  *outSession = session;
  return 1;
}

int aizip_compress_step(void* session, unsigned long long* outDone, unsigned long long* outTotal,
                        const wchar_t** outCurrent) {
  auto* real = static_cast<CompressSession*>(session);
  if (real == nullptr) {
    SetError(L"会话为空");
    return -1;
  }
  return real->Step(outDone, outTotal, outCurrent);
}

void aizip_compress_cancel(void* session) {
  auto* real = static_cast<CompressSession*>(session);
  if (real != nullptr) real->Cancel();
}

void aizip_compress_end(void* session) { delete static_cast<CompressSession*>(session); }

void aizip_compress_set_level(void* session, int level) {
  auto* real = static_cast<CompressSession*>(session);
  if (real != nullptr) real->SetLevel(level);
}

void aizip_compress_set_solid(void* session, int solid) {
  auto* real = static_cast<CompressSession*>(session);
  if (real != nullptr) real->SetSolid(solid != 0);
}

void aizip_compress_set_format(void* session, const wchar_t* formatName) {
  auto* real = static_cast<CompressSession*>(session);
  if (real != nullptr) real->SetFormat(formatName != nullptr ? formatName : L"");
}

void aizip_compress_set_volume(void* session, unsigned long long bytes) {
  auto* real = static_cast<CompressSession*>(session);
  if (real != nullptr) real->SetVolume(bytes);
}

}  // extern "C"

