// A local speech server for one model. See README.md.
#include "engine.h"
#include "json.h"
#include "worker.h"
#include <httplib.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
struct Options {
  std::string model, processor;
  std::vector<std::string> cards;
  int port = 0, threads = 4;
};

Options read_options(const std::vector<std::string>& args) {
  Options options;
  const auto folder = std::filesystem::path(std::u8string(args.at(0).begin(), args.at(0).end())).parent_path().u8string();
  options.processor.assign(folder.begin(), folder.end());
  for (std::size_t i = 1; i + 1 < args.size(); i += 2) {
    const auto& value = args[i + 1];
    if (args[i] == "--model") options.model = value;
    else if (args[i] == "--card") options.cards.push_back(value);
    else if (args[i] == "--processor") options.processor = value;
    else if (args[i] == "--port") options.port = std::stoi(value);
    else if (args[i] == "--threads") options.threads = std::stoi(value);
    else throw std::invalid_argument("Unknown option " + args[i]);
  }
  if (args.size() % 2 == 0 || options.model.empty())
    throw std::invalid_argument("Usage: speech-engine --model <file> [--card <folder>]... [--processor <folder>] [--threads <n>] [--port <n>]");
  return options;
}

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

int serve(const std::vector<std::string>& args) {
  const auto options = read_options(args);
  const char* key = std::getenv("SPEECH_ENGINE_KEY");
  if (!key || std::strlen(key) < 16) throw std::invalid_argument("Set SPEECH_ENGINE_KEY to a secret of 16 characters or more.");
  const auto bearer = std::string("Bearer ") + key;
  const auto file = std::filesystem::path(std::u8string(options.model.begin(), options.model.end())).filename().u8string();
  const std::string name(file.begin(), file.end());

  httplib::Server server;
  server.set_payload_max_length(25 << 20);
  server.set_tcp_nodelay(true);
  const int port = options.port ? (server.bind_to_port("127.0.0.1", options.port) ? options.port : -1) : server.bind_to_any_port("127.0.0.1");
  if (port < 0) throw std::runtime_error("The port could not be opened.");
  std::cout << "{\"event\":\"listening\",\"port\":" << port << "}" << std::endl;

  // The workers get this. For its own matrix programs the NVIDIA driver keeps up to 600 MiB more. They are not faster here.
#ifdef _WIN32
  _putenv_s("GGML_VK_DISABLE_COOPMAT2", "1");
#else
  setenv("GGML_VK_DISABLE_COOPMAT2", "1", 1);
#endif
  std::vector<std::vector<std::string>> workers;
  auto places = options.cards;
  places.push_back("");  // the processor
  for (const auto& card : places)
    workers.push_back({args.at(0), "worker", options.model, card, options.processor, std::to_string(options.threads)});
  Engine engine(workers, [](const std::string& line) { std::cout << line << std::endl; });

  server.set_pre_routing_handler([&](const httplib::Request& request, httplib::Response& response) {
    if (request.get_header_value("Authorization") == bearer) return httplib::Server::HandlerResponse::Unhandled;
    fail(response, 401, "The key is missing or wrong.");
    return httplib::Server::HandlerResponse::Handled;
  });
  server.Get("/health", [&](const httplib::Request&, httplib::Response& response) {
    response.set_content("{\"model\":" + quote(name) + ",\"device\":" + engine.device() + "}", "application/json");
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
    response.set_header("X-Speech-Device", answer.device);
    if (format == "json") return response.set_content("{\"text\":" + answer.text + "}", "application/json");
    char duration[32];
    std::snprintf(duration, sizeof(duration), "%.3f", seconds);
    response.set_content("{\"task\":\"transcribe\",\"language\":" + quote(language) + ",\"duration\":" + duration +
          ",\"text\":" + answer.text + ",\"words\":" + answer.words + "}", "application/json");
  });

  // This program lives as long as the one that started it.
  std::thread([&] {
    while (std::cin.get() != std::char_traits<char>::eof()) {}
    server.stop();
  }).detach();
  server.listen_after_bind();
  return 0;
}

int start(const std::vector<std::string>& args) try {
  if (args.size() == 6 && args[1] == "worker") return run_worker(args[2], args[3], args[4], std::stoi(args[5]));
  return serve(args);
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
