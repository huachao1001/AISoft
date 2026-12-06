// `setup.is_elevated()` —— 当前进程是否已提权。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

namespace {

aipy::Value isElevatedImpl(const aipy::Value*, int) {
  return aipy::Value(aipy::setup::isElevated());
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, is_elevated, isElevatedImpl);
