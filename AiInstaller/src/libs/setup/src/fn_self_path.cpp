// `setup.self_path()` —— 当前 exe 的完整路径。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

namespace {

aipy::Value selfPathImpl(const aipy::Value*, int) {
  return aipy::Value(aipy::setup::selfPath());
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, self_path, selfPathImpl);
