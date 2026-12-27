#include "child.h"
#include "json.h"
#include "upkeep.h"
#include "worker.h"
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

// Four small files in place of the real ones: "one", "two", "three" and "four".
const std::string cuda_folder = "cuda/b13146";
const std::vector<CardFile> cuda_files{
    {"ggml-cuda.dll", 3, "7692c3ad3540bb803c020b3aee66cd8887123234ea0c6e7143c0add73ff431ed"},
    {"cublas64_12.dll", 3, "3fc4ccfe745870e2c0d99f71f30ff0656c8dedd41cc1d7d3d376b0dbe685e2f3"},
    {"cublasLt64_12.dll", 5, "8b5b9db0c13db24256c829aa364aa90c6d2eba318b9232a4ab9313b954d3555f"},
    {"cudart64_12.dll", 4, "04efaf080f5a3e74e1c29d1ca6a48569382cbbcd324e8d59d2b83ef21c039f00"}};

// A test writes these values into its home folder, one in each line.
Release release(const std::filesystem::path& home) {
  Release values;
  std::ifstream file(home / "release.txt");
  std::getline(std::getline(std::getline(file, values.entry), values.address), values.key);
  return values;
}

void load_engine() {}

// It takes the place of the worker with the model. `card` is its kind, and a card of a kind "full..." has room when the
// file `room` is there. The language of a job tells the fake worker what to do: "slow" takes 2 s, "slower" 10 s,
// "crash" ends it, "last" ends it after the answer, "still" freezes it after the answer, "hang" gives no answer, also not to a stop, "settings" tells some of
// its environment and its first argument, "hotwords" gives the word list as its text, "repeats" gives a text that repeats itself, but not with a repair, "repairs" begins a repair after 3 s that takes 4 s, "laterepair" tells a repair after the stop and then hangs, "sleep-<process number>" freezes that process for 7 s, and "freeze-<process number>" for good.
// With CUDA it needs 8 s to start for the model file "late...", ends at the start for "crash..." and when "ggml-cuda.dll" is not the
// right file, and has no room for "full...".
// A file `behaves` in the folder of the program makes a version that is no good: "no job" gives an error for each job, "full" has no
// room on a card, "broken" starts no card, "no cuda" does not start CUDA, "hang" never starts, "late" needs 3 s, and a card of
// "very late" needs 6 s.
// No worker starts for the model file "dead...".
int run_worker(const std::string& room, const std::string& card, const std::string& program, int) {
  const auto name = std::filesystem::path(card).filename().string(), kind = card.empty() ? "processor" : name == "b13146" ? "cuda" : name;
  const auto model = std::filesystem::path(room).filename().string();
  binary_pipes();
  std::string behaves;
  std::getline(std::ifstream(std::filesystem::path(program) / "behaves"), behaves);
  if (behaves == "no job for " + model) behaves = "no job";
  if (behaves == "hang") std::this_thread::sleep_for(60s);
  if (behaves == "late") std::this_thread::sleep_for(3s);
  if (behaves == "very late" && kind != "processor") std::this_thread::sleep_for(6s);
  if (model.starts_with("dead")) return 1;
  if (behaves == "full" && kind != "processor") std::cout << "full\n" << std::flush;
  if ((behaves == "full" || behaves == "broken") && kind != "processor") return 1;
  if (behaves == "no cuda" && kind == "cuda") return 1;
  if (kind.starts_with("broken")) {
    if (kind == "broken late") std::this_thread::sleep_for(3s);
    std::cout << "error It is broken.\n" << std::flush;
    return 1;
  }
  if (kind.starts_with("full") && !std::filesystem::exists(room)) {
    std::cout << "full\n" << std::flush;
    return 1;
  }
  if (kind == "full late") std::this_thread::sleep_for(10s);
  if (kind == "looks full") {
    std::cout << "looks full\n" << std::flush;
    std::this_thread::sleep_for(3s);
  }
  if (kind == "late") std::this_thread::sleep_for(7s);
  if (kind == "cuda" && model.starts_with("late")) std::this_thread::sleep_for(8s);
  if (kind == "cuda") {
    std::string library;
    std::getline(std::ifstream(std::filesystem::path(card) / "ggml-cuda.dll"), library);
    if (model.starts_with("full")) std::cout << "full\n" << std::flush;
    if (model.starts_with("full") || model.starts_with("crash") || library != "one") return 1;
  }
  std::cout << "A line of the driver.\nready {\"device\":" << quote(kind) << "}\n" << std::flush;
  if (kind == "ends") return 1;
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
    if (language == "crash" && kind != "processor") std::_Exit(1);
    if (language == "always-crash") std::_Exit(1);
    if (language == "hang" && kind != "processor") continue;
    if (running.joinable()) running.join();
    stop = false;
    running = std::thread([&stop, behaves, id, language, repair, mode, hotwords, room, kind] {
      if (language == "laterepair" && kind != "processor") {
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
      const auto end = std::chrono::steady_clock::now() + (language == "slow" ? 2s : language == "slower" ? 10s : 0s);
      while (std::chrono::steady_clock::now() < end && !stop) std::this_thread::sleep_for(10ms);
      if (stop) std::cout << "stopped " + id + '\n' << std::flush;
      else if (behaves == "no job") std::cout << "error " + id + " 500 It is broken.\n" << std::flush;
      else if (language == "xx") std::cout << "error " + id + " 400 Unknown language.\n" << std::flush;
      else std::cout << "done " + id + (language == "repeats" && repair == "once" ? " repeats " : " good ") + quote(language == "settings" ? settings() + room : language == "hotwords" ? hotwords : mode) + "\t[{\"word\":\"a b\"}]\n" << std::flush;
      if (language == "last") std::_Exit(0);
      if (language == "still") freeze(GetCurrentProcessId(), false);
    });
  }
  std::_Exit(0);
}
