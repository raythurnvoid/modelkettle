#include "worker.h"
#include "cohere_v2.h"
#include "hooks.h"
#include "json.h"
#include "child.h"
#include "core/asr_context_bias.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

// From llama-b13146-bin-win-cuda-12.4-x64.zip and cudart-llama-bin-win-cuda-12.4-x64.zip, next to the file in cmake/downloads.cmake.
const std::string cuda_folder = "cuda/b13146";
const std::vector<CardFile> cuda_files{
    {"ggml-cuda.dll", 815'307'776, "a12499bcf66134e4d6a71a0ab66ff59160d2033c929d77b59d762d837d83bf99"},
    {"cublas64_12.dll", 100'033'536, "e40202fe4223c1cd2d2dce7beec59e1ed61c7801bd827309183be9b50e358f4c"},
    {"cublasLt64_12.dll", 473'551'360, "2a896460bef60ed57ef32b0875812f355a6984e671d638bb632f5e8c1d7a831f"},
    {"cudart64_12.dll", 553'984, "d28e42265da7462162a54da6b7a99ea4fa2caf8139d862bb500db875d0b32dfc"}};

namespace {
// The program starts with 500 MiB and grows to 680 MiB in the first minute of work. The rest is for the other programs:
// with a full card the system moves card memory away, and everything gets slow.
// CUDA grows to 970 MiB with long word lists.
constexpr std::uint64_t card_memory = 1024ull << 20, cuda_memory = 1536ull << 20;
constexpr int rate = 16'000;

#ifdef _WIN32
std::wstring wide(const std::string& text) {
  std::wstring out(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0)), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()));
  return out;
}
#endif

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

