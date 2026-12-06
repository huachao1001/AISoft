// 内核内部的流对象与密码提供者。
//
// 7-Zip 要的是它自己的 COM 接口（IInStream / ISequentialOutStream /
// ICryptoGetTextPassword*），这里把它们适配到 Win32 文件句柄。用裸
// ReadFile/WriteFile 而不是 CRT：内核是 DLL，不该把 C++ 流与 locale
// 一起拖进每一次压缩。
#pragma once

#include "z7api.h"

#include <string>
#include <vector>

namespace kcore {

// ── 口令 ──
//
// 一个会话一份状态：内核算到加密数据时才来要，此时用调用方给的口令；
// 没给就算「没定义」，由内核报错，外层再决定要不要问用户。
struct PasswordState {
  std::wstring password;
  bool requested = false;

  const std::wstring& Get() {
    requested = true;
    return password;
  }
};

// ICryptoGetTextPassword2 (5,0x11)：解压阶段用。
class PasswordProvider2 final : public z7::ICryptoGetTextPassword2 {
 public:
  explicit PasswordProvider2(PasswordState* src) : src_(src) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override;
  HRESULT STDMETHODCALLTYPE CryptoGetTextPassword2(z7::Int32* isDefined,
                                                   BSTR* password) override;

 private:
  PasswordState* src_;
  LONG refs_ = 1;
};

// ICryptoGetTextPassword (5,0x10)：7z 打开阶段只认这个老接口。
// 签名与 2 版不同（少一个 isDefined），且占同一个 vtable 槽位，必须独立实现。
class PasswordProvider1 final : public z7::IUnknown7 {
 public:
  explicit PasswordProvider1(PasswordState* src) : src_(src) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override;
  virtual HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* password);

 private:
  PasswordState* src_;
  LONG refs_ = 1;
};

// 一份状态 + 两个适配器，析构顺序保证适配器先于状态释放。
class PasswordSource {
 public:
  explicit PasswordSource(std::wstring initial);
  ~PasswordSource();
  PasswordSource(const PasswordSource&) = delete;
  PasswordSource& operator=(const PasswordSource&) = delete;

  // riid 命中密码接口时转发并返回 true。
  bool QueryPasswordInterface(REFIID riid, void** ppv);

  bool Requested() const { return state_.requested; }
  const std::wstring& Used() const { return state_.password; }

 private:
  PasswordState state_;
  PasswordProvider2* pwd2_;
  PasswordProvider1* pwd1_;
};

// ── 输入流 ──
class FileInStream final : public z7::IInStream {
 public:
  explicit FileInStream(HANDLE handle) : handle_(handle) {}
  ~FileInStream();

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override;
  HRESULT STDMETHODCALLTYPE Read(void* data, z7::UInt32 size, z7::UInt32* processed) override;
  HRESULT STDMETHODCALLTYPE Seek(z7::Int64 offset, z7::UInt32 origin,
                                 z7::UInt64* newPos) override;

  // 立刻关句柄：7-Zip 用完输入流未必 Release 到 0，句柄留着会让后续
  // 删除临时文件（两阶段压缩里的 tar）报共享冲突。
  void CloseHandleNow();

 private:
  HANDLE handle_;
  LONG refs_ = 1;
};

// ── 输出流 ──
class FileOutStream final : public z7::IOutStream {
 public:
  explicit FileOutStream(HANDLE handle) : handle_(handle) {}
  ~FileOutStream();

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override;
  HRESULT STDMETHODCALLTYPE Write(const void* data, z7::UInt32 size,
                                  z7::UInt32* processed) override;
  HRESULT STDMETHODCALLTYPE Seek(z7::Int64 offset, z7::UInt32 origin,
                                 z7::UInt64* newPos) override;
  HRESULT STDMETHODCALLTYPE SetSize(z7::UInt64 newSize) override;

  void CloseHandleNow();

 private:
  HANDLE handle_;
  LONG refs_ = 1;
};

// 按路径打开一个只读 / 只写流；失败返回 nullptr。
z7::IInStream* OpenInStream(const std::wstring& path);
z7::IOutStream* OpenOutStream(const std::wstring& path);

// ── 分卷输出 ──
//
// 7-Zip 自身不知道「卷」这件事，切分由这里完成：按虚拟位置 pos_ 算出该落在
// 哪一卷的哪个偏移，写的时候按卷打开。
//
// 必须是完整的 IOutStream（含 Seek / SetSize）而不是顺序流：7z 格式要回头
// 回填头部索引，zip 要写中央目录，两者都会 Seek 到已写过的位置。只提供
// ISequentialOutStream 会让 7z 分卷直接压缩失败。
class SplitOutStream final : public z7::IOutStream {
 public:
  SplitOutStream(std::wstring basePath, uint64_t volumeSize);
  ~SplitOutStream();

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
  ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(++refs_); }
  ULONG STDMETHODCALLTYPE Release() override;
  HRESULT STDMETHODCALLTYPE Write(const void* data, z7::UInt32 size,
                                  z7::UInt32* processed) override;
  HRESULT STDMETHODCALLTYPE Seek(z7::Int64 offset, z7::UInt32 origin,
                                 z7::UInt64* newPos) override;
  HRESULT STDMETHODCALLTYPE SetSize(z7::UInt64 newSize) override;

  int VolumeCount() const { return static_cast<int>(volumes_.size()); }

 private:
  // 第 index 卷的句柄；不够就按需创建。
  HANDLE VolumeAt(int index);
  // 丢弃 index 之后的卷（连同文件）。
  void DropAfter(int index);
  void CloseAll();

  std::wstring basePath_;
  uint64_t volumeSize_ = 0;
  uint64_t pos_ = 0;    // 虚拟写位置
  uint64_t total_ = 0;  // 已写内容的高水位
  std::vector<HANDLE> volumes_;
  LONG refs_ = 1;
};

// 分卷路径：base + ".001"（三位补零）。
std::wstring VolumePath(const std::wstring& basePath, int index);
// 删掉 base 下所有已存在的卷（旧包可能比新包多）。
void RemoveVolumes(const std::wstring& basePath);
// 收集一个分卷包的连续卷（xxx.001、xxx.002 …）。
std::vector<std::wstring> CollectVolumes(const std::wstring& filePath);

// 多卷拼成一条连续输入流。
class MultiVolumeInStream final : public z7::IInStream {
 public:
  explicit MultiVolumeInStream(std::vector<HANDLE> handles, std::vector<uint64_t> sizes);
  ~MultiVolumeInStream();

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override;
  HRESULT STDMETHODCALLTYPE Read(void* data, z7::UInt32 size, z7::UInt32* processed) override;
  HRESULT STDMETHODCALLTYPE Seek(z7::Int64 offset, z7::UInt32 origin,
                                 z7::UInt64* newPos) override;

 private:
  std::vector<HANDLE> handles_;
  std::vector<uint64_t> sizes_;   // 每卷长度
  std::vector<uint64_t> starts_;  // 每卷在拼接流里的起点
  uint64_t total_ = 0;
  uint64_t pos_ = 0;
  LONG refs_ = 1;
};

}  // namespace kcore
