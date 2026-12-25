#include "system.h"
#include "upkeep.h"

Release release(const std::filesystem::path& home) {
  std::error_code missing;
  // An app that wants its own folder also removes it. The address and the key come with the first release.
  return {std::filesystem::equivalent(home, user_folder() / ".modelkettle", missing) ? "modelkettle" : "", "", ""};
}
