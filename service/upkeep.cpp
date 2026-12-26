#include "upkeep.h"
#include "connect.h"
#include "json.h"
#include "system.h"
#include "worker.h"
#include <fstream>
#include <iostream>
#include <regex>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
// A time in the future counts as old: the clock was wrong once.
bool is_new(const std::filesystem::path& file, std::chrono::seconds time) {
  std::error_code missing;
  const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(file, missing);
  return !missing && age >= 0s && age < time;
}

bool updates_are_on(const std::filesystem::path& home) { return !release(home).key.empty() && !std::filesystem::exists(home / "updates off"); }

// The user removes modelkettle at this moment. A `remove` that was stopped can leave this file, so only a new one counts.
bool is_removed() { return is_new("versions/remove", 2s); }

// Runs a program that comes with Windows, in the home folder.
bool run(const std::string& name, const std::string& words) {
  const auto program = start_program(environment("SystemRoot") / "System32" / name, words, std::filesystem::current_path());
  for (; program && !exit_code(program); std::this_thread::sleep_for(20ms))
    if (is_removed()) end_service(program);
  return program && exit_code(program) == 0;
}

// False when it fails, takes longer than ten minutes, or has more than `most` bytes.
bool download(const std::string& address, const std::string& file, const std::string& most) {
  // -q: the user can have own settings for this program.
  return run("curl.exe", "-q --fail --silent --location --max-time " + std::to_string(10 * a_minute.count()) + " --max-filesize " + most + " --output " + file + ' ' + address);
}
}

void offer(const std::filesystem::path& program) {
  std::error_code error;
  // A second name for the same file. It takes the place in one step, so an app always finds a program.
  const auto next = "versions/new-" + random_hex(8);
  std::filesystem::create_hard_link(program, next, error);
  std::filesystem::rename(next, program.filename(), error);
  std::filesystem::remove(next, error);
  const auto home = std::filesystem::current_path();
  if (const auto entry = release(home).entry; !entry.empty()) list_app(entry, program.parent_path().filename().string(), home / program.filename());
}

int uninstall() {
  const auto home = home_folder();
  const auto begun = Clock::now();
  // An app can start the service again at once. So it is done when nothing was there for a whole second.
  for (auto seen = begun; Clock::now() < seen + 1s; std::this_thread::sleep_for(20ms)) {
    std::error_code error;
    const auto now = Clock::now();
    if (now > begun + 15s) throw std::runtime_error("Some files are still in use. Close the apps that use modelkettle, wait some minutes and try again.");
    // The service ends by itself after its jobs (see look): the driver of a card can fail when a program ends in the middle of one.
    if (now < begun + 5s && std::filesystem::exists(home / "service.txt", error)) {
      std::ofstream{home / "versions/remove"};
      seen = now;
      continue;
    }
    const auto line = read_address(home);
    if (const auto at = line.find("\"pid\":"); at != std::string::npos) end_process(std::stoul(line.substr(at + 6)), home / "versions");
    // Only our own names: a user can choose any folder with MODELKETTLE_HOME.
    for (const auto name : {"versions", "cuda", "hub", "log.txt", "service.txt", "update.txt", "updates off"}) {
      std::filesystem::remove_all(home / name, error);
      if (std::filesystem::exists(home / name, error)) seen = now;
    }
  }
  if (const auto entry = release(home).entry; !entry.empty()) unlist_app(entry);
  std::cout << "Removed. Only this program is left in " << home << std::endl;
  return 0;
}

int updates(const std::string& wish) {
  const auto home = home_folder(), off = home / "updates off";
  if (wish == "off") std::ofstream{off};
  if (wish == "on") std::filesystem::remove(off);
  std::cout << (updates_are_on(home) ? "Updates are on." : release(home).key.empty() ? "Updates are off: this program has no key to check them." : "Updates are off.") << std::endl;
  return 0;
}

bool Upkeep::look(bool quiet, const std::string& models) try {
  if (is_removed()) return true;
  const auto now = Clock::now();
  if (now >= next_day) {
    next_day = now + a_day;
    tried.clear();
    clean_up();
  }
  if (quiet) update();
  auto newest = program.parent_path();
  // The reason for `failed` can be gone, for example a computer that slept. So it gets one more try in a week.
  for (const auto& folder : installed(newest.parent_path()))
    if (version_of(folder) > version_of(newest) && !is_new(folder / "failed", 7 * a_day)) newest = folder;
  seen = newest == program.parent_path() ? Clock::time_point::max() : std::min(seen, now);
  // While the new one loads, a job can take a second longer. So nobody should work now, but a day is long enough to wait.
  if (now < seen || newest == tried || models.empty() || !(quiet || now >= seen + a_day)) return false;
  tried = newest;
  return change(newest, models);
} catch (const std::exception& error) {
  // The service goes on without it.
  report("{\"event\":\"error\",\"reason\":" + quote(error.what()) + "}");
  return false;
}

