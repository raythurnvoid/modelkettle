#pragma once
#include <string>

// Text models: this worker starts the released llama-server.exe and passes jobs to it. The rest of the program knows only
// this file.
//
// Input:  chat <id> <bytes>\n, then the JSON for llama-server. The next job comes after the end of this one.
//         stop <id>\n
// Output: error <reason>\n when it does not start, after no_card, card_full or cuda_files when that is why. Else
//         ready <JSON>\n once, then for each job
//         alive <id>\n while it works, at most once in a second
//         piece <id> <JSON>\n for each piece of the text: {"content":…} or {"reasoning_content":…}
//         and at the end one of
//         done <id> <JSON>\n with `message`, `finish_reason` and `usage`
//         stopped <id>\n at once. llama-server works on for a moment, and the next job can come
//         error <id> <HTTP status> <wrong field, or -> <code, or -> <message>\n
//
// `card` is the folder of the card library, or empty for the processor. `programs` has llama-server.exe. `socket` is the file
// where it listens, with the ending .sock. It ends when its input ends, or when llama-server does.
int run_text_worker(const std::string& model, const std::string& card, const std::string& programs, int threads,
                    const std::string& socket);
// Prints each card: its name, its place in the computer and its free bytes. An own process, because a card library keeps
// card memory until the process ends.
int print_cards(const std::string& folder);
