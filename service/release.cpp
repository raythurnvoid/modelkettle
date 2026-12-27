#include "system.h"
#include "upkeep.h"

Release release(const std::filesystem::path& home) {
  std::error_code missing;
  // An offline identity check has no home. Only the shared install belongs in the Windows list.
  const bool shared = !home.empty() && std::filesystem::equivalent(home, user_folder() / ".modelkettle", missing);
  return {shared ? "modelkettle" : "", "https://github.com/raythurnvoid/modelkettle/releases", "357cf4048df9fb72f9c190331f471f30b3baff61b5a3219da29442a9952600fde1cde4cc58904f2ce82f5711bdd50c2f3767d7731c6b84be82a70e14b03e5955"};
}
