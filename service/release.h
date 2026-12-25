#pragma once
#include <filesystem>
#include <string>

// What belongs to the releases of this project. service/release.cpp has the real values. The fake program reads its own from its
// home folder (tests/fake_worker.cpp).
struct Release {
  std::string entry;  // our name in the Windows list of installed apps. Empty: this folder is not in the list
};
Release release(const std::filesystem::path& home);
