#pragma once
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

// The exit code of a service that ends because another one runs.
constexpr int another_service = 3;

// The number of a version folder. Empty for any other folder.
std::vector<int> version_of(const std::filesystem::path& folder);
// The version folders, best first: the newest one that did a job, then the newest one that nobody tried. One that failed in a
// change comes last (see Upkeep).
std::vector<std::filesystem::path> installed(const std::filesystem::path& versions);
// Renames a folder. It tries for two seconds: a virus scanner, or an app that starts the program, can have a file open.
std::error_code move_folder(const std::filesystem::path& from, const std::filesystem::path& to);
// True when the service that wrote this line answers.
bool is_real(const std::string& line);

// Finds the service of this user, or starts it, and prints its line. `program` is the full path of this program.
int connect(const std::filesystem::path& program);
