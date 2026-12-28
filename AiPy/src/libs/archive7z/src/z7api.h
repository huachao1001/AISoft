// 7-Zip 内核的最小 COM 接口声明与 GUID。
//
// 与 AiZip 的 sevenzip.h / sevenzip_loader.h 同源，但只保留本内核用得到的
// 部分：不引 7-Zip SDK 头（那会把整个工程拖进来），只按 vtable 顺序声明。
#pragma once

#include <windows.h>
#include <propidl.h>

#include <cstdint>
#include <string>

namespace z7 {

using UInt32 = uint32_t;
using Int32 = int32_t;
using UInt64 = uint64_t;
using Int64 = int64_t;

// 属性 ID，取自 SDK PropID.h 的枚举顺序。
enum PropId : UInt32 {
  kpidPath = 3,
  kpidName = 4,
  kpidIsDir = 6,
  kpidSize = 7,
  kpidPackSize = 8,
  kpidAttrib = 9,
  kpidMTime = 12,
  kpidEncrypted = 15,
  kpidCRC = 19,
  kpidIsAnti = 21,
  kpidMethod = 22,
};

struct IUnknown7 {
  virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) = 0;
  virtual ULONG STDMETHODCALLTYPE AddRef() = 0;
  virtual ULONG STDMETHODCALLTYPE Release() = 0;

 protected:
  ~IUnknown7() = default;
};

struct IProgress7 : IUnknown7 {
  virtual HRESULT STDMETHODCALLTYPE SetTotal(UInt64 total) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64* complete) = 0;
};

struct ISequentialInStream : IUnknown7 {
  virtual HRESULT STDMETHODCALLTYPE Read(void* data, UInt32 size, UInt32* processed) = 0;
};

struct ISequentialOutStream : IUnknown7 {
  virtual HRESULT STDMETHODCALLTYPE Write(const void* data, UInt32 size, UInt32* processed) = 0;
};

struct IInStream : ISequentialInStream {
  virtual HRESULT STDMETHODCALLTYPE Seek(Int64 offset, UInt32 origin, UInt64* newPos) = 0;
};

struct IOutStream : ISequentialOutStream {
  virtual HRESULT STDMETHODCALLTYPE Seek(Int64 offset, UInt32 origin, UInt64* newPos) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetSize(UInt64 newSize) = 0;
};

// ICryptoGetTextPassword2 (5,0x11)：解压阶段用。
struct ICryptoGetTextPassword2 : IUnknown7 {
  virtual HRESULT STDMETHODCALLTYPE CryptoGetTextPassword2(Int32* passwordIsDefined,
                                                           BSTR* password) = 0;
};

struct IArchiveOpenCallback : IUnknown7 {
  virtual HRESULT STDMETHODCALLTYPE SetTotal(const UInt64* files, const UInt64* bytes) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64* files, const UInt64* bytes) = 0;
};

struct IArchiveExtractCallback : IProgress7 {
  virtual HRESULT STDMETHODCALLTYPE GetStream(UInt32 index, ISequentialOutStream** outStream,
                                              Int32 askExtractMode) = 0;
  virtual HRESULT STDMETHODCALLTYPE PrepareOperation(Int32 askExtractMode) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetOperationResult(Int32 opRes) = 0;
};

struct IInArchive : IUnknown7 {
  virtual HRESULT STDMETHODCALLTYPE Open(IInStream* stream, const UInt64* maxCheckStart,
                                         IArchiveOpenCallback* cb) = 0;
  virtual HRESULT STDMETHODCALLTYPE Close() = 0;
  virtual HRESULT STDMETHODCALLTYPE GetNumberOfItems(UInt32* numItems) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetProperty(UInt32 index, PropId propId,
                                                PROPVARIANT* value) = 0;
  virtual HRESULT STDMETHODCALLTYPE Extract(const UInt32* indices, UInt32 numItems, Int32 testMode,
                                            IArchiveExtractCallback* cb) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetArchiveProperty(PropId propId, PROPVARIANT* value) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetNumberOfProperties(UInt32* numProps) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetPropertyInfo(UInt32 index, BSTR* name, PropId* propId,
                                                    VARTYPE* varType) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetNumberOfArchiveProperties(UInt32* numProps) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetArchivePropertyInfo(UInt32 index, BSTR* name, PropId* propId,
                                                           VARTYPE* varType) = 0;
};

struct IArchiveUpdateCallback : IProgress7 {
  virtual HRESULT STDMETHODCALLTYPE GetUpdateItemInfo(UInt32 index, Int32* newData, Int32* newProps,
                                                      UInt32* indexInArchive) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetProperty(UInt32 index, PropId propId,
                                                PROPVARIANT* value) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetStream(UInt32 index, ISequentialInStream** inStream) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetOperationResult(Int32 opRes) = 0;
};

struct IOutArchive : IUnknown7 {
  virtual HRESULT STDMETHODCALLTYPE UpdateItems(ISequentialOutStream* outStream, UInt32 numItems,
                                                IArchiveUpdateCallback* cb) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetFileTimeType(UInt32* type) = 0;
};

struct ISetProperties : IUnknown7 {
  virtual HRESULT STDMETHODCALLTYPE SetProperties(const wchar_t* const* names,
                                                  const PROPVARIANT* values, UInt32 numProps) = 0;
};

