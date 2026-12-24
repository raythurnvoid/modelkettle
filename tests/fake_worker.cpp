#include "child.h"
#include "json.h"
#include "worker.h"
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <thread>

using namespace std::chrono_literals;

// It takes the place of the worker with the model. `card` is its kind, and a card of a kind "full..." has room when the
// file `room` is there. The language of a job tells the fake worker what to do: "slow" takes 2 s, "slower" 5 s, "crash" ends it,
// "last" ends it after the answer, and "hang" gives no answer, also not to a stop.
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
    std::size_t samples = 0;
    input >> command >> id >> order >> mode >> language >> samples;
    if (command == "stop") {
      stop = true;
      continue;
    }
    // ignore() waits for one more character on Linux.
    std::string pcm(samples * 2, '\0');
    std::cin.read(pcm.data(), static_cast<std::streamsize>(pcm.size()));
    if (language == "crash" && kind != "processor") std::_Exit(1);
    if (language == "always-crash") std::_Exit(1);
    if (language == "hang" && kind != "processor") continue;
    if (running.joinable()) running.join();
    stop = false;
    running = std::thread([&stop, id, language, mode] {
      for (int i = 0; i < (language == "slow" ? 200 : language == "slower" ? 500 : 0) && !stop; ++i) std::this_thread::sleep_for(10ms);
      if (stop) std::cout << "stopped " + id + '\n' << std::flush;
      else if (language == "xx") std::cout << "error " + id + " 400 Unknown language.\n" << std::flush;
      else std::cout << "done " + id + ' ' + quote(mode) + "\t[{\"word\":\"a b\"}]\n" << std::flush;
      if (language == "last") std::_Exit(0);
    });
  }
  std::_Exit(0);
}
