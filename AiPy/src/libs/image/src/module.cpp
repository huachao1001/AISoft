// `image` 模块注册。每个函数在各自的 fn_*.cpp 里登记，按需链接才能精确到
// 函数——只想知道尺寸的脚本不该把编码器拖进产物。
#include "aipy/pylib.h"

AIPY_PYLIB_MODULE(image);
