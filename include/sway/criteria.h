#ifndef _SWAY_CRITERIA_H
#define _SWAY_CRITERIA_H

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include "config.h"
#include "list.h"
#include "tree/view.h"

#if WLR_HAS_XWAYLAND
#include "sway/xwayland.h"
#endif

enum criteria_type {
	CT_COMMAND                 = 1 << 0,
	CT_ASSIGN_OUTPUT           = 1 << 1,
	CT_ASSIGN_WORKSPACE        = 1 << 2,
	CT_ASSIGN_WORKSPACE_NUMBER = 1 << 3,
	CT_NO_FOCUS                = 1 << 4,
	CT_WINDOW_RULE             = 1 << 5,
};

enum window_rule_property {
	WINDOW_RULE_NONE = 0,
	WINDOW_RULE_DEFAULT_FLOATING,
	WINDOW_RULE_DEFAULT_FLOATING_SIZE,
	WINDOW_RULE_DEFAULT_FLOATING_SIZE_RELATIVE,
	WINDOW_RULE_DEFAULT_POSITION,
	WINDOW_RULE_DEFAULT_FULLSCREEN,
	WINDOW_RULE_DEFAULT_MAXIMIZE,
	WINDOW_RULE_DEFAULT_STICKY,
	WINDOW_RULE_DEFAULT_FOCUSED,
	WINDOW_RULE_DEFAULT_SCRATCHPAD,
	WINDOW_RULE_DEFAULT_WORKSPACE,
	WINDOW_RULE_DEFAULT_OUTPUT,
	WINDOW_RULE_DEFAULT_SCROLLING_EXTENT,
};

enum window_rule_position {
	WINDOW_RULE_POSITION_CENTER = 0,
	WINDOW_RULE_POSITION_CURSOR,
};

struct sway_window_rule_state {
	bool has_default_floating;
	bool default_floating;
	bool has_floating_size;
	double floating_width;
	double floating_height;
	bool has_floating_size_relative;
	double floating_rel_width;
	double floating_rel_height;
	bool has_position;
	enum window_rule_position position;
	bool has_fullscreen;
	bool fullscreen;
	bool has_maximize;
	bool maximize;
	bool has_sticky;
	bool sticky;
	bool has_focused;
	bool focused;
	bool has_scratchpad;
	bool scratchpad;
	const char *workspace;
	const char *output;
	bool has_scrolling_extent;
	double scrolling_extent;
};

enum pattern_type {
	PATTERN_PCRE2,
	PATTERN_FOCUSED,
};

struct pattern {
	enum pattern_type match_type;
	pcre2_code *regex;
};

struct criteria {
	enum criteria_type type;
	char *raw; // entire criteria string (for logging)
	char *cmdlist;
	char *target; // workspace or output name for `assign` criteria

	struct pattern *title;
	struct pattern *shell;
	struct pattern *app_id;
	struct pattern *con_mark;
	uint32_t con_id; // internal ID
#if WLR_HAS_XWAYLAND
	struct pattern *class;
	uint32_t id; // X11 window ID
	struct pattern *instance;
	struct pattern *window_role;
	enum atom_name window_type;
#endif
	bool all;
	bool floating;
	bool tiling;
	char urgent; // 'l' for latest or 'o' for oldest
	struct pattern *workspace;
	pid_t pid;
	struct pattern *sandbox_engine;
	struct pattern *sandbox_app_id;
	struct pattern *sandbox_instance_id;
	struct pattern *tag;

	enum window_rule_property window_rule_property;
	bool window_rule_bool;
	double window_rule_value1;
	double window_rule_value2;
	enum window_rule_position window_rule_position;
	char *window_rule_string;
};

bool criteria_is_empty(struct criteria *criteria);
bool criteria_is_equal(struct criteria *left, struct criteria *right);

bool criteria_already_exists(struct criteria *criteria);

void criteria_destroy(struct criteria *criteria);

/**
 * Generate a criteria struct from a raw criteria string such as
 * [class="foo" instance="bar"] (brackets inclusive).
 *
 * The error argument is expected to be an address of a null pointer. If an
 * error is encountered, the function will return NULL and the pointer will be
 * changed to point to the error string. This string should be freed afterwards.
 */
struct criteria *criteria_parse(char *raw, char **error);

/**
 * Compile a list of criterias matching the given view.
 *
 * Criteria types can be bitwise ORed.
 */
list_t *criteria_for_view(struct sway_view *view, enum criteria_type types);

/**
 * Compile a list of containers matching the given criteria.
 */
list_t *criteria_get_containers(struct criteria *criteria);

/**
 * Evaluate window rules for a view before its initial placement. Later rules
 * override earlier ones for the same property.
 */
void criteria_apply_window_rules(struct sway_view *view,
		struct sway_window_rule_state *state);

#endif