// Starts the newer version next to this one. It takes the address after it has done a job with each model (see serve in main.cpp).
bool Upkeep::change(const std::filesystem::path& folder, const std::string& models) {
  const auto version = quote(folder.filename().string());
  report("{\"event\":\"change\",\"version\":" + version + "}");
  std::filesystem::remove(folder / "failed");
  const auto next = start_program(folder / program.filename(), "serve " + address_place() + models, std::filesystem::current_path());
  std::optional<int> code = 1;
  // At the first start of a new version the driver of the card can need minutes.
  for (const auto end = Clock::now() + 10 * a_minute; next && !(code = exit_code(next)) && Clock::now() < end; std::this_thread::sleep_for(50ms)) {
    // Without this service the new one ends too.
    if (is_removed()) return true;
    const auto other = read_address(std::filesystem::current_path());
    if (other != line && is_real(other)) return true;
  }
  if (next) end_service(next);
  // It can have ended in the middle of the change.
  write_address(line);
  if (code != slower_now) std::ofstream{folder / "failed"};
  report(std::string("{\"event\":\"") + (code == slower_now ? "slower" : "failed") + "\",\"while\":\"change\",\"version\":" + version + "}");
  return false;
}

// Looks for a newer release, once a day. It takes only a version above this one with our signature.
void Upkeep::update() {
  std::error_code error;
  // The time of this file tells when the last look was, also one that failed.
  if (!updates_are_on(std::filesystem::current_path()) || is_new("update.txt", a_day)) return;
  std::ofstream{"update.txt"};
  const auto [entry, address, key] = release(std::filesystem::current_path());
  if (!download(address + "/latest/download/update.txt", "update.txt", "300")) return;
  // <version> <SHA-256 of the ZIP> <its size> <signature of the text before>
  static const std::regex form("(([0-9]{1,6}\\.[0-9]{1,6}\\.[0-9]{1,6}) ([0-9a-f]{64}) ([0-9]{1,9})) ([0-9a-f]{128})\n");
  std::string text;
  std::getline(std::ifstream("update.txt"), text, '\0');
  std::smatch part;
  if (!std::regex_match(text, part, form) || !is_signed(part[1], part[5], key)) return report("{\"event\":\"failed\",\"while\":\"update\",\"reason\":\"The signature is wrong.\"}");
  // The signed file of an older version is good too, and somebody can send it again.
  const std::string version = part[2], copy = "versions/new-" + random_hex(8), zip = copy + "/zip", files = copy + "/files";
  if (version_of(version) <= version_of(program.parent_path()) || std::filesystem::exists("versions/" + version)) return;
  std::filesystem::create_directories(files);
  bool done = download(address + "/download/v" + version + "/modelkettle-" + version + ".zip", zip, part[4]);
  done = done && sha256_of(hold_file(zip).get()) == part[3] && run("tar.exe", "-xf " + zip + " -C " + files);
  done = done && !move_folder(files, "versions/" + version);
  std::filesystem::remove_all(copy, error);
  report(std::string("{\"event\":\"") + (done ? "update" : "failed\",\"while\":\"update") + "\",\"version\":" + quote(version) + "}");
}

void Upkeep::clean_up() {
  std::error_code error;
  // Before that somebody can need the older versions.
  if (const auto works = program.parent_path() / "works"; !std::filesystem::exists(works) || is_new(works, a_day)) return;
  // This version and the last one before it that works stay.
  bool kept = false;
  for (const auto& folder : installed("versions")) {
    if (version_of(folder) >= version_of(program.parent_path()) || (!kept && (kept = std::filesystem::exists(folder / "works")))) continue;
    // The mark goes first: Windows can refuse a file, and nobody must start what is left.
    std::filesystem::remove(folder / "works", error);
    std::filesystem::remove_all(folder, error);
  }
  // A CUDA file of another build without a second name takes real space: the app that shared it is gone or has newer files.
  for (const auto& build : std::filesystem::directory_iterator("cuda", error)) {
    // Behind a link are the files of somebody else.
    if (build.path() == cuda_folder || build.symlink_status().type() != std::filesystem::file_type::directory) continue;
    for (const auto& file : std::filesystem::directory_iterator(build, error))
      if (file.hard_link_count(error) == 1) std::filesystem::remove(file, error);
    // Only when it is empty.
    std::filesystem::remove(build, error);
  }
}
