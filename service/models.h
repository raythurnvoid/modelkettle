#pragma once
#include "engine.h"
#include <atomic>
#include <filesystem>
#include <future>
#include <map>

// How long a model stays loaded after its last job and hold, speech and text. After an update an app needs up to 10 seconds to
// hold it again, and a much shorter time would drop it just before.
#ifndef GRACE_SECONDS
#define GRACE_SECONDS 30
#endif

// The loaded models, one copy for each file, device and kind. Each one has its own order of jobs, and leaves the memory
// when no job used it and no app held it for some time.
class Models {
 public:
  // `program` is the full path of this program: it is the worker too. `report` is the one of Engine.
  Models(std::string program, std::function<void(const std::string&)> report);
  // Runs a job with the model of this name (docs/contract.md, part 3). The first job loads it.
  Answer run(const std::string& name, const std::string& device, Request request, const std::function<bool()>& gone);
  // Loads the model, and keeps it until the result is gone. Null: `answer` tells why not.
  std::shared_ptr<Engine> hold(const std::string& name, const std::string& device, bool text, Answer& answer);
  // Ends this hold. When nobody else uses the model, it leaves the memory before this comes back. Else false.
  bool release(std::shared_ptr<Engine> hold);
  struct State {
    // The name and the device of each loaded model, with spaces, speech first. The device of a text model begins with "text:".
    std::string loaded;
    bool expired = false;  // the time of a model is over
    bool broken = false;   // a model did not load or its worker ended, and more room on the card does not help
    bool speech_broke = false;  // the same for a speech model that we have tested, also when it works again
  };
  State state();
  // A model that is not loaded and did not fail.
  bool loads();
  // The time of all models begins again.
  void renew();
  // Ends the text models after their jobs. They load again after resume_texts(). When a newer version has `replaced` this service,
  // their jobs get that as an error.
  void pause_texts();
  void resume_texts(bool replaced);
  // Ends each model whose time is over, but not while `keep`. Comes back when none is left after `time`, or when `enough`.
  void wait_until_unused(std::chrono::seconds time, const std::function<bool()>& enough, const std::function<bool()>& keep);

  // An older service has the same speech models next to this one, and ends soon. So a text model needs no room for speech.
  std::atomic<bool> next_to_older = false;

 private:
  using Clock = std::chrono::steady_clock;
  struct Model {
    std::string name, backend;
    bool text;
    std::shared_ptr<void> file;       // held, so the workers load the bytes that were checked
    std::shared_future<bool> right;   // the file has the SHA-256 of its name
    std::shared_ptr<void> socket;     // deletes the file where a text worker listened
    Engine engine;
    Clock::time_point used;
  };
  // The model of this name, with the right file. Null: `answer` tells why not.
  std::shared_ptr<Model> open(const std::string& name, const std::string& device, bool text, Answer& answer);
  void used(Model& model);
  // With the lock. Nobody uses it, and it has no job.
  bool expired(const std::shared_ptr<Model>& model);
  static bool loads(Model& model);
  // With the lock: ends a model that was taken out of the list. Another thread waits for its worker, and no model starts until then.
  std::shared_future<void> end(std::shared_ptr<Model> model);
  // For Engine.
  Others::Turn turn(bool text);
  bool make_room();

  const std::string program_;
  const std::function<void(const std::string&)> report_;
  std::mutex mutex_;
  std::atomic<int> starts_ = 0, ending_ = 0;
  bool paused_ = false, replaced_ = false;
  std::map<std::string, std::shared_ptr<Model>> models_;  // by SHA-256, gpu or cpu, and kind
  std::vector<std::shared_future<void>> ends_;
  const Clock::time_point begun_ = Clock::now();
};
