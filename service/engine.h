#pragma once
#include "child.h"
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// A person waits for exactly this answer, a person watches, or nobody waits.
enum class Priority { background, interactive, live };
struct Request {
  // A higher job goes first. It stops a running lower one, which runs again after it. Only a live job stops the
  // same job a third time.
  Priority priority = Priority::interactive;
  std::string mode = "verbatim", language = "auto", hotwords;
  // How the word list helps. Boost: each step prefers its words. Checked: the text is written a second time with the words
  // that the sound can have, and a word stays only when the sound fits it.
  std::string words = "boost";
  bool repair = false;  // write a text that repeats itself again, in slow ways
  std::string pcm;  // 16 kHz mono PCM16
};
struct Answer {
  int status = 500;            // as in HTTP
  std::string text;            // JSON string, or the reason when the status is not 200
  std::string words = "[]";    // JSON array
  std::string suspect;         // why the text can be wrong: "repeats" itself, has "no_end", or empty
  std::string device;          // what ran it: CUDA, Vulkan, MTL, CPU
  std::chrono::milliseconds ran{};  // from its last start
  std::string param;           // the field that is wrong, when the status is 400 or 409
};

// Runs one job at a time in a worker process that holds the loaded model. The first worker of the list that starts does
// the work, the last one is the processor. A card worker that ends, stands still or answers too late is ended, and
// the processor does the same job. It also works while a card needs long to start. While only the
// processor works, the cards are tried again from time to time, also when no job comes: an app can hold
// the model for days. The pause gets longer with each failure without a good job in between. A card that
// started well and then fails once in a long time gets no pause. A card without free memory did not fail.
class Engine {
 public:
  // The command line of each worker, best first. `report` gets one line of JSON for each start and failure. `broken` is called when
  // the first card does not start, but not when it is only full.
  Engine(std::vector<std::vector<std::string>> workers, std::function<void(const std::string&)> report, std::function<void()> broken = {},
         std::chrono::milliseconds again = std::chrono::seconds(30), std::chrono::milliseconds start = std::chrono::minutes(10),
         std::chrono::milliseconds calm = std::chrono::minutes(10));
  ~Engine();
  // Waits for the answer. `gone` tells that nobody waits for it anymore; then the job stops.
  Answer run(Request request, const std::function<bool()>& gone);
  // What the next job runs on. Empty while the model starts.
  std::string device();
  // True when a card needs longer than usual to start. The processor does the jobs until then.
  bool card_starts();
  // True when the last failure was a card without room.
  bool full() { const std::lock_guard lock(mutex_); return told_full_; }

  // How long a worker can take to answer a job with this many seconds of audio.
  static std::chrono::milliseconds limit(double seconds, bool slow);
  // After this time a job does not wait longer for a card that starts.
  static constexpr std::chrono::seconds patience{5};

 private:
  using Clock = std::chrono::steady_clock;
  using Lock = std::unique_lock<std::mutex>;
  struct Job {
    Request request;
    std::uint64_t id = 0;
    int stops = 0;
    bool gone = false, done = false;
    bool broke_card = false;  // a card worker ended or stood still with it
    Answer answer;
  };
  // A process and its answers that nobody read yet. `ready` is what it told about its device.
  struct Worker {
    ~Worker();
    std::unique_ptr<Process> process;
    std::thread reader;
    std::deque<std::string> lines;
    std::string ready, name, error = "The worker ended.";
    Clock::time_point begun;
    bool full = false, ended = false;
  };
  using Place = std::unique_ptr<Worker>;
  void loop();
  void start(Lock& lock, Place& place, const std::vector<std::string>& command);
  void end(Lock& lock, Place& place);
  void failed(Lock& lock, Place& place, const char* when, const std::string& reason);
  bool ready(Lock& lock, Place& place);
  void work(Lock& lock, Place& place, const std::shared_ptr<Job>& job);
  void refuse_all(const char* reason);
  Clock::time_point now();

  std::vector<std::vector<std::string>> workers_;
  std::function<void(const std::string&)> report_;
  std::function<void()> broken_;
  // `start_`: how long a card can take to start. At the very first start its driver builds its programs, which can take minutes.
  // The processor works in that time, and gets a tenth of it for its own start.
  // `calm_`: a card that did not fail for this time starts again at once.
  const std::chrono::milliseconds again_, start_, calm_;
  std::mutex mutex_;
  std::condition_variable wake_, answered_;
  std::list<std::shared_ptr<Job>> waiting_;
  std::uint64_t ids_ = 0;
  bool closing_ = false;
  // The card in use, or the next one to try, is workers_[index_]. At the end of the list only the processor is left.
  std::size_t index_ = 0;
  Place card_, processor_;
  // When the processor starts to help a card that is not ready.
  Clock::time_point help_at_;
  // When each card is tried again, when it failed the last time, and how often.
  std::vector<Clock::time_point> again_at_, failed_at_;
  std::vector<int> failures_;
  // The time for the limits of the workers. See now().
  Clock::time_point now_, looked_ = Clock::now();
  bool told_full_ = false;
  std::thread loop_;
};
