#pragma once

#include "channel.h"

namespace codev {
struct Subscription {
  Link link;
  string project;
  bool deltas = false;
  int64_t sequence = -1;
};

// Owned by the desktop pipe reader. Keep one baseline for the active
// turn, regardless of how many peers subscribe to that project.
class TurnStream {
  Json previous;

 public:
  Json advance(const Json& state);
};
}  // namespace codev
