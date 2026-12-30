/*
 * Regression checks for the standalone address_standardizer C rule API.
 *
 * SQL tests cover the PostgreSQL extension surface.  This test calls
 * rules_add_rule() directly so the dependent library API cannot regress while
 * the SQL wrapper still behaves correctly.
 */

#include <stdio.h>
#include <string.h>

#include "gamma.h"
#include "pagc_api.h"
#include "pagc_std_api.h"

static int
check_rule(ERR_PARAM *err_p, const char *label, int expected, int *rule, int num)
{
	RULES *rules;
	int rc;

	memset(err_p, 0, sizeof(*err_p));
	err_p->error_buf = err_p->err_array[0].content_buf;

	rules = rules_init(err_p);
	if (!rules)
	{
		const char *msg = err_p->last_err > 0 ? err_p->err_array[err_p->last_err - 1].content_buf : "";
		fprintf(stderr, "%s: rules_init failed: %s\n", label, msg);
		return 1;
	}

	rc = rules_add_rule(rules, num, rule);
	rules_free(rules);

	if ((rc == 0) != expected)
	{
		fprintf(
		    stderr, "%s: rules_add_rule returned %d, expected %s", label, rc, expected ? "success" : "failure");
		if (err_p->last_err > 0)
			fprintf(stderr, ": %s", err_p->err_array[err_p->last_err - 1].content_buf);
		fputc('\n', stderr);
		return 1;
	}

	return 0;
}

static int
check_maxnode_cleanup(ERR_PARAM *err_p)
{
	RULES *rules;

	memset(err_p, 0, sizeof(*err_p));
	err_p->error_buf = err_p->err_array[0].content_buf;

	rules = rules_init(err_p);
	if (!rules)
	{
		const char *msg = err_p->last_err > 0 ? err_p->err_array[err_p->last_err - 1].content_buf : "";
		fprintf(stderr, "max-node cleanup: rules_init failed: %s\n", msg);
		return 1;
	}

	/*
	 * Simulate a rejected node and an oversized count. Cleanup must stay
	 * within the MAXNODES slots in both the trie and the output links.
	 */
	rules->last_node = MAXNODES;
	rules->r_p->num_nodes = MAXNODES + 1;
	rules_free(rules);

	return 0;
}

static int
check_morph_array_bound(ERR_PARAM *err_p)
{
	struct stand_with_canary {
		STAND_PARAM stand;
		int canary;
	} guarded;
	int rc;

	memset(&guarded, 0, sizeof(guarded));
	memset(err_p, 0, sizeof(*err_p));
	err_p->error_buf = err_p->err_array[0].content_buf;
	err_p->next_fatal = FALSE;
	guarded.stand.cur_morph = MAXMORPHS;
	guarded.stand.errors = err_p;
	guarded.canary = 123456;

	rc = new_morph(&guarded.stand, WORD, "X", 1);
	if (rc != FALSE || guarded.canary != 123456)
	{
		fprintf(stderr, "morpheme array bound: rejected=%d sentinel=%d\n", rc == FALSE, guarded.canary);
		return 1;
	}
	return 0;
}

struct lexeme_context {
	PAGC_GLOBAL glo;
	STAND_PARAM stand;
	LEXICON *lex;
	RULES *rules;
	char fields_buf[MAXOUTSYM][MAXFLDLEN];
	char *fields[MAXOUTSYM];
};

