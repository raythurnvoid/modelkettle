#include "engine.h"
#include "json.h"
#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <utility>

Engine::Engine(std::vector<std::vector<std::string>> workers, std::function<void(const std::string&)> report, std::function<void()> broken, std::chrono::milliseconds again, std::chrono::milliseconds start, std::chrono::milliseconds calm)
    : workers_(std::move(workers)), report_(std::move(report)), broken_(std::move(broken)), again_(again), start_(start), calm_(calm), again_at_(workers_.size() - 1), failed_at_(workers_.size() - 1, Clock::time_point::min()), failures_(workers_.size() - 1), loop_([this] { loop(); }) {}

Engine::~Engine() {
  {
    const std::lock_guard lock(mutex_);
    closing_ = true;
  }
  wake_.notify_all();
  loop_.join();
}

Engine::Worker::~Worker() {
  if (process) process->kill();
  if (reader.joinable()) reader.join();
}

// A free card answers 30 s of audio in 0.5 s, a busy one in a few seconds. The processor of a busy
// computer can need longer than the audio, and background work also repairs text that repeats itself.
std::chrono::milliseconds Engine::limit(double seconds, bool slow) {
  return std::chrono::milliseconds(static_cast<std::int64_t>(slow ? 60'000 + 4'000 * seconds : 5'000 + 200 * seconds));
}

// The time for the limits. It counts at most 1 s between two looks. When the computer sleeps, the worker
// also stands still, so that time must not count. While a limit runs, the loop looks 5 times a second or more.
Engine::Clock::time_point Engine::now() {
  const auto time = Clock::now();
  now_ += std::min<Clock::duration>(time - std::exchange(looked_, time), std::chrono::seconds(1));
  return now_;
}

Answer Engine::run(Request request, const std::function<bool()>& gone) {
  const auto job = std::make_shared<Job>();
  job->request = std::move(request);
  Lock lock(mutex_);
  job->id = ++ids_;
  waiting_.push_back(job);
  wake_.notify_all();
  while (!answered_.wait_for(lock, std::chrono::milliseconds(20), [&] { return job->done; })) {
    if (job->gone) continue;
    lock.unlock();
    const bool left = gone();
    lock.lock();
    if (!left) continue;
    job->gone = true;
    wake_.notify_all();
  }
  return job->answer;
}

bool Engine::full() {
  const Lock lock(mutex_);
  return told_full_;
}

std::string Engine::device() {
  const Lock lock(mutex_);
  for (const auto* place : {&card_, &processor_})
    if (*place && !(*place)->ended && !(*place)->ready.empty()) return (*place)->name;
  return {};
}

bool Engine::card_starts() {
  const Lock lock(mutex_);
  return card_ && !card_->ended && card_->ready.empty() && now() >= card_->begun + patience;
}

void Engine::loop() {
  Lock lock(mutex_);
  const auto last = workers_.size() - 1;
  // Only once: a job does not wait again for the next card of the list, or for a card that starts again.
  if (last) help_at_ = Clock::now() + patience;
  while (!closing_) {
    std::erase_if(waiting_, [&](const auto& job) {
      if (job->gone) job->done = true;
      return job->gone;
    });
    answered_.notify_all();
    if (!card_) {
      // A job that broke a card could break the next one too. The processor does it before a card starts again.
      const bool wait = std::any_of(waiting_.begin(), waiting_.end(), [](const auto& job) { return job->broke_card; });
      const auto next = std::find_if(again_at_.begin(), again_at_.end(), [&](const auto& time) { return !wait && Clock::now() >= time; });
      index_ = static_cast<std::size_t>(next - again_at_.begin());
      if (index_ < last) start(lock, card_, workers_[index_]);
    }
    const bool on_card = ready(lock, card_);
    if (index_ < last && !card_) continue;
    if (on_card) end(lock, processor_);
    else if (!processor_ && (index_ == last || (!waiting_.empty() && Clock::now() >= help_at_))) start(lock, processor_, workers_[last]);
    const bool started = processor_ && !processor_->ready.empty();
    const bool on_processor = !on_card && ready(lock, processor_);
    // It ended without a job, so it can start again.
    if (index_ == last && !processor_ && started) continue;
    // A worker that ends without a job is seen at once, so the next job does not have to wait for a new one. The processor
    // only when it did not just end, else a broken one would start again and again.
    const auto wake = [&] { return closing_ || !waiting_.empty() || (card_ && card_->ended) || (processor_ && processor_->ended && Clock::now() >= help_at_); };
    const auto next_try = last ? *std::min_element(again_at_.begin(), again_at_.end()) : Clock::time_point::max();
    if (index_ == last && !processor_) {
      // No worker is left. The next job tries the processor again.
      refuse_all("The model did not start.");
      wake_.wait_until(lock, next_try, wake);
      continue;
    }
    if (!on_card && !on_processor) {
      // Something starts, so there is more to see than the next job.
      wake_.wait_for(lock, std::chrono::milliseconds(20));
      continue;
    }
    if (waiting_.empty()) {
      if (on_card) wake_.wait(lock, wake);
      else if (card_) wake_.wait_for(lock, std::chrono::milliseconds(20), wake);
      else wake_.wait_until(lock, next_try, wake);
      continue;
    }
    const auto next = std::max_element(waiting_.begin(), waiting_.end(),
        [](const auto& a, const auto& b) { return a->request.priority < b->request.priority; });
    const auto job = *next;
    waiting_.erase(next);
    if (job->gone) waiting_.push_front(job);
    else work(lock, on_card ? card_ : processor_, job);
  }
  refuse_all("The program ends.");
  end(lock, card_);
  end(lock, processor_);
}

void Engine::refuse_all(const char* reason) {
  for (const auto& job : waiting_) {
    job->answer = {503, reason};
    job->done = true;
  }
  waiting_.clear();
  answered_.notify_all();
}

void Engine::start(Lock& lock, Place& place, const std::vector<std::string>& command) {
  auto worker = std::make_unique<Worker>();
  worker->begun = now();
  lock.unlock();
  try {
    worker->process = std::make_unique<Process>(command);
    worker->reader = std::thread([this, worker = worker.get()] {
      std::string text;
      char buffer[1 << 14];
      for (std::size_t size; (size = worker->process->read(buffer, sizeof(buffer)));) {
        text.append(buffer, size);
        for (std::size_t end; (end = text.find('\n')) != std::string::npos; text.erase(0, end + 1)) {
          const std::lock_guard guard(mutex_);
          worker->lines.push_back(text.substr(0, end));
          wake_.notify_all();
        }
      }
      const std::lock_guard guard(mutex_);
      worker->ended = true;
      wake_.notify_all();
    });
  } catch (const std::exception& error) {
    worker->error = error.what();
    worker->ended = true;
  }
  lock.lock();
  place = std::move(worker);
}

// The reader of a worker needs the lock to end.
void Engine::end(Lock& lock, Place& place) {
  if (!place) return;
  auto worker = std::exchange(place, nullptr);
  lock.unlock();
  worker.reset();
  lock.lock();
}

void Engine::failed(Lock& lock, Place& place, const char* when, const std::string& reason) {
  const bool full = place->full;
  // A card can stay full for hours. That is told once.
  if (!full || !told_full_)
    report_(std::string("{\"event\":\"failed\",\"while\":\"") + when + "\",\"device\":" + quote(place->name) + ",\"reason\":" + quote(reason) + "}");
  told_full_ = full;
  if (&place == &processor_) {
    // Not at once: the same job could end it again.
    help_at_ = Clock::now() + patience;
  } else {
    // At once after a good start, when it is the first failure since a good job and in a long time. Else 30 s, 1, 2, 4 ... 64
    // minutes. A full card can have room at any time.
    const bool at_once = !full && !failures_[index_] && when != std::string("start") && Clock::now() >= failed_at_[index_] + calm_;
    again_at_[index_] = Clock::now() + again_ * (at_once ? 0 : full ? 1 : 1 << std::min(failures_[index_]++, 7));
    if (!full) failed_at_[index_] = Clock::now();
    if (broken_ && index_ == 0 && !full && when == std::string("start")) broken_();
  }
  end(lock, place);
}

// True when the worker can take a job. A worker that did not start, or is gone, is ended.
bool Engine::ready(Lock& lock, Place& place) {
  if (!place) return false;
  auto& worker = *place;
  if (!worker.ready.empty() && !worker.ended) return true;
  // A driver can write its own lines first.
  while (!worker.lines.empty() && !worker.lines.front().starts_with("ready ")) {
    if (worker.lines.front() == "full") worker.full = true;
    if (worker.lines.front().starts_with("error ")) worker.error = worker.lines.front().substr(6);
    if (worker.lines.front() == "looks full") help_at_ = std::min(help_at_, Clock::now());
    worker.lines.pop_front();
  }
  if (!worker.lines.empty()) {
    worker.ready = worker.lines.front().substr(6);
    // {"device":"<name>",...
    worker.name = worker.ready.substr(11, worker.ready.find('"', 11) - 11);
    worker.lines.pop_front();
    report_("{\"event\":\"ready\",\"device\":" + worker.ready + "}");
    return true;
  }
  if (worker.ended) failed(lock, place, worker.ready.empty() ? "start" : "idle", worker.error);
  else if (now() >= worker.begun + (&place == &processor_ ? start_ / 10 : start_)) failed(lock, place, "start", "The worker did not start in time.");
  return false;
}

void Engine::work(Lock& lock, Place& place, const std::shared_ptr<Job>& job) {
  auto& worker = *place;
  const auto& request = job->request;
  const auto id = std::to_string(job->id);
  const auto samples = request.pcm.size() / 2;
  const bool processor = &place == &processor_;
  // Nobody waits for background work, and the card is fast.
  const bool background = request.priority == Priority::background, repair = request.repair || (background && !processor);
  const auto header = "job " + id + (background ? " later " : " now ") + (repair ? "repair " : "once ") + request.mode + ' ' + request.words + ' ' +
      request.language + ' ' + std::to_string(samples) + ' ' + std::to_string(request.hotwords.size()) + '\n' + request.hotwords;
  const auto begun = Clock::now();
  lock.unlock();
  const bool sent = worker.process->write(header.data(), header.size()) && worker.process->write(request.pcm.data(), request.pcm.size());
  lock.lock();
  const auto seconds = static_cast<double>(samples) / 16'000;
  auto deadline = now() + limit(seconds, processor || background);
  for (bool stopping = false; sent;) {
    const auto stop = [&] {
      return !stopping && (job->gone || std::any_of(waiting_.begin(), waiting_.end(), [&](const auto& other) {
        return other->request.priority > request.priority && (job->stops < 2 || other->request.priority == Priority::live) && !other->gone;
      }));
    };
    if (!wake_.wait_for(lock, std::chrono::milliseconds(200), [&] { return closing_ || worker.ended || !worker.lines.empty() || stop(); })) {
      if (now() < deadline) continue;
      break;
    }
    if (closing_) break;
    if (!worker.lines.empty()) {
      std::istringstream line(std::exchange(worker.lines.front(), {}));
      worker.lines.pop_front();
      std::string kind, number;
      line >> kind >> number;
      line.get();
      if (number != id) continue;
      if (kind == "repair") {
        // The first text is there, so the worker does not stand still. A repair can take longer than the sound.
        if (!stopping) deadline = now() + limit(seconds, true);
        continue;
      }
      if (kind == "stopped") {
        // This job goes on later, before other work of its kind.
        ++job->stops;
        waiting_.push_front(job);
        return;
      }
      if (kind == "done") {
        job->answer.status = 200;
        std::getline(line, kind, ' ');
        job->answer.suspect = kind == "good" ? "" : kind;
        std::getline(line, job->answer.text, '\t');
        std::getline(line, job->answer.words);
        if (!processor) failures_[index_] = 0;
      } else {
        line >> job->answer.status;
        // The worker knows what the model can do. The front has checked the other fields.
        if (job->answer.status == 400) job->answer.param = "language";
        line.get();
        std::getline(line, job->answer.text);
      }
      job->answer.device = worker.name;
      job->answer.ran = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begun);
      job->done = true;
      answered_.notify_all();
      return;
    }
    if (worker.ended) break;
    stopping = true;
    deadline = std::min(deadline, now() + limit(0, processor));
    const auto text = "stop " + id + '\n';
    lock.unlock();
    worker.process->write(text.data(), text.size());
    lock.lock();
  }
  if (closing_) {
    waiting_.push_front(job);
    return;
  }
  const char* reason = !sent || worker.ended ? "The worker ended." : "The worker did not answer in time.";
  failed(lock, place, "work", reason);
  if (processor && index_ + 1 == workers_.size()) {
    // Not again: this job could end the next worker too.
    job->answer = {500, reason};
    job->done = true;
    answered_.notify_all();
    return;
  }
  job->broke_card = !processor;
  // No card starts before this job is done, so captions must not hold it up.
  if (!processor) job->request.priority = std::max(request.priority, Priority::interactive);
  waiting_.push_front(job);
}
