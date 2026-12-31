#include "child.h"
#include "json.h"
#include "upkeep.h"
#include "card.h"
#include "crispasr/worker.h"
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

#include <windows.h>

using namespace std::chrono_literals;

namespace {
void freeze(unsigned long number, bool wakes) {
  const auto process = OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, number);
  const auto call = [&](const char* name) {
    reinterpret_cast<LONG(NTAPI*)(HANDLE)>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), name))(process);
  };
  call("NtSuspendProcess");
  if (wakes) std::this_thread::sleep_for(7s);
  if (wakes) call("NtResumeProcess");
}

std::string settings() {
  std::string all;
  for (const auto name : {"GGML_VK_DISABLE_F16", "GGML_BACKEND_PATH", "CRISPASR_COHERE_V2_VERIFIED_TRACE", "CRISPASR_COHERE_V2_VERIFIED_PRESET", "HF_HOME"})
    if (const auto value = std::getenv(name)) all += std::string(name) + '=' + value + ' ';
  return all;
}
}

// A test writes these values into its home folder, one in each line.
Release release(const std::filesystem::path& home) {
  Release values;
  std::ifstream file(home / "release.txt");
  std::getline(std::getline(std::getline(file, values.entry), values.address), values.key);
  return values;
}

void load_engine() {}

// The file `free` in the home folder has the free MiB of the card: before a load and after it. Without the second one the driver
// does not tell it.
namespace {
std::uint64_t free_memory(bool after) {
  std::uint64_t before = 8000, later = 8000;
  if (std::ifstream file("free"); file) {
    later = 0;
    file >> before >> later;
  }
  return (after ? later : before) << 20;
}
}
std::vector<Card> list_cards(const std::string& folder) {
  if (std::filesystem::exists("no card")) return {};
  const std::string name = folder.ends_with("vulkan") ? "Vulkan" : "CUDA";
  return {{name + '0', "small", 100 << 20}, {name + '1', "0000:01", free_memory(false)}};
}
std::optional<std::uint64_t> nvidia_free(const std::string&) {
  const auto free = free_memory(true);
  return free ? std::optional(free) : std::nullopt;
}
void prepare_process(const std::string&) {}
void set_priority(bool) {}

const std::vector<CardFile> cuda_files{
    {"ggml-cuda.dll", 3, "7692c3ad3540bb803c020b3aee66cd8887123234ea0c6e7143c0add73ff431ed"},
    {"cublas64_12.dll", 3, "3fc4ccfe745870e2c0d99f71f30ff0656c8dedd41cc1d7d3d376b0dbe685e2f3"},
    {"cublasLt64_12.dll", 5, "8b5b9db0c13db24256c829aa364aa90c6d2eba318b9232a4ab9313b954d3555f"},
    {"cudart64_12.dll", 4, "04efaf080f5a3e74e1c29d1ca6a48569382cbbcd324e8d59d2b83ef21c039f00"}};
// The file "model.gguf" of the tests.
const std::vector<std::string> tested_models{"7692c3ad3540bb803c020b3aee66cd8887123234ea0c6e7143c0add73ff431ed"};

