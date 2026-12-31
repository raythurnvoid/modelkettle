#include "models.h"
#include "json.h"
#include "system.h"
#include "crispasr/worker.h"
#include "llama/worker.h"
#include <algorithm>
#include <regex>
#include <utility>

Models::Models(std::string program, std::function<void(const std::string&)> report) : program_(std::move(program)), report_(std::move(report)) {}

std::shared_ptr<Models::Model> Models::open(const std::string& name, const std::string& device, bool text, Answer& answer) {
  const auto refuse = [&](int status, const char* text, const char* param = "model") {
    answer = {.status = status, .text = text, .param = param};
    return nullptr;
  };
  if (device != "gpu" && device != "cpu" && device != "cuda" && device != "vulkan")
    return refuse(400, "It must be gpu, cuda, vulkan or cpu.", "device");
  // No part can leave the Hugging Face folder: it has no slash and no colon.
  static const std::regex form("([A-Za-z0-9._-]+)/([A-Za-z0-9._-]+)@([0-9a-f]{40})/([A-Za-z0-9._-]+)#sha256:([0-9a-f]{64})");
  std::smatch part;
  if (!std::regex_match(name, part, form)) return refuse(400, "The model must be owner/repo@commit/file#sha256:hash.");
  const bool processor = device == "cpu";
  const auto backend = device == "gpu" ? "vulkan" : device;
  const std::string sha256 = part[5], key = sha256 + (processor ? "cpu" : "gpu") + (text ? "text" : "");
  std::unique_lock lock(mutex_);
  auto known = models_.find(key);
  // A generic request joins either card worker. An unheld failure leaves it free to start Vulkan.
  if (known != models_.end() && known->second->backend != backend) {
    const auto& current = known->second;
    const bool failed = !current->engine.failure().text.empty();
    if (current.use_count() == 1 && (failed || (device != "gpu" && !current->engine.device().empty()))) {
      // No hold, job or load. The idle worker ends before its replacement starts.
      end(std::move(known->second));
      models_.erase(known);
      known = models_.end();
    } else if (device != "gpu" || failed) {
      answer = {.status = 409, .text = "The model is in use with " + current->backend + ". Ask for it or wait.",
                .param = "device", .code = current->backend + "_in_use"};
      return nullptr;
    }
  }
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
    const auto words = [](const std::filesystem::path& path) {
      const auto name = path.u8string();
      return std::string(name.begin(), name.end());
    };
    const auto folder = std::filesystem::path(std::u8string(program_.begin(), program_.end())).parent_path();
    const auto card = backend == "cuda" ? folder.parent_path() / cuda_folder : folder / "vulkan";
    std::vector<std::string> worker{program_, text ? "text-worker" : "worker", words(path), processor ? "" : words(card), words(folder), text && !processor ? "8" : "4"};
    std::shared_ptr<void> socket;
    if (text) {
      const auto place = "versions/text-" + random_hex(8) + ".sock";
      worker.push_back(place);
      socket = {nullptr, [place](void*) {
        std::error_code ignored;
        std::filesystem::remove(place, ignored);
      }};
    }
    model.reset(new Model{name, backend, text, std::move(file), std::move(right), std::move(socket),
        {std::move(worker), processor, report_, std::chrono::minutes(10), {[this, text, processor] { return turn(text, processor); }, [this] { return make_room(); }}}, Clock::now()});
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

void Models::used(Model& model) {
  const std::lock_guard lock(mutex_);
  model.used = Clock::now();
}

Answer Models::run(const std::string& name, const std::string& device, Request request, const std::function<bool()>& gone) {
  Answer answer;
  if (const auto model = open(name, device, !request.chat.empty(), answer)) {
    answer = model->engine.run(std::move(request), gone);
    used(*model);
  }
  return answer;
}

std::shared_ptr<Engine> Models::hold(const std::string& name, const std::string& device, bool text, Answer& answer) {
  const auto model = open(name, device, text, answer);
  if (!model) return nullptr;
  model->engine.load();
  return {&model->engine, [this, model](Engine*) { used(*model); }};
}

bool Models::release(std::shared_ptr<Engine> hold) {
  std::weak_ptr<Model> mine;
  {
    const std::lock_guard lock(mutex_);
    for (const auto& [key, model] : models_)
      if (&model->engine == hold.get()) mine = model;
  }
  hold.reset();
  for (;; std::this_thread::sleep_for(std::chrono::milliseconds(20))) {
    std::unique_lock lock(mutex_);
    const auto entry = std::find_if(models_.begin(), models_.end(), [&](const auto& one) { return one.second == mine.lock(); });
    if (entry == models_.end()) return true;
    if (entry->second.use_count() > 1) return false;
    // The driver of a card can fail when a program ends in the middle of a load.
    if (loads(*entry->second)) continue;
    const auto done = end(std::move(entry->second));
    models_.erase(entry);
    lock.unlock();
    done.wait();
    return true;
  }
}

std::shared_future<void> Models::end(std::shared_ptr<Model> model) {
  ++ending_;
  std::erase_if(ends_, [](const auto& one) { return one.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
  return ends_.emplace_back(std::async(std::launch::async, [this, model = std::move(model)]() mutable {
    model.reset();
    --ending_;
  }));
}

Others::Turn Models::turn(bool text, bool processor) {
  const std::lock_guard lock(mutex_);
  if (text && replaced_) return {nullptr, Answer{503, "A newer version does the work now."}};
  if (ending_ || (text && paused_)) return {};
  if (processor) return {std::make_shared<int>(), {}};
  // A large text model and another model that load at the same time would both count the same free memory of the card.
  if (text_starts_ || (text && starts_)) return {};
  auto& starts = text ? text_starts_ : starts_;
  ++starts;
  return {std::shared_ptr<void>(this, [&starts](void*) { --starts; }), {}};
}

// Ends the loaded models on the card that nobody holds and no job uses.
bool Models::make_room() {
  std::vector<std::shared_future<void>> done;
  {
    const std::lock_guard lock(mutex_);
    std::erase_if(models_, [&](auto& entry) {
      if (entry.second.use_count() > 1 || entry.second->backend == "cpu" || entry.second->engine.device().empty()) return false;
      done.push_back(end(std::move(entry.second)));
      return true;
    });
  }
  for (const auto& one : done) one.wait();
  return !done.empty();
}

bool Models::loads(Model& model) { return model.engine.device().empty() && model.engine.failure().text.empty(); }

bool Models::expired(const std::shared_ptr<Model>& model) {
  // A job that runs holds its model too, as an app does.
  return model.use_count() == 1 && Clock::now() >= model->used + std::chrono::seconds(GRACE_SECONDS) && !loads(*model);
}

Models::State Models::state() {
  const std::lock_guard lock(mutex_);
  State all;
  std::string texts;
  for (const auto& [key, model] : models_) {
    // The worker can fail before the file check ends. Only a verified file says anything about this version.
    if (model->right.wait_for(std::chrono::seconds(0)) != std::future_status::ready || !model->right.get()) continue;
    const auto device = model->engine.device();
    const auto failure = model->engine.failure();
    if (!device.empty()) (model->text ? texts : all.loaded) += ' ' + model->name + (model->text ? " text:" : " ") + device;
    all.expired = all.expired || expired(model);
    all.broken = all.broken || (!failure.text.empty() && (failure.code.empty() || failure.code == "card_failed"));
    const bool tested = std::any_of(tested_models.begin(), tested_models.end(), [&](const auto& sha256) { return model->name.ends_with(sha256); });
    all.speech_broke = all.speech_broke || (!model->text && tested && model->engine.broke());
  }
  all.loaded += texts;
  return all;
}

bool Models::loads() {
  const std::lock_guard lock(mutex_);
  return std::any_of(models_.begin(), models_.end(), [](const auto& one) { return loads(*one.second); });
}

void Models::renew() {
  const std::lock_guard lock(mutex_);
  for (const auto& [key, model] : models_) model->used = Clock::now();
}

void Models::pause_texts() {
  std::vector<std::shared_ptr<Model>> texts;
  {
    const std::lock_guard lock(mutex_);
    paused_ = true;
    for (const auto& [key, model] : models_)
      if (model->text) texts.push_back(model);
  }
  for (const auto& model : texts) model->engine.restart();
}

void Models::resume_texts(bool replaced) {
  const std::lock_guard lock(mutex_);
  paused_ = false;
  replaced_ = replaced;
}

void Models::wait_until_unused(std::chrono::seconds time, const std::function<bool()>& enough, const std::function<bool()>& keep) {
  for (; !enough(); std::this_thread::sleep_for(std::chrono::seconds(1))) {
    const bool all = keep();
    const std::lock_guard lock(mutex_);
    std::erase_if(models_, [&](auto& entry) {
      if (all || !expired(entry.second)) return false;
      end(std::move(entry.second));
      return true;
    });
    // A new job can still come. So the service looks once more after the last worker has ended.
    if (!ending_ && models_.empty() && Clock::now() >= begun_ + time) return;
  }
}
