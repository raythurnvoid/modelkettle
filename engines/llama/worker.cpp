#include "worker.h"
#include "card.h"
#include "child.h"
#include "json.h"
#include "system.h"
#include <httplib.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;
using nlohmann::json;

namespace {
void say(const std::string& line) {
  static std::mutex mutex;
  const std::lock_guard lock(mutex);
  std::cout << line + '\n' << std::flush;
}

// Its text goes to the app and the log, so it has no path.
struct Failure : std::runtime_error {
  Failure(std::string code, const std::string& text) : runtime_error(text), code(std::move(code)) {}
  std::string code;
};

// llama-server reads many settings from the environment and from files in APPDATA and PROGRAMDATA. One of them writes the
// prompts into a file. So its environment has only these.
void clean_environment(const std::string& card) {
  auto cache = environment("CUDA_CACHE_PATH");
  if (const auto data = environment("APPDATA"); cache.empty() && !data.empty()) cache = data / "NVIDIA/ComputeCache";
  std::vector<std::wstring> names;
  const auto all = GetEnvironmentStringsW();
  for (auto at = all; *at; at += std::wcslen(at) + 1)
    if (const auto end = std::wcschr(at + 1, L'=')) names.emplace_back(at, end);
  FreeEnvironmentStringsW(all);
  for (const auto& name : names) {
    const std::vector<const wchar_t*> kept{L"SystemRoot", L"TEMP", L"GGML_VK_DISABLE_COOPMAT2", L"GGML_VK_DISABLE_HOST_VISIBLE_VIDMEM"};
    if (std::none_of(kept.begin(), kept.end(), [&](const auto* one) { return _wcsicmp(name.c_str(), one) == 0; })) SetEnvironmentVariableW(name.c_str(), nullptr);
  }
  const auto path = [](const std::string& text) { return std::filesystem::path(std::u8string(text.begin(), text.end())); };
  // The place where the driver keeps the programs that it has built. Else each start builds them again.
  if (!cache.empty()) SetEnvironmentVariableW(L"CUDA_CACHE_PATH", cache.make_preferred().c_str());
  if (card.empty()) return;
  SetEnvironmentVariableW(L"PATH", path(card).make_preferred().c_str());
  SetEnvironmentVariableW(L"GGML_BACKEND_PATH", (path(card) / (card.ends_with("vulkan") ? "ggml-vulkan.dll" : "ggml-cuda.dll")).make_preferred().c_str());
}

// All that a program prints.
std::string output_of(const std::vector<std::string>& command) {
  Process process(command, true);
  std::string all;
  char buffer[1 << 12];
  for (std::size_t size; (size = process.read(buffer, sizeof(buffer)));) all.append(buffer, size);
  return all;
}

// Why llama.cpp could not use the file, from its last line that has an error. Without the path of the file.
[[noreturn]] void refuse(const std::string& output) {
  std::string reason, line;
  bool full = false;
  for (std::istringstream lines(output); std::getline(lines, line);) {
    for (const auto text : {"unable to allocate", "failed to allocate", "out of memory", "OutOfDeviceMemory"}) full = full || line.find(text) != std::string::npos;
    static const std::string start = "error loading model: ";
    if (const auto at = line.find(start); at != std::string::npos) reason = line.substr(at + start.size());
  }
  while (!reason.empty() && static_cast<unsigned char>(reason.back()) < ' ') reason.pop_back();
  if (reason.find_first_of("/\\") != std::string::npos) reason.clear();
  if (full) throw Failure("card_full", "The memory was full while the model was loading.");
  throw std::runtime_error("The text engine cannot load this model" + (reason.empty() ? "." : ": " + reason.substr(0, 200)));
}

// The card with the most free memory.
Card find_card(const std::string& self, const std::string& folder) {
  Card best;
  std::istringstream lines(output_of({self, "cards", folder}));
  for (std::string line; std::getline(lines, line);) {
    std::istringstream part(line);
    std::string kind, name, pci;
    std::uint64_t free = 0;
    if (std::getline(part, kind, '\t') && kind == "card" && std::getline(part, name, '\t') && std::getline(part, pci, '\t') && part >> free && (best.name.empty() || free > best.free))
      best = {name, pci, free};
  }
  if (best.name.empty()) throw Failure("no_card", "No graphics card found.");
  return best;
}

void check_room(std::uint64_t free, std::uint64_t need, int room) {
  if (free >= need + (static_cast<std::uint64_t>(room) << 20)) return;
  throw Failure("card_full", "The card has only " + std::to_string(free >> 20) + " MiB of free memory. " +
      (need ? "This model needs " + std::to_string(need >> 20) + " MiB, and " : "") + std::to_string(room) + " MiB must stay free for speech.");
}

struct Server {
  Process process;
  std::string socket, key;
  std::atomic<bool> ready = false;
  std::mutex mutex;
  std::string output;  // until it is ready. After that it could have text of a job, and is thrown away
  std::atomic<bool> ended = false;

