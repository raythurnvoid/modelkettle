#pragma once
#include <filesystem>

// The exit code of a service that ends because another one runs.
constexpr int another_service = 3;

// Finds the service of this user, or starts it, and prints its line. `program` is the full path of this program.
int connect(const std::filesystem::path& program);
