// The place of each word in made-up scores with a long pause, without a model.
#include "align.h"
#include <cstdlib>
#include <iostream>

namespace {
constexpr int classes = 200, blank = 199;
void check(bool ok, const char* what) {
  if (ok) return;
  std::cerr << "FAIL " << what << std::endl;
  std::_Exit(1);
}
// One frame: the standard deviation of its scores, and how far one class is over the blank.
void add(std::vector<float>& scores, float spread, int best, float lead) {
  for (int v = 0; v < classes; ++v) scores.push_back(v % 2 ? 100 + spread : 100 - spread);
  scores[scores.size() - classes + blank] = 100;
  scores[scores.size() - classes + best] = 100 + lead;
}
std::vector<ctc_label_span> align(const std::vector<float>& scores, const std::vector<int>& labels) {
  return ctc_forced_align_labels(scores.data(), static_cast<int>(scores.size()) / classes, classes, labels, blank);
}
}  // namespace

int main() {
  std::vector<float> scores;
  const auto pause = [&] { for (int i = 0; i < 5; ++i) add(scores, 240, blank, 0); };
  add(scores, 25, 2, 40);
  add(scores, 25, 4, 40);
  add(scores, 45, 6, 40);
  pause();
  // Both look like a better place for the last word.
  add(scores, 80, 6, 100);
  add(scores, 240, 6, 500);
  pause();
  auto words = align(scores, {2, 4, 6});
  check(words.size() == 3 && words[0].start == 0 && words[1].start == 1 && words[2].start == 2 && words[2].end == 3, "a word stays out of a long pause");

  scores.clear();
  add(scores, 25, 2, 40);
  pause();
  words = align(scores, {2, 4, 6});
  check(words.size() == 3, "each word has a time when only the pause has room");
  std::cout << "ok\n";
}
