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
#include <optional>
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
  // A job for a text model: the JSON for its worker (engines/llama/worker.h). Then only the priority counts of the fields above.
  std::string chat;
  // Gets each piece of a text as JSON, before the answer. When a piece is out, the job cannot begin again.
  std::function<void(const std::string&)> piece = {};
};
struct Answer {
  int status = 500;            // as in HTTP
  std::string text;            // JSON string (JSON object for a text model), or the reason when the status is not 200
  std::string words = "[]";    // JSON array
  std::string suspect;         // why the text can be wrong: "repeats" itself, has "no_end", or empty
  std::string device;          // what ran it: Vulkan, CUDA, MTL, CPU
  std::chrono::milliseconds ran{};  // from its last start
  std::string param;           // the field that is wrong, when the status is 400 or 409
  std::string code;            // why the card could not take the job (contract, part 6)
};

// What an engine asks about the other ones. It calls them without its lock.
struct Others {
  // Null: the start has to wait. Else this start has its turn until the token is gone. `word` goes to the worker as its last
  // argument. With `instead` nothing starts, and all jobs get this answer.
  struct Turn {
    std::shared_ptr<void> token;
    std::string word;
    std::optional<Answer> instead;
  };
  std::function<Turn()> turn = [] { return Turn{std::make_shared<int>(), {}, {}}; };
  // Ends models that nobody uses, for room on the card. False when there was none.
  std::function<bool()> make_room = [] { return false; };
};

// Runs one job at a time in a worker process that holds the loaded model. The app chose where it runs. When the model does not
// load, all jobs that wait get the reason. When the worker ends, stands still or answers too late in a job, this job gets an
// error. The next job, or the next app that holds the model, loads it again on the same device.
class Engine {
 public:
  // `worker` is its command line. `report` gets one line of JSON for each start and failure.
  Engine(std::vector<std::string> worker, bool processor, std::function<void(const std::string&)> report,
         std::chrono::milliseconds start = std::chrono::minutes(10), Others others = {});
  ~Engine();
  // Waits for the answer. `gone` tells that nobody waits for it anymore; then the job stops.
  Answer run(Request request, const std::function<bool()>& gone);
  // Loads the model if it is not loaded.
  void load();
  // What the next job runs on. Empty while the model starts, and after a failure.
  std::string device();
  // The last failure, until the model loads again. Without one its text is empty.
  Answer failure();
  // The worker did not start or ended once, and more room on the card would not have helped.
  bool broke();
  // Ends the worker after its job, and waits for that. Then the model loads again.
  void restart();

  // How long a worker can take to answer a job with this many seconds of audio.
  static std::chrono::milliseconds limit(double seconds, bool slow);

 private:
  using Clock = std::chrono::steady_clock;
  using Lock = std::unique_lock<std::mutex>;
  struct Job {
    Request request;
    std::uint64_t id = 0;
    int stops = 0;
    bool gone = false, done = false, begun = false;  // begun: the app has a piece
    std::deque<std::string> pieces;
    Answer answer;
  };
  // A process and its answers that nobody read yet. `name` is its device, empty until it is ready.
  struct Worker {
    ~Worker();
    std::unique_ptr<Process> process;
    std::thread reader;
    std::deque<std::string> lines;
    std::string name, error = "The worker ended.", code;
    Clock::time_point begun, last_job = Clock::now(), last_stop{};
    std::shared_ptr<void> turn;  // while it loads
    int jobs = 0;
    bool ended = false;
  };
  void loop();
  bool start(Lock& lock);
  void end(Lock& lock);
  void failed(Lock& lock, const std::string& when, const std::string reason);
  bool ready(Lock& lock);
  void work(Lock& lock, const std::shared_ptr<Job>& job);
  void refuse_all(const Answer& answer);
  Clock::time_point now();

  const std::vector<std::string> command_;
  const bool processor_;
  const std::function<void(const std::string&)> report_;
  // How long a card can take to start. At the very first start its driver builds its programs, which can take minutes. The
  // processor has a tenth of it.
  const std::chrono::milliseconds start_;
  const Others others_;
  std::mutex mutex_;
  std::condition_variable wake_, answered_;
  std::list<std::shared_ptr<Job>> waiting_;
  std::uint64_t ids_ = 0;
  bool closing_ = false, wanted_ = true, restarts_ = false, made_room_ = false;
  std::unique_ptr<Worker> worker_;
  Answer failure_;
  bool broke_ = false;
  // The time for the limits of the workers. See now().
  Clock::time_point now_, looked_ = Clock::now();
  std::thread loop_;
};
