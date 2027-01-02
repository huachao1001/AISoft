#pragma once
#include "protocol.h"
namespace codev {
inline bool includes(const Json& array, const string& item) {
  return array.is_array() &&
         std::find(array.begin(), array.end(), item) != array.end();
}
inline bool permitted(const Json& peer, const string& right) {
  return peer.contains("rights") && includes(peer.at("rights"), right);
}
bool validOrigin(const string& url);
Json loadConfig(const string& path);
void saveConfig(const string& path, const Json& config);
int configure(int argc, char** argv);
Json login(const string& server, const Json& params);
void output(const Json& message);
}  // namespace codev
