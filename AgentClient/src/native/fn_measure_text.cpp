#include "aipy/pylib.h"
#include "platform/native.h"

namespace {

aipy::Value measureTextImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(0LL);
  const std::string text = args[0].toString();
  int size = count >= 2 ? static_cast<int>(args[1].toInt()) : 13;
  if (size < 1) size = 13;
  const bool bold = count >= 3 && args[2].toBool();
  const bool mono = count >= 4 && args[3].toBool();
  const bool italic = count >= 5 && args[4].toBool();
  const std::string family = count >= 6 ? args[5].toString() : std::string();
  return aipy::Value(static_cast<long long>(
      aipy::ui::native::advanceTextStyled(text, size, bold, mono, italic,
                                          family)));
}

}  // namespace

AIPY_PYLIB_FUNCTION(agentui, measure_text, measureTextImpl);
