#pragma once
// What the patched model code (patches/crispasr.patch) asks of this program.
#include "ggml-backend.h"
#include "ggml.h"
#include <atomic>

namespace hooks {
// Set: the running job ends before its next graph. The processor also stops inside a graph.
inline std::atomic<bool> stop{false};
// The model decodes text that repeats itself again, in slow ways. That can take longer than the audio.
inline bool repair = false;
// The model code sets it: the text of this job repeats itself, or the model did not stop by itself.
inline bool suspect = false;
// The graphics card to run on. Null: the processor.
inline ggml_backend_dev_t card = nullptr;

// Puts every step that the card can do on the card. The scheduler would move some to the processor.
inline void place(ggml_backend_sched_t sched, ggml_cgraph* graph, ggml_backend_t backend) {
  if (!card) return;
  for (int i = 0; i < ggml_graph_n_nodes(graph); ++i) {
    auto* node = ggml_graph_node(graph, i);
    if (node->op == GGML_OP_NONE || node->op == GGML_OP_VIEW || node->op == GGML_OP_RESHAPE ||
        node->op == GGML_OP_PERMUTE || node->op == GGML_OP_TRANSPOSE)
      continue;
    if (ggml_backend_supports_op(backend, node)) ggml_backend_sched_set_tensor_backend(sched, node, backend);
  }
}
}
