#include "aipy/pylib.h"
#include "chat_preview.h"

namespace {

aipy::Value chatPreviewImpl(const aipy::Value*, int) {
  return aipy::ui::wrapView(std::make_shared<agentclient::ChatPreview>());
}

}  // namespace

AIPY_PYLIB_FUNCTION(agentui, chat_preview, chatPreviewImpl);
