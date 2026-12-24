#pragma once
#include <string>

// The program that holds the model. It reads jobs from its input and writes one line per job.
//
// Input:  job <id> <now|later> <verbatim|clean> <language|auto> <samples> <bytes>\n, then the word list with commas,
//         then 16 kHz mono PCM16 samples. The next job comes after the answer. A job for later runs at normal priority.
//         stop <id>\n
// Output: error <reason>\n when it does not start. Else ready <JSON>\n once, then for each job one of
//         done <id> <good|suspect> <text as JSON>\t<words as JSON>\n   suspect: the text repeats itself or has no end
//         stopped <id>\n
//         error <id> <HTTP status> <message>\n
//
// `card` is the folder of the card library, or empty for the processor. The process ends with an
// error when the card cannot be used. It ends when its input ends.
int run_worker(const std::string& model, const std::string& card, const std::string& processor, int threads);
