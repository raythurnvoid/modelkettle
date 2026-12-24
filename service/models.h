#pragma once
#include "engine.h"
#include <filesystem>
#include <future>
#include <map>

// The loaded models, one copy for each file. Each one has its own order of jobs, and leaves the memory
// when no job used it for some time.
class Models {
 public:
  // `program` is the full path of this program: it is the worker too. `report` is the one of Engine.
  Models(std::string program, std::function<void(const std::string&)> report);
  // Runs a job with the model of this name (docs/contract.md, part 3). The first job loads it.
  Answer run(const std::string& name, Request request, const std::function<bool()>& gone);
  // Ends each model that no job used for this long. Comes back when none is left.
  void wait_until_unused(std::chrono::seconds time);

 private:
  using Clock = std::chrono::steady_clock;
  struct Model {
    std::shared_ptr<void> file;       // held, so the workers load the bytes that were checked
    std::shared_future<bool> right;   // the file has the SHA-256 of its name
    Engine engine;
    Clock::time_point used;
  };
  const std::string program_;
  const std::function<void(const std::string&)> report_;
  std::mutex mutex_;
  std::map<std::string, std::shared_ptr<Model>> models_;  // by SHA-256
  const Clock::time_point begun_ = Clock::now();
};
