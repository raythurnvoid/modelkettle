#include "system.h"
#include <windows.h>
#include <bcrypt.h>
#include <sddl.h>
#include <shlobj.h>
#include <userenv.h>
#include <wrl/client.h>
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

// The list of installed apps of this user.
const std::wstring apps = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\";

std::filesystem::path known_folder(REFKNOWNFOLDERID id) {
  PWSTR name = nullptr;
  const auto result = SHGetKnownFolderPath(id, 0, nullptr, &name);
  const std::filesystem::path folder = SUCCEEDED(result) ? name : L"";
  CoTaskMemFree(name);
  return folder;
}

// A shortcut is optional. Never replace an existing one or remove one with a different target.
void update_shortcut(const std::filesystem::path& menu, const std::filesystem::path& program, bool remove) {
  if (menu.empty()) return;
  const auto path = menu / "Update modelkettle.lnk";
  const std::wstring description = L"Check for a signed update to modelkettle";
  std::error_code error;
  if (std::filesystem::exists(path, error) != remove || FAILED(CoInitialize(nullptr))) return;
  const std::shared_ptr<void> done(nullptr, [](void*) { CoUninitialize(); });
  Microsoft::WRL::ComPtr<IShellLinkW> link;
  Microsoft::WRL::ComPtr<IPersistFile> file;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
      FAILED(link.As(&file))) return;
  if (remove) {
    std::wstring target(32'768, L'\0');
    wchar_t args[256]{}, label[256]{};
    if (SUCCEEDED(file->Load(path.c_str(), STGM_READ)) &&
        SUCCEEDED(link->GetPath(target.data(), static_cast<int>(target.size()), nullptr, SLGP_RAWPATH)) &&
        program == target.c_str() && SUCCEEDED(link->GetArguments(args, 256)) && !*args &&
        SUCCEEDED(link->GetDescription(label, 256)) && label == description)
      DeleteFileW(path.c_str());
  } else {
    const auto temp = program.parent_path() / "versions" / ("new-" + random_hex(8) + ".lnk");
    if (SUCCEEDED(link->SetPath(program.c_str())) && SUCCEEDED(link->SetDescription(description.c_str())) &&
        SUCCEEDED(link->SetShowCmd(SW_SHOWMINNOACTIVE)) && SUCCEEDED(file->Save(temp.c_str(), TRUE)))
      CopyFileW(temp.c_str(), path.c_str(), TRUE);
    DeleteFileW(temp.c_str());
  }
}
}

unsigned long process_number() { return GetCurrentProcessId(); }

std::filesystem::path environment(const char* name) {
  const auto* value = _wgetenv(std::wstring(name, name + std::char_traits<char>::length(name)).c_str());
  return value ? value : L"";
}

std::filesystem::path user_folder() {
  // Not from USERPROFILE: an app can change that, and then it would get a service of its own.
  const auto folder = known_folder(FOLDERID_Profile);
  if (folder.empty()) throw std::runtime_error("The home folder of the user was not found.");
  return folder;
}

std::filesystem::path home_folder() {
  auto home = environment("MODELKETTLE_HOME");
  if (home.empty()) home = user_folder() / ".modelkettle";
  // The service has another working folder than the program that starts it.
  if (!home.is_absolute()) throw std::runtime_error("MODELKETTLE_HOME must be a full path.");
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

std::string address_place() { return std::to_string(process_number()) + ' ' + std::to_string(reinterpret_cast<std::uintptr_t>(address)); }

void* share_address(const std::string& process, const std::string& handle) {
  const auto older = OpenProcess(PROCESS_DUP_HANDLE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, std::stoul(process));
  check(DuplicateHandle(older, reinterpret_cast<HANDLE>(std::stoull(handle)), GetCurrentProcess(), &address, 0, FALSE, DUPLICATE_SAME_ACCESS), "The address was not shared");
  return older;
}

void write_address(const std::string& line) {
  DWORD done = 0;
  // In a change the line of the other service is here.
  SetFilePointer(address, 0, nullptr, FILE_BEGIN);
  SetEndOfFile(address);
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

bool has_high_rights() {
  alignas(TOKEN_MANDATORY_LABEL) unsigned char label[SECURITY_MAX_SID_SIZE + sizeof(TOKEN_MANDATORY_LABEL)];
  DWORD size = 0;
  check(GetTokenInformation(GetCurrentProcessToken(), TokenIntegrityLevel, label, sizeof(label), &size), "The rights were not read");
  return *GetSidSubAuthority(reinterpret_cast<TOKEN_MANDATORY_LABEL*>(label)->Label.Sid, 0) > SECURITY_MANDATORY_MEDIUM_RID;
}

void* start_program(const std::filesystem::path& program, const std::string& words, const std::filesystem::path& folder) {
  auto line = L"\"" + program.wstring() + L"\" " + std::wstring(words.begin(), words.end());
  // An app can have settings for a card library or a model folder of its own.
  void* settings = nullptr;
  check(CreateEnvironmentBlock(&settings, GetCurrentProcessToken(), FALSE), "The settings of the user were not read");
  const std::unique_ptr<void, decltype(&DestroyEnvironmentBlock)> free_settings(settings, DestroyEnvironmentBlock);
  STARTUPINFOW start{sizeof(start)};
  PROCESS_INFORMATION info{};
  // It gets no handles: else the app waits for the output of `connect` until the service ends.
  // It works in its own folder: else Windows does not let the app delete or move its folder.
  // It gets normal priority: else it has the low one of an app that works in the background.
  // It gets our error mode: else Windows shows a window when a library is missing, and the program waits for a click.
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | NORMAL_PRIORITY_CLASS, settings, folder.c_str(), &start, &info)) return nullptr;
  CloseHandle(info.hThread);
  return info.hProcess;
}

