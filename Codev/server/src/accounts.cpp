#include "accounts.h"
namespace codev {
namespace {
struct Query {
  sqlite3_stmt* s = nullptr;
  Query(sqlite3* db, const char* sql, std::initializer_list<string> args) {
    require(sqlite3_prepare_v2(db, sql, -1, &s, nullptr) == SQLITE_OK,
            "database unavailable");
    int i = 1;
    for (auto& arg : args)
      sqlite3_bind_text(s, i++, arg.data(), int(arg.size()), SQLITE_TRANSIENT);
  }
  ~Query() { sqlite3_finalize(s); }
  bool row() {
    int rc = sqlite3_step(s);
    require(rc == SQLITE_ROW || rc == SQLITE_DONE, "database operation failed");
    return rc == SQLITE_ROW;
  }
  string at(int i) {
    return reinterpret_cast<const char*>(sqlite3_column_text(s, i));
  }
};
bool validName(const string& s) {
  return s.size() && s.size() <= 80 &&
         std::none_of(s.begin(), s.end(),
                      [](unsigned char c) { return c < 32 || c == 127; });
}
}  // namespace
Accounts::Accounts(const char* path) {
  require(sqlite3_open(path, &db) == SQLITE_OK, "unable to open database");
  sqlite3_busy_timeout(db, 3000);
  require(
      sqlite3_exec(db,
                   "PRAGMA foreign_keys=ON;"
                   "CREATE TABLE IF NOT EXISTS users(user TEXT PRIMARY "
                   "KEY,salt TEXT NOT NULL,hash TEXT NOT NULL);"
                   "CREATE TABLE IF NOT EXISTS devices(id TEXT PRIMARY "
                   "KEY,user TEXT REFERENCES users(user),"
                   "name TEXT,kind TEXT,token TEXT UNIQUE,expires INTEGER);",
                   nullptr, nullptr, nullptr) == SQLITE_OK);
}
void Accounts::create(const string& user, const string& password) {
  require(validName(user));
  string salt = secret(16);
  Query(db, "INSERT INTO users VALUES(?,?,?)",
        {user, salt, passwordHash(password, salt)})
      .row();
}
Json Accounts::login(const Json& request) {
  string user = request.at("user"), password = request.at("password"),
         name = request.at("name"), kind = request.at("kind");
  require(validName(user) && validName(name) && password.size() <= 256 &&
          (kind == "agent" || kind == "client"));
  string salt = secret(16), hash;
  {
    Lock guard(mutex);
    Query q(db, "SELECT salt,hash FROM users WHERE user=?", {user});
    if (q.row()) {
      salt = q.at(0);
      hash = q.at(1);
    }
  }
  require(equal(passwordHash(password, salt), hash), "invalid login");
  auto token = secret(32), id = secret(16);
  Lock guard(mutex);
  Query(db, "DELETE FROM devices WHERE expires<=unixepoch()", {}).row();
  Query(db, "INSERT INTO devices VALUES(?,?,?,?,?,unixepoch()+2592000)",
        {id, user, name, kind, digest(token)})
      .row();
  return {{"id", id}, {"token", token}};
}
Device Accounts::authenticate(const string& token) {
  require(isHex(token, 64));
  Lock guard(mutex);
  Query q(db,
          "SELECT id,user,name,kind FROM devices WHERE token=? AND "
          "expires>unixepoch()",
          {digest(token)});
  require(q.row(), "unauthorized");
  return {q.at(0), q.at(1), q.at(2), q.at(3)};
}
void Accounts::revoke(const string& user, const string& id) {
  Lock guard(mutex);
  Query(db, "DELETE FROM devices WHERE user=? AND id=?", {user, id}).row();
}
Json Accounts::list(const string& user) {
  Lock guard(mutex);
  Query q(
      db,
      "SELECT id,name,kind FROM devices WHERE user=? AND expires>unixepoch()",
      {user});
  Json out = Json::array();
  while (q.row())
    out.push_back({{"id", q.at(0)}, {"name", q.at(1)}, {"kind", q.at(2)}});
  return out;
}
}  // namespace codev
