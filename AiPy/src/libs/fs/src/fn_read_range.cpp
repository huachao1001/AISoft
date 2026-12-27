// `fs.read_range(path, offset, length=-1)` —— 读取文件的一段原始字节。
//
// 返回 bytes；失败返回 None。文本解码由调用方决定：会话 JSONL 与文本预览
// 都可以按 UTF-8 解码，二进制文件则直接以原始字节做十六进制视图。
#include "aipy/fs/io.h"
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value readRangeImpl(const aipy::Value* args, int count) {
  if (count < 2) return aipy::Value();
  const std::string path = args[0].toString();
  const long long offset = static_cast<long long>(args[1].toInt());
  const long long length = count >= 3 ? static_cast<long long>(args[2].toInt()) : -1LL;
  std::string data;
  std::string error;
  if (!aipy::fs::readRange(path, offset, length, &data, &error)) {
    if (!error.empty()) aipy::diagnose(error);
    return aipy::Value();
  }
  return aipy::Value::bytes(std::move(data));
}

}  // namespace

AIPY_PYLIB_FUNCTION(fs, read_range, readRangeImpl);
