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
  std::string code;            // why the card did not load the model: no_card, card_full or card_failed
};

// Runs one job at a time in a worker process that holds the loaded model. The app chose where it runs. When the model does not
// load, all jobs that wait get the reason. When the worker ends, stands still or answers too late in a job, this job gets an
// error. The next job, or the next app that holds the model, loads it again on the same device.
class Engine {
 public:
  // `worker` gives its command line for each start. `report` gets one line of JSON for each start and failure. `broken` is
  // called when a card with room does not start.
  Engine(std::function<std::vector<std::string>()> worker, bool processor, std::function<void(const std::string&)> report,
         std::function<void()> broken = {}, std::chrono::milliseconds start = std::chrono::minutes(10));
  ~Engine();
  // Waits for the answer. `gone` tells that nobody waits for it anymore; then the job stops.
  Answer run(Request request, const std::function<bool()>& gone);
  // Loads the model if it is not loaded.
  void load();
  // What the next job runs on. Empty while the model starts, and after a failure.
  std::string device();
  // The last failure, until the model loads again. Without one its text is empty.
  Answer failure();

  // How long a worker can take to answer a job with this many seconds of audio.
  static std::chrono::milliseconds limit(double seconds, bool slow);

 private:
  using Clock = std::chrono::steady_clock;
  using Lock = std::unique_lock<std::mutex>;
  struct Job {
    Request request;
    std::uint64_t id = 0;
    int stops = 0;
    bool gone = false, done = false;
    Answer answer;
  };
  // A process and its answers that nobody read yet. `name` is its device, empty until it is ready.
  struct Worker {
    ~Worker();
    std::unique_ptr<Process> process;
    std::thread reader;
    std::deque<std::string> lines;
    std::string name, error = "The worker ended.", code;
    Clock::time_point begun;
    bool ended = false;
  };
  void loop();
  void start(Lock& lock);
  void end(Lock& lock);
  void failed(Lock& lock, const std::string& when, const std::string& reason);
  bool ready(Lock& lock);
  void work(Lock& lock, const std::shared_ptr<Job>& job);
  void refuse_all(const Answer& answer);
  Clock::time_point now();

  const std::function<std::vector<std::string>()> command_;
  const bool processor_;
  const std::function<void(const std::string&)> report_;
  const std::function<void()> broken_;
  // How long a card can take to start. At the very first start its driver builds its programs, which can take minutes. The
  // processor has a tenth of it.
  const std::chrono::milliseconds start_;
  std::mutex mutex_;
  std::condition_variable wake_, answered_;
  std::list<std::shared_ptr<Job>> waiting_;
  std::uint64_t ids_ = 0;
  bool closing_ = false, wanted_ = true;
  std::unique_ptr<Worker> worker_;
  Answer failure_;
  // The time for the limits of the workers. See now().
  Clock::time_point now_, looked_ = Clock::now();
  std::thread loop_;
};
