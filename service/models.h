#pragma once
#include "engine.h"
#include <filesystem>
#include <future>
#include <map>

// The loaded models, one copy for each file and device. Each one has its own order of jobs, and leaves the memory
// when no job used it and no app held it for some time.
class Models {
 public:
  // `program` is the full path of this program: it is the worker too. `report` is the one of Engine.
  Models(std::string program, std::function<void(const std::string&)> report);
  // Runs a job with the model of this name (docs/contract.md, part 3) on `device`: "gpu" or "cpu". The first job loads it.
  Answer run(const std::string& name, const std::string& device, Request request, const std::function<bool()>& gone);
  // Loads the model, and keeps it until the result is gone. Null: `answer` tells why not.
  std::shared_ptr<Engine> hold(const std::string& name, const std::string& device, Answer& answer);
  // The name and the device of each loaded model, with spaces. Without a model that starts or cannot start.
  std::string loaded();
  // Ends each model that no job used and no app held for this long. Comes back when none is left, or when `enough`.
  void wait_until_unused(std::chrono::seconds time, const std::function<bool()>& enough);

 private:
  using Clock = std::chrono::steady_clock;
  struct Model {
    std::string name;
    std::shared_ptr<void> file;       // held, so the workers load the bytes that were checked
    std::shared_future<bool> right;   // the file has the SHA-256 of its name
    Engine engine;
    Clock::time_point used;
  };
  // The model of this name, with the right file. Null: `answer` tells why not.
  std::shared_ptr<Model> open(const std::string& name, const std::string& device, Answer& answer);
  void used(Model& model);
  // True when all CUDA files are there. It removes a file with a wrong size, and with `read` also one with wrong bytes.
  bool cuda_is_right(bool read);

  const std::string program_;
  const std::function<void(const std::string&)> report_;
  // Before the models: an engine can still ask for the check while it ends.
  std::once_flag checked_;
  std::future<void> check_;
  std::mutex mutex_;
  std::map<std::string, std::shared_ptr<Model>> models_;  // by SHA-256 and device
  const Clock::time_point begun_ = Clock::now();
};
