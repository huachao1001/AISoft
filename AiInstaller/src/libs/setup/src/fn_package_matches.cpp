// `setup.package_matches(path, target)` —— 包内文件与目标文件内容是否逐字节相同。
//
// ── 为什么要有这条 ──
// 重装时的「已存在就跳过」原本按文件大小判断，而两个版本的 dll 可以字节数
// 完全相同、内容不同（实测两个版本的 dll 都是 179200 字节，只差 PE
// 时间戳 4 个字节）。于是重装静默跳过了该更新的文件，症状是「改了代码、
// 装了、还是旧行为」，而安装过程一切正常。
//
// 判据只能是内容。包内文件要先解压才能比，所以这条比 `package_file_size`
// 贵——但它只在「大小恰好相同」时才需要，那次解压换掉的是一整类难查的缺陷。
//
// 目标不存在、读不了、包里没有这份文件，一律返回 false（= 需要安装）。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "package.h"
#include "script_util.h"

namespace {

aipy::Value packageMatchesImpl(const aipy::Value* args, int count) {
  const std::string relative = aipy::setup::script::argText(args, count, 0);
  const std::string target = aipy::setup::script::argText(args, count, 1);
  if (relative.empty() || target.empty()) return aipy::Value(false);

  aipy::setup::pkg::Package package;
  std::string error;
  if (!package.openSelf(error)) return aipy::Value(false);
  const aipy::setup::pkg::File* file = package.find(relative);
  if (file == nullptr) return aipy::Value(false);
  return aipy::Value(package.matchesTarget(*file, target));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, package_matches, packageMatchesImpl);
