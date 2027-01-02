#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <json.hpp>
#include <map>
#include <memory>
#include <mutex>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace codev {
using Json = nlohmann::json;
using std::string;
using Lock = std::lock_guard<std::mutex>;
inline void require(bool ok, const char* why = "invalid request") {
  if (!ok) throw std::runtime_error(why);
}
inline int64_t now() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}
inline bool isHex(const string& value, size_t length) {
  return value.size() == length &&
         value.find_first_not_of("0123456789abcdef") == string::npos;
}
inline string encode(const Json& data) {
  return data.dump(-1, ' ', false, Json::error_handler_t::replace);
}
string secret(size_t bytes);
string digest(const string&);
bool equal(const string&, const string&);
string passwordHash(const string& password, const string& salt);
string readPassword();
string seal(const string& key, const string& aad, const Json& data);
Json openBox(const string& key, const string& aad, const string& data);
inline string address(const string& from, const string& to, const string& src,
                      const string& dst) {
  return "codev/1/" + from + "/" + to + "/" + src + "/" + dst;
}
}  // namespace codev
