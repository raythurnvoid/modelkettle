#pragma once
#include <array>
#include <filesystem>
#include <functional>
#include <map>

// The exit code of a service that ends because another one runs.
constexpr int another_service = 3;

// The version folders by number, newest first.
using Versions = std::map<std::array<int, 3>, std::filesystem::path, std::greater<>>;
Versions installed(const std::filesystem::path& versions);

// Finds the service of this user, or starts it, and prints its line. `program` is the full path of this program.
int connect(const std::filesystem::path& program);
