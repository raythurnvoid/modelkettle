#include "engine.h"
#include "json.h"
#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <utility>

// The word guesses of a text model take more memory with each job, until its program ends. So it starts again after this many
// jobs, when no job came for this long.
#ifndef RESTART_JOBS
#define RESTART_JOBS 300
#define RESTART_SECONDS 300
#endif
// How long a text model on a card can work without a sign. The processor has ten times that.
#ifndef TEXT_SECONDS
#define TEXT_SECONDS 60
#endif

Engine::Engine(std::vector<std::string> worker, bool processor, std::function<void(const std::string&)> report, std::chrono::milliseconds start, Others others)
    : command_(std::move(worker)), processor_(processor), report_(std::move(report)), start_(start), others_(std::move(others)), loop_([this] { loop(); }) {}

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
  for (;;) {
    const bool news = answered_.wait_for(lock, std::chrono::milliseconds(20), [&] { return job->done || !job->pieces.empty(); });
    if (!job->pieces.empty()) {
      const auto pieces = std::exchange(job->pieces, {});
      lock.unlock();
      for (const auto& piece : pieces) job->request.piece(piece);
      lock.lock();
      continue;
    }
    if (news) break;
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

void Engine::load() {
  const Lock lock(mutex_);
  if (worker_) return;
  wanted_ = true;
  // Else the app that asks gets the old reason first.
  failure_ = {};
  wake_.notify_all();
}

std::string Engine::device() {
  const Lock lock(mutex_);
  return worker_ && !worker_->ended ? worker_->name : "";
}

Answer Engine::failure() {
  const Lock lock(mutex_);
  return failure_;
}

bool Engine::broke() {
  const Lock lock(mutex_);
  return broke_;
}

void Engine::restart() {
  Lock lock(mutex_);
  restarts_ = true;
  wake_.notify_all();
  answered_.wait(lock, [&] { return !restarts_; });
}

void Engine::loop() {
  Lock lock(mutex_);
  while (!closing_) {
    std::erase_if(waiting_, [&](const auto& job) {
      if (job->gone) job->done = true;
      return job->gone;
    });
    answered_.notify_all();
    // A worker that loads goes on until it is ready.
    if (restarts_ && (!worker_ || !worker_->name.empty() || worker_->ended)) {
      if (worker_) {
        end(lock);
        wanted_ = true;
      }
      restarts_ = false;
      continue;
    }
    if (!worker_) {
      // The first time it loads at once. After a failure an app has to ask for it.
      if (wanted_ || !waiting_.empty()) {
        if (!start(lock)) wake_.wait_for(lock, std::chrono::milliseconds(20));
      } else wake_.wait(lock, [&] { return closing_ || restarts_ || wanted_ || !waiting_.empty(); });
      continue;
    }
    if (!ready(lock)) {
      // While it starts there is more to see than the next job.
      if (worker_) wake_.wait_for(lock, std::chrono::milliseconds(20));
      continue;
    }
    if (waiting_.empty()) {
      const auto news = [&] { return closing_ || restarts_ || !waiting_.empty() || worker_->ended; };
      if (worker_->jobs < RESTART_JOBS) wake_.wait(lock, news);
      else if (!wake_.wait_until(lock, worker_->last_job + std::chrono::seconds(RESTART_SECONDS), news)) {
        end(lock);
        wanted_ = true;
      }
      continue;
    }
    const auto next = std::max_element(waiting_.begin(), waiting_.end(),
        [](const auto& a, const auto& b) { return a->request.priority < b->request.priority; });
    const auto job = *next;
    waiting_.erase(next);
    if (job->gone) waiting_.push_front(job);
    else work(lock, job);
  }
  refuse_all({503, "The program ends."});
  end(lock);
}

void Engine::refuse_all(const Answer& answer) {
  for (const auto& job : waiting_) {
    job->answer = answer;
    job->done = true;
  }
  waiting_.clear();
  answered_.notify_all();
}

// False when other models have to start or end first.
bool Engine::start(Lock& lock) {
  lock.unlock();
  auto turn = others_.turn();
  lock.lock();
  if (turn.instead) {
    wanted_ = false;
    failure_ = *turn.instead;
    refuse_all(failure_);
    return true;
  }
  if (!turn.token) return false;
  auto worker = std::make_unique<Worker>();
  worker->turn = std::move(turn.token);
  auto command = command_;
  if (!turn.word.empty()) command.push_back(turn.word);
  worker->begun = now();
  if (!processor_) worker->code = "card_failed";
  failure_ = {};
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
  worker_ = std::move(worker);
  wanted_ = false;
  return true;
}

// The reader of a worker needs the lock to end.
void Engine::end(Lock& lock) {
  auto worker = std::exchange(worker_, nullptr);
  lock.unlock();
  // A text model works on for a moment after a stop. The driver of a card can fail when a program ends in the middle of its work.
  if (worker && !worker->ended) std::this_thread::sleep_until(worker->last_stop + std::chrono::milliseconds(500));
  worker.reset();
  lock.lock();
}

void Engine::failed(Lock& lock, const std::string& when, const std::string reason) {
  const bool start = when == "start";
  const auto device = worker_->name, code = start ? worker_->code : "";
  if (code == "card_full" && !std::exchange(made_room_, true)) {
    end(lock);
    lock.unlock();
    const bool room = others_.make_room();
    lock.lock();
    wanted_ = room;
    if (room) return;
  }
  made_room_ = false;
  failure_ = {.status = start ? 409 : 500, .text = reason, .param = start ? "device" : "", .code = code};
  broke_ = broke_ || code.empty() || code == "card_failed";
  report_("{\"event\":\"failed\",\"while\":" + quote(when) + ",\"device\":" + quote(device) + ",\"reason\":" + quote(reason) + "}");
  // They all waited for this start. A job that waits for the end of another one gets a new start.
  if (start) refuse_all(failure_);
  end(lock);
}

// True when the worker can take a job. A worker that did not start, or is gone, is ended.
bool Engine::ready(Lock& lock) {
  auto& worker = *worker_;
  if (!worker.name.empty() && !worker.ended) return true;
  // A driver can write its own lines first.
  while (!worker.lines.empty() && !worker.lines.front().starts_with("ready ")) {
    const auto& line = worker.lines.front();
    if (line == "no_card" || line == "card_full" || line == "cuda_files") worker.code = line;
    if (line.starts_with("error ")) worker.error = line.substr(6);
    worker.lines.pop_front();
  }
  if (!worker.lines.empty()) {
    const auto ready = worker.lines.front().substr(6);
    // {"device":"<name>",...
    worker.name = ready.substr(11, ready.find('"', 11) - 11);
    worker.lines.pop_front();
    worker.turn.reset();
    made_room_ = false;
    report_("{\"event\":\"ready\",\"device\":" + ready + "}");
    return true;
  }
  if (worker.ended) failed(lock, worker.name.empty() ? "start" : "idle", worker.error);
  else if (now() >= worker.begun + (processor_ ? start_ / 10 : start_)) failed(lock, "start", "The worker did not start in time.");
  return false;
}

void Engine::work(Lock& lock, const std::shared_ptr<Job>& job) {
  auto& worker = *worker_;
  const auto& request = job->request;
  const auto id = std::to_string(job->id);
  const auto samples = request.pcm.size() / 2;
  // Nobody waits for background work, and the card is fast.
  const bool background = request.priority == Priority::background, repair = request.repair || (background && !processor_);
  // A text model gets JSON, and its answer is JSON too.
  const bool text = !request.chat.empty();
  const auto header = text ? "chat " + id + ' ' + std::to_string(request.chat.size()) + '\n' + request.chat :
      "job " + id + (background ? " later " : " now ") + (repair ? "repair " : "once ") + request.mode + ' ' + request.words + ' ' +
      request.language + ' ' + std::to_string(samples) + ' ' + std::to_string(request.hotwords.size()) + '\n' + request.hotwords;
  const auto begun = Clock::now();
  lock.unlock();
  const bool sent = worker.process->write(header.data(), header.size()) && worker.process->write(request.pcm.data(), request.pcm.size());
  lock.lock();
  const auto seconds = static_cast<double>(samples) / 16'000;
  const auto silence = std::chrono::seconds(processor_ ? 10 * TEXT_SECONDS : TEXT_SECONDS);
  auto deadline = now() + (text ? silence : limit(seconds, processor_ || background));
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
      if (kind == "alive" || kind == "piece") {
        if (!stopping) deadline = now() + silence;
        if (kind == "alive") continue;
        std::string piece;
        if (!request.piece || !std::getline(line, piece)) continue;
        job->pieces.push_back(std::move(piece));
        job->begun = true;
        answered_.notify_all();
        continue;
      }
      worker.last_job = Clock::now();
      if (text) ++worker.jobs;
      if (kind == "stopped") {
        if (text) worker.last_stop = Clock::now();
        if (job->begun && !job->gone) {
          job->answer = {.status = 503, .text = "A more important job stopped this one. Send it again.", .code = "stopped"};
          job->done = true;
          answered_.notify_all();
          return;
        }
        // This job goes on later, before other work of its kind.
        ++job->stops;
        waiting_.push_front(job);
        return;
      }
      if (kind == "done") {
        job->answer.status = 200;
        if (!text) {
          std::getline(line, kind, ' ');
          job->answer.suspect = kind == "good" ? "" : kind;
        }
        std::getline(line, job->answer.text, '\t');
        std::getline(line, job->answer.words);
      } else {
        line >> job->answer.status >> job->answer.param >> job->answer.code;
        for (auto* value : {&job->answer.param, &job->answer.code})
          if (*value == "-") value->clear();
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
    deadline = std::min(deadline, now() + limit(0, processor_));
    const auto order = "stop " + id + '\n';
    lock.unlock();
    worker.process->write(order.data(), order.size());
    lock.lock();
  }
  if (closing_) {
    waiting_.push_front(job);
    return;
  }
  // Not again: this job could end the next worker too. The app decides.
  const char* reason = !sent || worker.ended ? "The worker ended." : "The worker did not answer in time.";
  job->answer = {500, reason};
  failed(lock, "work", reason);
  job->done = true;
  answered_.notify_all();
}
