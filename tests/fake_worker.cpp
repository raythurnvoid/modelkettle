#include "child.h"
#include "json.h"
#include "worker.h"
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#define getpid GetCurrentProcessId
#else
#include <csignal>
#include <unistd.h>
#endif

using namespace std::chrono_literals;

namespace {
void freeze(unsigned long number, bool wakes) {
#ifdef _WIN32
  const auto process = OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, number);
  const auto call = [&](const char* name) {
    reinterpret_cast<LONG(NTAPI*)(HANDLE)>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), name))(process);
  };
  call("NtSuspendProcess");
  if (wakes) std::this_thread::sleep_for(7s);
  if (wakes) call("NtResumeProcess");
#else
  kill(static_cast<pid_t>(number), SIGSTOP);
  if (wakes) std::this_thread::sleep_for(7s);
  if (wakes) kill(static_cast<pid_t>(number), SIGCONT);
#endif
}

std::string settings() {
  std::string all;
  for (const auto name : {"GGML_VK_DISABLE_F16", "GGML_BACKEND_PATH", "HF_HOME"})
    if (const auto value = std::getenv(name)) all += std::string(name) + '=' + value + ' ';
  return all;
}
}

// It takes the place of the worker with the model. `card` is its kind, and a card of a kind "full..." has room when the
// file `room` is there. The language of a job tells the fake worker what to do: "second" takes 1 s, "slow" 2 s, "slower" 10 s,
// "crash" ends it, "last" ends it after the answer, "still" freezes it after the answer, "hang" gives no answer, also not to a stop, "settings" tells some of
// its environment, "hotwords" gives the word list as its text, "suspect" gives a suspect text, "sleep-<process number>" freezes that process for 7 s, and "freeze-<process number>" for good.
int run_worker(const std::string& room, const std::string& card, const std::string&, int) {
  const auto kind = card.empty() ? "processor" : std::filesystem::path(card).filename().string();
  binary_pipes();
  if (kind == "broken") {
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
  std::cout << "A line of the driver.\nready {\"device\":" << quote(kind) << "}\n" << std::flush;
  std::atomic<bool> stop = false;
  std::thread running;
  for (std::string line; std::getline(std::cin, line);) {
    std::istringstream input(line);
    std::string command, id, order, mode, language;
    std::size_t samples = 0, bytes = 0;
    input >> command >> id >> order >> mode >> language >> samples >> bytes;
    if (command == "stop") {
      stop = true;
      continue;
    }
    // ignore() waits for one more character on Linux.
    std::string hotwords(bytes, '\0'), pcm(samples * 2, '\0');
    std::cin.read(hotwords.data(), static_cast<std::streamsize>(bytes)).read(pcm.data(), static_cast<std::streamsize>(pcm.size()));
    if (language == "crash" && kind != "processor") std::_Exit(1);
    if (language == "always-crash") std::_Exit(1);
    if (language == "hang" && kind != "processor") continue;
    if (running.joinable()) running.join();
    stop = false;
    running = std::thread([&stop, id, language, mode, hotwords] {
      if (const auto number = language.find('-'); number != std::string::npos) {
        freeze(std::stoul(language.substr(number + 1)), language.starts_with("sleep"));
        std::this_thread::sleep_for(1500ms);
      }
      const int parts = language == "second" ? 100 : language == "slow" ? 200 : language == "slower" ? 1000 : 0;
      for (int i = 0; i < parts && !stop; ++i) std::this_thread::sleep_for(10ms);
      if (stop) std::cout << "stopped " + id + '\n' << std::flush;
      else if (language == "xx") std::cout << "error " + id + " 400 Unknown language.\n" << std::flush;
      else std::cout << "done " + id + (language == "suspect" ? " suspect " : " good ") + quote(language == "settings" ? settings() : language == "hotwords" ? hotwords : mode) + "\t[{\"word\":\"a b\"}]\n" << std::flush;
      if (language == "last") std::_Exit(0);
      if (language == "still") freeze(getpid(), false);
    });
  }
  std::_Exit(0);
}