std::optional<int> exit_code(void* service) {
  DWORD code = 0;
  if (WaitForSingleObject(service, 0) != WAIT_OBJECT_0 || !GetExitCodeProcess(service, &code)) return std::nullopt;
  return static_cast<int>(code);
}

void end_service(void* service) { TerminateProcess(service, 1); }

void end_process(unsigned long number, const std::filesystem::path& folder) {
  const auto process = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, number);
  if (!process) return;
  std::wstring program(32'768, L'\0');
  auto size = static_cast<DWORD>(program.size());
  std::error_code error;
  if (QueryFullProcessImageNameW(process, 0, program.data(), &size) &&
      std::filesystem::equivalent(std::filesystem::path(program.substr(0, size)).parent_path().parent_path(), folder, error))
    TerminateProcess(process, 1);
  CloseHandle(process);
}

void list_app(const std::string& name, const std::string& version, const std::filesystem::path& program) {
  const auto key = apps + std::wstring(name.begin(), name.end());
  const auto set = [&](const wchar_t* value, const std::wstring& text) {
    RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), value, REG_SZ, text.c_str(), static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t)));
  };
  set(L"DisplayName", L"modelkettle");
  set(L"DisplayVersion", std::wstring(version.begin(), version.end()));
  if (name == "modelkettle") update_shortcut(known_folder(FOLDERID_Programs), program, false);
  // A program cannot delete its own file, so this line does it, and again when an app runs it at this moment (ping waits a
  // second). The user can have another MODELKETTLE_HOME.
  const auto file = L"\"" + program.wstring() + L"\"", home = program.parent_path().wstring();
  set(L"UninstallString", L"cmd.exe /d /c \"set \"MODELKETTLE_HOME=" + home + L"\"&& " + file + L" remove && ((for /l %i in (1,1,5) do @if exist " + file + L" (del " + file +
      L" 2>nul & ping -n 2 127.0.0.1 >nul)) & rd \"" + home + L"\")\"");
}

void unlist_app(const std::string& name, const std::filesystem::path& program) {
  if (name == "modelkettle") update_shortcut(known_folder(FOLDERID_Programs), program, true);
  RegDeleteTreeW(HKEY_CURRENT_USER, (apps + std::wstring(name.begin(), name.end())).c_str());
}

bool confirm_update() {
  // Only the window uses this path. Leave any console of the caller alone.
  FreeConsole();
  return MessageBoxW(nullptr, L"Check for a newer version and install it if available?", L"Update modelkettle",
                     MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES;
}

void show_update_result(const std::string& message, bool failed) {
  MessageBoxA(nullptr, message.c_str(), "Update modelkettle", MB_OK | (failed ? MB_ICONERROR : MB_ICONINFORMATION));
}

std::shared_ptr<void> take_turn() {
  const auto mutex = CreateMutexW(nullptr, FALSE, L"Local\\" REPAIR_MUTEX);
  if (!mutex) return nullptr;
  const auto result = WaitForSingleObject(mutex, 20'000);
  if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) {
    CloseHandle(mutex);
    return nullptr;
  }
  return {mutex, [](void* held) { ReleaseMutex(held); CloseHandle(held); }};
}

std::shared_ptr<void> begin_update(const std::filesystem::path& file) {
  const auto handle = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
  return handle == INVALID_HANDLE_VALUE ? nullptr : std::shared_ptr<void>(handle, CloseHandle);
}

std::shared_ptr<void> hold_file(const std::filesystem::path& file) {
  const auto handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  return handle == INVALID_HANDLE_VALUE ? nullptr : std::shared_ptr<void>(handle, CloseHandle);
}

std::string sha256_of(void* file) {
  BCRYPT_HASH_HANDLE hash = nullptr;
  bool ok = BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0) == 0;
  std::vector<unsigned char> part(1 << 20), result(32);
  DWORD size = 0;
  while (ok && (ok = ReadFile(file, part.data(), static_cast<DWORD>(part.size()), &size, nullptr)) && size) ok = BCryptHashData(hash, part.data(), size, 0) == 0;
  ok = ok && BCryptFinishHash(hash, result.data(), static_cast<ULONG>(result.size()), 0) == 0;
  if (hash) BCryptDestroyHash(hash);
  return ok ? hex(result) : "";
}

bool is_signed(const std::string& text, const std::string& signature, const std::string& key) {
  const auto bytes = [](const std::string& text) {
    std::vector<unsigned char> all;
    for (std::size_t i = 0; i < text.size(); i += 2) all.push_back(static_cast<unsigned char>(std::stoi(text.substr(i, 2), nullptr, 16)));
    return all;
  };
  // Windows wants "ECS1" and the length of a number before the key.
  auto point = bytes("4543533120000000" + key), proof = bytes(signature), hash = std::vector<unsigned char>(32);
  BCRYPT_KEY_HANDLE handle = nullptr;
  const bool good = BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(text.data())), static_cast<ULONG>(text.size()), hash.data(), 32) == 0 &&
      BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPUBLIC_BLOB, &handle, point.data(), static_cast<ULONG>(point.size()), 0) == 0 &&
      BCryptVerifySignature(handle, nullptr, hash.data(), 32, proof.data(), static_cast<ULONG>(proof.size()), 0) == 0;
  if (handle) BCryptDestroyKey(handle);
  return good;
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