static const char *
init_lexeme_context(struct lexeme_context *ctx, ERR_PARAM *err_p)
{
	int rule[] = {WORD, -1, STREET, -1, ARC_C, 0};
	int i;

	memset(err_p, 0, sizeof(*err_p));
	err_p->error_buf = err_p->err_array[0].content_buf;
	ctx->glo.process_errors = err_p;

	if (!setup_default_defs(&ctx->glo))
		return "setup_default_defs failed";
	ctx->lex = lex_init(err_p);
	if (!ctx->lex)
		return "lex_init failed";
	if (!lex_add_entry(ctx->lex, 1, "STE", "SUITE", UNITH))
		return "lex_add_entry failed";
	ctx->rules = rules_init(err_p);
	if (!ctx->rules)
		return "rules_init failed";
	if (rules_add_rule(ctx->rules, lengthof(rule), rule) != 0 || rules_ready(ctx->rules) != 0)
		return "rules setup failed";
	ctx->stand.stz_info = create_segments(err_p);
	if (!ctx->stand.stz_info)
		return "create_segments failed";

	for (i = 0; i < MAXOUTSYM; i++)
		ctx->fields[i] = ctx->fields_buf[i];
	ctx->stand.default_def = ctx->glo.default_def;
	ctx->stand.lexicon = ctx->lex->hash_table;
	ctx->stand.standard_fields = ctx->fields;
	ctx->stand.errors = err_p;
	ctx->stand.rules = ctx->rules->r_p;
	ctx->stand.start_state = MICRO_B;
	return NULL;
}

static void
free_lexeme_context(struct lexeme_context *ctx)
{
	destroy_segments(ctx->stand.stz_info);
	rules_free(ctx->rules);
	lex_free(ctx->lex);
	remove_default_defs(&ctx->glo);
}

static int
make_word_morphs(STAND_PARAM *stand, int count)
{
	int i;

	initialize_morphs(stand);
	for (i = 0; i < count; i++)
	{
		if (!new_morph(stand, WORD, "MAIN", 4))
		{
			fprintf(
			    stderr, "lexeme bounds: rejected %s morph %d\n", count == MAXLEX ? "64-word" : "valid", i);
			return FALSE;
		}
	}
	return TRUE;
}

static int
make_recombining_morphs(STAND_PARAM *stand)
{
	int i;

	initialize_morphs(stand);
	for (i = 0; i < MAXLEX - 3; i++)
	{
		if (!new_morph(stand, WORD, "ZZZ", 3))
			return FALSE;
		set_term(stand, 2, " ");
	}
	if (!new_morph(stand, DWORDT, "STE", 3))
		return FALSE;
	set_term(stand, 2, " ");
	/* Leave Term == 0 between "9" and "A" so fix_mixed() recombines them. */
	if (!new_morph(stand, DNUMBER, "9", 1) || !new_morph(stand, DSINGLE, "A", 1))
		return FALSE;
	return TRUE;
}

static int
run_lexeme_bounds_checks(STAND_PARAM *stand)
{
	/* Evaluate 63 lexemes with the sentinel in the last slot. */
	if (!make_word_morphs(stand, MAXLEX - 1))
		return 1;
	if (!process_input(stand) || stand->LexNum != MAXLEX - 1)
	{
		fprintf(stderr, "lexeme bounds: 63-lexeme input failed (LexNum=%d)\n", stand->LexNum);
		return 1;
	}
	if (!evaluator(stand))
	{
		fprintf(stderr, "lexeme bounds: evaluator failed on 63 lexemes\n");
		return 1;
	}

	/* 64 morphs that recombine down to 63 lexemes must succeed. */
	if (!make_recombining_morphs(stand))
	{
		fprintf(stderr, "lexeme bounds: failed to build 64 recombining morphs\n");
		return 1;
	}
	if (!process_input(stand) || stand->LexNum != MAXLEX - 1)
	{
		fprintf(stderr, "lexeme bounds: recombining 64-morph input failed (LexNum=%d)\n", stand->LexNum);
		return 1;
	}
	if (strcmp(stand->lex_vector[MAXLEX - 2].Text, "9A") != 0)
	{
		fprintf(stderr,
			"lexeme bounds: expected recombined lexeme '9A', got '%s'\n",
			stand->lex_vector[MAXLEX - 2].Text);
		return 1;
	}
	if (!evaluator(stand))
	{
		fprintf(stderr, "lexeme bounds: evaluator failed on recombined 63 lexemes\n");
		return 1;
	}

	/* All 64 morphs must fit, but process_input() must reject 64 final lexemes. */
	if (!make_word_morphs(stand, MAXLEX))
		return 1;
	if (process_input(stand) != FALSE)
	{
		fprintf(stderr, "lexeme bounds: 64-lexeme input was accepted (LexNum=%d)\n", stand->LexNum);
		return 1;
	}
	return 0;
}

