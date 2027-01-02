#pragma once
#include <sqlite3.h>

#include "protocol.h"
namespace codev {
struct Device {
  string id, user, name, kind;
};
class Accounts {
  sqlite3* db = nullptr;
  std::mutex mutex;

 public:
  explicit Accounts(const char* path);
  ~Accounts() { sqlite3_close(db); }
  void create(const string& user, const string& password);
  Json login(const Json& request);
  Device authenticate(const string& token);
  void revoke(const string& user, const string& id);
  Json list(const string& user);
};
}  // namespace codev
