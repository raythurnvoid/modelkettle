#include "card.h"
#include "ggml-backend.h"
#include <algorithm>
#include <optional>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {
#ifdef _WIN32
std::wstring wide(const std::string& text) {
  std::wstring out(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0)), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()));
  return out;
}
#endif

// The free memory of an NVIDIA card, from its driver.
std::optional<std::uint64_t> nvidia_free(const std::string& pci) {
  if (pci.empty()) return std::nullopt;
#ifdef _WIN32
  const auto library = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  const auto find = [&](const char* name) { return reinterpret_cast<void*>(GetProcAddress(library, name)); };
#else
  const auto library = dlopen("libnvidia-ml.so.1", RTLD_NOW);
  const auto find = [&](const char* name) { return dlsym(library, name); };
#endif
  if (!library) return std::nullopt;
  struct Memory {
    unsigned long long total, free, used;
  } memory{};
  const auto start = reinterpret_cast<int (*)()>(find("nvmlInit_v2"));
  const auto open = reinterpret_cast<int (*)(const char*, void**)>(find("nvmlDeviceGetHandleByPciBusId_v2"));
  const auto read = reinterpret_cast<int (*)(void*, Memory*)>(find("nvmlDeviceGetMemoryInfo"));
  void* device = nullptr;
  if (!start || !open || !read || start() != 0 || open(pci.c_str(), &device) != 0 || read(device, &memory) != 0) return std::nullopt;
  return memory.free;
}
}

void prepare_process(const std::string& card) {
#ifdef _WIN32
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  // Libraries come only from the program folder, the card folder and Windows. Never from PATH.
  SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS);
  if (!card.empty()) {
    auto folder = wide(card);
    std::replace(folder.begin(), folder.end(), L'/', L'\\');
    AddDllDirectory(folder.c_str());
  }
  // Without this, Windows can run a hidden program on slow cores.
  PROCESS_POWER_THROTTLING_STATE full{PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED, 0};
  SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &full, sizeof(full));
#else
  (void)card;
#endif
}

// Other systems do not let a normal user raise a priority.
void set_priority(bool now) {
#ifdef _WIN32
  SetPriorityClass(GetCurrentProcess(), now ? ABOVE_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
#else
  (void)now;
#endif
}

std::vector<Card> list_cards(const std::string& folder) {
  ggml_backend_load_all_from_path(folder.c_str());
  const std::string library = folder.ends_with("vulkan") ? "Vulkan" : "CUDA";
  std::vector<Card> cards;
  for (std::size_t i = 0; i < ggml_backend_dev_count(); ++i) {
    const auto device = ggml_backend_dev_get(i);
    if (ggml_backend_dev_type(device) != GGML_BACKEND_DEVICE_TYPE_GPU) continue;
    if (ggml_backend_reg_name(ggml_backend_dev_backend_reg(device)) != library) continue;
    ggml_backend_dev_props props{};
    ggml_backend_dev_get_props(device, &props);
    Card card{ggml_backend_dev_name(device), props.device_id ? props.device_id : "", props.memory_free};
    // On Windows the card libraries tell what this program may use, not what is free.
    card.free = nvidia_free(card.pci).value_or(card.free);
    cards.push_back(std::move(card));
  }
  return cards;
}
