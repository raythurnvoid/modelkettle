#include "upkeep.h"
#include "connect.h"
#include "release.h"
#include "system.h"
#include "worker.h"
#include <algorithm>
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
  if (const auto entry = release(home).entry; !entry.empty()) list_app(entry, home / program.filename());
}

void clean_up(const std::filesystem::path& program) {
  const auto own = program.parent_path(), versions = own.parent_path();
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
