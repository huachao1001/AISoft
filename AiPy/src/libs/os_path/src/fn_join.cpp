// `os.path.join(a, b, ...)` —— 依次拼路径。
//
// ── 为什么是变参 ──
//
// 早先只收两段，理由是「AiPy 没有列表展开，脚本写不出 join(*parts)，收变参
// 会让人以为能一次拼完」。那个理由只对了一半：两段确实够用（嵌套调用），
// 但**多传的实参会被静默丢掉**——`join(root, "docs", "guide.md")` 得到
// `root/docs`，然后 `open(..., "w")` 报「没有访问权限」（那是个目录）。
// 报错指向的是一次正常的写文件调用，与真正的原因隔着一层。
//
// CPython 的 join 本来就是变参，实参个数等于段数。这里照做：循环把每一段
// 接到结果上，语义与只有两段时逐字相同。
//
// ── 绝对路径覆盖前面所有段 ──
//
// 这是 CPython 的语义，也是唯一说得通的：`join("C:/a", "D:/b")` 应该得到
// `D:/b`——那一段是绝对的，它本身就指明了完整位置。拼成 `C:/a/D:/b` 会
// 得到一个磁盘上不存在的路径，而那种错误只有在真的去打开时才暴露。
#include "aipy/pylib.h"

#include <string>

namespace {

bool IsSeparator(char c) { return c == '\\' || c == '/'; }

// 这一段是不是「从根开始」：`C:\x`、`\x`、`/x`、`\\server\share`。
bool IsAbsolute(const std::string& path) {
  if (path.empty()) return false;
  if (IsSeparator(path[0])) return true;
  // `C:` 后跟分隔符才算绝对。`C:foo` 是「C 盘当前目录下的 foo」，
  // 在拼路径的语境里当成相对段更安全（不会把前一段悄悄丢掉）。
  return path.size() >= 3 && path[1] == ':' && IsSeparator(path[2]);
}

// 把一段接到结果尾部。`out` 为空时它就是那一段本身。
void AppendSegment(std::string& out, const std::string& segment) {
  // 空段不改变结果。CPython 的 `join("a", "")` 得到 `"a/"`，那个多余的
  // 分隔符在「拼文件名」的语境里只是噪音，而这里的所有调用点都在拼
  // 「目录 + 名字」。
  if (segment.empty()) return;
  // 绝对段从根开始，前面拼的全部作废。
  if (IsAbsolute(segment)) {
    out = segment;
    return;
  }
  if (out.empty()) {
    out = segment;
    return;
  }

  const bool outEndsWithSeparator = IsSeparator(out.back());
  const bool segmentStartsWithSeparator = IsSeparator(segment[0]);
  if (outEndsWithSeparator && segmentStartsWithSeparator) {
    // 两段各自都带分隔符：只留一个。两侧都保留会得到 `a\\b`，Windows 上
    // 能打开，但显示出来是坏的。
    out.append(segment.c_str() + 1);
  } else if (outEndsWithSeparator || segmentStartsWithSeparator) {
    out.append(segment);
  } else {
    // 分隔符跟结果已有的风格走：`C:/a` 拼出来是 `C:/a/b`，`C:\a` 是
    // `C:\a\b`。统一换成 `\` 会让「本来就写 `/` 的路径」显示成另一种样子。
    out.push_back(out.find('/') != std::string::npos ? '/' : '\\');
    out.append(segment);
  }
}

aipy::Value joinImpl(const aipy::Value* args, int count) {
  // 单参数就是它自己：`join("a")` 在 CPython 里也返回 "a"。
  if (count < 1) return aipy::Value("");
  std::string out;
  bool hasSegment = false;
  for (int i = 0; i < count; ++i) {
    const std::string segment = args[i].toString();
    // 空段不改变结果，但它不影响「第一段是谁」的判定——`join("", "a")`
    // 仍然得到 `"a"`（与只有两段时的行为一致）。
    if (segment.empty()) continue;
    if (!hasSegment) {
      out = segment;
      hasSegment = true;
      continue;
    }
    AppendSegment(out, segment);
  }
  return aipy::Value(out);
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_path, "os.path", join, joinImpl);
