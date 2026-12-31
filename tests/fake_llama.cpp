// It takes the place of llama-server.exe and llama-fit-params.exe. The model file "big..." needs more memory, "bad..." does not
// load, "deaf..." never listens, "late..." needs 2 s to load, and "wrong..." loads but does no job.
// The last message tells the fake server what to do: "slow" writes for 3 s, "read" reads for 3 s first, "crash" ends it, "hang" gives
// no answer, "settings" tells its environment and its arguments, "running" tells how many other jobs run, "think" has thoughts,
// "cut" ends at the limit, "long" does not fit, "half" loses the connection in the middle, "body" gives back the request. Else it says the message again.
#include <httplib.h>
#include <nlohmann/json.hpp>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <thread>

using namespace std::chrono_literals;
using nlohmann::json;

int main(int count, char** all) {
  const std::vector<std::string> args(all + 1, all + count);
  const auto value = [&](const std::string& name) {
    const auto at = std::find(args.begin(), args.end(), name);
    return at == args.end() ? std::string() : *(at + 1);
  };
  const auto model = std::filesystem::path(value("-m")).filename().string();
  if (std::filesystem::path(all[0]).stem() == "llama-fit-params") {
    if (model.starts_with("bad")) {
      std::cerr << "0.00.1 E llama_model_load: error loading model: missing tensor 'a'\n0.00.1 E load: failed to load model '" << value("-m") << "'\n";
      return 1;
    }
    std::cout << "Host 10 0 30\n" << value("--device") << (model.starts_with("big") ? " 5000" : " 1000") << " 100 500\n";
    return 0;
  }
  if (model.starts_with("deaf")) std::this_thread::sleep_for(60s);
  if (model.starts_with("late")) std::this_thread::sleep_for(2s);
  if (model.starts_with("bad")) {
    std::cerr << "0.00.1 E llama_model_load: error loading model: missing tensor 'a'\n";
    return 1;
  }
  const std::string key = std::getenv("LLAMA_API_KEY");
  static std::atomic<int> running = 0;
  httplib::Server server;
  server.set_address_family(AF_UNIX);
  server.Get("/health", [](const auto&, auto& response) { response.set_content("{}", "application/json"); });
  server.Post("/v1/chat/completions", [&](const httplib::Request& request, httplib::Response& response) {
    const auto fail = [&](int status, const char* type, const char* text) {
      response.status = status;
      response.set_content(json{{"error", {{"code", status}, {"type", type}, {"message", text}}}}.dump(), "application/json");
    };
    if (request.get_header_value("Authorization") != "Bearer " + key) return fail(401, "authentication_error", "Invalid API Key");
    const auto body = json::parse(request.body);
    const std::string text = body["messages"].back()["content"];
    if (model.starts_with("wrong")) return fail(500, "server_error", "It is broken.");
    if (text == "long") return fail(400, "exceed_context_size_error", "request (9000 tokens) exceeds the available context size (8192 tokens)");
    if (text == "crash") std::_Exit(1);
    std::string answer = "You said: " + text;
    if (text == "settings") {
      answer.clear();
      const auto names = GetEnvironmentStringsA();
      for (auto at = names; *at; at += std::strlen(at) + 1) answer += std::string(at) + '\n';
      for (const auto& arg : args) answer += arg + '\n';
      for (std::size_t at; (at = answer.find(key)) != std::string::npos;) answer.replace(at, key.size(), "<key>");
    }
    if (text == "running") answer = std::to_string(running.load());
    if (text == "body") answer = request.body;
    response.set_chunked_content_provider("text/event-stream", [=, place = std::shared_ptr<void>(&running, [](void*) { --running; }), step = 0](std::size_t, httplib::DataSink& sink) mutable {
      const auto send = [&](const json& choices, json more = json::object()) {
        more["choices"] = choices;
        const auto line = "data: " + more.dump() + "\n\n";
        return sink.write(line.data(), line.size());
      };
      const auto choice = [](const json& delta, const json& reason) { return json::array({json{{"index", 0}, {"finish_reason", reason}, {"delta", delta}}}); };
      const auto piece = [&](const char* name, const std::string& part) { return send(choice(json{{name, part}}, nullptr)); };
      if (!step++) return send(choice(json{{"role", "assistant"}, {"content", nullptr}}, nullptr));
      if (text == "hang") return std::this_thread::sleep_for(100ms), true;
      if (text == "read" && step < 32) return std::this_thread::sleep_for(100ms), send(json::array(), json{{"prompt_progress", json{{"processed", step}}}});
      if (text == "slow" && step < 32) return std::this_thread::sleep_for(100ms), piece("content", "word ");
      if (text == "fast" && step < 4000) return std::this_thread::sleep_for(1ms), piece("content", "word ");
      if (text == "half") return piece("content", "half"), std::this_thread::sleep_for(300ms), false;
      if (text == "think") piece("reasoning_content", "hm");
      // In two pieces.
      const auto half = answer.size() / 2;
      piece("content", answer.substr(0, half));
      piece("content", answer.substr(half));
      send(choice(json::object(), text == "cut" ? "length" : "stop"));
      send(json::array(), json{{"usage", json{{"prompt_tokens", 7}, {"completion_tokens", 2}, {"total_tokens", 9}, {"prompt_tokens_details", json{{"cached_tokens", 5}}}}}});
      sink.write("data: [DONE]\n\n", 14);
      sink.done();
      return true;
    });
    ++running;
  });
  return server.listen(value("--host"), 80) ? 0 : 1;
}
