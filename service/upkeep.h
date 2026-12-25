#pragma once
#include <chrono>
#include <filesystem>

// The tests have shorter days.
#ifndef DAY_SECONDS
#define DAY_SECONDS 86400
#endif
constexpr std::chrono::seconds a_day{DAY_SECONDS};

// The service keeps its own folder in order. `program` is the full path of the program in its version folder.

// Puts this program at the path that the contract promises to all apps, and into the Windows list of installed apps.
void offer(const std::filesystem::path& program);
// Removes what nobody needs any more, when this version has worked for a day.
void clean_up(const std::filesystem::path& program);
// Ends the service and removes all that modelkettle has put on this computer.
int uninstall();
