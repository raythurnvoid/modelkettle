// The queue, the stop and the failures, with a fake worker: this program itself.
#include "engine.h"
#include "json.h"
#include "worker.h"
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <future>
#include <iostream>
#include <process.h>

using namespace std::chrono_literals;

namespace {
std::string self;

std::mutex report_mutex;
std::string reports;
void check(bool ok, const char* what) {
  if (ok) return;
  std::cerr << "FAIL " << what << "\n" << reports << std::endl;
  std::_Exit(1);
}
std::function<std::vector<std::string>()> worker(const char* kind) {
  return [=] { return std::vector<std::string>{self, "model", kind}; };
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

void queue_and_crash() {
  Engine engine(worker("card"), false, report);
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

  // Only this job gets the error. One that waits gets its answer, and so does the next one.
  auto broken = std::async(std::launch::async, [&] { return ask(engine, "hang", Priority::live); });
  std::this_thread::sleep_for(300ms);
  auto waits = std::async(std::launch::async, [&] { return ask(engine, "en"); });
  const auto failed = broken.get(), good = waits.get();
  check(failed.status == 500 && failed.param.empty() && failed.code.empty(), "a job that ends its worker fails");
  check(good.status == 200 && good.device == "card", "a job that waits goes on after a failure");
  check(ask(engine, "crash").text == "The worker ended.", "the error tells that the worker ended");
  check(ask(engine, "en").status == 200, "the next job loads the model again");
}

// Captions stop saved work again and again. It must get done all the same.
void many_stops() {
  Engine engine(worker("card"), false, report);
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
  std::atomic<int> failures = 0, checks = 0;
  const auto count = [&](const std::string& line) { report(line), failures += line.find("failed") != std::string::npos; };
  Engine broken(worker("broken late"), false, count, [&] { ++checks; });
  std::vector<std::thread> jobs;
  for (int i = 0; i < 3; ++i)
    jobs.emplace_back([&] {
      const auto answer = ask(broken, "en");
      check(answer.status == 409 && answer.param == "device" && answer.code == "card_failed" && answer.text == "It is broken.", "each job that waits gets the reason");
    });
  for (auto& job : jobs) job.join();
  check(broken.failure().code == "card_failed" && broken.device().empty(), "the reason stays until the next start");
  std::this_thread::sleep_for(4s);
  check(failures == 1, "nothing starts again without a job");
  check(ask(broken, "en").status == 409 && failures == 2 && checks == 2, "the next job tries it again, and a bad start is told");
  check(reports.find("\"reason\":\"It is broken.\"") != std::string::npos, "the log tells why a worker did not start");
  broken.load();
  check(broken.failure().text.empty(), "who loads it again does not get the old reason");
  Engine none(worker("none"), false, report, [&] { ++checks; }), full(worker("full"), false, report, [&] { ++checks; });
  check(ask(none, "en").code == "no_card" && ask(full, "en").code == "card_full" && checks == 2, "a missing and a full card have their own reasons");
}

void hold_in_a_failure() {
  Engine engine(worker("card"), false, report);
  std::atomic<bool> over = false;
  std::thread holds([&] {
    for (; !over; std::this_thread::yield()) engine.load();
  });
  // The moment is short, so one try is not enough.
  for (int i = 0; i < 40; ++i) {
    const auto answer = ask(engine, "crash");
    check(answer.status == 500 && answer.text == "The worker ended.", "an app that loads the model again does not take the reason away");
  }
  over = true;
  holds.join();
}

void hang() {
  Engine still(worker("card"), false, report);
  // Its worker stands still before the largest job comes. The job must fit into the pipe, else this waits forever.
  auto largest = std::async(std::launch::async, [&] {
    ask(still, "still");
    std::this_thread::sleep_for(300ms);
    Request request;
    request.pcm = std::string(960'000, '\0');
    request.hotwords = std::string(256'000, 'x');
    return still.run(std::move(request), [] { return false; }).status;
  });
  Engine engine(worker("card"), false, report);
  // A job that asks for a repair too: only the repair can take long.
  const auto asked = std::chrono::steady_clock::now();
  check(ask(engine, "hang", Priority::live, [] { return false; }, true).status == 500 && std::chrono::steady_clock::now() - asked < 10s,
      "a card that stands still is ended in time");
  check(ask(engine, "en").status == 200, "the next job loads the model again after a stand still");
  // Background work gets more time, but nobody waits for it.
  Engine other(worker("card"), false, report);
  std::thread background([&] { check(ask(other, "hang", Priority::background).status == 500, "background work that stands still fails"); });
  std::this_thread::sleep_for(300ms);
  const auto begun = std::chrono::steady_clock::now();
  check(ask(other, "en", Priority::live).status == 200 && std::chrono::steady_clock::now() - begun < 10s,
      "a live job does not wait for background work that stands still");
  background.join();
  // The worker told of its repair just before it saw the stop. That gives the stopped job no more time.
  Engine third(worker("card"), false, report);
  std::thread stopped([&] { ask(third, "laterepair"); });
  std::this_thread::sleep_for(300ms);
  auto next = std::async(std::launch::async, [&] { return ask(third, "en", Priority::live).status; });
  check(next.wait_for(10s) == std::future_status::ready && next.get() == 200, "a repair after the stop does not hold the next job");
  stopped.join();
  check(largest.wait_for(20s) == std::future_status::ready && largest.get() == 500, "the largest job does not hang when the worker stands still");
}

// This whole program freezes for longer than the limit of the job, as when the computer sleeps. Right after
// that another job comes, so the engine looks at the limit before the first answer.
void computer_sleeps() {
  Engine engine(worker("card"), false, report);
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
  Engine engine(worker("card"), false, report);
  check(ask(engine, "repairs", Priority::live, [] { return false; }, true).device == "card", "a repair gets more time than the first text");
}

void slow_processor() {
  // It needs 7 s to start, and has a tenth of 20 s.
  Engine engine(worker("late"), true, report, {}, 20s);
  const auto answer = ask(engine, "en");
  check(answer.status == 409 && answer.param == "device" && answer.code.empty(), "the processor has a shorter time to start");
  Engine good(worker("processor"), true, report);
  check(ask(good, "repeats", Priority::background).suspect == "repeats", "the slow processor repairs a text only when the app asks for it");
}

// An app can hold the model for days without a job.
void without_a_job() {
  std::atomic<int> starts = 0;
  Engine engine(worker("card"), false, [&](const std::string& line) { starts += line.find("ready") != std::string::npos; });
  check(ask(engine, "last").status == 200 && starts == 1, "a job gets its answer before its worker ends");
  std::this_thread::sleep_for(1s);
  check(engine.device().empty() && engine.failure().status == 500 && !engine.failure().text.empty(), "the end of a worker without a job is seen");
  check(starts == 1, "it does not start again without a job");
  check(ask(engine, "en").status == 200 && engine.device() == "card" && engine.failure().text.empty(), "the next job loads the model again");
}
}

int main(int argc, char** argv) {
  self = std::filesystem::absolute(argv[0]).string();
#ifdef _WIN32
  if (!self.ends_with(".exe")) self += ".exe";
#endif
  if (argc == 3) return run_worker(argv[1], argv[2], "", 0);
  std::vector<std::thread> tests;
  for (const auto test : {queue_and_crash, many_stops, no_start, hold_in_a_failure, hang, long_repair, slow_processor, without_a_job}) tests.emplace_back(test);
  for (auto& test : tests) test.join();
  // Alone, because it freezes all threads.
  computer_sleeps();
  check(quote("a\"\\\n\xC3\xA8\xFF\xED\xA0\x80") == "\"a\\\"\\\\\\u000a\xC3\xA8\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\"", "text is valid JSON");
  std::cout << "engine tests passed" << std::endl;
}