static int
check_lexeme_array_bounds(ERR_PARAM *err_p)
{
	struct lexeme_context ctx = {0};
	const char *error = init_lexeme_context(&ctx, err_p);
	int status = 1;

	if (error)
		fprintf(stderr, "lexeme bounds: %s\n", error);
	else
		status = run_lexeme_bounds_checks(&ctx.stand);

	free_lexeme_context(&ctx);
	return status;
}

static int
check_rule_space_boundary(ERR_PARAM *err_p)
{
	RULES *rules;
	int rule[] = {WORD, -1, STREET, -1, ARC_C, 0};
	int rc;

	memset(err_p, 0, sizeof(*err_p));
	err_p->error_buf = err_p->err_array[0].content_buf;
	rules = rules_init(err_p);
	if (!rules)
		return 1;

	/* Position r so only 2 SYMB slots remain: input + FAIL + output + FAIL needs 4. */
	rules->r = rules->rule_end - 2;
	rc = rules_add_rule(rules, lengthof(rule), rule);
	rules_free(rules);
	if (rc != 5)
	{
		fprintf(stderr, "rule_space boundary: expected rc=5, got %d\n", rc);
		return 1;
	}
	return 0;
}

static int
check_def_block_isolation(ERR_PARAM *err_p)
{
	PAGC_GLOBAL glo1 = {0};
	PAGC_GLOBAL glo2 = {0};
	LEXICON *lex1;
	LEXICON *lex2;

	memset(err_p, 0, sizeof(*err_p));
	err_p->error_buf = err_p->err_array[0].content_buf;
	glo1.process_errors = err_p;
	glo2.process_errors = err_p;

	lex1 = lex_init(err_p);
	lex2 = lex_init(err_p);
	if (!lex1 || !lex2)
	{
		lex_free(lex1);
		lex_free(lex2);
		return 1;
	}
	/* Add ST -> SAINT first and ST -> STREET second to verify break placement. */
	if (lex_add_entry(lex1, 1, "ST", "SAINT", WORD) != TRUE || lex_add_entry(lex1, 2, "ST", "STREET", TYPE) != TRUE)
	{
		lex_free(lex1);
		lex_free(lex2);
		return 1;
	}
	if (lex_add_entry(lex2, 1, "AV", "AVENUE", TYPE) != TRUE)
	{
		lex_free(lex1);
		lex_free(lex2);
		return 1;
	}

	glo1.addr_lexicon = lex1->hash_table;
	glo2.addr_lexicon = lex2->hash_table;
	if (!install_def_block_table(&glo1) || !install_def_block_table(&glo2))
	{
		lex_free(lex1);
		lex_free(lex2);
		return 1;
	}

	if (glo1.def_block_defs[0] == NULL || strcmp(glo1.def_block_defs[0]->Standard, "STREET") != 0 ||
	    glo2.def_block_defs[0] != NULL)
	{
		fprintf(stderr, "def_block isolation failed\n");
		lex_free(lex1);
		lex_free(lex2);
		return 1;
	}

	lex_free(lex1);
	lex_free(lex2);
	return 0;
}