  Server(const std::vector<std::string>& command, std::string socket, std::string key) : process(command, true), socket(std::move(socket)), key(std::move(key)) {
    std::thread([this] {
      char buffer[1 << 12];
      for (std::size_t size; (size = process.read(buffer, sizeof(buffer)));) {
        const std::lock_guard lock(mutex);
        if (!ready) output.append(buffer, size);
        if (output.size() > 1 << 20) output.erase(0, 1 << 19);
      }
      ended = true;
      // A job that ran gets its error from the front.
      if (ready) std::_Exit(1);
    }).detach();
  }
  std::unique_ptr<httplib::Client> client() {
    auto client = std::make_unique<httplib::Client>(socket, 80);
    client->set_address_family(AF_UNIX);
    // The front has the limits.
    client->set_read_timeout(24h);
    client->set_default_headers({{"Authorization", "Bearer " + key}});
    return client;
  }
};

struct Job {
  std::string id;
  std::unique_ptr<httplib::Client> client;
  std::atomic<bool> over = false;
  // Only the first end counts.
  void end(const std::string& line) {
    if (!over.exchange(true)) say(line);
  }
};

void run(const std::shared_ptr<Job>& job, const std::string& body) {
  int status = 0;
  std::string rest, text, thoughts, reason;
  json usage, error;
  auto told = std::chrono::steady_clock::now();
  httplib::Request request;
  request.method = "POST";
  request.path = "/v1/chat/completions";
  request.body = body;
  request.set_header("Content-Type", "application/json");
  request.response_handler = [&](const httplib::Response& response) {
    status = response.status;
    return true;
  };
  request.content_receiver = [&](const char* data, std::size_t size, std::size_t, std::size_t) {
    if (job->over) return false;
    rest.append(data, size);
    if (status != 200) return true;
    for (std::size_t end; (end = rest.find('\n')) != std::string::npos; rest.erase(0, end + 1)) {
      if (!rest.starts_with("data: {")) continue;
      const auto event = json::parse(rest.begin() + 6, rest.begin() + static_cast<std::ptrdiff_t>(end), nullptr, false);
      if (event.is_discarded()) continue;
      if (event.contains("error")) error = event["error"];
      if (event.contains("usage") && event["usage"].is_object()) usage = event["usage"];
      if (const auto now = std::chrono::steady_clock::now(); now >= told + 1s) {
        told = now;
        say("alive " + job->id);
      }
      if (!event.contains("choices") || event["choices"].empty()) continue;
      const auto& choice = event["choices"][0];
      if (choice.contains("finish_reason") && choice["finish_reason"].is_string()) reason = choice["finish_reason"];
      if (!choice.contains("delta")) continue;
      for (const auto& [name, all] : {std::pair{"reasoning_content", &thoughts}, std::pair{"content", &text}}) {
        const auto piece = choice["delta"].find(name);
        if (piece == choice["delta"].end() || !piece->is_string() || piece->get_ref<const std::string&>().empty()) continue;
        *all += piece->get_ref<const std::string&>();
        if (!job->over) say("piece " + job->id + ' ' + json{{name, *piece}}.dump());
      }
    }
    return true;
  };
  httplib::Response response;
  auto lost = httplib::Error::Success;
  const bool sent = job->client->send(request, response, lost);
  if (job->over) return;
  if (sent && status != 200) {
    const auto answer = json::parse(rest, nullptr, false);
    error = answer.is_object() && answer.contains("error") ? answer["error"] : json{{"message", "The model gave no answer."}};
  }
  if (!error.is_null()) {
    auto message = error.value("message", "The model gave no answer.");
    std::replace_if(message.begin(), message.end(), [](unsigned char c) { return c < ' '; }, ' ');
    const bool full = error.value("type", "") == "exceed_context_size_error";
    return job->end("error " + job->id + ' ' + (status == 400 ? full ? "400 messages context_full " : "400 - - " : "500 - - ") +
        (full ? "The messages do not fit into the context of 8,192 tokens." : message));
  }
  if (!sent || reason.empty()) {
    // When llama-server has ended, this program ends now too.
    std::this_thread::sleep_for(1s);
    return job->end("error " + job->id + " 500 - - The model gave no answer.");
  }
  json message{{"role", "assistant"}, {"content", text}}, counts;
  if (!thoughts.empty()) message["reasoning_content"] = thoughts;
  for (const auto name : {"prompt_tokens", "completion_tokens", "total_tokens"}) counts[name] = usage.value(name, 0);
  job->end("done " + job->id + ' ' + json{{"message", message}, {"finish_reason", reason}, {"usage", counts}}.dump());
}
}

