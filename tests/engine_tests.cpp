// The queue, the stop and the way to the next worker, with a fake worker: this program itself.
#include "engine.h"
#include "json.h"
#include "worker.h"
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <process.h>

using namespace std::chrono_literals;

namespace {
std::string self;
// The card of a worker "full..." has room when this file is there.
std::string room(const std::string& kind) { return self + "." + kind; }

std::mutex report_mutex;
std::string reports;
void check(bool ok, const char* what) {
  if (ok) return;
  std::cerr << "FAIL " << what << "\n" << reports << std::endl;
  std::_Exit(1);
}
std::vector<std::vector<std::string>> workers(std::initializer_list<const char*> kinds) {
  std::vector<std::vector<std::string>> list;
  for (const auto kind : kinds) list.push_back({self, room(kind), kind});
  return list;
}
void report(const std::string& line) {
  const std::lock_guard lock(report_mutex);
  reports += line + "\n";
}
Answer ask(Engine& engine, const char* language, Priority priority = Priority::interactive, std::function<bool()> gone = [] { return false; }, bool repair = false) {
  Request request;
  request.repair = repair;
  request.priority = priority;
  request.language = language;
  request.pcm = std::string(3'200, '\0');
  return engine.run(std::move(request), gone);
}

bool comes_back(Engine& engine, const char* card) {
  for (int i = 0; i < 100 && engine.device() != card; ++i) std::this_thread::sleep_for(50ms);
  return engine.device() == card;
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

  // The card worker ends. The same job goes to the processor.
  check(ask(engine, "crash").device == "processor", "a job goes on after a crash");
  check(ask(engine, "always-crash").status == 500, "a job that ends the last worker fails");
  check(ask(engine, "en").status == 200, "the last worker starts again");
}

// Captions stop saved work again and again. It must get done all the same.
void many_stops() {
  Engine engine(workers({"card", "processor"}), report);
  ask(engine, "en");
  std::atomic<bool> done = false;
  const auto begun = std::chrono::steady_clock::now();
  std::thread saved([&] {
    check(ask(engine, "slow", Priority::background).status == 200, "a job that is stopped many times gets its answer");
    done = true;
  });
  while (!done && std::chrono::steady_clock::now() - begun < 6s) {
    std::this_thread::sleep_for(50ms);
    ask(engine, "en");
  }
  check(done, "after two stops a job gets done");
  saved.join();
  // A live job stops it also then.
  done = false;
  std::thread again([&] {
    ask(engine, "slow", Priority::background);
    done = true;
  });
  for (int i = 0; i < 4; ++i) {
    std::this_thread::sleep_for(300ms);
    const auto asked = std::chrono::steady_clock::now();
    ask(engine, "en", Priority::live);
    check(!done && std::chrono::steady_clock::now() - asked < 1s, "a live job stops a job each time");
  }
  again.join();
}

void no_start() {
  Engine engine(workers({"broken", "processor"}), report);
  check(ask(engine, "en").device == "processor", "a card that does not start is left out");
  std::atomic<int> failures = 0, checks = 0;
  Engine two(workers({"broken", "card", "processor"}), [&](const std::string& line) { failures += line.find("failed") != std::string::npos; }, [&] { ++checks; });
  check(ask(two, "en").device == "card", "the next card does the work of one that does not start");
  check(checks == 1, "a bad start of the first card is told");
  ask(two, "crash");
  std::this_thread::sleep_for(500ms);
  check(failures == 2, "a card that did not start waits, also when the next one starts again");
  Engine full(workers({"full", "broken", "processor"}), report, [&] { ++checks; });
  check(ask(full, "en").device == "processor" && checks == 1, "a full card and a bad second one are no bad start of the first card");
  // Both cards together get the time of one.
  Engine slow(workers({"broken late", "late", "processor"}), report);
  const auto asked = std::chrono::steady_clock::now();
  check(ask(slow, "en").device == "processor" && std::chrono::steady_clock::now() - asked < 7s, "a job waits only once for the cards");
  Engine nothing(workers({"broken"}), report);
  check(ask(nothing, "en").status == 503, "no worker gives an error");
  check(reports.find("\"reason\":\"It is broken.\"") != std::string::npos, "the log tells why a worker did not start");
  Engine alone(workers({"processor"}), report);
  check(ask(alone, "last").status == 200, "a job gets its answer before its worker ends");
  std::this_thread::sleep_for(1s);
  check(ask(alone, "en").status == 200, "a worker that ended without a job starts again");
  check(ask(alone, "repeats", Priority::background).suspect == "repeats", "the slow processor repairs a text only when the app asks for it");
}

void hang() {
  Engine still(workers({"card", "processor"}), report);
  // Its card worker stands still before the largest job comes. The job must fit into the pipe, else this waits forever.
  auto largest = std::async(std::launch::async, [&] {
    ask(still, "still");
    std::this_thread::sleep_for(300ms);
    Request request;
    request.pcm = std::string(960'000, '\0');
    request.hotwords = std::string(256'000, 'x');
    return still.run(std::move(request), [] { return false; }).device;
  });
  Engine engine(workers({"card", "processor"}), report);
  // A job that asks for a repair too: only the repair can take long.
  const auto asked = std::chrono::steady_clock::now();
  check(ask(engine, "hang", Priority::live, [] { return false; }, true).device == "processor" && std::chrono::steady_clock::now() - asked < 10s,
      "a card that stands still is left out in time");
  check(comes_back(engine, "card"), "a card that stood still starts again at once");
  // Background work gets more time, but nobody waits for it.
  Engine other(workers({"card", "processor"}), report);
  std::thread background([&] { check(ask(other, "hang", Priority::background).device == "processor", "background work goes on after a stand still"); });
  std::this_thread::sleep_for(300ms);
  const auto begun = std::chrono::steady_clock::now();
  check(ask(other, "en", Priority::live).status == 200 && std::chrono::steady_clock::now() - begun < 10s,
      "a live job does not wait for background work that stands still");
  background.join();
  // The worker told of its repair just before it saw the stop. That gives the stopped job no more time.
  Engine third(workers({"card", "processor"}), report);
  std::thread stopped([&] { ask(third, "laterepair"); });
  std::this_thread::sleep_for(300ms);
  auto next = std::async(std::launch::async, [&] { return ask(third, "en", Priority::live).status; });
  check(next.wait_for(10s) == std::future_status::ready && next.get() == 200, "a repair after the stop does not hold the next job");
  stopped.join();
  check(largest.wait_for(20s) == std::future_status::ready && largest.get() == "processor", "the largest job goes on when the card stands still");
}

// This whole program freezes for longer than the limit of the job, as when the computer sleeps. Right after
// that another job comes, so the engine looks at the limit before the first answer.
void computer_sleeps() {
  Engine engine(workers({"card", "processor"}), report);
  std::thread other([&] {
    std::this_thread::sleep_for(1s);
    check(ask(engine, "en").status == 200, "a job after the sleep gets its answer");
  });
  const auto begun = std::chrono::steady_clock::now();
  check(ask(engine, ("sleep-" + std::to_string(_getpid())).c_str()).device == "card", "a job goes on after the computer slept");
  check(std::chrono::steady_clock::now() - begun > 6s, "this program was frozen");
  other.join();
}

void long_repair() {
  Engine engine(workers({"card", "processor"}), report);
  check(ask(engine, "repairs", Priority::live, [] { return false; }, true).device == "card", "a repair gets more time than the first text");
}

void late_card() {
  Engine engine(workers({"late", "processor"}), report);
  check(ask(engine, "en").device == "processor", "the processor helps while a card starts");
  std::this_thread::sleep_for(4s);
  check(ask(engine, "en").device == "late", "the card takes over when it is ready");
  ask(engine, "last");
  std::this_thread::sleep_for(300ms);
  const auto asked = std::chrono::steady_clock::now();
  check(ask(engine, "en").device == "processor" && std::chrono::steady_clock::now() - asked < 3s, "a job does not wait for a card that starts again");
}

void slow_processor() {
  // It needs 7 s to start, and has a tenth of 20 s.
  Engine engine(workers({"late"}), report, {}, 30s, 20s);
  check(ask(engine, "en").status == 503, "the processor has a shorter time to start");
}

void looks_full() {
  Engine engine(workers({"looks full", "processor"}), report);
  check(ask(engine, "en").device == "processor", "the processor helps at once when a card looks full");
  std::this_thread::sleep_for(4s);
  check(ask(engine, "en").device == "looks full", "a card that only looks full is used");
}

void processor_ends() {
  std::filesystem::remove(room("full late"));
  Engine engine(workers({"full late", "processor"}), report, {}, 200ms);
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
  Engine engine(workers({"full", "processor"}), report, {}, 200ms), two(workers({"broken", "full", "processor"}), report, {}, 200ms);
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
  // Two failures with a good job in between can happen in a long day.
  for (int i = 0; i < 6; ++i) {
    const auto begun = std::chrono::steady_clock::now();
    check(ask(engine, "crash").device == "processor", "a job goes on after a crash");
    check(comes_back(engine) && std::chrono::steady_clock::now() < begun + 2s, "after a good job the pauses are short again");
  }
  std::filesystem::remove(room("full"));
}

// One failure can be chance.
void one_failure() {
  std::atomic<int> failures = 0;
  Engine engine(workers({"card", "next card", "processor"}), [&](const std::string& line) { failures += line.find("failed") != std::string::npos; });
  check(ask(engine, "crash").device == "processor" && failures == 1, "only the processor does a job that broke a card");
  check(comes_back(engine, "card"), "the same card starts again at once after one failure");
  check(ask(engine, "en").device == "card", "it does the next job");
  ask(engine, "crash");
  check(comes_back(engine, "next card"), "a card that fails two times in a short time waits");
  Engine calm(workers({"card", "processor"}), report, {}, 30s, 600s, 1s);
  for (int i = 0; i < 3; ++i) {
    check(ask(calm, "crash").device == "processor" && comes_back(calm, "card"), "a failure long ago does not count");
    std::this_thread::sleep_for(1s);
  }
  std::filesystem::remove(room("full first"));
  Engine first(workers({"full first", "processor"}), report, {}, 3s);
  check(ask(first, "en").device == "processor", "a full card is left out");
  std::ofstream(room("full first")).put('1');
  check(comes_back(first, "full first") && ask(first, "crash").device == "processor", "the card is tried again");
  const auto begun = std::chrono::steady_clock::now();
  check(comes_back(first, "full first") && std::chrono::steady_clock::now() < begun + 2s, "a full card did not fail");
  std::filesystem::remove(room("full first"));
}

// Two streams of captions wait while a background job hangs in the card. After that they keep the processor busy all the time.
void captions_after_a_failure() {
  Engine engine(workers({"card", "processor"}), report);
  ask(engine, "en");
  std::atomic<bool> done = false, late = false;
  std::thread saved([&] {
    ask(engine, "hang", Priority::background);
    done = true;
  });
  std::this_thread::sleep_for(300ms);
  std::vector<std::thread> captions;
  for (int i = 0; i < 2; ++i)
    captions.emplace_back([&, end = std::chrono::steady_clock::now() + 10s] {
      while (!done && !late) {
        ask(engine, "slow");
        if (!done && std::chrono::steady_clock::now() > end) late = true;
      }
    });
  for (auto& stream : captions) stream.join();
  saved.join();
  check(!late, "a job that broke a card does not wait for captions");
}

// Its second pause is longer than the calm time.
void no_good_job() {
  Engine engine(workers({"card", "processor"}), report, {}, 3s, 600s, 2s);
  for (int i = 0; i < 2; ++i) check(ask(engine, "crash").device == "processor" && comes_back(engine, "card"), "a card that failed comes back");
  ask(engine, "crash");
  std::this_thread::sleep_for(1500ms);
  check(engine.device() != "card", "a card without a good job does not start again at once");
}

void longer_pauses() {
  std::atomic<int> failures = 0;
  Engine engine(workers({"card", "processor"}), [&](const std::string& line) { failures += line.find("failed") != std::string::npos; }, {}, 200ms);
  // The pauses are 0, 0.2, 0.4, 0.8 and 1.6 seconds. Without a longer pause it is 15 failures.
  for (const auto begun = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() < begun + 3s; std::this_thread::sleep_for(20ms))
    check(ask(engine, "crash").device == "processor", "a job goes on after each crash");
  check(failures >= 3 && failures <= 5, "a card that fails again and again gets longer pauses");
  std::this_thread::sleep_for(3500ms);
  check(ask(engine, "en").device == "card", "a card that failed many times is still tried again");
}

// An app can hold the model for days without a job.
void without_a_job() {
  std::filesystem::remove(room("full for a while"));
  std::atomic<int> starts = 0;
  Engine broken(workers({"ends"}), [&](const std::string& line) { starts += line.find("ready") != std::string::npos; });
  Engine ends(workers({"card", "processor"}), report), alone(workers({"processor"}), report), full(workers({"full for a while", "processor"}), report, {}, 200ms);
  check(ask(ends, "last").device == "card" && ask(alone, "last").device == "processor" && ask(full, "en").device == "processor", "both work");
  std::this_thread::sleep_for(500ms);
  check(comes_back(ends, "card"), "a card worker that ended starts again without a job");
  check(comes_back(alone, "processor"), "a processor worker too");
  check(starts <= 2, "a worker that always ends does not start again and again");
  check(full.device() == "processor", "the device of a full card is the processor");
  std::ofstream(room("full for a while")).put('1');
  check(comes_back(full, "full for a while"), "a card that has room again is used without a job");
  std::filesystem::remove(room("full for a while"));
}
}

int main(int argc, char** argv) {
  self = std::filesystem::absolute(argv[0]).string();
#ifdef _WIN32
  if (!self.ends_with(".exe")) self += ".exe";
#endif
  if (argc == 3) return run_worker(argv[1], argv[2], "", 0);
  std::vector<std::thread> tests;
  for (const auto test : {queue_and_crash, many_stops, no_start, hang, long_repair, late_card, slow_processor, looks_full, processor_ends, back_to_the_card, one_failure, captions_after_a_failure, no_good_job, longer_pauses, without_a_job}) tests.emplace_back(test);
  for (auto& test : tests) test.join();
  // Alone, because it freezes all threads.
  computer_sleeps();
  check(quote("a\"\\\n\xC3\xA8\xFF\xED\xA0\x80") == "\"a\\\"\\\\\\u000a\xC3\xA8\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\"", "text is valid JSON");
  std::cout << "engine tests passed" << std::endl;
}
