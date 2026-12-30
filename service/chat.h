#pragma once
#include "engine.h"
#include <optional>
#include <string>

// POST /v1/chat/completions: the request of an app, and its answers (docs/contract.md, part 9).
struct Chat {
  std::string model, device = "gpu";
  bool stream = false;
  Request job;
};
// The wrong field, and why. Nothing when the request is right.
struct Wrong {
  std::string param, reason;
};
std::optional<Wrong> read_chat(const std::string& body, Chat& chat);

// The answers for one job.
class ChatAnswer {
 public:
  explicit ChatAnswer(std::string model);
  // The whole answer.
  std::string whole(const Answer& answer) const;
  // One event of a stream, for a piece of the text or for the end.
  std::string piece(const std::string& delta);
  std::string end(const Answer& answer) const;

 private:
  std::string event(const std::string& choice, const std::string& rest) const;
  const std::string model_, id_;
  const long long created_;
  bool begun_ = false;
};
