// modelkettle connect finds or starts the shared service. See docs/contract.md.
#include "connect.h"
#include "json.h"
#include "models.h"
#include "system.h"
#include "upkeep.h"
#include "chat.h"
#include "crispasr/worker.h"
#include "llama/worker.h"
#include <httplib.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>

#ifndef UNUSED_SECONDS
#define UNUSED_SECONDS 900
#endif

namespace {
// The samples of a WAV file. Only the format that the model takes: 16 kHz, mono, PCM16.
std::string read_wav(const std::string& file) {
  const auto number = [&](std::size_t at, int bytes) {
    std::uint32_t value = 0;
    for (int i = 0; i < bytes; ++i) value |= static_cast<std::uint32_t>(static_cast<unsigned char>(file[at + i])) << (8 * i);
    return value;
  };
  if (file.size() < 12 || file.compare(0, 4, "RIFF") != 0 || file.compare(8, 4, "WAVE") != 0) throw std::invalid_argument("The file is not a WAV file.");
  bool known = false;
  for (std::size_t at = 12; at + 8 <= file.size();) {
    const std::size_t size = number(at + 4, 4), body = at + 8;
    if (file.compare(at, 4, "fmt ") == 0 && size >= 16 && body + 16 <= file.size())
      known = number(body, 2) == 1 && number(body + 2, 2) == 1 && number(body + 4, 4) == 16'000 && number(body + 14, 2) == 16;
    if (file.compare(at, 4, "data") == 0) {
      if (!known) break;
      return file.substr(body, std::min(size, file.size() - body) & ~std::size_t{1});
    }
    at = body + size + size % 2;
  }
  throw std::invalid_argument("Send 16 kHz mono PCM16 WAV.");
}

// `param` is the field that is wrong. `code` is the reason for a program, see Answer.
std::string error_json(const std::string& message, const std::string& param, const std::string& code) {
  return "{\"error\":{\"message\":" + quote(message) + (param.empty() ? "" : ",\"param\":" + quote(param)) + (code.empty() ? "" : ",\"code\":" + quote(code)) + "}}";
}
void fail(httplib::Response& response, int status, const std::string& message, const std::string& param = {}, const std::string& code = {}) {
  response.status = status;
  response.set_content(error_json(message, param, code), "application/json");
}

// The name of a device for an app.
std::string device_name(std::string device) {
  if (device == "MTL") return "metal";
  std::transform(device.begin(), device.end(), device.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return device;
}

// One line of JSON for each start, failure and end, in log.txt. Never sound, text or the name of an app.
void write(std::ofstream& log, const std::string& event) {
  const auto now = std::time(nullptr);
  char at[32];
  std::strftime(at, sizeof(at), "%FT%TZ", std::gmtime(&now));
  log << "{\"at\":\"" << at << "\"," << event.substr(1) << std::endl;
}

// An app that holds a model. `model` is null after the app has ended the hold with its ID.
struct Hold {
  std::mutex mutex;
  std::shared_ptr<Engine> model;
};

// A text job whose answer goes out in pieces. Its thread ends with it.
struct Stream {
  std::mutex mutex;
  std::condition_variable news;
  std::deque<std::string> pieces;
  std::optional<Answer> answer;
  std::atomic<bool> gone = false;
  std::thread thread;
  ~Stream() {
    gone = true;
    if (thread.joinable()) thread.join();
  }
};

// An older service starts this one with more `args`: two for share_address(), and the name and the device of each of its models
// (State::loaded of Models).
int serve(const std::vector<std::string>& args, std::ofstream& log) {
  const std::filesystem::path self = std::u8string(args[0].begin(), args[0].end());
  const auto version = self.parent_path().filename().string();
  write(log, "{\"event\":\"start\",\"version\":" + quote(version) + ",\"pid\":" + std::to_string(process_number()) + "}");
  const auto older = args.size() > 2 ? share_address(args[2], args[3]) : nullptr;
  load_engine();
  httplib::Server server;
  server.set_tcp_nodelay(true);
  // A job holds its thread while it waits. There must always be one for a proof.
  server.new_task_queue = [] { return new httplib::ThreadPool(8, 192); };
  server.set_socket_options([](socket_t socket) {
    // Else another program can open the same port, and get the sound.
    httplib::set_socket_opt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
    // Room for a whole job. Else an app can wait for room again and again. For 25 s of sound that took 30 ms on one computer, and
    // no time on another one.
    httplib::set_socket_opt(socket, SOL_SOCKET, SO_RCVBUF, 2 << 20);
  });
  const int port = server.bind_to_any_port("127.0.0.1");
  if (port < 0) throw std::runtime_error("The port could not be opened.");

  // The workers get these. For its own matrix programs the NVIDIA driver keeps up to 600 MiB more. They are not faster here.
  _putenv_s("GGML_VK_DISABLE_COOPMAT2", "1");
  // On a nearly full card Windows can put the model into slow memory. This makes it rare.
  _putenv_s("GGML_VK_DISABLE_HOST_VISIBLE_VIDMEM", "1");
  // A user can have this one for another program. GGML then loads that library too.
  _putenv_s("GGML_BACKEND_PATH", "");
  // With the first one the engine writes words of the lists to its error output. The second one changes how it checks them.
  _putenv_s("CRISPASR_COHERE_V2_VERIFIED_TRACE", "");
  _putenv_s("CRISPASR_COHERE_V2_VERIFIED_PRESET", "");
  std::mutex log_mutex;
  const auto report = [&](const std::string& event) {
    const std::lock_guard lock(log_mutex);
    write(log, event);
  };
  Models models(args[0], report);
  // Each kind has its own number, so many text jobs never refuse the sound of somebody who speaks.
  std::atomic<int> speech_jobs = 0, text_jobs = 0, holds = 0;
  std::atomic<std::chrono::steady_clock::time_point> last_job = std::chrono::steady_clock::now();
  // A newer version has the address, and this service ends after its last job.
  std::atomic<bool> replaced = false;
  // `connect` prefers a version with the mark `works` unless it failed a later check, and leaves out a `pending` one.
  // `speech` comes after a good speech job. Without it, speech that does not work puts the version back.
  std::mutex marks_mutex;
  const auto note_good_job = [&](bool speech) {
    try {
      const std::lock_guard lock(marks_mutex);
      if (const auto works = self.parent_path() / "works"; !std::filesystem::exists(works)) {
        // This mark goes first, so a version never has both. When Windows refuses it now, the next job does it.
        std::error_code error;
        std::filesystem::remove(self.parent_path() / "pending", error);
        if (!error) std::ofstream{works};
      }
      if (const auto mark = self.parent_path() / "speech"; speech && !std::filesystem::exists(mark)) {
        std::ofstream{mark};
        // One bad sound can have put it back before.
        std::error_code ignored;
        std::filesystem::remove(self.parent_path() / "failed", ignored);
      }
    } catch (const std::exception& error) {
      // The answer is good, and the next job tries again.
      report("{\"event\":\"error\",\"reason\":" + quote(error.what()) + "}");
    }
  };

  const auto key = random_hex(32), proof_key = random_hex(32), bearer = "Bearer " + key;
  server.set_pre_routing_handler([&](const httplib::Request& request, httplib::Response& response) {
    const bool known = request.path == "/v1/service" || request.get_header_value("Authorization") == bearer;
    if (known && !replaced) return httplib::Server::HandlerResponse::Unhandled;
    // The app runs `connect` then and finds the newer version.
    fail(response, known ? 503 : 401, known ? "A newer version does the work now." : "The key is missing or wrong.");
    return httplib::Server::HandlerResponse::Handled;
  });
  // The library refuses some requests by itself, with an empty answer.
  server.set_error_handler([](const httplib::Request&, httplib::Response& response) {
    if (response.body.empty()) fail(response, response.status, "The service cannot use this request.");
  });
  // Without the key: an app asks this before it sends the key.
  server.Get("/v1/service", [&](const httplib::Request& request, httplib::Response& response) {
    response.set_content("{\"proof\":\"" + hmac_sha256(proof_key, request.get_param_value("nonce")) + "\"}", "application/json");
  });
  std::mutex ids_mutex;
  std::map<std::string, std::weak_ptr<Hold>> ids;
  // The model stays loaded as long as this connection is open. When the app ends or crashes, the system closes it.
  server.Get("/v1/hold", [&](const httplib::Request& request, httplib::Response& response) {
    auto place = std::shared_ptr<void>(nullptr, [&](void*) { --holds; });
    if (++holds > 32) return fail(response, 429, "Too many apps hold a model.");
    const auto kind = request.has_param("kind") ? request.get_param_value("kind") : "speech";
    if (kind != "speech" && kind != "text") return fail(response, 400, "It must be speech or text.", "kind");
    Answer answer;
    auto model = models.hold(request.get_param_value("model"), request.has_param("device") ? request.get_param_value("device") : "gpu", kind == "text", answer);
    if (!model) return fail(response, answer.status, answer.text, answer.param, answer.code);
    const auto hold = std::make_shared<Hold>();
    hold->model = std::move(model);
    const auto id = random_hex(16);
    {
      const std::lock_guard lock(ids_mutex);
      std::erase_if(ids, [](const auto& entry) { return entry.second.expired(); });
      ids[id] = hold;
    }
    // Before each call the library looks if the app is still there and if the service ends.
    response.set_chunked_content_provider("application/x-ndjson", [place = std::move(place), hold, id, last = std::string()](std::size_t, httplib::DataSink& sink) mutable {
      std::unique_lock lock(hold->mutex);
      if (!hold->model) {
        sink.done();
        return true;
      }
      const auto failure = hold->model->failure();
      const auto device = device_name(hold->model->device());
      lock.unlock();
      if (failure.status == 503) {
        // A new version took over. The app connects again.
        sink.done();
        return true;
      }
      const auto line = "\"device\":" + (device.empty() ? "null" : quote(device)) + (failure.text.empty() ? "" : ",\"error\":" + quote(failure.text)) +
          (failure.code.empty() ? "" : ",\"code\":" + quote(failure.code)) + "}\n";
      if (line != last) {
        const auto first = (last.empty() ? "{\"hold\":" + quote(id) + ',' : "{") + line;
        last = line;
        return sink.write(first.data(), first.size());
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      return true;
    });
  });
  // "I am done": the app ends its own hold. The memory is free when it gets the answer.
  server.Delete("/v1/hold", [&](const httplib::Request& request, httplib::Response& response) {
    std::shared_ptr<Engine> model;
    {
      const std::lock_guard lock(ids_mutex);
      if (const auto entry = ids.find(request.get_param_value("id")); entry != ids.end()) {
        if (const auto hold = entry->second.lock()) {
          const std::lock_guard held(hold->mutex);
          model = std::move(hold->model);
        }
        ids.erase(entry);
      }
    }
    if (!model) return fail(response, 404, "This hold has ended.", "id");
    response.set_content(std::string("{\"unloaded\":") + (models.release(std::move(model)) ? "true" : "false") + '}', "application/json");
  });
  server.Post("/v1/audio/transcriptions", [&](const httplib::Request& request, httplib::Response& response) {
    // A setting is never ignored in silence.
    static const std::set<std::string> known{"model", "device", "language", "response_format", "timestamp_granularities[]", "priority", "transcript_mode", "hotwords", "hotwords_mode", "repair"};
    for (const auto& [name, value] : request.form.fields)
      if (!known.contains(name) || request.form.get_field_count(name) > 1) return fail(response, 400, "This version does not know this field, or it comes two times.", name);
    if (request.form.files.size() != 1) return fail(response, 400, "The form must have one file.", "file");
    const auto field = [&](const char* name, const char* other) {
      const auto value = request.form.get_field(name);
      return value.empty() ? std::string(other) : value;
    };
    const auto format = field("response_format", "json"), priority = field("priority", "interactive"), repair = field("repair", "false");
    Request job;
    job.mode = field("transcript_mode", "verbatim");
    job.language = field("language", "auto");
    job.hotwords = field("hotwords", "");
    job.words = field("hotwords_mode", "boost");
    if (format != "json" && format != "verbose_json") return fail(response, 400, "It must be json or verbose_json.", "response_format");
    for (const auto& value : request.form.get_fields("timestamp_granularities[]"))
      if (value != "word" || format == "json") return fail(response, 400, "Only word, with verbose_json.", "timestamp_granularities[]");
    if (priority == "live") job.priority = Priority::live;
    else if (priority == "background") job.priority = Priority::background;
    else if (priority != "interactive") return fail(response, 400, "It must be live, interactive or background.", "priority");
    if (job.mode != "verbatim" && job.mode != "clean") return fail(response, 400, "It must be verbatim or clean.", "transcript_mode");
    if (job.words != "boost" && job.words != "checked") return fail(response, 400, "It must be boost or checked.", "hotwords_mode");
    // A web form makes "\r\n" of a new line. In a checked list a comma belongs to its word.
    std::erase(job.hotwords, '\r');
    if (job.words == "boost") std::replace(job.hotwords.begin(), job.hotwords.end(), '\n', ',');
    if (repair != "true" && repair != "false") return fail(response, 400, "It must be true or false.", "repair");
    job.repair = repair == "true";
    // The pipe to a worker takes 2 MiB at once: 30 s of sound, the language and the list. So nothing waits for a worker that
    // stands still.
    if (job.language.size() > 35 || !std::all_of(job.language.begin(), job.language.end(), [](unsigned char c) { return std::isalnum(c) || c == '-'; }))
      return fail(response, 400, "This is no language.", "language");
    if (job.hotwords.size() > 256'000) return fail(response, 400, "The list is longer than 256,000 bytes.", "hotwords");
    try {
      job.pcm = read_wav(request.form.get_file("file").content);
    } catch (const std::invalid_argument& error) {
      return fail(response, 400, error.what(), "file");
    }
    const auto seconds = static_cast<double>(job.pcm.size()) / 32'000;
    if (seconds > 30) return fail(response, 413, "The audio is longer than 30 seconds.", "file");
    const std::shared_ptr<void> place(nullptr, [&](void*) {
      last_job = std::chrono::steady_clock::now();
      --speech_jobs;
    });
    if (++speech_jobs > 48) return fail(response, 429, "Too many jobs wait. Send it again later.");
    const auto language = job.language;
    const auto answer = models.run(field("model", ""), field("device", "gpu"), std::move(job), request.is_connection_closed);
    if (answer.status != 200) return fail(response, answer.status, answer.text, answer.param, answer.code);
    note_good_job(true);
    char duration[32];
    std::snprintf(duration, sizeof(duration), "%.3f", seconds);
    response.set_content("{\"text\":" + answer.text + ",\"language\":" + quote(language) + ",\"duration\":" + duration +
        (format == "json" ? "" : ",\"words\":" + answer.words) + ",\"service\":{\"device\":" + quote(device_name(answer.device)) +
        ",\"suspect\":" + (answer.suspect.empty() ? "false" : "true,\"suspect_reason\":" + quote(answer.suspect)) + ",\"run_ms\":" + std::to_string(answer.ran.count()) + "}}", "application/json");
  });

  server.Post("/v1/chat/completions", [&](const httplib::Request& request, httplib::Response& response) {
    // The pipe to a worker takes 2 MiB at once.
    if (request.body.size() > 1 << 20) return fail(response, 400, "The request is longer than 1 MiB.");
    const auto chat = std::make_shared<Chat>();
    if (const auto wrong = read_chat(request.body, *chat)) return fail(response, 400, wrong->reason, wrong->param);
    const std::shared_ptr<void> place(&text_jobs, [&](void*) {
      last_job = std::chrono::steady_clock::now();
      --text_jobs;
    });
    if (++text_jobs > 48) return fail(response, 429, "Too many jobs wait. Send it again later.");
    const auto make = std::make_shared<ChatAnswer>(chat->model);
    const auto run = [&models, note_good_job, chat](const std::function<bool()>& gone) {
      auto answer = models.run(chat->model, chat->device, std::move(chat->job), gone);
      answer.device = device_name(answer.device);
      if (answer.status == 200) note_good_job(false);
      return answer;
    };
    if (!chat->stream) {
      const auto answer = run(request.is_connection_closed);
      if (answer.status != 200) return fail(response, answer.status, answer.text, answer.param, answer.code);
      return response.set_content(make->whole(answer), "application/json");
    }
    const auto stream = std::make_shared<Stream>();
    chat->job.piece = [stream = stream.get()](const std::string& piece) {
      const std::lock_guard lock(stream->mutex);
      stream->pieces.push_back(piece);
      stream->news.notify_all();
    };
    stream->thread = std::thread([stream = stream.get(), run, place] {
      auto answer = run([&] { return stream->gone.load(); });
      const std::lock_guard lock(stream->mutex);
      stream->answer = std::move(answer);
      stream->news.notify_all();
    });
    // The status goes out with the first piece. So an error before it has its normal status.
    std::unique_lock lock(stream->mutex);
    while (!stream->news.wait_for(lock, std::chrono::milliseconds(20), [&] { return stream->answer || !stream->pieces.empty(); }))
      if (request.is_connection_closed()) return;
    if (const auto& answer = stream->answer; answer && answer->status != 200 && stream->pieces.empty())
      return fail(response, answer->status, answer->text, answer->param, answer->code);
    response.set_chunked_content_provider("text/event-stream", [stream, make](std::size_t, httplib::DataSink& sink) {
      std::unique_lock lock(stream->mutex);
      // Before each call the library looks if the app is still there.
      stream->news.wait_for(lock, std::chrono::milliseconds(50), [&] { return stream->answer || !stream->pieces.empty(); });
      std::string events;
      for (const auto& piece : std::exchange(stream->pieces, {})) events += make->piece(piece);
      const auto answer = stream->answer;
      lock.unlock();
      if (answer) events += answer->status == 200 ? make->end(*answer) : "data: " + error_json(answer->text, answer->param, answer->code) + "\n\n";
      if (!events.empty() && !sink.write(events.data(), events.size())) return false;
      if (answer) sink.done();
      return true;
    });
  });

  // The older service goes on until this one has loaded its models and done a job with each of them.
  bool later = false, speech = false;
  std::vector<std::shared_ptr<Engine>> tested;
  for (std::size_t i = 4; i + 1 < args.size(); i += 2) {
    const bool text = args[i + 1].starts_with("text:");
    const auto device = device_name(args[i + 1].substr(text ? 5 : 0));
    Answer answer;
    const auto model = models.hold(args[i], device, text, answer);
    while (model && model->device().empty() && model->failure().text.empty() && !exit_code(older)) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    // Else nobody could end this one while it waits, and it has the lock.
    if (exit_code(older)) throw std::runtime_error("The older service is gone.");
    Request job;
    bool processor = false;
    if (text) job.chat = R"({"stream":true,"max_tokens":1,"messages":[{"role":"user","content":"Hi"}]})";
    else job.pcm.resize(32'000);
    if (model && (answer = model->failure()).text.empty()) answer = models.run(args[i], device, job, [] { return false; });
    // The older one has ended its copy, so another program has the room now. That says nothing about this version.
    if (text && answer.code == "card_full") continue;
    // The older one keeps the model. The processor only tests the new program.
    if (answer.code == "card_full" || answer.code == "cuda_files") {
      later = processor = true;
      if (text) continue;
      answer = models.run(args[i], "cpu", job, [] { return false; });
    }
    if (answer.status != 200) throw std::runtime_error("The test job gave: " + answer.text);
    // The next load must not make room by ending a model we just tested.
    tested.push_back(model);
    speech = speech || (!text && !processor);
  }
  // Without a model of the older one there was no test. Then the first good job of an app counts.
  if (!tested.empty()) note_good_job(speech);
  // No room next to the old one, or the CUDA files are missing.
  if (later || (args.size() > 4 && tested.empty())) return try_later;
  tested.clear();

  if (const auto error = offer(self); !error.empty()) {
    report("{\"event\":\"error\",\"reason\":" + quote(error) + "}");
    return older ? try_later : 2;
  }
  const auto line = "{\"contract\":\"0.5\",\"version\":\"" + version + "\",\"url\":\"http://127.0.0.1:" + std::to_string(port) +
      "\",\"key\":\"" + key + "\",\"proof_key\":\"" + proof_key + "\",\"pid\":" + std::to_string(process_number()) + "}\n";
  write_address(line);
  std::thread end([&] {
    Upkeep upkeep{self, line, report, [&] { models.pause_texts(); }, [&](bool newer) { models.resume_texts(newer); }};
    // The apps find this version only now. Their models must not leave before they hold them again.
    models.renew();
    models.wait_until_unused(std::chrono::seconds(UNUSED_SECONDS), [&] {
      const auto state = models.state();
      if (state.speech_broke) {
        const std::lock_guard lock(marks_mutex);
        upkeep.put_back();
      }
      const bool idle = speech_jobs == 0 && text_jobs == 0;
      // The time of one model can be over while another app works, so its pauses count too.
      const auto pause = state.expired ? std::chrono::seconds(GRACE_SECONDS) : a_minute;
      const bool quiet = idle && std::chrono::steady_clock::now() >= last_job.load() + pause;
      replaced = replaced || upkeep.look(quiet, state.loaded, state.broken);
      // The driver of a card can fail when a program ends in the middle of its work, also of a load.
      return replaced && speech_jobs == 0 && text_jobs == 0 && !models.loads();
    }, [&] { return upkeep.waits; });
    server.stop();
  });
  server.listen_after_bind();
  end.join();
  return 0;
}

// `connect` starts it in the home folder, also the `connect` of an older version. An older service does it too.
int serve(const std::vector<std::string>& args) {
  // In a change the older service has the address, and it still writes into the log.
  if (args.size() == 2) {
    if (!take_address(std::filesystem::current_path())) return another_service;
    // `remove` can finish while this program still starts. It must not write new files then.
    if (!std::filesystem::exists(std::u8string(args[0].begin(), args[0].end()))) return 2;
    std::ofstream("log.txt");
    // After a crash the files of the text workers are still there.
    std::error_code ignored;
    for (const auto& entry : std::filesystem::directory_iterator("versions", ignored))
      if (entry.path().extension() == ".sock") std::filesystem::remove(entry, ignored);
  }
  std::ofstream log("log.txt", std::ios::app);
  try {
    const int code = serve(args, log);
    write(log, "{\"event\":\"end\",\"pid\":" + std::to_string(process_number()) + "}");
    return code;
  } catch (const std::exception& error) {
    write(log, "{\"event\":\"error\",\"reason\":" + quote(error.what()) + "}");
    return 2;
  }
}

// A worker checks the optional library once, outside the front. Keep the files open until it ends.
bool check_cuda(const std::filesystem::path& folder, std::vector<std::shared_ptr<void>>& files) try {
  if (std::filesystem::canonical(folder) != folder) return false;
  std::size_t count = 0;
  for (const auto& entry : std::filesystem::directory_iterator(folder)) {
    if (entry.symlink_status().type() != std::filesystem::file_type::regular || entry.hard_link_count() != 1) return false;
    ++count;
  }
  if (count != cuda_files.size()) return false;
  for (const auto& wanted : cuda_files) {
    const auto path = folder / wanted.name;
    const auto file = hold_file(path);
    if (!file || std::filesystem::file_size(path) != wanted.size || sha256_of(file.get()) != wanted.sha256) return false;
    files.push_back(file);
  }
  return true;
} catch (const std::filesystem::filesystem_error&) {
  return false;
}

int start(const std::vector<std::string>& args) try {
  if (args.size() == 1 || (args.size() == 2 && args[1] == "update")) {
    const bool window = args.size() == 1;
    if (window && !confirm_update()) return 0;
    try {
      const auto result = update(std::u8string(args[0].begin(), args[0].end()));
      if (window) show_update_result(result, false);
      else std::cout << result << std::endl;
      return 0;
    } catch (const std::exception& error) {
      const auto message = std::string("Update failed. No version was replaced. ") + error.what();
      if (window) show_update_result(message, true);
      else std::cerr << message << std::endl;
      return 2;
    }
  }
  if (args.size() == 2 && args[1] == "release-info") {
    const auto info = release({});
    std::cout << "{\"version\":" << quote(MODELKETTLE_VERSION) << ",\"feed\":" << quote(info.address) << ",\"key\":" << quote(info.key) << "}\n";
    return 0;
  }
  if (args.size() == 3 && args[1] == "cards") return print_cards(args[2]);
  const bool text = args.size() == 7 && args[1] == "text-worker";
  if (text || (args.size() == 6 && args[1] == "worker")) {
    std::vector<std::shared_ptr<void>> files;
    if (args[3].ends_with(cuda_folder) && !check_cuda(std::u8string(args[3].begin(), args[3].end()), files)) {
      binary_pipes();
      std::cout << "cuda_files\nerror The CUDA files are missing or wrong. Check versions/" << cuda_folder << "." << std::endl;
      return 1;
    }
    if (text) return run_text_worker(args[2], args[3], args[4], std::stoi(args[5]), args[6]);
    return run_worker(args[2], args[3], args[4], std::stoi(args[5]));
  }
  if (args.size() > 1 && args[1] == "serve") return serve(args);
  if (args.size() == 2 && args[1] == "connect") return connect(std::u8string(args[0].begin(), args[0].end()));
  if (args.size() == 2 && args[1] == "remove") return uninstall();
  if ((args.size() == 2 || (args.size() == 3 && args[2] == "off")) && args[1] == "updates") {
    std::cout << "Automatic updates are off. Run modelkettle update to update once." << std::endl;
    return 0;
  }
  throw std::invalid_argument("Usage: modelkettle connect | update | release-info | remove");
} catch (const std::exception& error) {
  std::cerr << error.what() << std::endl;
  return 2;
}
}

#ifdef _WIN32
int wmain(int, wchar_t**) {
  int count = 0;
  const auto list = CommandLineToArgvW(GetCommandLineW(), &count);
  std::vector<std::string> args;
  for (int i = 0; i < count; ++i) {
    std::string arg(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, list[i], -1, nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, list[i], -1, arg.data(), static_cast<int>(arg.size()), nullptr, nullptr);
    arg.pop_back();
    args.push_back(std::move(arg));
  }
  // The program can be started by its bare name. The worker needs its full path.
  std::wstring self(32'768, L'\0');
  self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
  args[0].assign(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, self.c_str(), -1, nullptr, 0, nullptr, nullptr)), '\0');
  WideCharToMultiByte(CP_UTF8, 0, self.c_str(), -1, args[0].data(), static_cast<int>(args[0].size()), nullptr, nullptr);
  args[0].pop_back();
  return start(args);
}
#else
int main(int argc, char** argv) { return start({argv, argv + argc}); }
#endif