static int
check_export_bounds_and_house_zero(ERR_PARAM *err_p)
{
	struct lexeme_context ctx = {0};
	const char *error = init_lexeme_context(&ctx, err_p);
	char long_name[MAXFLDLEN];
	char house_num[] = "00123";
	DEF *house_def;
	int status = 1;

	if (error)
	{
		fprintf(stderr, "export bounds: %s\n", error);
		free_lexeme_context(&ctx);
		return 1;
	}

	/* 255-byte street name plus prefix must not overflow standard_fields. */
	memset(long_name, 'A', MAXFLDLEN - 1);
	long_name[MAXFLDLEN - 1] = '\0';
	if (lex_add_entry(ctx.lex, 1, "LONGST", long_name, WORD) != TRUE)
	{
		free_lexeme_context(&ctx);
		return 1;
	}
	if (lex_add_entry(ctx.lex, 1, "00123", house_num, NUMBER) != TRUE)
	{
		free_lexeme_context(&ctx);
		return 1;
	}

	{
		ENTRY *e = find_entry(ctx.lex->hash_table, "LONGST");
		ENTRY *he = find_entry(ctx.lex->hash_table, "00123");

		if (!e || !he)
		{
			free_lexeme_context(&ctx);
			return 1;
		}
		house_def = he->DefList;

		ctx.stand.LexNum = 1;
		ctx.stand.best_defs[0] = e->DefList;
		ctx.stand.best_output[0] = BOXT;
		ctx.stand.lex_vector[0].DefList = e->DefList;
		strcpy(ctx.stand.lex_vector[0].Text, "LONGST");
		ctx.stand.standard_fields[BOXT][0] = '\0';
		stuff_fields(&ctx.stand);

		/* Leading-zero stripping must not mutate DEF->Standard in place. */
		ctx.stand.best_defs[0] = house_def;
		ctx.stand.best_output[0] = HOUSE;
		ctx.stand.lex_vector[0].DefList = house_def;
		strcpy(ctx.stand.lex_vector[0].Text, "00123");
		ctx.stand.standard_fields[HOUSE][0] = '\0';
		stuff_fields(&ctx.stand);

		if (strcmp(ctx.stand.standard_fields[HOUSE], "123") != 0 || strcmp(house_def->Standard, "00123") != 0)
		{
			fprintf(stderr,
				"house zero strip failed: out='%s', def='%s'\n",
				ctx.stand.standard_fields[HOUSE],
				house_def->Standard);
		}
		else
		{
			status = 0;
		}
	}

	free_lexeme_context(&ctx);
	return status;
}

static int
check_duplicate_rules_dedup(ERR_PARAM *err_p)
{
	RULES *rules;
	int rule[] = {WORD, -1, STREET, -1, MICRO_C, 10};
	int i;

	memset(err_p, 0, sizeof(*err_p));
	err_p->error_buf = err_p->err_array[0].content_buf;
	rules = rules_init(err_p);
	if (!rules)
		return 1;
	for (i = 0; i < MAXRULES + 10; i++)
	{
		if (rules_add_rule(rules, (int)lengthof(rule), rule) != 0)
		{
			fprintf(stderr, "duplicate rule exhausted MAXRULES at iteration %d\n", i);
			rules_free(rules);
			return 1;
		}
	}
	if (rules->rule_number != 1)
	{
		fprintf(stderr, "expected 1 deduplicated rule, got %d\n", rules->rule_number);
		rules_free(rules);
		return 1;
	}
	rules_free(rules);
	return 0;
}

static int
check_composition_cap(ERR_PARAM *err_p)
{
	struct lexeme_context ctx = {0};
	const char *error = init_lexeme_context(&ctx, err_p);
	ENTRY *dup_entry;
	int i;
	int rc;
	int saw_cap_error = 0;

	if (error)
	{
		fprintf(stderr, "composition cap: %s\n", error);
		free_lexeme_context(&ctx);
		return 1;
	}
	if (lex_add_entry(ctx.lex, 1, "DUP", "DUP", WORD) != TRUE ||
	    lex_add_entry(ctx.lex, 2, "DUP", "DUP", TYPE) != TRUE)
	{
		free_lexeme_context(&ctx);
		return 1;
	}
	dup_entry = find_entry(ctx.lex->hash_table, "DUP");
	if (!dup_entry)
	{
		free_lexeme_context(&ctx);
		return 1;
	}

	/* 20 lexemes with 2 definitions each yield 2^20 > MAX_COMPOSITIONS combinations. */
	ctx.stand.LexNum = 20;
	ctx.stand.start_state = MICRO_M;
	for (i = 0; i < ctx.stand.LexNum; i++)
	{
		ctx.stand.lex_vector[i].DefList = dup_entry->DefList;
		strcpy(ctx.stand.lex_vector[i].Text, "DUP");
	}

	rc = evaluator(&ctx.stand);
	for (i = 0; i < err_p->last_err && i < MAX_ERRORS; i++)
	{
		if (strstr(err_p->err_array[i].content_buf, "composition search limit exceeded"))
			saw_cap_error = 1;
	}
	if (rc != FALSE || ctx.stand.stz_info->stz_list_size != 0 || !saw_cap_error)
	{
		fprintf(stderr,
			"composition cap failed: rc=%d stz_list_size=%d saw_cap_error=%d\n",
			rc,
			ctx.stand.stz_info->stz_list_size,
			saw_cap_error);
		free_lexeme_context(&ctx);
		return 1;
	}

	free_lexeme_context(&ctx);
	return 0;
}

