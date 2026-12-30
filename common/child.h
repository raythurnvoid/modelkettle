#pragma once
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

// A child program with pipes on its input and output. It never outlives this program, and its own children end with it.
class Process {
 public:
  // The arguments are UTF-8. The first one is the program file. Throws when it does not start. `errors`: read() also gives its
  // error output.
  explicit Process(const std::vector<std::string>& args, bool errors = false);
  ~Process();
  Process(const Process&) = delete;
  Process& operator=(const Process&) = delete;
  // False when the child is gone.
  bool write(const void* data, std::size_t size);
  // Waits for output. 0 when the child is gone.
  std::size_t read(void* data, std::size_t size);
  // Ends the child now. A read or write that waits returns.
  void kill();

 private:
  struct State;
  std::unique_ptr<State> state_;
};
// Turns off text translation for the standard input and output of this program.
void binary_pipes();
