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

// The service keeps its own folder in order. `program` is the full path of the program in its version folder.

// Puts this program at the path that the contract promises to all apps, and into the Windows list of installed apps.
void offer(const std::filesystem::path& program);
// Notes that this version did a job. `connect` takes such a version before all others.
void note_good_job(const std::filesystem::path& program);

// Removes old versions, and changes to a newer one that an app or an update brought.
class Upkeep {
 public:
  // `line` is the address of this service. `report` gets one line of JSON for each change.
  Upkeep(std::filesystem::path program, std::string line, std::function<void(const std::string&)> report);
  // For a call each second. `quiet`: no job came for a minute. `models` is Models::loaded(). True when a newer version has taken
  // the address. Then this service has to end.
  bool look(bool quiet, const std::string& models);

 private:
  using Clock = std::chrono::steady_clock;
  void clean_up();
  bool change(const std::filesystem::path& folder, const std::string& models);

  const std::filesystem::path program_;
  const std::string line_;
  const std::function<void(const std::string&)> report_;
  Clock::time_point next_day_ = Clock::now(), seen_ = Clock::time_point::max();
  std::filesystem::path tried_;  // today
};
// Ends the service and removes all that modelkettle has put on this computer.
int uninstall();
