#include <stdlib.h>
#include <time.h>
#include "log.h"
#include "util.h"
#include "sway/output.h"
#include "sway/perf_stats.h"

#define PERF_STATS_INTERVAL 120

uint64_t sway_perf_stats_configure_nodes;
uint64_t sway_perf_stats_layer_calls;

static bool perf_stats_initialized;
static bool perf_stats_on;
static uint64_t perf_frames;
static uint64_t perf_configure_node_sum;
static uint64_t perf_layer_call_sum;
static int64_t perf_configure_ns_sum;
static int64_t perf_build_ns_sum;

bool sway_perf_stats_enabled(void) {
	if (!perf_stats_initialized) {
		const char *value = getenv("SWAY_PERF_STATS");
		perf_stats_on = value != NULL && parse_boolean(value, false);
		perf_stats_initialized = true;
	}
	return perf_stats_on;
}

void sway_perf_stats_output_frame(struct sway_output *output,
		uint64_t configure_nodes, uint64_t layer_calls,
		int64_t configure_ns, int64_t build_ns) {
	if (!sway_perf_stats_enabled()) {
		return;
	}
	perf_frames++;
	perf_configure_node_sum += configure_nodes;
	perf_layer_call_sum += layer_calls;
	perf_configure_ns_sum += configure_ns;
	perf_build_ns_sum += build_ns;
	if (perf_frames < PERF_STATS_INTERVAL) {
		return;
	}
	double frames = (double)perf_frames;
	sway_log(SWAY_INFO, "PERFSTATS sway output=%s frames=%llu "
		"configure_nodes_avg=%.1f layer_calls_avg=%.1f "
		"configure_us_avg=%.1f build_us_avg=%.1f",
		output && output->wlr_output ? output->wlr_output->name : "?",
		(unsigned long long)perf_frames,
		(double)perf_configure_node_sum / frames,
		(double)perf_layer_call_sum / frames,
		(double)perf_configure_ns_sum / frames / 1000.0,
		(double)perf_build_ns_sum / frames / 1000.0);
	perf_frames = 0;
	perf_configure_node_sum = 0;
	perf_layer_call_sum = 0;
	perf_configure_ns_sum = 0;
	perf_build_ns_sum = 0;
}