int
main(void)
{
	ERR_PARAM err_p;
	LEXICON *lex;
	int valid_extra[] = {1, -1, 5, -1, 4, 0};
	int valid_perfect_weight[] = {1, -1, 5, -1, 4, PERFECT};
	int invalid_high[] = {1, -1, 5, -1, MAX_CL, 0};
	int invalid_low[] = {1, -1, 5, -1, -1, 0};
	int invalid_weight_high[] = {1, -1, 5, -1, 4, NUMBER_OF_WEIGHTS};
	int invalid_weight_low[] = {1, -1, 5, -1, 4, -1};
	int mismatched_arity[] = {1, 2, -1, 5, -1, 2, 7};

	if (check_rule(&err_p, "valid EXTRA_C rule type", 1, valid_extra, sizeof(valid_extra) / sizeof(valid_extra[0])))
		return 1;
	if (check_rule(&err_p,
		       "valid PERFECT rule weight",
		       1,
		       valid_perfect_weight,
		       sizeof(valid_perfect_weight) / sizeof(valid_perfect_weight[0])))
		return 1;
	if (check_rule(
		&err_p, "invalid MAX_CL rule type", 0, invalid_high, sizeof(invalid_high) / sizeof(invalid_high[0])))
		return 1;
	if (check_rule(
		&err_p, "invalid negative rule type", 0, invalid_low, sizeof(invalid_low) / sizeof(invalid_low[0])))
		return 1;
	if (check_rule(&err_p,
		       "invalid NUMBER_OF_WEIGHTS rule weight",
		       0,
		       invalid_weight_high,
		       sizeof(invalid_weight_high) / sizeof(invalid_weight_high[0])))
		return 1;
	if (check_rule(&err_p,
		       "invalid negative rule weight",
		       0,
		       invalid_weight_low,
		       sizeof(invalid_weight_low) / sizeof(invalid_weight_low[0])))
		return 1;
	if (is_input_symbol(MAXINSYM) || !is_input_symbol(MAXINSYM - 1))
	{
		fprintf(stderr, "input symbol bounds are incorrect\n");
		return 1;
	}
	if (is_output_symbol(MAXOUTSYM) || !is_output_symbol(MAXOUTSYM - 1))
	{
		fprintf(stderr, "output symbol bounds are incorrect\n");
		return 1;
	}
	if (check_rule(&err_p,
		       "mismatched input/output length",
		       0,
		       mismatched_arity,
		       sizeof(mismatched_arity) / sizeof(mismatched_arity[0])))
		return 1;
	memset(&err_p, 0, sizeof(err_p));
	{
		char error_buf[MAXSTRLEN];
		memset(error_buf, 0, sizeof(error_buf));
		err_p.error_buf = error_buf;
		lex = lex_init(&err_p);
		if (!lex)
			return 1;
		if (lex_add_entry(lex, 1, "bad-token", "bad-token", MAXINSYM) != FALSE)
		{
			fprintf(stderr, "lex_add_entry accepted an out-of-range token\n");
			lex_free(lex);
			return 1;
		}
		lex_free(lex);
	}
	if (check_maxnode_cleanup(&err_p))
		return 1;
	if (check_morph_array_bound(&err_p))
		return 1;
	if (check_lexeme_array_bounds(&err_p))
		return 1;
	if (check_rule_space_boundary(&err_p))
		return 1;
	if (check_def_block_isolation(&err_p))
		return 1;
	if (check_export_bounds_and_house_zero(&err_p))
		return 1;
	if (check_duplicate_rules_dedup(&err_p))
		return 1;
	if (check_composition_cap(&err_p))
		return 1;

	return 0;
}
