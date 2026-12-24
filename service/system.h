#pragma once
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

// What is different on each system. One file per system implements it.

// The number of this process.
unsigned long process_number();
// The path in an environment variable. Empty when it is not set.
std::filesystem::path environment(const char* name);
// The folder of the service, the same for all programs of this user. It is made when it is not there.
std::filesystem::path home_folder();

// service.txt is the lock and the address of the service. The service holds it open while it lives.
// Others can read it, but not change or delete it. It is gone when the service ends, also after a crash.
// Only this user can read it.
// take: for as long as this program runs. False when another service has it. read: empty when no service has written it.
bool take_address(const std::filesystem::path& home);
void write_address(const std::string& line);
std::string read_address(const std::filesystem::path& home);

// Starts the service so that it does not hold on to this program. `program` is UTF-8.
void* start_service(const std::string& program, const std::filesystem::path& home);
// Nothing while it runs.
std::optional<int> exit_code(void* service);

// Random bytes for a key, and the HMAC-SHA256 of a text. Both as lower case hex.
std::string random_hex(std::size_t bytes);
std::string hmac_sha256(const std::string& key, const std::string& text);
