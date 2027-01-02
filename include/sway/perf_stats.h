#ifndef SWAY_PERF_STATS_H
#define SWAY_PERF_STATS_H

#include <stdbool.h>
#include <stdint.h>

struct sway_output;

bool sway_perf_stats_enabled(void);

extern uint64_t sway_perf_stats_configure_nodes;
extern uint64_t sway_perf_stats_layer_calls;

void sway_perf_stats_output_frame(struct sway_output *output,
	uint64_t configure_nodes, uint64_t layer_calls,
	int64_t configure_ns, int64_t build_ns);

#endif
