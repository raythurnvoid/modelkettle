#include "models.h"
#include "json.h"
#include "system.h"
#include "worker.h"
#include <regex>
#include <utility>

Models::Models(std::string program, std::function<void(const std::string&)> report) : program_(std::move(program)), report_(std::move(report)) {}

std::shared_ptr<Models::Model> Models::open(const std::string& name, const std::string& device, Answer& answer) {
  const auto refuse = [&](int status, const char* text, const char* param = "model") {
    answer = {.status = status, .text = text, .param = param};
    return nullptr;
  };
  if (device != "gpu" && device != "cpu") return refuse(400, "It must be gpu or cpu.", "device");
  // No part can leave the Hugging Face folder: it has no slash and no colon.
  static const std::regex form("([A-Za-z0-9._-]+)/([A-Za-z0-9._-]+)@([0-9a-f]{40})/([A-Za-z0-9._-]+)#sha256:([0-9a-f]{64})");
  std::smatch part;
  if (!std::regex_match(name, part, form)) return refuse(400, "The model must be owner/repo@commit/file#sha256:hash.");
  const std::string sha256 = part[5], key = sha256 + device;
  std::unique_lock lock(mutex_);
  const auto known = models_.find(key);
  auto model = known == models_.end() ? nullptr : known->second;
  if (!model) {
    std::shared_ptr<void> file;
    std::filesystem::path path;
    // The first one is in the home folder of the service. It works there.
    for (const auto& hub : {std::filesystem::path("hub"), environment("HF_HUB_CACHE"), environment("HF_HOME") / "hub", user_folder() / ".cache" / "huggingface" / "hub"}) {
      // The name in the folder can be a link to the file.
      std::error_code missing;
      path = std::filesystem::canonical(hub / ("models--" + part[1].str() + "--" + part[2].str()) / "snapshots" / part[3].str() / part[4].str(), missing);
      if (!missing && (file = hold_file(path))) break;
    }
    if (!file) return refuse(409, "The model file is not in .modelkettle/hub or the Hugging Face folder of the user, or another program writes it.");
    // The model loads during the check, so the check costs no time.
    auto right = std::async(std::launch::async, [file, sha256] { return sha256_of(file.get()) == sha256; }).share();
    const auto text = [](const std::filesystem::path& path) {
      const auto name = path.u8string();
      return std::string(name.begin(), name.end());
    };
    const auto folder = std::filesystem::path(std::u8string(program_.begin(), program_.end())).parent_path();
    const bool processor = device == "cpu";
    const auto worker = [=, this, model = text(path)] {
      const auto card = processor ? "" : text(cuda_is_right(false) ? std::filesystem::absolute(cuda_folder) : folder / "vulkan");
      return std::vector<std::string>{program_, "worker", model, card, text(folder), "4"};
    };
    std::function<void()> broken;
    // Once in each run: it reads 1.4 GB.
    if (!processor) broken = [this] { std::call_once(checked_, [this] { check_ = std::async(std::launch::async, [this] { cuda_is_right(true); }); }); };
    model.reset(new Model{name, std::move(file), std::move(right), {worker, processor, report_, std::move(broken)}, Clock::now()});
    models_[key] = model;
  }
  lock.unlock();
  if (model->right.get()) return model;
  lock.lock();
  if (const auto at = models_.find(key); at != models_.end() && at->second == model) models_.erase(at);
  // The last job ends the worker here. Other models do not wait for that.
  lock.unlock();
  return refuse(409, "The model file is another file: its SHA-256 is not the one in the name.");
}

bool Models::cuda_is_right(bool read) {
  bool right = true;
  for (const auto& wanted : cuda_files) {
    const auto path = std::filesystem::path(cuda_folder) / wanted.name;
    std::error_code error;
    bool wrong = std::filesystem::file_size(path, error) != wanted.size;
    if (const auto file = read && !wrong ? hold_file(path) : nullptr) wrong = sha256_of(file.get()) != wanted.sha256;
    if (wrong) right = false;
    // An app brings a missing file when it starts.
    if (!wrong || error) continue;
    report_("{\"event\":\"removed\",\"file\":" + quote(wanted.name) + "}");
    // Windows does not delete the last name of a file that a program has loaded. It can get another name.
    if (!std::filesystem::remove(path, error)) std::filesystem::rename(path, path.string() + ".wrong", error);
  }
  return right;
}

void Models::used(Model& model) {
  const std::lock_guard lock(mutex_);
  model.used = Clock::now();
}

Answer Models::run(const std::string& name, const std::string& device, Request request, const std::function<bool()>& gone) {
  Answer answer;
  if (const auto model = open(name, device, answer)) {
    answer = model->engine.run(std::move(request), gone);
    used(*model);
  }
  return answer;
}

std::shared_ptr<Engine> Models::hold(const std::string& name, const std::string& device, Answer& answer) {
  const auto model = open(name, device, answer);
  if (!model) return nullptr;
  model->engine.load();
  return {&model->engine, [this, model](Engine*) { used(*model); }};
}

std::string Models::loaded() {
  const std::lock_guard lock(mutex_);
  std::string all;
  for (const auto& [key, model] : models_)
    if (const auto device = model->engine.device(); !device.empty()) all += ' ' + model->name + ' ' + device;
  return all;
}

void Models::wait_until_unused(std::chrono::seconds time, const std::function<bool()>& enough) {
  for (; !enough(); std::this_thread::sleep_for(std::chrono::seconds(1))) {
    // The workers end after the lock is free again.
    std::vector<std::shared_ptr<Model>> old;
    const std::lock_guard lock(mutex_);
    const auto now = Clock::now();
    // A job that runs holds its model too, as an app does.
    std::erase_if(models_, [&](auto& entry) {
      if (entry.second.use_count() > 1 || now < entry.second->used + time) return false;
      old.push_back(std::move(entry.second));
      return true;
    });
    // While a worker ends, a new job can come. So the service looks once more after it.
    if (old.empty() && models_.empty() && now >= begun_ + time) return;
  }
}
