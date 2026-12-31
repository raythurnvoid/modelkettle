#include "upkeep.h"
#include "connect.h"
#include "json.h"
#include "system.h"
#include "crispasr/worker.h"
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

// Removal cancels the command, including a download that has stopped responding.
const std::filesystem::path checking = "versions/checking";
const std::filesystem::path old_program = "versions/old-program";

// The user removes modelkettle at this moment. A `remove` that was stopped can leave this file, so only a new one counts.
bool is_removed() { return is_new("versions/remove", 2s); }

// Runs a program that comes with Windows, in the home folder.
bool run(const std::string& name, const std::string& words) {
  if (is_removed()) return false;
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

std::string offer(const std::filesystem::path& program) {
  std::error_code error;
  if (!std::filesystem::equivalent(program, program.filename(), error)) {
    // Replace the name in one step, so an app always finds a program.
    const auto next = "versions/new-" + random_hex(8);
    std::filesystem::create_hard_link(program, next, error);
    if (error) return "Could not link the program (Windows error " + std::to_string(error.value()) + ").";
    std::filesystem::rename(next, program.filename(), error);
    // If the version file was lost, Windows cannot replace the last name of the running connect.
    std::error_code ignored;
    if (error == std::errc::permission_denied && std::filesystem::hard_link_count(program.filename(), ignored) == 1) {
      std::filesystem::remove(old_program, ignored);
      std::filesystem::create_hard_link(program.filename(), old_program, ignored);
      if (!ignored) {
        std::filesystem::rename(next, program.filename(), error);
        if (error) std::filesystem::remove(old_program, ignored);
      }
    }
    if (error) {
      std::filesystem::remove(next, ignored);
      return "Could not replace the program (Windows error " + std::to_string(error.value()) + ").";
    }
  }
  const auto home = std::filesystem::current_path();
  if (const auto entry = release(home).entry; !entry.empty()) list_app(entry, program.parent_path().filename().string(), home / program.filename());
  return {};
}

int uninstall() {
  const auto home = home_folder();
  const auto begun = Clock::now();
  // An app can start the service again at once. So it is done when nothing was there for a whole second.
  for (auto seen = begun;; std::this_thread::sleep_for(20ms)) {
    std::error_code error;
    const auto now = Clock::now();
    // The service ends by itself after its jobs (see look): the driver of a card can fail when a program ends in the middle of one.
    if (now < begun + 5s && (std::filesystem::exists(home / "service.txt", error) || std::filesystem::exists(home / checking, error))) {
      // A service that starts late can come after `versions` is gone.
      std::filesystem::create_directory(home / "versions", error);
      std::ofstream{home / "versions/remove"};
      seen = now;
      continue;
    }
    const auto line = read_address(home);
    if (const auto at = line.find("\"pid\":"); at != std::string::npos) end_process(std::stoul(line.substr(at + 6)), home / "versions");
    // Only our own names: a user can choose any folder with MODELKETTLE_HOME.
    for (const auto name : {"versions", "cuda", "hub", "log.txt", "service.txt", "update.txt", "updates off"})
      if (std::filesystem::remove_all(home / name, error) != 0) seen = Clock::now();
    // On a busy computer one look can take longer than a second. So only a look that found nothing ends this.
    if (now >= seen + 1s) break;
    if (now > begun + 15s) throw std::runtime_error("Some files are still in use. Close the apps that use modelkettle, wait some minutes and try again.");
  }
  if (const auto entry = release(home).entry; !entry.empty()) unlist_app(entry, home / "modelkettle.exe");
  std::cout << "Removed. Only this program is left in " << home << std::endl;
  return 0;
}

bool Upkeep::look(bool quiet, const std::string& models, bool broken) try {
  waits = false;
  if (is_removed()) return true;
  // The old name can go once connect exits. A restart also cleans up after a crash.
  if (remove_old_program) {
    std::error_code error;
    std::filesystem::remove(old_program, error);
    remove_old_program = bool(error);
  }
  const auto now = Clock::now();
  if (now >= next_day) {
    next_day = now + a_day;
    std::erase_if(retry_change, [&](const auto& entry) { return entry.second <= now; });
    clean_up();
  }
  auto newest = program.parent_path();
  // The reason for `failed` can be gone, for example a computer that slept. So it gets one more try in a week.
  for (const auto& folder : installed(newest.parent_path()))
    if (version_of(folder) > version_of(newest) && !is_new(folder / "failed", 7 * a_day) &&
        std::filesystem::is_regular_file(folder / program.filename())) newest = folder;
  if (newest == program.parent_path()) return false;
  // A later version can fail while another one waits.
  auto& again = retry_change[newest];
  // The new version shows with the loaded models that it works. Without one it waits for the next one, however long that takes.
  // Only when a model does not work here, it takes over without a test: it can be the repair.
  if (now < again || (models.empty() && !broken)) return false;
  // While the new one loads, a job can take a second longer. So nobody should work now, but a day is long enough to wait.
  waits = !quiet && is_new(newest, a_day);
  if (waits) return false;
  again = next_day;
  // It loads the text models too, and often there is no room for two copies. So nobody can use them for some seconds.
  pause_texts();
  const bool replaced = change(newest, models);
  resume_texts(replaced);
  return replaced;
} catch (const std::exception& error) {
  resume_texts(false);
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
  const auto begun = Clock::now();
  for (; next && !(code = exit_code(next)) && Clock::now() < begun + 10 * a_minute; std::this_thread::sleep_for(50ms)) {
    // Text jobs cannot wait that long. When the new version then finds no room for them, it goes on without that test.
    if (Clock::now() >= begun + a_minute) resume_texts(false);
    // Without this service the new one ends too.
    if (is_removed()) return true;
    const auto other = read_address(std::filesystem::current_path());
    if (other != line && is_real(other)) return true;
  }
  if (next) end_service(next);
  // It can have taken the name and then crashed before it answered.
  std::error_code error;
  if (next && std::filesystem::equivalent(folder / program.filename(), program.filename(), error)) {
    if (const auto reason = offer(program); !reason.empty()) report("{\"event\":\"error\",\"reason\":" + quote(reason) + "}");
  } else if (error) {
    report("{\"event\":\"error\",\"reason\":\"Could not check the program (Windows error " + std::to_string(error.value()) + ").\"}");
  }
  write_address(line);
  if (code == try_later) retry_change[folder] = Clock::now() + a_day;
  else std::ofstream{folder / "failed"};
  report(std::string("{\"event\":\"") + (code == try_later ? "later" : "failed") + "\",\"while\":\"change\",\"version\":" + version + "}");
  return false;
}

// Only the explicit command runs this. A service may be busy or not running at all.
std::string update(const std::filesystem::path& program) {
  if (has_high_rights()) throw std::runtime_error("Run as a normal user.");
  const auto home = home_folder();
  std::error_code error;
  if (!std::filesystem::equivalent(program.parent_path(), home, error) || !std::filesystem::is_directory(home / "versions"))
    throw std::runtime_error("Run the installed copy of modelkettle.");
  const auto [entry, address, key] = release(home);
  if (key.empty()) throw std::runtime_error("This build has no release key.");
  const auto turn = begin_update(home / checking);
  if (!turn) throw std::runtime_error("Another update may be running.");
  std::filesystem::current_path(home);
  if (is_removed()) throw std::runtime_error("Removal is in progress.");
  const auto copy = "versions/new-" + random_hex(8), zip = copy + "/zip", files = copy + "/files";
  if (!std::filesystem::create_directory(copy)) throw std::runtime_error("Could not start the download.");
  const std::shared_ptr<void> cleanup(nullptr, [&](void*) { std::filesystem::remove_all(copy, error); });
  if (!download(address + "/latest/download/update.txt", copy + "/update.txt", "300"))
    throw std::runtime_error("Could not get the release details.");
  // <version> <SHA-256 of the ZIP> <its size> <signature of the text before>
  static const std::regex form("(([0-9]{1,6}\\.[0-9]{1,6}\\.[0-9]{1,6}) ([0-9a-f]{64}) ([1-9][0-9]{0,8})) ([0-9a-f]{128})\n");
  std::string text;
  std::getline(std::ifstream(copy + "/update.txt"), text, '\0');
  std::smatch part;
  if (text.size() != std::filesystem::file_size(copy + "/update.txt") ||
      !std::regex_match(text, part, form) || !is_signed(part[1], part[5], key))
    throw std::runtime_error("The release signature is wrong.");
  const std::string version = part[2], place = "versions/" + version;
  if (std::filesystem::exists(place + "/failed")) throw std::runtime_error("This version failed its test here.");
  auto newest = std::filesystem::path("versions") / MODELKETTLE_VERSION;
  bool fallback = false;
  for (const auto& folder : installed("versions")) {
    if (std::filesystem::exists(folder / "failed")) continue;
    if (version_of(folder) > version_of(newest)) newest = folder;
    if (version_of(folder) < version_of(version) && !std::filesystem::exists(folder / "pending") &&
        std::filesystem::is_regular_file(folder / "modelkettle.exe")) fallback = true;
  }
  // A fallback can be running because a previously working version lost its program.
  const bool repair = newest.filename() == version && std::filesystem::exists(newest / "works") &&
                      !std::filesystem::exists(newest / "pending") && !std::filesystem::exists(newest / "modelkettle.exe");
  if (!repair && version_of(version) <= version_of(newest)) {
    const auto name = newest.filename().string();
    const auto exe = newest / "modelkettle.exe";
    if (!std::filesystem::is_regular_file(exe)) throw std::runtime_error("Version " + name + " is incomplete.");
    // The installed path can change while this command waits for the release details.
    if (std::filesystem::equivalent(program, exe)) return "No newer release. Installed version " + name + ".";
    return "Version " + name + " is already installed. It can take over when safe.";
  }
  if (!fallback) throw std::runtime_error("The installation is incomplete. Run setup again to repair it.");
  std::filesystem::create_directory(files);
  if (!download(address + "/download/v" + version + "/modelkettle-" + version + ".zip", zip, part[4]))
    throw std::runtime_error("Could not download the update.");
  const auto file = hold_file(zip);
  if (!file || std::filesystem::file_size(zip) != std::stoull(part[4]) || sha256_of(file.get()) != part[3])
    throw std::runtime_error("The download does not match the signed release.");
  if (!run("tar.exe", "-xf " + zip + " -C " + files) || !std::filesystem::is_regular_file(files + "/modelkettle.exe"))
    throw std::runtime_error("Could not unpack the update.");
  // Mark it after extraction so the wait starts now, even for an old ZIP.
  if (!std::ofstream(files + "/pending")) throw std::runtime_error("Could not prepare the update.");
  if (repair && (is_removed() || move_folder(place, copy + "/broken"))) throw std::runtime_error("Could not move the damaged version.");
  if (is_removed() || move_folder(files, place)) throw std::runtime_error("Could not install the update.");
  return "Installed version " + version + ". It can take over when safe.";
}

namespace {
// An older version than `folder` that can start in its place.
bool is_fallback(const std::filesystem::path& older, const std::filesystem::path& folder) {
  return version_of(older) < version_of(folder) && !std::filesystem::exists(older / "pending") && !std::filesystem::exists(older / "failed") &&
         std::filesystem::is_regular_file(older / "modelkettle.exe");
}
}

void Upkeep::put_back() try {
  const auto folder = program.parent_path();
  if (std::filesystem::exists(folder / "speech") || std::filesystem::exists(folder / "failed")) return;
  const auto all = installed(folder.parent_path());
  if (std::none_of(all.begin(), all.end(), [&](const auto& older) { return is_fallback(older, folder); })) return;
  std::ofstream{folder / "failed"};
  report("{\"event\":\"failed\",\"while\":\"speech\",\"version\":" + quote(folder.filename().string()) + "}");
} catch (const std::exception& error) {
  report("{\"event\":\"error\",\"reason\":" + quote(error.what()) + "}");
}

void Upkeep::clean_up() {
  std::error_code error;
  // Before that somebody can need the older versions.
  if (const auto works = program.parent_path() / "works"; !std::filesystem::exists(works) || is_new(works, a_day)) return;
  // Keep the best previous service, even if it only held a model. A skipped download cannot replace it.
  bool kept = false;
  for (const auto& folder : installed("versions")) {
    if (version_of(folder) >= version_of(program.parent_path())) continue;
    if (!kept && is_fallback(folder, program.parent_path())) {
      kept = true;
      continue;
    }
    // The mark goes first: Windows can refuse a file, and nobody must start what is left.
    std::filesystem::remove(folder / "works", error);
    std::filesystem::remove_all(folder, error);
  }
  // Apps shared their CUDA files here with versions before 0.4.
  std::filesystem::remove_all("cuda", error);
}
