#include "chat.h"
#include "json.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <ctime>
#include <utility>

using nlohmann::json;

namespace {
void check(bool right, const char* param, const char* reason) {
  if (!right) throw Wrong{param, reason};
}
bool only(const json& value, std::initializer_list<const char*> known) {
  for (const auto& [name, one] : value.items())
    if (std::none_of(known.begin(), known.end(), [&, &name = name](const char* other) { return name == other; })) return false;
  return true;
}
}

std::optional<Wrong> read_chat(const std::string& body, Chat& chat) try {
  const auto request = json::parse(body, nullptr, false);
  check(request.is_object(), "", "Send a JSON object.");
  // What llama-server gets. It changes some wrong values in silence, so all of them are checked here.
  json out{{"stream", true}, {"stream_options", {{"include_usage", true}}}, {"return_progress", true}};
  for (const auto& [name, value] : request.items()) {
    const auto* param = name.c_str();
    const auto number = [&](double most) { check(value.is_number() && value >= 0 && value <= most, param, "This number is not allowed."); };
    const auto whole = [&](std::int64_t least) { check(value.is_number_integer() && value >= least && value <= 2'000'000'000, param, "This number is not allowed."); };
    if (name == "model" || name == "device") {
      check(value.is_string(), param, "It must be a text.");
      (name == "model" ? chat.model : chat.device) = value;
      continue;
    }
    if (name == "priority") {
      check(value == "live" || value == "interactive" || value == "background", param, "It must be live, interactive or background.");
      chat.job.priority = value == "live" ? Priority::live : value == "background" ? Priority::background : Priority::interactive;
      continue;
    }
    if (name == "stream") {
      check(value.is_boolean(), param, "It must be true or false.");
      chat.stream = value;
      continue;
    }
    if (name == "reasoning_effort") {
      check(value == "none", param, "Only none.");
      out["chat_template_kwargs"] = {{"enable_thinking", false}};
      out["reasoning_budget_tokens"] = 0;
      continue;
    }
    if (name == "messages") {
      check(value.is_array() && !value.empty(), param, "It must be a list with a message.");
      for (const auto& message : value)
        check(message.is_object() && only(message, {"role", "content"}) && message.value("content", json()).is_string() &&
              message.contains("role") && (message["role"] == "system" || message["role"] == "user" || message["role"] == "assistant"),
              param, "Each message has a role (system, user or assistant) and a content, which is a text.");
    } else if (name == "max_tokens") {
      whole(1);
    } else if (name == "seed" || name == "top_k") {
      whole(0);
    } else if (name == "temperature") {
      number(2);
    } else if (name == "top_p" || name == "min_p") {
      number(1);
    } else if (name == "stop") {
      const auto list = value.is_array() ? value : json::array({value});
      check(!list.empty() && list.size() <= 4 && std::all_of(list.begin(), list.end(), [](const auto& one) { return one.is_string() && !one.empty() && one != ""; }), param,
            "It must be a text, or up to 4 of them.");
    } else if (name == "response_format") {
      check(value.is_object() && only(value, {"type", "json_schema"}), param, "It must have a type.");
      const auto type = value.value("type", json());
      const auto form = value.value("json_schema", json());
      check(type == "json_schema" ? form.is_object() && only(form, {"name", "strict", "schema"}) && form.value("schema", json()).is_object()
                                  : (type == "text" || type == "json_object") && form.is_null(), param,
            "It must be text, json_object, or json_schema with a schema.");
    } else {
      check(false, param, "This version does not know this field.");
    }
    out[name] = value;
  }
  check(!chat.model.empty(), "model", "The model must be owner/repo@commit/file#sha256:hash.");
  check(out.contains("messages"), "messages", "It must be a list with a message.");
  chat.job.chat = out.dump();
  return {};
} catch (const Wrong& wrong) {
  return wrong;
}

namespace {
std::atomic<int> count = 0;
std::string service(const Answer& answer) {
  return "\"service\":{\"device\":" + quote(answer.device) + ",\"run_ms\":" + std::to_string(answer.ran.count()) + '}';
}
}

ChatAnswer::ChatAnswer(std::string model) : model_(std::move(model)), id_("job-" + std::to_string(++count)), created_(std::time(nullptr)) {}

// The worker gives `message`, `finish_reason` and `usage` as one JSON object.
std::string ChatAnswer::whole(const Answer& answer) const {
  const auto done = json::parse(answer.text);
  return "{\"id\":" + quote(id_) + ",\"object\":\"chat.completion\",\"created\":" + std::to_string(created_) + ",\"model\":" + quote(model_) +
      ",\"choices\":[{\"index\":0,\"message\":" + done["message"].dump() + ",\"finish_reason\":" + done["finish_reason"].dump() + "}],\"usage\":" +
      done["usage"].dump() + ',' + service(answer) + '}';
}

std::string ChatAnswer::event(const std::string& choice, const std::string& rest) const {
  return "data: {\"id\":" + quote(id_) + ",\"object\":\"chat.completion.chunk\",\"created\":" + std::to_string(created_) + ",\"model\":" + quote(model_) +
      ",\"choices\":[{\"index\":0," + choice + "}]" + rest + "}\n\n";
}

std::string ChatAnswer::piece(const std::string& delta) {
  // The first one also has the role, as in the OpenAI route.
  const bool first = !std::exchange(begun_, true);
  return event("\"delta\":" + (first ? "{\"role\":\"assistant\"," + delta.substr(1) : delta) + ",\"finish_reason\":null", {});
}

std::string ChatAnswer::end(const Answer& answer) const {
  const auto done = json::parse(answer.text);
  return event("\"delta\":{},\"finish_reason\":" + done["finish_reason"].dump(), ",\"usage\":" + done["usage"].dump() + ',' + service(answer)) + "data: [DONE]\n\n";
}