// Work that somebody waits for goes before other programs. Other systems do not let a normal user raise a priority.
void set_priority(bool now) {
#ifdef _WIN32
  SetPriorityClass(GetCurrentProcess(), now ? ABOVE_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
#else
  (void)now;
#endif
}

// The free memory of an NVIDIA card, from its driver. Without a name: of the only card.
std::optional<std::uint64_t> nvidia_free(const char* pci) {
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
  const auto count = reinterpret_cast<int (*)(unsigned*)>(find("nvmlDeviceGetCount_v2"));
  const auto first = reinterpret_cast<int (*)(unsigned, void**)>(find("nvmlDeviceGetHandleByIndex_v2"));
  const auto open = reinterpret_cast<int (*)(const char*, void**)>(find("nvmlDeviceGetHandleByPciBusId_v2"));
  const auto read = reinterpret_cast<int (*)(void*, Memory*)>(find("nvmlDeviceGetMemoryInfo"));
  void* device = nullptr;
  unsigned cards = 0;
  if (!start || !count || !first || !open || !read || start() != 0 || count(&cards) != 0) return std::nullopt;
  if (pci ? open(pci, &device) != 0 : cards != 1 || first(0, &device) != 0) return std::nullopt;
  if (read(device, &memory) != 0) return std::nullopt;
  return memory.free;
}

// The first real graphics card with room. A graphics unit inside the processor is left out.
ggml_backend_dev_t find_card() {
  std::string full;
  for (std::size_t i = 0; i < ggml_backend_dev_count(); ++i) {
    const auto device = ggml_backend_dev_get(i);
    if (ggml_backend_dev_type(device) != GGML_BACKEND_DEVICE_TYPE_GPU) continue;
    ggml_backend_dev_props props{};
    ggml_backend_dev_get_props(device, &props);
    // On Windows the card libraries tell what this program may use, not what is free.
    const auto nvidia = props.device_id ? nvidia_free(props.device_id) : std::nullopt;
    const auto free = nvidia ? *nvidia : props.memory_free;
    const bool cuda = std::string(ggml_backend_reg_name(ggml_backend_dev_backend_reg(device))) == "CUDA";
    if (free >= (cuda ? cuda_memory : card_memory)) return device;
    full = "The card has only " + std::to_string(free >> 20) + " MiB of free memory.";
  }
  if (full.empty()) throw std::runtime_error("No graphics card found.");
  // The engine tries the cards again later.
  std::cout << "full\n" << std::flush;
  throw std::runtime_error(full);
}

struct Job {
  std::string id, order, repair, mode, words, language, hotwords;
  std::vector<float> pcm;
};

// Finds the words of a list that the sound can have. The settings are those of CrispASR's own program for this model.
struct FreeSpotter { void operator()(cohere_v2_spotter* spotter) const { cohere_v2_spotter_free(spotter); } };
using Spotter = std::unique_ptr<cohere_v2_spotter, FreeSpotter>;
Spotter make_spotter(cohere_v2_context* model, const std::vector<const char*>& words, const std::string& language) {
  std::vector<cohere_v2_spotter_term> terms;
  for (const auto* word : words) terms.push_back({word, word, COHERE_V2_TIER_LIBRARY, 1.0F, 0});
  auto settings = cohere_v2_spotter_default_params();
  settings.stage_a_min_mean_logp = -9.0F;
  settings.stage_a_top_k = 250;
  settings.min_llr_per_label = -3.6F;
  settings.stage_b_top_k = 16;
  settings.boundary_weight = 0.05F;
  settings.keep_core_always_active = false;
  settings.max_always_active_core = 0;
  settings.max_prompt_terms = 8;
  settings.max_prompt_tokens = 128;
  settings.index_non_orthographic_aliases = false;
  settings.max_internal_blank_frames = 6;
  settings.max_span_frames_per_label = 4.0F;
  settings.max_occurrences_per_term = 3;
  settings.verified_precision = true;
  return Spotter(cohere_v2_spotter_create(model, terms.data(), static_cast<int>(terms.size()), language.c_str(), settings));
}

std::string answer(cohere_v2_context* model, const Job& job) {
  if (job.language != "auto" && !cohere_v2_is_supported_language(model, job.language.c_str()))
    return "error " + job.id + " 400 The model does not know this language.";
  // Shorter audio gets silence at its end. The card has other programs for very short audio.
  auto pcm = job.pcm;
  pcm.resize(std::max<std::size_t>(pcm.size(), rate));
  const bool checked = job.words == "checked";
  std::vector<std::string> list;
  if (checked) {
    std::istringstream lines(job.hotwords);
    for (std::string word; std::getline(lines, word);) list.push_back(word);
  } else {
    list = core_context_bias::parse_hotwords(job.hotwords);
  }
  std::vector<const char*> hotwords;
  for (const auto& word : list) hotwords.push_back(word.c_str());
  // Also an empty list. Else the words of the job before stay.
  cohere_v2_set_hotwords(model, hotwords.data(), checked ? 0 : static_cast<int>(hotwords.size()), 0);
  // An app sends the same list with each job, and a long one takes time.
  static Spotter spotter;
  static std::string made_for;
  if (const auto key = job.language + ' ' + job.hotwords; checked && (!spotter || key != made_for)) {
    spotter = make_spotter(model, hotwords, job.language);
    if (!spotter) throw std::runtime_error("The word list was not made.");
    made_for = key;
  }
  cohere_v2_set_spotter(model, checked ? spotter.get() : nullptr);
  hooks::repeats = hooks::no_end = false;
  const std::unique_ptr<cohere_v2_result, decltype(&cohere_v2_result_free)> result(
      cohere_v2_transcribe_ex(model, pcm.data(), static_cast<int>(pcm.size()), job.language.c_str(), job.mode.c_str()), cohere_v2_result_free);
  if (hooks::stop) return "stopped " + job.id;
  if (!result || !result->text) throw std::runtime_error("The model gave no answer.");
  if (result->align_error && *result->align_error) std::cerr << "word times: " << result->align_error << std::endl;
  const double end = static_cast<double>(job.pcm.size()) / rate;
  std::string words = "[";
  for (int i = 0; i < result->n_words; ++i) {
    const auto& word = result->words[i];
    if (!std::isfinite(word.t0) || !std::isfinite(word.t1)) continue;
    const double from = std::clamp<double>(word.t0, 0, end), to = std::clamp<double>(word.t1, from, end);
    char times[64];
    std::snprintf(times, sizeof(times), ",\"start\":%.3f,\"end\":%.3f}", from, to);
    words += (words.size() > 1 ? ",{\"word\":" : "{\"word\":") + quote(word.text) + times;
  }
  return "done " + job.id + (hooks::repeats ? " repeats " : hooks::no_end ? " no_end " : " good ") + quote(result->text) + '\t' + words + ']';
}
}

void load_engine() { ggml_backend_reg_count(); }

