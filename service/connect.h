#pragma once
#include <filesystem>
#include <vector>

// The exit code of a service that ends because another one runs.
constexpr int another_service = 3;

// The number of a version folder. Empty for any other folder.
std::vector<int> version_of(const std::filesystem::path& folder);
// The version folders, newest first.
std::vector<std::filesystem::path> installed(const std::filesystem::path& versions);

// Finds the service of this user, or starts it, and prints its line. `program` is the full path of this program.
int connect(const std::filesystem::path& program);
