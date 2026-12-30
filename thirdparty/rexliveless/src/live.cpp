#include "live.h"

#include <cctype>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace rexglue_guide {

const char* ThisPlatform() {
#if defined(__APPLE__)
  return "macos";
#elif defined(_WIN32)
  return "windows";
#elif defined(__linux__)
  return "linux";
#else
  return "";
#endif
}

std::string ValidateGamertag(const std::string& gamertag) {
  if (gamertag.empty()) return "Enter a gamertag.";
  if (gamertag.size() > 15) return "Gamertags can be up to 15 characters.";
  if (!std::isalpha(static_cast<unsigned char>(gamertag[0]))) return "Gamertags must start with a letter.";
  for (size_t i = 0; i < gamertag.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(gamertag[i]);
    if (c == ' ') {
      if (gamertag[i - 1] == ' ' || i + 1 == gamertag.size()) return "Gamertags can't have double or trailing spaces.";
    } else if (!std::isalnum(c)) {
      return "Gamertags can only use letters, numbers and spaces.";
    }
  }
  return {};
}

namespace live {
namespace {

std::mutex g_mutex;
Backend* g_backends[kMaxUsers] = {};
std::vector<std::function<void(Backend&)>> g_work;

}  // namespace

LiveSnapshot Snapshot(int user) {
  std::lock_guard lock(g_mutex);
  if (user < 0 || user >= kMaxUsers || !g_backends[user]) return LiveSnapshot{};
  return g_backends[user]->Snapshot();
}

bool Online() {
  const LiveSnapshot s = Snapshot();
  return s.signed_in && s.connected;
}

void Post(std::function<void(Backend&)> work) {
  std::lock_guard lock(g_mutex);
  g_work.push_back(std::move(work));
}

void Attach(int user, Backend* backend) {
  if (user < 0 || user >= kMaxUsers) return;
  std::lock_guard lock(g_mutex);
  g_backends[user] = backend;
}

void Pump() {
  std::vector<std::function<void(Backend&)>> work;
  Backend* backend;
  {
    std::lock_guard lock(g_mutex);
    work.swap(g_work);
    backend = g_backends[0];
  }
  if (!backend) return;
  for (auto& w : work) w(*backend);
}

}  // namespace live
}  // namespace rexglue_guide