// 接口 GUID 布局：{23170F69-40C1-278A-0000-00<group>00<sub>0000}
constexpr GUID MakeIfaceGuid(unsigned group, unsigned sub) {
  return GUID{0x23170F69,
              0x40C1,
              0x278A,
              {0x00, 0x00, 0x00, static_cast<BYTE>(group), 0x00, static_cast<BYTE>(sub), 0x00,
               0x00}};
}

// 格式 handler GUID 布局：{23170F69-40C1-278A-1000-0001 10 <sub> 0000}
constexpr GUID MakeHandlerGuid(unsigned sub) {
  return GUID{0x23170F69,
              0x40C1,
              0x278A,
              {0x10, 0x00, 0x00, 0x01, 0x10, static_cast<BYTE>(sub), 0x00, 0x00}};
}

constexpr GUID kClsidZip = MakeHandlerGuid(0x01);
constexpr GUID kClsidBZip2 = MakeHandlerGuid(0x02);
constexpr GUID kClsidRar = MakeHandlerGuid(0x03);
constexpr GUID kClsidArj = MakeHandlerGuid(0x04);
constexpr GUID kClsidZ = MakeHandlerGuid(0x05);
constexpr GUID kClsidLzh = MakeHandlerGuid(0x06);
constexpr GUID kClsid7z = MakeHandlerGuid(0x07);
constexpr GUID kClsidCab = MakeHandlerGuid(0x08);
constexpr GUID kClsidNsis = MakeHandlerGuid(0x09);
constexpr GUID kClsidLzma = MakeHandlerGuid(0x0A);
constexpr GUID kClsidXz = MakeHandlerGuid(0x0C);
constexpr GUID kClsidPpmd = MakeHandlerGuid(0x0D);
constexpr GUID kClsidZstd = MakeHandlerGuid(0x0E);
constexpr GUID kClsidRar5 = MakeHandlerGuid(0xCC);
constexpr GUID kClsidSplit = MakeHandlerGuid(0xEA);
constexpr GUID kClsidGZip = MakeHandlerGuid(0xEF);
constexpr GUID kClsidTar = MakeHandlerGuid(0xEE);
constexpr GUID kClsidIso = MakeHandlerGuid(0xE7);
constexpr GUID kClsidWim = MakeHandlerGuid(0xE6);
// 不包含 DMG：macOS 的安装包（.dmg）不该被 Windows 解压工具默认打开；
// 它按内容也能命中 DmgHandler，所以必须从尝试列表里整个拿掉。
constexpr GUID kClsidUdf = MakeHandlerGuid(0xE0);
constexpr GUID kClsidCpio = MakeHandlerGuid(0xED);
constexpr GUID kClsidRpm = MakeHandlerGuid(0xEB);
constexpr GUID kClsidAr = MakeHandlerGuid(0xEC);
constexpr GUID kClsidChm = MakeHandlerGuid(0xE9);
constexpr GUID kClsidBase64 = MakeHandlerGuid(0xC5);
constexpr GUID kClsidVhd = MakeHandlerGuid(0xDC);
constexpr GUID kClsidVhdx = MakeHandlerGuid(0xC4);
constexpr GUID kClsidQcow = MakeHandlerGuid(0xCA);
constexpr GUID kClsidVdi = MakeHandlerGuid(0xC9);
constexpr GUID kClsidVmdk = MakeHandlerGuid(0xC8);

constexpr GUID kIidIInArchive = MakeIfaceGuid(6, 0x60);
constexpr GUID kIidIOutArchive = MakeIfaceGuid(6, 0xA0);
constexpr GUID kIidISetProperties = MakeIfaceGuid(6, 0x03);

// 打开时依次尝试的 handler。顺序即猜测优先级：常见容器在前。
constexpr GUID kAllHandlers[] = {
    kClsid7z,   kClsidZip,  kClsidRar,  kClsidRar5, kClsidTar,  kClsidGZip,
    kClsidBZip2, kClsidXz,  kClsidZstd, kClsidLzma, kClsidPpmd, kClsidCab,
    kClsidIso,  kClsidUdf,  kClsidWim,  kClsidLzh,  kClsidArj,  kClsidZ,
    kClsidNsis, kClsidChm,  kClsidCpio, kClsidRpm,  kClsidAr,
    kClsidBase64, kClsidSplit, kClsidVhd, kClsidVhdx, kClsidQcow, kClsidVdi,
    kClsidVmdk,
};

// 7-Zip 静态库的入口（Z7StaticExports.cpp 导出，与官方 7z.dll 同名）。
IInArchive* CreateInArchive(const GUID& clsId);
IOutArchive* CreateOutArchive(const GUID& clsId);

// 按扩展名推断容器格式。
GUID FormatFromExtension(const std::wstring& ext);
const wchar_t* FormatNameFromExtension(const std::wstring& ext);
// 按「真正打开它的 handler」取格式显示名；未收录返回 nullptr。
const wchar_t* FormatNameFromClsid(const GUID& clsId);

// 可创建的压缩格式。
struct FormatInfo {
  const wchar_t* name;   // 下拉显示名，如 L"TAR.GZ"
  const wchar_t* ext;    // 主扩展名，含点
  GUID clsId;
  bool singleFile;       // 只能容纳一个文件（gzip/bzip2/xz）
  bool tarWrapped;       // 先打 tar 再压缩（TAR.GZ 等）
  bool solidCapable;     // 支持固实
  int maxLevel;          // 最高档位（0 表示只能存储）
};

const FormatInfo* Formats();
int FormatCount();
int FormatIndexByName(const wchar_t* name);

}  // namespace z7
