// modelkettle connect finds or starts the shared service. See docs/contract.md.
#include "connect.h"
#include "engine.h"
#include "json.h"
#include "system.h"
#include "worker.h"
#include <httplib.h>
#include <algorithm>
#include <cctype>
#include <ctime>
#include <fstream>
#include <iostream>
#include <mutex>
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

void fail(httplib::Response& response, int status, const std::string& message) {
  response.status = status;
  response.set_content("{\"error\":{\"message\":" + quote(message) + "}}", "application/json");
}

// One line of JSON for each start, failure and end, in log.txt. Never sound, text or the name of an app.
class Log {
 public:
  explicit Log(const std::filesystem::path& home) : file_(home / "log.txt") {}
  void write(const std::string& event) {
    const std::lock_guard lock(mutex_);
    const auto now = std::time(nullptr);
    char at[32];
    std::strftime(at, sizeof(at), "%FT%TZ", std::gmtime(&now));
    file_ << "{\"at\":\"" << at << "\"," << event.substr(1) << std::endl;
  }

 private:
  std::mutex mutex_;
  std::ofstream file_;
};

void set_environment(const char* name, const char* value) {
#ifdef _WIN32
  _putenv_s(name, value);
#else
  setenv(name, value, 1);
#endif
}

void serve(const std::string& program, ServiceFile& address, Log& log) {
  // Until models have full names: the file comes from the first app.
  const auto model = environment("MODELKETTLE_MODEL");
  const auto text = [](const std::filesystem::path& path) {
    const auto name = path.u8string();
    return std::string(name.begin(), name.end());
  };
  const auto name = text(std::filesystem::path(std::u8string(model.begin(), model.end())).filename());
  if (name.empty()) throw std::invalid_argument("MODELKETTLE_MODEL is not set.");

  httplib::Server server;
  server.set_payload_max_length(2 << 20);
  server.set_tcp_nodelay(true);
#ifdef _WIN32
  // Else another program can open the same port, and get the sound.
  bool alone = false;
  server.set_socket_options([&](socket_t socket) { alone = httplib::set_socket_opt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1); });
#else
  const bool alone = true;
  server.set_socket_options([](socket_t) {});
