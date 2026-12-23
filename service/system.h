#pragma once
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

// What is different on each system. One file per system implements it.

// The number of this process.
unsigned long process_number();
// The value of an environment variable as UTF-8. Empty when it is not set.
std::string environment(const char* name);
// The folder of the service, the same for all programs of this user. It is made when it is not there.
std::filesystem::path home_folder();

// service.txt is the lock and the address of the service. The service holds it open while it lives.
// Others can read it, but not change or delete it. It is gone when the service ends, also after a crash.
// Only this user, administrators and the system can read it.
class ServiceFile {
 public:
  explicit ServiceFile(const std::filesystem::path& home);
  ~ServiceFile();
  ServiceFile(const ServiceFile&) = delete;
  ServiceFile& operator=(const ServiceFile&) = delete;
  // False when another service has it.
  bool held() const { return file_ != nullptr; }
  void write(const std::string& line);
  // Empty when no service has written it.
  static std::string read(const std::filesystem::path& home);

 private:
  void* file_ = nullptr;
};

// The service, started so that it does not hold on to the program that started it.
class ServiceProcess {
 public:
  // `program` is UTF-8.
  ServiceProcess(const std::string& program, const std::filesystem::path& home);
  ~ServiceProcess();
  ServiceProcess(const ServiceProcess&) = delete;
  ServiceProcess& operator=(const ServiceProcess&) = delete;
  // Nothing while it runs.
  std::optional<int> exit_code() const;

 private:
  void* process_ = nullptr;
};

// Random bytes for a key, and the HMAC-SHA256 of a text. Both as lower case hex.
std::string random_hex(std::size_t bytes);
std::string hmac_sha256(const std::string& key, const std::string& text);
