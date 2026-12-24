#include "system.h"
#include <windows.h>
#include <bcrypt.h>
#include <sddl.h>
#include <shlobj.h>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
void check(bool ok, const char* what) {
  if (!ok) throw std::runtime_error(std::string(what) + " (Windows error " + std::to_string(GetLastError()) + ").");
}
std::string hex(const std::vector<unsigned char>& bytes) {
  std::string text;
  for (const auto byte : bytes) (text += "0123456789abcdef"[byte >> 4]) += "0123456789abcdef"[byte & 15];
  return text;
}

// service.txt of this service. Windows closes it when the program ends.
HANDLE address = nullptr;
}

unsigned long process_number() { return GetCurrentProcessId(); }

std::filesystem::path environment(const char* name) {
  const auto* value = _wgetenv(std::wstring(name, name + std::char_traits<char>::length(name)).c_str());
  return value ? value : L"";
}

std::filesystem::path home_folder() {
  auto home = environment("MODELKETTLE_HOME");
  if (home.empty()) {
    // Not from USERPROFILE: an app can change that, and then it would get a service of its own.
    PWSTR user = nullptr;
    const auto result = SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &user);
    if (SUCCEEDED(result)) home = std::filesystem::path(user) / ".modelkettle";
    CoTaskMemFree(user);
    if (FAILED(result)) throw std::runtime_error("The home folder of the user was not found.");
  }
  // The service has another working folder than the program that starts it.
  if (!home.is_absolute()) throw std::runtime_error("MODELKETTLE_HOME must be a full path.");
  std::filesystem::create_directories(home);
  return home;
}

bool take_address(const std::filesystem::path& home) {
  // Full rights for the owner. The last part keeps out programs with low rights.
  PSECURITY_DESCRIPTOR rights = nullptr;
  check(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;OW)S:(ML;;NRNWNX;;;ME)", SDDL_REVISION_1, &rights, nullptr),
      "The file rights were not made");
  SECURITY_ATTRIBUTES attributes{sizeof(attributes), rights, FALSE};
  // A file that is still here after a power cut can have other rights, so it goes first. The one of a running service stays.
  DeleteFileW((home / "service.txt").c_str());
  address = CreateFileW((home / "service.txt").c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ, &attributes,
      CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
  if (address != INVALID_HANDLE_VALUE) return true;
  // Access is also denied while the file of the last service goes away.
  check(GetLastError() == ERROR_FILE_EXISTS || GetLastError() == ERROR_ACCESS_DENIED, "service.txt did not open");
  return false;
}

void write_address(const std::string& line) {
  DWORD done = 0;
  check(WriteFile(address, line.data(), static_cast<DWORD>(line.size()), &done, nullptr), "service.txt was not written");
}

std::string read_address(const std::filesystem::path& home) {
  const auto file = CreateFileW((home / "service.txt").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
      nullptr, OPEN_EXISTING, 0, nullptr);
  if (file == INVALID_HANDLE_VALUE) return {};
  char text[1024];
  DWORD size = 0;
  if (!ReadFile(file, text, sizeof(text), &size, nullptr)) size = 0;
  CloseHandle(file);
  return {text, size};
}

void* start_service(const std::string& program, const std::filesystem::path& home) {
  const std::filesystem::path path(std::u8string(program.begin(), program.end()));
  auto line = L"\"" + path.wstring() + L"\" serve";
  STARTUPINFOW start{sizeof(start)};
  PROCESS_INFORMATION info{};
  // It gets no handles: else the app waits for the output of `connect` until the service ends.
  // It works in its own folder: else Windows does not let the app delete or move its folder.
  check(CreateProcessW(path.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, home.c_str(), &start, &info),
      "The service did not start");
  CloseHandle(info.hThread);
  return info.hProcess;
}

std::optional<int> exit_code(void* service) {
  DWORD code = 0;
  if (WaitForSingleObject(service, 0) != WAIT_OBJECT_0 || !GetExitCodeProcess(service, &code)) return std::nullopt;
  return static_cast<int>(code);
}

std::string random_hex(std::size_t bytes) {
  std::vector<unsigned char> random(bytes);
  if (BCryptGenRandom(nullptr, random.data(), static_cast<ULONG>(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
    throw std::runtime_error("Windows gave no random bytes.");
  return hex(random);
}

std::string hmac_sha256(const std::string& key, const std::string& text) {
  std::vector<unsigned char> hash(32);
  const auto bytes = [](const std::string& value) { return reinterpret_cast<PUCHAR>(const_cast<char*>(value.data())); };
  if (BCryptHash(BCRYPT_HMAC_SHA256_ALG_HANDLE, bytes(key), static_cast<ULONG>(key.size()), bytes(text), static_cast<ULONG>(text.size()),
      hash.data(), static_cast<ULONG>(hash.size())) != 0)
    throw std::runtime_error("Windows did not make the proof.");
  return hex(hash);
}
