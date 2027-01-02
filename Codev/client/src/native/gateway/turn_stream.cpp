#include "turn_stream.h"

namespace codev {
Json TurnStream::advance(const Json& state) {
  Json delta;
  if (state.at("finished") == true) {
    previous = nullptr;
    return delta;
  }
  if (previous.is_object() && previous.at("run") == state.at("run")) {
    const auto& text = state.at("text").get_ref<const string&>();
    const auto& prefix = previous.at("text").get_ref<const string&>();
    if (text.compare(0, prefix.size(), prefix) == 0) {
      delta = Json::object();
      for (const auto& field : state.items()) {
        const auto& name = field.key();
        if (name == "text") continue;
        if ((name == "prompt" || name == "inputs") &&
            previous.at(name) == field.value())
          continue;
        // Approval fields are always replaced, never merged.
        delta[name] = field.value();
      }
      delta["base"] = previous.at("seq");
      delta["append"] = text.substr(prefix.size());
    }
  }
  previous = state;
  return delta;
}
}  // namespace codev
