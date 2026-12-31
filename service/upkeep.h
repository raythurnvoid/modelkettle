#pragma once
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <string>

// The tests have shorter ones.
#ifndef DAY_SECONDS
#define DAY_SECONDS 86400
#define MINUTE_SECONDS 60
#endif
constexpr std::chrono::seconds a_day{DAY_SECONDS}, a_minute{MINUTE_SECONDS};
// The exit code of a newer version that works but cannot take over yet.
constexpr int try_later = 4;

// The values of our releases, from release.cpp. The fake program of the tests has its own.
struct Release {
  std::string entry;    // our name in the Windows list of installed apps. Empty: this folder is not in the list
  std::string address;  // where the releases are
  std::string key;      // the public key that checks them: X and Y of a P-256 key, as hex. Empty: no updates
};
Release release(const std::filesystem::path& home);

// Puts this program at the path that the contract promises to all apps, and into the Windows list of installed apps.
// Gives the reason if the program could not take that path.
std::string offer(const std::filesystem::path& program);
// The commands `remove` and `update`.
int uninstall();
std::string update(const std::filesystem::path& program);

// Removes old versions and switches to one the user has installed.
struct Upkeep {
  const std::filesystem::path program;
  const std::string line;  // the address of this service
  const std::function<void(const std::string&)> report;  // gets one line of JSON for each change

  // They free the card memory of the text models while a newer version tests itself. See Models.
  const std::function<void()> pause_texts;
  const std::function<void(bool replaced)> resume_texts;

  // For a call each second. `quiet`: nobody works, and no job came for a minute or a model has to leave now. `models` is
  // State::loaded of Models. `broken`: a model does not work with this version. True when this service has to end: a newer version
  // has the address, or the user removes modelkettle.
  bool look(bool quiet, const std::string& models, bool broken);
  bool change(const std::filesystem::path& folder, const std::string& models);
  void clean_up();
  // Speech does not work with this version, and never did. An older version starts first after a restart, if there is one.
  void put_back();

  // A newer version waits for its test. It needs a loaded model for that, so none must leave now.
  bool waits = false;
  bool remove_old_program = true;
  std::chrono::steady_clock::time_point next_day = std::chrono::steady_clock::now();
  std::map<std::filesystem::path, std::chrono::steady_clock::time_point> retry_change;
};
