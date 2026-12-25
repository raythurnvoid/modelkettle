#include "upkeep.h"
#include "connect.h"
#include "json.h"
#include "release.h"
#include "system.h"
#include "worker.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;

void offer(const std::filesystem::path& program) {
  std::error_code error;
  if (!std::filesystem::equivalent(program, program.filename(), error)) {
    // A second name for the same file. It takes the place in one step, so an app always finds a program.
    const auto next = program.parent_path().parent_path() / ("new-" + random_hex(8));
    std::filesystem::create_hard_link(program, next, error);
    std::filesystem::rename(next, program.filename(), error);
    std::filesystem::remove(next, error);
  }
  const auto home = std::filesystem::current_path();
  if (const auto entry = release(home).entry; !entry.empty()) list_app(entry, program.parent_path().filename().string(), home / program.filename());
}

void note_good_job(const std::filesystem::path& program) {
  if (const auto works = program.parent_path() / "works"; !std::filesystem::exists(works)) std::ofstream{works};
}

Upkeep::Upkeep(std::filesystem::path program, std::string line, std::function<void(const std::string&)> report)
    : program_(std::move(program)), line_(std::move(line)), report_(std::move(report)) {}

bool Upkeep::look(bool quiet, const std::string& models) try {
  const auto now = Clock::now();
  if (now >= next_day_) {
    next_day_ = now + a_day;
    tried_.clear();
    clean_up();
  }
  auto newest = program_.parent_path();
  for (const auto& folder : installed(newest.parent_path()))
    if (version_of(folder) > version_of(newest) && !std::filesystem::exists(folder / "failed")) newest = folder;
  seen_ = newest == program_.parent_path() ? Clock::time_point::max() : std::min(seen_, now);
  // While the new one loads, a job can take a second longer. So nobody should work now, but a day is long enough to wait.
  if (now < seen_ || newest == tried_ || models.empty() || !(quiet || now >= seen_ + a_day)) return false;
  tried_ = newest;
  return change(newest, models);
} catch (const std::exception& error) {
  // The service goes on without it.
  report_("{\"event\":\"error\",\"reason\":" + quote(error.what()) + "}");
  return false;
}

// Starts the newer version next to this one. It takes the address after it has done a job with each model (see serve in main.cpp).
bool Upkeep::change(const std::filesystem::path& folder, const std::string& models) {
  const auto version = quote(folder.filename().string());
  report_("{\"event\":\"change\",\"version\":" + version + "}");
  const auto next = start_service(folder / program_.filename(), std::filesystem::current_path(), models);
  std::optional<int> code = 1;
  // At the first start of a new version the driver of the card can need minutes.
  for (const auto end = Clock::now() + 10 * a_minute; next && !(code = exit_code(next)) && Clock::now() < end; std::this_thread::sleep_for(50ms)) {
    const auto line = read_address(std::filesystem::current_path());
    if (line == line_ || !is_real(line)) continue;
    leave_address();
    return true;
  }
  if (next) end_service(next);
  // It can have ended in the middle of the change.
  write_address(line_);
  if (code == slower_now) return false;
  std::ofstream{folder / "failed"};
  report_("{\"event\":\"failed\",\"while\":\"change\",\"version\":" + version + "}");
  return false;
}

void Upkeep::clean_up() {
  const auto own = program_.parent_path(), versions = own.parent_path();
  const auto day_ago = std::filesystem::file_time_type::clock::now() - a_day;
  std::error_code error;
  const auto works = std::filesystem::last_write_time(own / "works", error);
  if (error || works > day_ago) return;
  // This one and the last one before it that works stay.
  bool kept = false;
  for (const auto& folder : installed(versions)) {
    if (version_of(folder) >= version_of(own)) continue;
    if (!kept && std::filesystem::exists(folder / "works")) {
      kept = true;
      continue;
    }
    // Another name first: Windows can refuse some files, and nobody must start what is left.
    const auto old = versions / ("old-" + random_hex(8));
    std::filesystem::rename(folder, old, error);
    if (!error) std::filesystem::remove_all(old, error);
  }
  // A copy that did not end, for example after a power cut.
  for (const auto& rest : std::filesystem::directory_iterator(versions, error))
    if (version_of(rest).empty() && rest.last_write_time(error) < day_ago) std::filesystem::remove_all(rest, error);
  // A CUDA file without another name takes real space: the app that shared it is gone or has newer files. Ours are still in use.
  for (const auto& build : std::filesystem::directory_iterator("cuda", error)) {
    for (const auto& file : std::filesystem::directory_iterator(build, error)) {
      const bool ours = build == std::filesystem::path(cuda_folder) && std::any_of(cuda_files.begin(), cuda_files.end(), [&](const auto& wanted) { return file.path().filename() == wanted.name; });
      if (!ours && file.hard_link_count(error) == 1) std::filesystem::remove(file, error);
    }
    // Only when it is empty.
    std::filesystem::remove(build, error);
  }
}

int uninstall() {
  const auto home = home_folder();
  bool done = false;
  for (const auto end = std::chrono::steady_clock::now() + 10s; !done; std::this_thread::sleep_for(100ms)) {
    if (std::chrono::steady_clock::now() > end) throw std::runtime_error("Some files are still in use. Close the apps that use modelkettle and try again.");
    // An app can start the service again until its program is gone.
    end_processes(home / "versions");
    done = true;
    // Only our own names: a user can choose any folder with MODELKETTLE_HOME.
    for (const auto name : {"versions", "cuda", "hub", "log.txt", "service.txt"}) {
      std::error_code error;
      std::filesystem::remove_all(home / name, error);
      done = done && !std::filesystem::exists(home / name, error);
    }
  }
  if (const auto entry = release(home).entry; !entry.empty()) unlist_app(entry);
  std::cout << "Removed. Only this program is left in " << home << std::endl;
  return 0;
}
