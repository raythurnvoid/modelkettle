#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// For the workers only: the front never loads a card library.
struct Card {
  std::string name;  // for GGML, such as CUDA0
  std::string pci;   // its place in the computer. Empty when the driver does not tell it
  std::uint64_t free = 0;
};
// Loads the card library in this folder. Gives the real graphics cards: a graphics unit inside the processor is left out.
std::vector<Card> list_cards(const std::string& folder);
// The free memory of an NVIDIA card, from its driver.
std::optional<std::uint64_t> nvidia_free(const std::string& pci);
// Safe places for libraries, no error windows, and no slow cores for a hidden program.
void prepare_process(const std::string& card);
// Work that somebody waits for goes before other programs.
void set_priority(bool now);
