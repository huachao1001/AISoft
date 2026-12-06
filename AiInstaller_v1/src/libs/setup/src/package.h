// 安装包读取的内部契约（只给本库用，不进公共头）。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace aipy {
namespace setup {
namespace pkg {

// 清单里的一个文件。
struct File {
  std::string path;        // 安装后的相对路径
  std::uint64_t offset = 0;  // 压缩块相对载荷区起点的偏移
  std::uint64_t size = 0;    // 解压后的字节数
  std::uint64_t packedSize = 0;  // 压缩块字节数
  bool install = true;
};

// 打开当前进程的 exe 并定位包。
// 返回 false 表示这不是打包过的安装器：error 为空是「没打包」，非空是「损坏」。
class Package {
 public:
  bool openSelf(std::string& error);

  const std::string& manifestText() const { return manifestText_; }
  const std::vector<File>& files() const { return files_; }
  bool hasPayload() const { return payloadSize_ > 0; }

  const File* find(const std::string& relativePath) const;

  // 解压到 targetPath（父目录自动建）。返回空串表示成功。
  std::string extractFile(const File& file, const std::string& targetPath) const;

  // 包里的这份文件与 targetPath 的内容是否**逐字节相同**。
  //
  // ── 为什么必须比内容，不能比大小 ──
  // 重装时「大小相同就跳过」看起来是优化，实际会静默跳过该更新的文件：
  // 实测两个版本的 dll 都是 179200 字节，只差 PE 时间戳 4 个
  // 字节，于是重装之后跑的还是旧库。这类缺陷的症状是「改了代码、装了、
  // 还是旧行为」，而所有环节都不报错。
  //
  // targetPath 不存在或读不了时返回 false（那就是「需要装」）。
  // 安装包里没有这份文件时返回 false。
  bool matchesTarget(const File& file, const std::string& targetPath) const;

  // 把安装器本体（去掉清单与压缩块）复制到 targetPath。
  std::string copySelfTo(const std::string& targetPath) const;

 private:
  std::uint64_t bundleStartOfSelf() const;
  static std::string copyRange(void* source, void* target, std::uint64_t offset,
                               std::uint64_t size);

  std::string selfPath_;
  bool packaged_ = false;
  std::string manifestText_;
  std::vector<File> files_;
  std::uint64_t dataOffset_ = 0;
  std::uint64_t manifestSize_ = 0;
  std::uint64_t payloadBase_ = 0;
  std::uint64_t payloadSize_ = 0;
};

// 解析清单的 [files] 段。
bool parseManifestFiles(const std::string& text, std::vector<File>& out,
                        std::string& error);

// 把清单写进一个已存在的 AiPy 产物（载荷为空）。
std::string embedManifestIn(const std::string& exePath, const std::string& manifestText);

}  // namespace pkg
}  // namespace setup
}  // namespace aipy