int run_worker(const std::string& path, const std::string& card, const std::string& processor, int threads) try {
  const auto begun = std::chrono::steady_clock::now();
  binary_pipes();
  std::ios::sync_with_stdio(false);
  // Only the errors of GGML. Its other lines hide why a worker failed.
  ggml_log_set([](ggml_log_level level, const char* text, void*) { if (level == GGML_LOG_LEVEL_ERROR) std::cerr << text << std::flush; }, nullptr);
  prepare_process(card);
  if (!card.empty()) {
    // On a busy computer the card library needs 2 s to start. After this quick look the processor starts in that time.
    // Another card can have room, so the check after it counts.
    if (const auto free = nvidia_free(nullptr); free && *free < card_memory) std::cout << "looks full\n" << std::flush;
    ggml_backend_load_all_from_path(card.c_str());
    hooks::card = find_card();
  }
  if (!ggml_backend_dev_by_type(GGML_BACKEND_DEVICE_TYPE_CPU)) ggml_backend_load_all_from_path(processor.c_str());
  if (!ggml_backend_dev_by_type(GGML_BACKEND_DEVICE_TYPE_CPU)) throw std::runtime_error("The processor library is missing.");
  auto params = cohere_v2_context_default_params();
  params.use_gpu = hooks::card != nullptr;
  params.n_threads = threads;
  params.verbosity = 0;
  params.word_timestamps = true;
  set_priority(true);
  const auto model = cohere_v2_init_from_file(path.c_str(), params);
  if (!model) throw std::runtime_error("The model file did not load.");
  // The first decode of each size prepares the card, so it must not be a real one. The first start
  // after a driver update can take a minute: the driver builds its programs then. The card has six
  // kinds: for up to 32, up to 64 and more steps of 80 ms, each also for a multiple of 32, 64 or 128.
  // The longest is first, so the card memory does not grow later.
  hooks::prepare = true;
  if (hooks::card)
    for (const char* words : {"checked", "boost"})
      for (const double seconds : {30.0, 10.2, 5.1, 4.0, 2.5, 1.0})
        answer(model, {"0", "now", "once", "verbatim", words, "auto", "word", std::vector<float>(static_cast<std::size_t>(seconds * rate))});
  hooks::prepare = false;
  const auto device = hooks::card ? hooks::card : ggml_backend_dev_by_type(GGML_BACKEND_DEVICE_TYPE_CPU);
  const auto load_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begun).count();
  std::cout << "ready {\"device\":" << quote(ggml_backend_reg_name(ggml_backend_dev_backend_reg(device))) << ",\"name\":"
            << quote(ggml_backend_dev_description(device)) << ",\"loadMs\":" << load_ms << "}\n" << std::flush;

  std::mutex mutex;
  std::condition_variable wake;
  std::optional<Job> next;
  std::string running;
  std::thread([&] {
    for (std::string line; std::getline(std::cin, line);) {
      std::istringstream input(line);
      std::string kind;
      Job job;
      std::size_t samples = 0, bytes = 0;
      input >> kind >> job.id;
      if (kind == "stop") {
        const std::lock_guard lock(mutex);
        if (job.id == running) hooks::stop = true;
        continue;
      }
      input >> job.order >> job.repair >> job.mode >> job.words >> job.language >> samples >> bytes;
      std::vector<std::int16_t> pcm(samples);
      job.hotwords.resize(bytes);
      if (kind != "job" || !input || !std::cin.read(job.hotwords.data(), static_cast<std::streamsize>(bytes)) || !std::cin.read(reinterpret_cast<char*>(pcm.data()), static_cast<std::streamsize>(samples * 2))) break;
      job.pcm.resize(samples);
      std::transform(pcm.begin(), pcm.end(), job.pcm.begin(), [](std::int16_t value) { return static_cast<float>(value) / 32'768.0F; });
      const std::lock_guard lock(mutex);
      running = job.id;
      hooks::stop = false;
      next = std::move(job);
      wake.notify_one();
    }
    // The program that started this one is gone.
    std::_Exit(0);
  }).detach();
  for (;;) {
    Job job;
    {
      std::unique_lock lock(mutex);
      wake.wait(lock, [&] { return next.has_value(); });
      job = std::move(*next);
      next.reset();
    }
    set_priority(job.order == "now");
    hooks::repair = job.repair == "repair";
    hooks::begin_repair = [&] { std::cout << "repair " + job.id + '\n' << std::flush; };
    std::cout << answer(model, job) + '\n' << std::flush;
  }
} catch (const std::exception& error) {
  std::cout << "error " << error.what() << std::endl;
  // No clean up: a broken card library can wait forever there.
  std::_Exit(1);
}
