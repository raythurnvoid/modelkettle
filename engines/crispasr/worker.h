#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Optional Windows runtime. The worker checks its own files before loading any of them.
inline constexpr char cuda_folder[] = "cuda-b13146";
struct CardFile {
  std::string name;
  std::uintmax_t size;
  std::string sha256;
};
extern const std::vector<CardFile> cuda_files;
// The SHA-256 of the model files that we have tested with this engine. Only with them a failure tells something about the
// version: an app can name a wrong or damaged file with its own hash.
extern const std::vector<std::string> tested_models;

// The program that holds the model. It reads jobs from its input and writes one line per job.
//
// Input:  job <id> <now|later> <once|repair> <verbatim|clean> <boost|checked> <language|auto> <samples> <bytes>\n, then
//         the word list, then 16 kHz mono PCM16 samples. The next job comes after the answer. A job for later runs at
//         normal priority. See Request in service/engine.h. A list for boost has commas, one for checked has new lines.
//         stop <id>\n
// Output: error <reason>\n when it does not start, after no_card, card_full or cuda_files when that is why. Else
//         ready <JSON>\n once, then for each job
//         repair <id>\n when the first text repeats itself and a repair begins, and one of
//         done <id> <good|repeats|no_end> <text as JSON>\t<words as JSON>\n
//         stopped <id>\n
//         error <id> <HTTP status> <wrong field, or -> <code, or -> <message>\n
//
// `card` is the folder of the card library, or empty for the processor. The process ends with an
// error when the card cannot be used. It ends when its input ends.
int run_worker(const std::string& model, const std::string& card, const std::string& processor, int threads);
// Loads the libraries of the engine. The service calls it once: without one of them it ends at its start, and not in each job.
void load_engine();
