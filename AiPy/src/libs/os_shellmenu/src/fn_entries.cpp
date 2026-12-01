// `os.shellmenu.entries(target="files")` —— 列出本库在某目标下登记的项。
//
// 返回 id 的列表。为什么只列本库登记的：`entriesOf` 只读
// `*\shell\<id>` 那一层，而系统与别的程序装的项也在那里——不区分的话
// 「我装了哪些」这个问题就没有答案。
#include "aipy/os_shellmenu/shellmenu.h"
#include "aipy/pylib.h"

#include <string>
#include <vector>

namespace {

aipy::Value entriesImpl(const aipy::Value* args, int count) {
  const std::string target = count >= 1 ? args[0].toString() : "files";
  aipy::Value::List out;
  const std::vector<std::string> ids =
      aipy::os_shellmenu::entriesOf(target);
  for (std::size_t i = 0; i < ids.size(); ++i) {
    out.push_back(aipy::Value(ids[i]));
  }
  return aipy::Value::list(std::move(out));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_shellmenu, "os.shellmenu", entries, entriesImpl);