// It takes the place of the worker with the model. `card` is its kind. The language of a job tells the fake worker what to do:
// "slow" takes 2 s, "slower" 16 s, "crash" ends it, "last" ends it after the answer, "still" freezes it after the answer, "hang"
// gives no answer, also not to a stop, "settings" tells some of its environment and its first argument, "hotwords" gives the word
// list as its text, "repeats" gives a text that repeats itself, but not with a repair, "repairs" begins a repair after 3 s that
// takes 4 s, "laterepair" tells a repair after the stop and then hangs, "sleep-<process number>" freezes that process for 7 s,
// and "freeze-<process number>" for good.
// On a card the model file "none..." finds no card, "full..." has room only when the file `room` is in the home folder, and
// "broken..." does not load.
// A file `behaves` in the folder of the program makes a version that is no good: "no job" gives an error for each job, "full" has no
// room on a card, "broken" starts no card, "hang" never starts, and "late" needs 3 s.
// No worker starts for the model file "dead...".
int run_worker(const std::string& room, const std::string& card, const std::string& program, int) {
  const auto name = std::filesystem::path(card).filename().string(), kind = card.empty() ? "cpu" : name == cuda_folder ? "cuda" : name;
  const auto model = std::filesystem::path(room).filename().string();
  binary_pipes();
  std::string behaves;
  std::getline(std::ifstream(std::filesystem::path(program) / "behaves"), behaves);
  if (behaves == "no job for " + model) behaves = "no job";
  if (behaves == "hang") std::this_thread::sleep_for(60s);
  if (behaves == "late") std::this_thread::sleep_for(3s);
  if (model.starts_with("dead")) return 1;
  const auto is = [&](const char* what) { return kind != "cpu" && (behaves == what || kind.starts_with(what) || model.starts_with(what)); };
  if (kind == "broken late") std::this_thread::sleep_for(3s);
  if (kind == "late") std::this_thread::sleep_for(7s);
  if (is("none")) std::cout << "no_card\n" << std::flush;
  const bool full = is("full") && !std::filesystem::exists("room");
  if (full) std::cout << "card_full\n" << std::flush;
  if (is("none") || is("broken") || full) {
    std::cout << "error It is broken.\n" << std::flush;
    return 1;
  }
  std::cout << "A line of the driver.\nready {\"device\":" << quote(kind) << "}\n" << std::flush;
  std::atomic<bool> stop = false;
  std::thread running;
  for (std::string line; std::getline(std::cin, line);) {
    std::istringstream input(line);
    std::string command, id, order, repair, mode, words, language;
    std::size_t samples = 0, bytes = 0;
    input >> command >> id >> order >> repair >> mode >> words >> language >> samples >> bytes;
    if (command == "stop") {
      stop = true;
      continue;
    }
    // ignore() waits for one more character on Linux.
    std::string hotwords(bytes, '\0'), pcm(samples * 2, '\0');
    std::cin.read(hotwords.data(), static_cast<std::streamsize>(bytes)).read(pcm.data(), static_cast<std::streamsize>(pcm.size()));
    if (words == "checked") hotwords = "checked " + hotwords;
    if (language == "crash") std::_Exit(1);
    if (language == "hang") continue;
    if (running.joinable()) running.join();
    stop = false;
    running = std::thread([&stop, behaves, id, language, repair, mode, hotwords, room] {
      if (language == "laterepair") {
        while (!stop) std::this_thread::sleep_for(10ms);
        std::cout << "repair " + id + '\n' << std::flush;
        return;
      }
      if (const auto number = language.find('-'); number != std::string::npos) {
        freeze(std::stoul(language.substr(number + 1)), language.starts_with("sleep"));
        std::this_thread::sleep_for(1500ms);
      }
      if (language == "repairs") {
        std::this_thread::sleep_for(3s);
        std::cout << "repair " + id + '\n' << std::flush;
        std::this_thread::sleep_for(4s);
      }
      const auto end = std::chrono::steady_clock::now() + (language == "slow" ? 2s : language == "slower" ? 16s : 0s);
      while (std::chrono::steady_clock::now() < end && !stop) std::this_thread::sleep_for(10ms);
      if (stop) std::cout << "stopped " + id + '\n' << std::flush;
      else if (behaves == "no job") std::cout << "error " + id + " 500 - - It is broken.\n" << std::flush;
      else if (language == "xx") std::cout << "error " + id + " 400 language - Unknown language.\n" << std::flush;
      else std::cout << "done " + id + (language == "repeats" && repair == "once" ? " repeats " : " good ") + quote(language == "settings" ? settings() + room : language == "hotwords" ? hotwords : mode) + "\t[{\"word\":\"a b\"}]\n" << std::flush;
      if (language == "last") std::_Exit(0);
      if (language == "still") freeze(GetCurrentProcessId(), false);
    });
  }
  std::_Exit(0);
}
