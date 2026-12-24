#include "connect.h"
#include "system.h"
#include <httplib.h>
#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <map>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;

namespace {
// One value of the line of a service. No value has a quote or a comma in it.
std::string value(const std::string& line, const std::string& start) {
  const auto at = line.find(start);
  return at == std::string::npos ? std::string() : line.substr(at + start.size(), line.find_first_of("\",}", at + start.size()) - at - start.size());
}

// True when the service that wrote this line answers. After a power cut the line can be old, and another
// program can have the port.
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

// Copies the folder of this program to its place in `versions`. Other apps can do the same at this moment, and this
// program can end in the middle. So the copy gets its name when it is complete. Gives the reason when it did not work.
std::string install(const std::filesystem::path& program, const std::filesystem::path& versions) {
  const auto place = versions / MODELKETTLE_VERSION;
  if (std::filesystem::exists(place)) return {};
  std::filesystem::create_directories(versions);
  const auto copy = versions / ("new-" + random_hex(8));
  std::error_code error;
  std::filesystem::copy(program.parent_path(), copy, std::filesystem::copy_options::recursive, error);
  if (!error) std::filesystem::rename(copy, place, error);
  if (!error) return {};
  std::error_code ignored;
  std::filesystem::remove_all(copy, ignored);
  return " The program was not copied: " + error.message();
}

// The version folders by number, newest first.
using Versions = std::map<std::array<int, 3>, std::filesystem::path, std::greater<>>;
Versions installed(const std::filesystem::path& versions) {
  Versions found;
  for (const auto& folder : std::filesystem::directory_iterator(versions)) {
    std::array<int, 3> number{};
    char more = 0;
    const auto name = folder.path().filename().u8string();
    if (std::sscanf(reinterpret_cast<const char*>(name.c_str()), "%d.%d.%d%c", &number[0], &number[1], &number[2], &more) == 3) found[number] = folder.path();
  }
  return found;
}
}

int connect(const std::filesystem::path& program) {
  const auto home = home_folder(), versions = home / "versions";
  // Every program of the user can change the files in `versions`. So nothing starts from there with administrator rights.
  const bool high_rights = has_high_rights();
  const auto problem = high_rights ? " This program has administrator rights, so it can only use a service that runs." : install(program, versions);
  auto next = high_rights ? Versions() : installed(versions);
  void* service = nullptr;
  std::string last;
  const auto begun = std::chrono::steady_clock::now();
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
      if (next.empty()) throw std::runtime_error("No version of the service started. The reason can be in log.txt in " + home.string() + '.' + problem);
      started = now;
      try {
        service = start_service(next.begin()->second / program.filename(), home);
      } catch (const std::exception&) {
        // A damaged version.
        next.erase(next.begin());
        continue;
      }
    }
    const auto code = exit_code(service);
    if (code == another_service) {
      // Another service starts, ends, is slow or hangs. Look again, and start one when it is gone.
      service = nullptr;
      if (now < seen + 35s) continue;
      end_process(std::strtoul(value(line, "\"pid\":").c_str(), nullptr, 10), versions);
      seen = now;
    } else if (code || now > started + 15s) {
      // This version is broken.
      end_service(service);
      service = nullptr;
      next.erase(next.begin());
    }
  }
  throw std::runtime_error("The service did not answer in time. The reason can be in log.txt in " + home.string());
}
