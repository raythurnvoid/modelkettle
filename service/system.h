#pragma once
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

// What is different on each system. One file per system implements it.

// The number of this process.
unsigned long process_number();
// The path in an environment variable. Empty when it is not set.
std::filesystem::path environment(const char* name);
// The folder of this user.
std::filesystem::path user_folder();
// The folder of the service, the same for all programs of this user.
std::filesystem::path home_folder();

// service.txt is the lock and the address of the service. The service holds it open while it lives.
// Others can read it, but not change or delete it. It is gone when the service ends, also after a crash.
// Only this user can read it.
// take: for as long as this program runs. False when another service has it. read: empty when no service has written it.
// share: from the older service that started this one, with the two numbers of its address_place(). Then both have it. Gives the
// older one, for exit_code().
bool take_address(const std::filesystem::path& home);
std::string address_place();
void* share_address(const std::string& process, const std::string& handle);
void write_address(const std::string& line);
std::string read_address(const std::filesystem::path& home);

// True when this program has administrator rights, and others of this user do not.
bool has_high_rights();
// Starts a program in this folder, with the settings of the user and not of this program. It does not hold on to this program.
// Null when Windows cannot start it. `words`: the rest of its command line.
void* start_program(const std::filesystem::path& program, const std::string& words, const std::filesystem::path& folder);
// Nothing while it runs.
std::optional<int> exit_code(void* service);
void end_service(void* service);
// Ends the process with this number, when its program is in a folder in `folder`.
void end_process(unsigned long number, const std::filesystem::path& folder);

// Puts `program` into the list of installed apps of this user, or takes it out. The system runs `<program> remove` to remove it.
void list_app(const std::string& name, const std::string& version, const std::filesystem::path& program);
void unlist_app(const std::string& name, const std::filesystem::path& program);
bool confirm_update();
void show_update_result(const std::string& message, bool failed);

// Makes the other programs of this user wait here while it is held. Null on failure or after 20 seconds.
std::shared_ptr<void> take_turn();
// One update per home. Windows removes the file when the command ends.
std::shared_ptr<void> begin_update(const std::filesystem::path& file);
// Nobody can change, replace or delete the file while it is held. Null when it is not there or somebody writes it.
std::shared_ptr<void> hold_file(const std::filesystem::path& file);
// The SHA-256 of a held file, as lower case hex.
std::string sha256_of(void* file);

// True when the owner of this key signed the text (ECDSA P-256 with SHA-256). Signature and key are two numbers each, as hex.
bool is_signed(const std::string& text, const std::string& signature, const std::string& key);
// Random bytes for a key, and the HMAC-SHA256 of a text. Both as lower case hex.
std::string random_hex(std::size_t bytes);
std::string hmac_sha256(const std::string& key, const std::string& text);
