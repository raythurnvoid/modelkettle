// The queue, the stop and the way to the next worker, with a fake worker: this program itself.
#include "engine.h"
#include "json.h"
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace std::chrono_literals;

namespace {
std::string self;
// The card of a worker "full..." has room when this file is there.
std::string room(const std::string& kind) { return self + "." + kind; }

// The language of a job tells the fake worker what to do: "slow" takes 2 s, "crash" ends it,
// "last" ends it after the answer, and "hang" gives no answer, also not to a stop.
int fake_worker(const std::string& kind) {
  binary_pipes();
  if (kind == "broken") return 1;
  if (kind.starts_with("full") && !std::filesystem::exists(room(kind))) {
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
      for (int i = 0; language == "slow" && i < 200 && !stop; ++i) std::this_thread::sleep_for(10ms);
      if (stop) std::cout << "stopped " + id + '\n' << std::flush;
      else if (language == "xx") std::cout << "error " + id + " 400 Unknown language.\n" << std::flush;
      else std::cout << "done " + id + ' ' + quote(mode) + "\t[{\"word\":\"a b\"}]\n" << std::flush;
      if (language == "last") std::_Exit(0);
    });
  }
  std::_Exit(0);
}

std::mutex report_mutex;
std::string reports;
void check(bool ok, const char* what) {
  if (ok) return;
  std::cerr << "FAIL " << what << "\n" << reports << std::endl;
  std::_Exit(1);
}
std::vector<std::vector<std::string>> workers(std::initializer_list<const char*> kinds) {
  std::vector<std::vector<std::string>> list;
  for (const auto kind : kinds) list.push_back({self, "fake", kind});
  return list;
}
void report(const std::string& line) {
  const std::lock_guard lock(report_mutex);
  reports += line + "\n";
}
Answer ask(Engine& engine, const char* language, Priority priority = Priority::interactive, std::function<bool()> gone = [] { return false; }) {
  Request request;
  request.priority = priority;
  request.language = language;
  request.pcm = std::string(3'200, '\0');
  return engine.run(std::move(request), gone);
}

void queue_and_crash() {
  Engine engine(workers({"card", "processor"}), report);
  const auto answer = ask(engine, "en");
  check(answer.status == 200 && answer.text == "\"verbatim\"" && answer.words == "[{\"word\":\"a b\"}]" && answer.device == "card", "a job gets its answer");
  check(ask(engine, "xx").status == 400, "the worker refuses a language");

  // A higher job stops a lower one, which still gets its answer.
  for (const auto [low, high] : {std::pair{Priority::background, Priority::interactive}, {Priority::interactive, Priority::live}}) {
    std::atomic<bool> low_done = false;
    std::thread lower([&] {
      check(ask(engine, "slow", low).status == 200, "a stopped job runs again");
      low_done = true;
    });
    std::this_thread::sleep_for(300ms);
    const auto begun = std::chrono::steady_clock::now();
    check(ask(engine, "en", high).status == 200 && !low_done, "a higher job goes first");
    check(std::chrono::steady_clock::now() - begun < 1s, "a higher job does not wait for a lower one");
    lower.join();
  }

  // A caller that left frees the model.
  const auto left = std::chrono::steady_clock::now();
  ask(engine, "slow", Priority::interactive, [] { return true; });
  check(ask(engine, "en").status == 200 && std::chrono::steady_clock::now() - left < 1s, "work stops when its caller left");

  // The card worker ends. The same job goes to the processor, and later jobs too.
  check(ask(engine, "crash").device == "processor", "a job goes on after a crash");
  check(ask(engine, "en").device == "processor", "a broken card is not used again at once");
  check(ask(engine, "always-crash").status == 500, "a job that ends the last worker fails");
  check(ask(engine, "en").status == 200, "the last worker starts again");
}

void no_start() {
  Engine engine(workers({"broken", "processor"}), report);
  check(ask(engine, "en").device == "processor", "a card that does not start is left out");
  Engine nothing(workers({"broken"}), report);
  check(ask(nothing, "en").status == 503, "no worker gives an error");
  Engine alone(workers({"processor"}), report);
  check(ask(alone, "last").status == 200, "a job gets its answer before its worker ends");
  std::this_thread::sleep_for(1s);
  check(ask(alone, "en").status == 200, "a worker that ended without a job starts again");
}

void hang() {
  Engine engine(workers({"card", "processor"}), report);
  check(ask(engine, "hang").device == "processor", "a card that stands still is left out");
  // Background work gets more time, but nobody waits for it.
  Engine other(workers({"card", "processor"}), report);
  std::thread background([&] { check(ask(other, "hang", Priority::background).device == "processor", "background work goes on after a stand still"); });
  std::this_thread::sleep_for(300ms);
  const auto begun = std::chrono::steady_clock::now();
  check(ask(other, "en", Priority::live).status == 200 && std::chrono::steady_clock::now() - begun < 10s,
      "a live job does not wait for background work that stands still");
  background.join();
}

void late_card() {
  Engine engine(workers({"late", "processor"}), report);
  check(ask(engine, "en").device == "processor", "the processor helps while a card starts");
  std::this_thread::sleep_for(4s);
  check(ask(engine, "en").device == "late", "the card takes over when it is ready");
}

void looks_full() {
  Engine engine(workers({"looks full", "processor"}), report);
  check(ask(engine, "en").device == "processor", "the processor helps at once when a card looks full");
  std::this_thread::sleep_for(4s);
  check(ask(engine, "en").device == "looks full", "a card that only looks full is used");
}

void processor_ends() {
  std::filesystem::remove(room("full late"));
  Engine engine(workers({"full late", "processor"}), report, 200ms);
  check(ask(engine, "en").device == "processor", "a full card is left out");
  std::ofstream(room("full late")).put('1');
  std::this_thread::sleep_for(300ms);
  check(ask(engine, "last").device == "processor", "the processor works while the card is tried again");
  std::this_thread::sleep_for(1s);
  check(ask(engine, "en").device == "processor", "a processor worker that ended helps again before a slow card is ready");
  std::filesystem::remove(room("full late"));
}

void back_to_the_card() {
  std::filesystem::remove(room("full"));
  Engine engine(workers({"full", "processor"}), report, 200ms), two(workers({"broken", "full", "processor"}), report, 200ms);
  const auto comes_back = [](Engine& engine) {
    for (int i = 0; i < 100; ++i) {
      if (ask(engine, "en").device == "full") return true;
      std::this_thread::sleep_for(50ms);
    }
    return false;
  };
  for (int i = 0; i < 5; ++i) {
    check(ask(engine, "en").device == "processor" && ask(two, "en").device == "processor", "a full card is left out");
    std::this_thread::sleep_for(300ms);
  }
  std::ofstream(room("full")).put('1');
  check(comes_back(engine), "a card is used again when it has room");
  check(comes_back(two), "a broken card does not end the tries of the next one");
  check(ask(engine, "crash").device == "processor", "a job goes on after a crash");
  check(comes_back(engine), "a card that failed once is tried again");
  check(ask(engine, "crash").device == "processor", "a job goes on after the second crash");
  check(!comes_back(engine), "a card that failed twice is not used again");
  std::filesystem::remove(room("full"));
}
}

int main(int argc, char** argv) {
  self = std::filesystem::absolute(argv[0]).string();
#ifdef _WIN32
  if (!self.ends_with(".exe")) self += ".exe";
#endif
  if (argc == 3) return fake_worker(argv[2]);
  std::vector<std::thread> tests;
  for (const auto test : {queue_and_crash, no_start, hang, late_card, looks_full, processor_ends, back_to_the_card}) tests.emplace_back(test);
  for (auto& test : tests) test.join();
  check(quote("a\"\\\n\xC3\xA8\xFF\xED\xA0\x80") == "\"a\\\"\\\\\\u000a\xC3\xA8\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\"", "text is valid JSON");
  std::cout << "engine tests passed" << std::endl;
}
