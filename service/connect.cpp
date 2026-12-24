#include "connect.h"
#include "system.h"
#include <httplib.h>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;

std::string proof(const std::string& proof_key, const std::string& nonce) {
  return "{\"proof\":\"" + hmac_sha256(proof_key, nonce) + "\"}";
}

namespace {
// True when the service that wrote this line answers. After a power cut the line can be old, and another
// program can have the port.
bool is_real(const std::string& line) {
  // The service wrote the line, so no value has a quote in it.
  const auto after = [&](const std::string& start) {
    const auto at = line.find(start);
    return at == std::string::npos ? std::string() : line.substr(at + start.size(), line.find('"', at + start.size()) - at - start.size());
  };
  const auto port = after("\"url\":\"http://127.0.0.1:"), proof_key = after("\"proof_key\":\"");
  if (port.empty() || proof_key.empty()) return false;
  httplib::Client client("127.0.0.1", std::atoi(port.c_str()));
  client.set_connection_timeout(1s);
  client.set_max_timeout(1s);
  const auto nonce = random_hex(16);
  const auto answer = client.Get("/v1/service?nonce=" + nonce);
  return answer && answer->body == proof(proof_key, nonce);
}
}

int connect(const std::string& program) {
  const auto home = home_folder();
  const auto end = std::chrono::steady_clock::now() + 40s;
  for (std::optional<ServiceProcess> service; std::chrono::steady_clock::now() < end; std::this_thread::sleep_for(50ms)) {
    if (const auto line = ServiceFile::read(home); is_real(line)) {
      std::cout << line << std::flush;
      return 0;
    }
    if (!service) service.emplace(program, home);
    const auto code = service->exit_code();
    if (!code) continue;
    if (*code != another_service) throw std::runtime_error("The service ended with code " + std::to_string(*code) + ". The reason is in log.txt.");
    // Another service starts, ends or is slow. Look again, and start one when it is gone.
    std::this_thread::sleep_for(200ms);
    service.reset();
  }
  throw std::runtime_error("The service did not answer in time. This program must be able to write in its folder: " + home.string());
}
