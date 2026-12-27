#include "connect.h"
#include "system.h"
#include <httplib.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;

namespace {
// One value of the line of a service. No value has a quote or a comma in it.
std::string value(const std::string& line, const std::string& start) {
  const auto at = line.find(start);
  return at == std::string::npos ? std::string() : line.substr(at + start.size(), line.find_first_of("\",}", at + start.size()) - at - start.size());
}

// Copies the folder of this program to its place in `versions`. Other apps can do the same at this moment, and this
// program can end in the middle. So the copy gets its name when it is complete. Gives the reason when it did not work.
std::string install(const std::filesystem::path& program, const std::filesystem::path& versions, bool repair = false) {
  const auto place = versions / MODELKETTLE_VERSION;
  if (std::filesystem::exists(place) || (!repair && !installed(versions).empty())) return {};
  std::filesystem::create_directories(versions);
  const auto copy = versions / ("new-" + random_hex(8));
  std::error_code error;
  std::filesystem::copy(program.parent_path(), copy, std::filesystem::copy_options::recursive, error);
  if (!error) {
    // Two apps can bring different first versions. Only the first copy wins.
    const auto turn = take_turn();
    if (!turn) error = std::make_error_code(std::errc::device_or_resource_busy);
    else if (repair || installed(versions).empty()) {
      error = move_folder(copy, place);
      if (!error) return {};
    }
  }
  std::error_code ignored;
  std::filesystem::remove_all(copy, ignored);
  return error ? " The program was not copied: " + error.message() : "";
}

// The same as install(), when the copy that is there has a file that is not the one of this program: a virus scanner took it,
// or the power went off. A good copy and one in use stay.
std::string replace_damaged(const std::filesystem::path& program, const std::filesystem::path& versions) {
  const auto place = versions / MODELKETTLE_VERSION, old = versions / ("old-" + random_hex(8));
  const auto hash = [](const std::filesystem::path& path) {
    const auto file = hold_file(path);
    return file ? sha256_of(file.get()) : "";
  };
  // Nobody can move the folder while another app reads it. The next app then finds a good copy.
  const auto turn = take_turn();
  if (!turn) return " Could not lock the folder for repair.";
  std::error_code error;
  bool good = true;
  for (const auto& file : std::filesystem::recursive_directory_iterator(program.parent_path(), error))
    good = good && (file.is_directory() || hash(file.path()) == hash(place / file.path().lexically_relative(program.parent_path())));
  if (good || error) return {};
  move_folder(place, old);
  std::filesystem::remove_all(old, error);
  return install(program, versions, true);
}
}

std::error_code move_folder(const std::filesystem::path& from, const std::filesystem::path& to) {
  std::error_code error;
  for (int i = 0; i < 40; ++i, std::this_thread::sleep_for(50ms)) {
    std::filesystem::rename(from, to, error);
    if (!error || std::filesystem::exists(to)) break;
  }
  return error;
}

// After a power cut the line can be old, and another program can have the port.
bool is_real(const std::string& line) {
  const auto port = value(line, "\"url\":\"http://127.0.0.1:"), proof_key = value(line, "\"proof_key\":\"");
  if (port.empty() || proof_key.empty()) return false;
  httplib::Client client("127.0.0.1", std::atoi(port.c_str()));
  client.set_connection_timeout(1s);
  client.set_max_timeout(1s);
  const auto nonce = random_hex(16);
  const auto answer = client.Get("/v1/service?nonce=" + nonce);
  // A later service can add fields to this answer.
  return answer && answer->body.find('"' + hmac_sha256(proof_key, nonce) + '"') != std::string::npos;
}

std::vector<int> version_of(const std::filesystem::path& folder) {
  std::vector<int> number(3);
  char more = 0;
  const auto name = folder.filename().u8string();
  if (std::sscanf(reinterpret_cast<const char*>(name.c_str()), "%d.%d.%d%c", &number[0], &number[1], &number[2], &more) != 3) number.clear();
  return number;
}

std::vector<std::filesystem::path> installed(const std::filesystem::path& versions) {
  std::vector<std::filesystem::path> found;
  std::error_code missing;
  for (const auto& folder : std::filesystem::directory_iterator(versions, missing))
    if (!version_of(folder).empty()) found.push_back(folder);
  const auto order = [](const std::filesystem::path& folder) {
    // Older versions could leave both marks when the second model failed.
    const int rank = std::filesystem::exists(folder / "failed") ? -1 : std::filesystem::exists(folder / "works");
    return std::pair(rank, version_of(folder));
  };
  std::sort(found.begin(), found.end(), [&](const auto& a, const auto& b) { return order(a) > order(b); });
  return found;
}

int connect(const std::filesystem::path& program) {
  const auto begun = std::chrono::steady_clock::now();
  const auto home = home_folder(), versions = home / "versions";
  // Every program of the user can change the files in `versions`. So nothing starts from there with administrator rights.
  const bool high_rights = has_high_rights();
  // The program at the promised path, also of another home folder, has all versions around it and not only its own files.
  std::error_code missing;
  const bool promised = std::filesystem::exists(program.parent_path() / "versions") || std::filesystem::equivalent(program.parent_path(), home, missing);
  bool tried = promised;
  auto problem = high_rights ? " This program has administrator rights, so it can only use a service that runs." : promised ? "" : install(program, versions);
  auto next = high_rights ? std::vector<std::filesystem::path>() : installed(versions);
  // The running service tries a download first, with its own models.
  std::erase_if(next, [](const auto& folder) { return std::filesystem::exists(folder / "pending"); });
  void* service = nullptr;
  std::string last;
  for (auto started = begun, seen = begun; std::chrono::steady_clock::now() < begun + 55s; std::this_thread::sleep_for(50ms)) {
    const auto line = read_address(home);
    if (is_real(line)) {
      std::cout << line << std::flush;
      return 0;
    }
    const auto now = std::chrono::steady_clock::now();
    if (line != last) {
      last = line;
      seen = now;
    }
    if (!service) {
      if (next.empty()) throw std::runtime_error("No version of the service started. The reason can be in log.txt." + problem);
      started = now;
      service = start_program(next.front() / program.filename(), "serve", home);
    }
    const auto code = service ? exit_code(service) : 1;
    if (code == another_service) {
      // Another service starts, ends, is slow or hangs. Look again, and start one when it is gone.
      service = nullptr;
      // After a sleep of the computer the 35 seconds can be over at once. So it gets one more question.
      if (now < seen + 35s || is_real(line)) continue;
      end_process(std::strtoul(value(line, "\"pid\":").c_str(), nullptr, 10), versions);
      seen = now;
    } else if (code || now > started + 15s) {
      // This version is broken.
      end_service(service);
      service = nullptr;
      if (tried || next.front() != versions / MODELKETTLE_VERSION) {
        next.erase(next.begin());
      } else {
        // Our own version gets a second try. Only a program that ended by itself can be damaged, not one that is slow. Without
        // its folder it is not damaged: the user has removed it at this moment.
        tried = true;
        if (code && std::filesystem::exists(next.front())) problem += replace_damaged(program, versions);
      }
    }
  }
  throw std::runtime_error("The service did not answer in time. The reason can be in log.txt.");
}
