#include "release.h"
#include "system.h"

Release release(const std::filesystem::path& home) {
  std::error_code missing;
  // An app that wants its own folder also removes it.
  return {std::filesystem::equivalent(home, user_folder() / ".modelkettle", missing) ? "modelkettle" : ""};
}
