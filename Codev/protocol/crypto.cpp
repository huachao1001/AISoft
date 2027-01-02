#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include "protocol.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

namespace codev {
namespace {
using Byte = unsigned char;
const Byte* ptr(const string& text) {
  return reinterpret_cast<const Byte*>(text.data());
}
string hex(const Byte* bytes, size_t size) {
  constexpr char digits[] = "0123456789abcdef";
  string result(size * 2, '0');
  for (size_t i = 0; i < size; ++i) {
    result[2 * i] = digits[bytes[i] >> 4];
    result[2 * i + 1] = digits[bytes[i] & 15];
  }
  return result;
}
string decodeHex(const string& text) {
  require(text.size() % 2 == 0 && isHex(text, text.size()));
  auto digit = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
  string raw(text.size() / 2, '\0');
  for (size_t i = 0; i < raw.size(); ++i)
    raw[i] = char(16 * digit(text[2 * i]) + digit(text[2 * i + 1]));
  return raw;
}
}  // namespace
string secret(size_t bytes) {
  std::vector<Byte> result(bytes);
  require(RAND_bytes(result.data(), int(bytes)) == 1);
  return hex(result.data(), bytes);
}
string digest(const string& s) {
  Byte bytes[32];
  require(EVP_Digest(s.data(), s.size(), bytes, nullptr, EVP_sha256(),
                     nullptr) == 1);
  return hex(bytes, sizeof(bytes));
}
bool equal(const string& a, const string& b) {
  return a.size() == b.size() &&
         CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}
string passwordHash(const string& password, const string& salt) {
  Byte bytes[32];
  require(PKCS5_PBKDF2_HMAC(password.data(), int(password.size()), ptr(salt),
                            int(salt.size()), 600000, EVP_sha256(),
                            sizeof(bytes), bytes) == 1);
  return hex(bytes, sizeof(bytes));
}
string readPassword() {
  std::cerr << "Password: ";
#ifdef _WIN32
  auto handle = GetStdHandle(STD_INPUT_HANDLE);
  DWORD mode{};
  bool terminal = GetConsoleMode(handle, &mode);
  if (terminal) require(SetConsoleMode(handle, mode & ~ENABLE_ECHO_INPUT) != 0);
#else
  termios saved{};
  bool terminal = tcgetattr(STDIN_FILENO, &saved) == 0;
  if (terminal) {
    auto mode = saved;
    mode.c_lflag &= ~ECHO;
    require(tcsetattr(STDIN_FILENO, TCSANOW, &mode) == 0);
  }
#endif
  string password;
  std::getline(std::cin, password);
#ifdef _WIN32
  if (terminal) SetConsoleMode(handle, mode);
#else
  if (terminal) tcsetattr(STDIN_FILENO, TCSANOW, &saved);
#endif
  std::cerr << '\n';
  require(password.size() >= 12 && password.size() <= 256,
          "password must be 12-256 bytes");
  return password;
}
// Web Crypto AES-GCM wire format: 96-bit random IV || ciphertext || 128-bit
// tag.
string seal(const string& key, const string& aad, const Json& data) {
  require(isHex(key, 64));
  auto raw = decodeHex(key);
  auto plain = encode(data);
  std::vector<Byte> buf(12 + plain.size() + 16);
  std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx(
      EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  auto c = ctx.get();
  int n = 0, m = 0;
  require(c && RAND_bytes(buf.data(), 12) == 1 &&
          EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), nullptr, ptr(raw),
                             buf.data()) == 1 &&
          EVP_EncryptUpdate(c, nullptr, &n, ptr(aad), int(aad.size())) == 1 &&
          EVP_EncryptUpdate(c, buf.data() + 12, &n, ptr(plain),
                            int(plain.size())) == 1 &&
          EVP_EncryptFinal_ex(c, buf.data() + 12 + n, &m) == 1 &&
          EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16,
                              buf.data() + 12 + n + m) == 1);
  return hex(buf.data(), buf.size());
}
Json openBox(const string& key, const string& aad, const string& data) {
  require(isHex(key, 64) && data.size() >= 56 &&
          data.size() <= 8 * 1024 * 1024);
  auto raw = decodeHex(key), bytes = decodeHex(data);
  std::vector<Byte> buf(bytes.size());
  std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx(
      EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  auto c = ctx.get();
  int n = 0, m = 0;
  require(c &&
          EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), nullptr, ptr(raw),
                             ptr(bytes)) == 1 &&
          EVP_DecryptUpdate(c, nullptr, &n, ptr(aad), int(aad.size())) == 1 &&
          EVP_DecryptUpdate(c, buf.data(), &n, ptr(bytes) + 12,
                            int(bytes.size() - 28)) == 1 &&
          EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16,
                              bytes.data() + bytes.size() - 16) == 1 &&
          EVP_DecryptFinal_ex(c, buf.data() + n, &m) == 1);
  return Json::parse(buf.data(), buf.data() + n + m);
}
}  // namespace codev