#endif
  const int port = server.bind_to_any_port("127.0.0.1");
  if (port < 0 || !alone) throw std::runtime_error("The port could not be opened.");

  // The workers get these. For its own matrix programs the NVIDIA driver keeps up to 600 MiB more. They are not faster here.
  set_environment("GGML_VK_DISABLE_COOPMAT2", "1");
  // On a nearly full card Windows can put the model into slow memory. This makes it rare.
  set_environment("GGML_VK_DISABLE_HOST_VISIBLE_VIDMEM", "1");
  const auto folder = std::filesystem::path(std::u8string(program.begin(), program.end())).parent_path();
  std::vector<std::vector<std::string>> workers;
  if (std::filesystem::exists(folder / "vulkan")) workers.push_back({program, "worker", model, text(folder / "vulkan"), text(folder), "4"});
  workers.push_back({program, "worker", model, "", text(folder), "4"});
  Engine engine(workers, [&](const std::string& event) { log.write(event); });

  const auto key = random_hex(32), proof_key = random_hex(32), bearer = "Bearer " + key;
  server.set_pre_routing_handler([&](const httplib::Request& request, httplib::Response& response) {
    if (request.path == "/v1/service" || request.get_header_value("Authorization") == bearer) return httplib::Server::HandlerResponse::Unhandled;
    fail(response, 401, "The key is missing or wrong.");
    return httplib::Server::HandlerResponse::Handled;
  });
  // The library refuses some requests by itself, for example one with more than 2 MiB. Its answer is empty.
  server.set_error_handler([](const httplib::Request&, httplib::Response& response) {
    if (response.body.empty()) fail(response, response.status, "The request is not valid or too large.");
  });
  // Without the key: an app asks this before it sends the key.
  server.Get("/v1/service", [&](const httplib::Request& request, httplib::Response& response) {
    response.set_content(proof(proof_key, request.get_param_value("nonce")), "application/json");
  });
  server.Post("/v1/audio/transcriptions", [&](const httplib::Request& request, httplib::Response& response) {
    const auto field = [&](const char* name, const char* other) {
      const auto value = request.form.get_field(name);
      return value.empty() ? std::string(other) : value;
    };
    const auto format = field("response_format", "json"), priority = field("priority", "interactive"), model = field("model", "");
    Request job;
    job.mode = field("transcript_mode", "verbatim");
    job.language = field("language", "auto");
    if (format != "json" && format != "verbose_json") return fail(response, 400, "response_format must be json or verbose_json.");
    if (model != name) return fail(response, 400, "The model must be " + name + ".");
    if (priority == "live") job.priority = Priority::live;
    else if (priority == "background") job.priority = Priority::background;
    else if (priority != "interactive") return fail(response, 400, "priority must be live, interactive or background.");
    if (job.mode != "verbatim" && job.mode != "clean") return fail(response, 400, "transcript_mode must be verbatim or clean.");
    if (!std::all_of(job.language.begin(), job.language.end(), [](unsigned char c) { return std::isalpha(c) || c == '-'; }))
      return fail(response, 400, "The language is not valid.");
    try {
      job.pcm = read_wav(request.form.get_file("file").content);
    } catch (const std::invalid_argument& error) {
      return fail(response, 400, error.what());
    }
    const auto seconds = static_cast<double>(job.pcm.size()) / 32'000;
    if (seconds > 30) return fail(response, 413, "The audio is longer than 30 seconds.");
    const auto language = job.language;
    const auto answer = engine.run(std::move(job), request.is_connection_closed);
    if (answer.status != 200) return fail(response, answer.status, answer.text);
    auto device = answer.device == "MTL" ? "metal" : answer.device;
    std::transform(device.begin(), device.end(), device.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    char duration[32];
    std::snprintf(duration, sizeof(duration), "%.3f", seconds);
    response.set_content("{\"text\":" + answer.text + ",\"language\":" + quote(language) + ",\"duration\":" + duration +
        (format == "json" ? "" : ",\"words\":" + answer.words) + ",\"service\":{\"device\":" + quote(device) +
        ",\"wait_ms\":" + std::to_string(answer.waited.count()) + ",\"run_ms\":" + std::to_string(answer.ran.count()) + "}}", "application/json");
  });

  address.write("{\"contract\":\"0.1\",\"version\":\"" MODELKETTLE_VERSION "\",\"url\":\"http://127.0.0.1:" + std::to_string(port) +
      "\",\"key\":\"" + key + "\",\"proof_key\":\"" + proof_key + "\"}\n");
  std::thread end([&] {
    engine.wait_until_unused(std::chrono::seconds(UNUSED_SECONDS));
    server.stop();
  });
  server.listen_after_bind();
  end.join();
}

int serve(const std::string& program) {
  const auto home = home_folder();
  ServiceFile address(home);
  if (!address.held()) return another_service;
  Log log(home);
  log.write("{\"event\":\"start\",\"version\":\"" MODELKETTLE_VERSION "\",\"pid\":" + std::to_string(process_number()) + "}");
  try {
    serve(program, address, log);
  } catch (const std::exception& error) {
    log.write("{\"event\":\"error\",\"reason\":" + quote(error.what()) + "}");
    return 2;
  }
  log.write("{\"event\":\"end\"}");
  return 0;
}

int start(const std::vector<std::string>& args) try {
  if (args.size() == 6 && args[1] == "worker") return run_worker(args[2], args[3], args[4], std::stoi(args[5]));
  if (args.size() == 2 && args[1] == "serve") return serve(args[0]);
  if (args.size() == 2 && args[1] == "connect") return connect(args[0]);
  throw std::invalid_argument("Usage: modelkettle connect");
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
