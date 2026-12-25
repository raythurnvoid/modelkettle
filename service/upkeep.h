#pragma once
#include <chrono>
#include <filesystem>
#include <functional>
#include <string>

// The tests have shorter ones.
#ifndef DAY_SECONDS
#define DAY_SECONDS 86400
#define MINUTE_SECONDS 60
#endif
constexpr std::chrono::seconds a_day{DAY_SECONDS}, a_minute{MINUTE_SECONDS};
// The exit code of a newer version that works, but slower than the one that started it.
constexpr int slower_now = 4;

// The values of our releases, from release.cpp. The fake program of the tests has its own.
struct Release {
  std::string entry;    // our name in the Windows list of installed apps. Empty: this folder is not in the list
  std::string address;  // where the releases are
  std::string key;      // the public key that checks them: X and Y of a P-256 key, as hex. Empty: no updates
};
Release release(const std::filesystem::path& home);

// Puts this program at the path that the contract promises to all apps, and into the Windows list of installed apps.
void offer(const std::filesystem::path& program);
// The commands `remove` and `updates`.
int uninstall();
int updates(const std::string& wish);

// Keeps the home folder in order while the service runs: removes old versions, gets newer ones and changes to them.
struct Upkeep {
  const std::filesystem::path program;
  const std::string line;  // the address of this service
  const std::function<void(const std::string&)> report;  // gets one line of JSON for each change

  // For a call each second. `quiet`: no job came for a minute. `models` is Models::loaded(). True when this service has to
  // end: a newer version has the address, or the user removes modelkettle.
  bool look(bool quiet, const std::string& models);
  bool change(const std::filesystem::path& folder, const std::string& models);
  void update();
  void clean_up();

  std::chrono::steady_clock::time_point next_day = std::chrono::steady_clock::now(), seen = std::chrono::steady_clock::time_point::max();
  std::filesystem::path tried;  // today
};