int print_cards(const std::string& folder) {
  prepare_process(folder);
  for (const auto& card : list_cards(folder)) std::cout << "card\t" << card.name << '\t' << card.pci << '\t' << card.free << std::endl;
  std::cout.flush();
  // No clean up: a broken card library can wait forever there.
  std::_Exit(0);
}

int run_text_worker(const std::string& model, const std::string& card, const std::string& programs, int threads,
                    const std::string& socket, int room) try {
  const auto begun = std::chrono::steady_clock::now();
  binary_pipes();
  prepare_process({});
  clean_environment(card);
  const auto key = random_hex(32);
  SetEnvironmentVariableA("LLAMA_API_KEY", key.c_str());
  const std::vector<std::string> size{"--ctx-size", "16384", "--parallel", "2", "--batch-size", "512"};
  Card place{"none", "", 0};
  if (!card.empty()) {
    wchar_t self[32'768];
    GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
    const auto name = std::filesystem::path(self).u8string();
    place = find_card({name.begin(), name.end()}, card);
    // It loads nothing. Prints for each device: <name> <MiB of the model> <of the context> <of the work>.
    std::vector<std::string> command{programs + "/llama-fit-params.exe", "-m", model, "--device", place.name, "-ngl", "99", "--fit-print", "on"};
    command.insert(command.end(), size.begin(), size.end());
    const auto output = output_of(command);
    std::uint64_t need = 0;
    std::istringstream lines(output);
    for (std::string line; std::getline(lines, line);) {
      std::istringstream part(line);
      std::string device;
      std::uint64_t weights = 0, context = 0;
      // Its number for the work is much too high. The look after the load finds a model that needs more.
      if (part >> device >> weights >> context && device == place.name) need = weights + context + 256;
    }
    if (!need) refuse(output);
    check_room(place.free, need << 20, room);
  }
  // Two places for prompts: a job that has to begin at once does not wait for the end of a stopped one.
  std::vector<std::string> command{programs + "/llama-server.exe", "-m", model, "--host", socket, "--device", place.name, "-ngl", card.empty() ? "0" : "99", "--fit", "off",
      "--cache-ram", "1024", "--spec-type", "ngram-cache", "--jinja", "--no-webui", "--threads", std::to_string(threads)};
  command.insert(command.end(), size.begin(), size.end());
  std::error_code ignored;
  std::filesystem::remove(socket, ignored);
  auto& server = *new Server(command, socket, key);
  for (;; std::this_thread::sleep_for(20ms)) {
    if (server.ended) refuse(server.output);
    const auto client = server.client();
    if (const auto answer = client->Get("/health"); answer && answer->status == 200) break;
  }
  // The first job prepares the card, so it must not be a real one.
  {
    const auto client = server.client();
    const auto answer = client->Post("/v1/chat/completions", R"({"messages":[{"role":"user","content":"Hi"}],"max_tokens":1})", "application/json");
    if (server.ended) refuse(server.output);
    if (!answer || answer->status != 200) throw std::runtime_error("The text engine loaded this model but cannot work with it.");
  }
  if (const auto free = nvidia_free(place.pci)) check_room(*free, 0, room);
  {
    const std::lock_guard lock(server.mutex);
    server.ready = true;
    server.output.clear();
  }
  if (server.ended) throw std::runtime_error("The text engine ended.");
  say(std::string("ready {\"device\":\"") + (card.empty() ? "CPU" : card.ends_with("vulkan") ? "Vulkan" : "CUDA") + "\",\"loadMs\":" +
      std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begun).count()) + "}");

  std::shared_ptr<Job> job;
  for (std::string line; std::getline(std::cin, line);) {
    std::istringstream input(line);
    std::string kind, id;
    std::size_t bytes = 0;
    input >> kind >> id >> bytes;
    if (kind == "stop") {
      if (!job || job->id != id || job->over) continue;
      job->end("stopped " + id);
      // This closes the connection, and llama-server stops the job.
      job->client->stop();
      continue;
    }
    std::string body(bytes, '\0');
    if (kind != "chat" || !input || !std::cin.read(body.data(), static_cast<std::streamsize>(bytes))) break;
    job = std::make_shared<Job>();
    job->id = id;
    job->client = server.client();
    std::thread([job, body = std::move(body)] {
      try {
        run(job, body);
      } catch (const std::exception&) {
        // The reason could have text of the job.
        job->end("error " + job->id + " 500 - - The answer of the model could not be read.");
      }
    }).detach();
  }
  // The program that started this one is gone.
  std::_Exit(0);
} catch (const std::exception& error) {
  const auto failure = dynamic_cast<const Failure*>(&error);
  say((failure ? failure->code + '\n' : "") + "error " + error.what());
  // This ends llama-server too.
  std::_Exit(1);
}
