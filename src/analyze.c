/* analyze.c

This file contains the routines for finding the rules that
best fit the input address and assigns each element of the
input to the appropriate output field. The process is
essentially one of pattern-matching. The Aho-Corasick algorithm
is used to match rules that map input symbols found by the tokenizer
to output symbols. In the general case a clause tree is built left to
right, matching rules of a particular class, depending on the state.

Copyright (c) 2009 Walter Bruce Sinclair

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

*/

#define USE_FORCE_MACRO

#include <stdlib.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include "pagc_api.h"
#ifndef PAGC_STANDALONE
#include "miscadmin.h"
#endif

static inline void
check_for_interrupts(void)
{
#ifndef PAGC_STANDALONE
	CHECK_FOR_INTERRUPTS();
#endif
}

/* Leave room for a trailing FAIL or NULL at index LexNum. */
static int
bounded_lex_count(const STAND_PARAM *stand)
{
	return Min(Max(stand->LexNum, FIRST_LEX_POS), MAXLEX - 1);
}

/* ------------------------------------------------------------
A lookup string with a particular standardization is prevented
   from becoming associated with a particular output symbol
------------------------------------------------------------- */
typedef struct def_blocker
{
   char *lookup ;
   char *standard ;
   SYMB output_symbol ;
   DEF *definition ;
} DEF_BLOCKER ;

#define NUM_DEF_BLOCKERS 2

/* ---------------------------------------------------------------
When adding to this list, increment NUM_DEF_BLOCKERS for each new
   entry. This list blocks the use of the lookup string (first entry)
   as the standardization (second entry) as an output symbol (third)
   binding to the definition (fourth entry). The fourth entry is
   added at initialization after the lexicon is read into memory.
   Thus ST is blocked as STREET as a pretype. This occurs if the
   rule attempts to move ST (as SAINT) left from STREET into PRETYP.
---------------------------------------------------------------- */
static DEF_BLOCKER def_block_table[NUM_DEF_BLOCKERS] =
{
   {"ST", "STREET", PRETYP, NULL } ,
   {"ST", "STREET", CITY, NULL }
} ;

/* -- local prototypes -- */

static int check_def_block( STAND_PARAM * , int ) ;
static void delete_stz( STZ_PARAM * , int ) ;
static int delete_duplicate_stz( STZ_PARAM * , int ) ;
static int first_composition( STAND_PARAM * ) ;
static int prepare_target_pattern( STAND_PARAM * ) ;
static int no_break( STAND_PARAM *stand , int ) ;
static int do_left_combine( STAND_PARAM * , int , int ) ;
static int need_compression( STAND_PARAM *, SYMB , int , int  ) ;
static int select_next_composition( STAND_PARAM * ) ;
static int copy_best( STAND_PARAM * , const int * , SYMB , int , SYMB * ) ;
static void save_current_composition( STAND_PARAM * , SEG * , int , SYMB * , DEF ** ) ;
static void scan_clause_tree(  STAND_PARAM * , int, int ) ;
static void shallow_clause_scan( STAND_PARAM * , int , int ) ;
static void deposit_stz( STAND_PARAM *, double , int ) ;
static STZ *copy_stz( STAND_PARAM * , double ) ;
static void make_singleton( SEG * , SYMB , int , int , double ) ;
static int lex_has_def( STAND_PARAM * , int , SYMB ) ;
static void force_deposit( STAND_PARAM * , int ) ;
static int have_schema_symbol( const int * , SYMB ) ;
static void default_seg_val( int * , int , SEG * , int , SYMB , double ) ;
static int modify_position( STAND_PARAM *, SEG * , int , int , SYMB , SYMB ) ;
static int schema_modify_position( STAND_PARAM * , SEG * , int , int , SYMB , SYMB ) ;
static void force_arc_clause( STAND_PARAM * ) ;
#ifdef USE_FORCE_MACRO
static void force_macro_clause( STAND_PARAM * ) ;
#endif
static int non_geocode_address( STAND_PARAM * ) ;
static int evaluate_micro_l(STAND_PARAM *) ;

/* Transition table guide:
         MACRO_C MICRO_C ARC_C   CIVIC_C EXTRA_C
MICRO_B  FAIL    FAIL    EXIT    FAIL    FAIL
MICRO_M  FAIL    EXIT    PREFIX  FAIL    MICRO_M
MACRO    EXIT    FAIL    FAIL    FAIL    FAIL
PREFIX   FAIL    FAIL    FAIL    EXIT    FAIL
EXIT     FAIL    FAIL    FAIL    FAIL    EXIT
*/

static int tran_table[MAX_CL][MAX_CL] = {
   { FAIL, FAIL, EXIT, FAIL, FAIL } ,
   { FAIL, EXIT, PREFIX, FAIL, MICRO_M } ,
   { EXIT, FAIL, FAIL, FAIL, FAIL } ,
   { FAIL, FAIL, FAIL, EXIT, FAIL } ,
   { FAIL, FAIL, FAIL, FAIL, EXIT }
} ;

/* -- skew weights for each rule class -- */
static double weight_table[MAX_CL] =
{
  1.0, 0.95, 0.95, 0.8 , 0.85
} ;


#define TARG_START 0
#define FIRST_STZ 0
#define INITIAL_STZ_CUTOFF .05
#define VERY_LOW_WEIGHT .15
#define START_DEPTH 0

static double load_value[ NUMBER_OF_WEIGHTS ] =
{
   0.00, 0.325, 0.35 , 0.375 , 0.4 ,
   0.475 , 0.55, 0.6 , 0.65 , 0.675 ,
   0.7 , 0.75 , 0.8 , 0.825 , 0.85 ,
   0.9 , 0.95 , 1.00
} ;

#ifdef OCCUPANCY_DEBUG
static const char *rule_type_names[] =
{
   "MACRO" , "MICRO" , "ARC" , "CIVIC" , "EXTRA"
} ;
#endif


/* Process-level initialization for def_block_table; returns FALSE on error. */
int install_def_block_table( ENTRY **hash_table, ERR_PARAM *err_p )
{
	int i ;
	for ( i = 0 ; i < NUM_DEF_BLOCKERS ; i++ )
	{
		DEF * standard_def ;
		ENTRY *lookup_entry = find_entry( hash_table , def_block_table[i].lookup ) ;
		if (lookup_entry == NULL)
		{
			pagc_error(err_p, "install_def_block_table: Could not find def_block for %s\n",
			           def_block_table[i].lookup);
			return FALSE;
		}
		for ( standard_def = lookup_entry->DefList ; standard_def != NULL ; standard_def = standard_def->Next )
		{
			if ( strcmp( standard_def->Standard , def_block_table[i].standard ) == 0 )
			{
	            def_block_table[i].definition = standard_def ;
			}
            break ;
		}
		if ( def_block_table[i].definition == NULL )
		{
			pagc_error(err_p, "install_def_block_table: Could not find def_block definition for %s\n",
			           def_block_table[i].standard);
			return FALSE;
		}
	}
	return TRUE ;
}

static int populate_segments(STZ_PARAM *info, ERR_PARAM *err)
{
	int i;

	info->stz_array = pagc_calloc(MAX_STZ, sizeof(STZ *), err);
	if (info->stz_array == NULL)
		return FALSE;
	for (i = FIRST_STZ; i < MAX_STZ; i++)
	{
		info->stz_array[i] = pagc_alloc(sizeof(STZ), err);
		if (info->stz_array[i] == NULL)
			return FALSE;
	}
	info->segs = pagc_calloc(MAXLEX, sizeof(SEG), err);
	return info->segs != NULL;
}

/* Context-level initialization; must run after the lexicon is loaded.
 * Returns NULL on error. */
STZ_PARAM *create_segments(ERR_PARAM *err)
{
	STZ_PARAM *info = pagc_calloc(1, sizeof(*info), err);

	if (info == NULL)
		return NULL;
	if (!populate_segments(info, err))
	{
		destroy_segments(info);
		return NULL;
	}
	return info;
}

/* Context-level cleanup. */
void destroy_segments(STZ_PARAM *info)
{
	if (!info)
		return;
	pagc_free_2d(info->stz_array, MAX_STZ);
	free(info->segs);
	free(info);
}

/* Lower-grade standardizations must score below higher-grade ones so a
 * forced match cannot tie a proper match on the wrong reference record. */
double get_stz_downgrade( STAND_PARAM *stand , int request_stz )
{
	double numerator ;
	double denominator ;
	STZ_PARAM *stz_info = stand->stz_info ;
	if (( stz_info->stz_list_size - 1 ) < request_stz )
	{
		return 0. ;
	}
	if ( request_stz == 0 )
	{
		return 1.0 ;
	}
	denominator = stz_info->stz_array[0]->score ;
	if (denominator == 0.)
	{
		return denominator ;
	}
	numerator = stz_info->stz_array[request_stz]->score ;
	return ( numerator / denominator ) ;
}

/* Return FALSE when the requested standardization does not exist (terminating
 * iteration and reporting none found for slot 0) or already matches
 * last_stz_output. FAIL acts as an override to re-emit slot 0. */
int get_next_stz( STAND_PARAM *stand , int request_stz_in )
{
	int i ;

	DEF **best_defs = stand->best_defs ;
	SYMB *best_output = stand->best_output ;
	STZ_PARAM *stz_info = stand->stz_info ;
	int n = bounded_lex_count(stand) ;
	int request_stz = request_stz_in ;
    STZ * cur_stz ;
	if (request_stz_in != FAIL)
	{
		if ((( stz_info->stz_list_size - 1 ) < request_stz ) || ( stz_info->last_stz_output == request_stz ))
		{
			/*-- Indicate that this is the last one : don't call
				get_next_stz with 0 unless you want a FALSE --*/
			return FALSE ;
		}
		/*-- Delete standardizations that contain blocked definitions --*/
		while (check_def_block(stand, request_stz) && stz_info->stz_list_size > request_stz) ;
		/*-- Have we reached the end of the list? --*/
		if ( stz_info->stz_list_size == request_stz )
		{
			return FALSE ;
		}
		/* A clause tree can produce identical output to a MICRO_C by combining
		 * an ARC_C and CIVIC_C pair; keep only the first occurrence. */
		if ( request_stz > FIRST_STZ )
		{
			while (delete_duplicate_stz(stz_info, request_stz) && stz_info->stz_list_size > request_stz) ;
			if ( stz_info->stz_list_size == request_stz )
			{
				return FALSE ;
			}
		}
	}
	else
	{
		request_stz = FIRST_STZ ;
	}
	/*-- Reload the best defs and output from the new stz --*/
	cur_stz = stz_info->stz_array[request_stz] ;
	for ( i = FIRST_LEX_POS ; i < n ; i++ )
	{
		best_defs[i] = cur_stz->definitions[i] ;
		best_output[i] = cur_stz->output[i] ;
	}
	best_defs[i] = NULL ;
	best_output[i] = FAIL ;
	/* -------------------------------------------------------------------
		Because this function is called with values greater than 0 only to
		redo a MICRO
	-------------------------------------------------------------------- */
	if (request_stz > FIRST_STZ || request_stz_in == FAIL)
	{
		/*-- LEFT : just MICRO here --*/
		init_output_fields(stand,LEFT) ;
		stuff_fields( stand ) ;
	}
	stz_info->last_stz_output = request_stz ;
	return TRUE ;
}

static int check_def_block( STAND_PARAM *stand , int request_stz )
{
	int i ;
	int j ;
	STZ_PARAM *stz_info = stand->stz_info ;
	SYMB *cur_sym_ptr = stz_info->stz_array[ request_stz ]->output ;
	DEF **stz_definitions = stz_info->stz_array[ request_stz ]->definitions ;
	int n = stand->LexNum ;
	for (i = FIRST_LEX_POS ; i < n ; i++)
	{
		for (j = 0 ; j < NUM_DEF_BLOCKERS ; j ++)
		{
			if (cur_sym_ptr[i] == def_block_table[j].output_symbol &&
				stz_definitions[i] == def_block_table[j].definition)
			{
				delete_stz(stz_info, request_stz) ;
				return TRUE ;
			}
		}
	}
	return FALSE ;
}

static void delete_stz( STZ_PARAM *stz_info , int request_stz )
{
	int i ;
	int n ;
    STZ **stz_list ;
    STZ *stz_ptr ;

	stz_info->stz_list_size -- ; /* -- change list count for deletion -- */
	n = stz_info->stz_list_size ;
	stz_list = stz_info->stz_array ;

	/*-- last on list? - it just becomes inactive --*/
	if ( request_stz == stz_info->stz_list_size )
	{
		return ;
	}
	/*-- we don't want to lose this pointer --*/
	stz_ptr = stz_list[request_stz] ;
	/* ----------------------------------------------------------
		move the rest of the list down to eliminate the duplicate.
		The replacement entry will become the new, requested stz

		if there are, for instance, n stz pointers active, stz_list_size
		will be n. So the ordinal n-1 is the last active stz. In this
		function, after the first instruction, n will point to the last
		active stz. When we move the stz pointers down, when i = n-1,
		the nth is moved into n-1. So, in order not to lose the pointer,
		the deleted stz goes into the vacated nth spot
		 0       req       n-1  n  inactive  MAX_STZ - 1
		[ ] [ ] [ ] ...   [ ] [ ] [ ] ...   [ ]
	----------------------------------------------------------- */
	for ( i = request_stz ; i < n ; i ++ )
	{
		stz_list[i] = stz_list[i+1] ;
	}
	/* -- save the pointer, now inactive, for reuse -- */
	stz_list[n] = stz_ptr ;
}

static int delete_duplicate_stz(STZ_PARAM *stz_info, int request_stz)
{
	/* ---------------------------------------------------------------------
      if the requested_stz is identical to any earlier ones on the list,
      both for definition and output symbol, or if it contains a blocked
      definition , eliminate this entry and move the rest of the list down
      one. Return TRUE if this happens, otherwise FALSE
	  -----------------------------------------------------------------------*/

	STZ **list = stz_info->stz_array;
	const STZ *current = list[request_stz];
	int i;
	int pos;

	for (i = FIRST_STZ; i < request_stz; i++)
	{
		const STZ *prev = list[i];

		for (pos = FIRST_LEX_POS; pos < MAXLEX; pos++)
		{
			if (prev->output[pos] != current->output[pos])
				break;
			/* A differing definition can change the result even for the same output token. */
			if (prev->definitions[pos] != current->definitions[pos])
				return FALSE;
			if (current->output[pos] == FAIL)
			{
				delete_stz(stz_info, request_stz);
				return TRUE;
			}
		}
	}
	return FALSE ;
}

/* Dedicated evaluation routine for landmark words (MICRO_L). */
static int evaluate_micro_l( STAND_PARAM *stand )
{
	int i ;
	int desired_type ;
	int output_field ;
	int def_marked[MAXLEX][MAXDEF] = {{0}};
	int *orig_pos = stand->orig_str_pos ;
	int *sym_sel = stand->cur_sym_sel ;
	int *num_defs = stand->def_cnt ;
	LEXEME *lexemes = stand->lex_vector ;
	int n = bounded_lex_count(stand) ;
	/* Map landmark start state to expected lexicon token type. */
	switch ( stand->start_state )
	{
	case FEAT_L :
		desired_type = 1 ;
		output_field = FEATNAME ;
		break ;
	case FEAT_T :
		desired_type = 2 ;
		output_field = FEATTYPE ;
		break ;
	case FEAT_A :
		desired_type = 1 ;
		output_field = FEATAREA ;
		break ;
	default :
		return FALSE ;
	}
	/* -- read the symbols from the definitions into the lex_sym array -- */
	for (i = FIRST_LEX_POS ; i < n ; i++)
	{
		int j ;
		DEF *def ;
		orig_pos[i] = i ; /* we won't use compression here */
		sym_sel[i] = 0 ; /* -- start at 0 for each Lexeme -- */
		/* -- walk the def chain, counting the symbs and putting them
		into the array -- */
		for (j = 0, def = lexemes[i].DefList; def != NULL; def = def->Next, j++)
		{
			if (j >= MAXDEF)
				return FALSE ;
			stand->comp_lex_sym[i][j] = def->Type ;
			stand->def_array[i][j] = def ;
			/* Accept only the desired lexicon type or protected default definitions. */
			def_marked[i][j] = def->Type == desired_type || def->Protect ;
		}
		num_defs[i] = j ;
	}
	/*-- Now go through all the compositions, looking for those consisting
		only of unduplicated defs --*/
	do
	{
		int marked ;
		double seg_score ;

		check_for_interrupts();
		/* one duplicated def disqualifies this composition */
		for (i = n-1, marked = TRUE; i >= FIRST_LEX_POS; i--)
		{
			if (!def_marked[i][sym_sel[i]])
			{
				marked = FALSE ;
				break ;
			}
		}
		/* Accept fallback types with a LOW score instead of discarding them. */
		seg_score = (marked ? EXCELLENT : LOW) ;
		default_seg_val(sym_sel, n, stand->stz_info->segs, FALSE, output_field, seg_score) ;
		force_deposit(stand, ( n - 1)) ;
	} while ( select_next_composition(stand)) ;
	return get_next_stz(stand, FIRST_STZ) ; /* -- in case nothing was found -- */
}


int evaluator(STAND_PARAM *stand)
{

    int state ;
	STZ_PARAM *stz_info = stand->stz_info ;
	stz_info->stz_list_cutoff = INITIAL_STZ_CUTOFF ;
	state = stand->start_state ;

#ifdef OCCUPANCY_DEBUG
	if (state == EXTRA_STATE)
	{
		stz_info->stz_list_cutoff = 0.00 ;
	}
#endif
	stz_info->stz_list_size = FIRST_STZ ;
	stz_info->last_stz_output = FAIL ;

	if (stand->LexNum < FIRST_LEX_POS || stand->LexNum > MAXLEX)
		return FALSE ;

	/* Use landmark evaluation for states above EXTRA_STATE. */
	if (state > EXTRA_STATE)
	{
		return evaluate_micro_l(stand) ;
	}
	while (TRUE)
	{
		if (!first_composition(stand))
			return FALSE ;
		/* -- cycle through all the possible compositions -- */
		do
		{
			int target_len ;

			check_for_interrupts();
			target_len = prepare_target_pattern(stand) ;
			if (target_len == TARG_START)
			{
				continue ;
			}
			/* --------------------------------------------------------------
            We don't need to build a clause tree for each composition for
            MICRO_B and MACRO start states since we only want one
            segment.
			----------------------------------------------------------------*/
			switch (state)
			{
            case MACRO :
				shallow_clause_scan(stand, MACRO_C, target_len) ;
				break ;
            case MICRO_B :
				shallow_clause_scan(stand, ARC_C, target_len) ;
               break ;
            case EXTRA_STATE :
				/* Scan for occupancy only. */
				shallow_clause_scan(stand, EXTRA_C, target_len) ;
				break ;
			default :
				scan_clause_tree(stand, state, target_len) ;
			}
			/* ----------------------------------------------------------------
            If we don't check the list size, we may be checking the score
            of some previous result in the case where no standardization is
            found
			----------------------------------------------------------------- */
			if ((stz_info->stz_list_size > FIRST_STZ) && (!stand->analyze_complete) && (stz_info->stz_array[FIRST_STZ]->score >= load_value[EXCELLENT]))
			{
				break ;
			}
		} while (select_next_composition(stand)) ;
		if ((stz_info->stz_list_size > FIRST_STZ) && (stz_info->stz_array[FIRST_STZ]->score >= load_value[1]))
		{
			break ;
		}
		/* -- force a segment -- */
		if (state == MICRO_B)
		{
			force_arc_clause(stand) ;
			break ;
		}
#ifdef USE_FORCE_MACRO
		if (state == MACRO)
		{
			force_macro_clause(stand) ;
			break ;
		}
#endif
		if (state != MICRO_M)
		{
			break ;
		}
		if (!non_geocode_address(stand))
		{
			break ;
		}
		state = EXIT ;
	} /*-- end of while TRUE --*/
	return get_next_stz(stand, FIRST_STZ) ; /* -- in case nothing was found -- */
}


/* Initialize best_output and cur_sym_sel, and populate comp_lex_sym, def_array,
 * and def_cnt from the definitions in lex_vector. */
static int first_composition( STAND_PARAM *stand )
{
	int i ;

	int *sym_sel = stand->cur_sym_sel ;
	int *num_defs = stand->def_cnt ;
	LEXEME *lexemes = stand->lex_vector ;
	int n = stand->LexNum ;
	/* Read definition symbols into comp_lex_sym. */
	for (i = FIRST_LEX_POS; i < n; i++)
	{
		int j ;
		DEF *def ;
		sym_sel[i] = 0 ;
		/* Walk the def chain, counting and storing each symbol. */
		for (j = 0, def = lexemes[i].DefList; def != NULL; def = def->Next, j++)
		{
			if (j >= MAXDEF)
				return FALSE ;
			stand->comp_lex_sym[i][j] = def->Type ;
			stand->def_array[i][j] = def ;
		}
		num_defs[i] = j ;
	}
	return TRUE ;
}

static int prepare_target_pattern(STAND_PARAM *stand)
{
	int lex_pos;
	int target_pos = TARG_START;
	int *sym_sel = stand->cur_sym_sel ;
	SYMB *p_target = stand->target ;
	int *orig_pos = stand->orig_str_pos ;
	int n = bounded_lex_count(stand) ;
	NODE **g_function = stand->rules->gamma_matrix ;

	/* Compression emits at most one target symbol per lexeme. */
	for (lex_pos = FIRST_LEX_POS; lex_pos < n; lex_pos++)
	{
		SYMB in_symb = stand->comp_lex_sym[lex_pos][sym_sel[lex_pos]] ;
		/* ------------------------------------------------------------
			compress multiple words and stopwords - the idea is that
			any combination of LEFT and RIGHT compression tokens (words
			and stopwords, compress as a single word
		------------------------------------------------------------- */
		if ( !need_compression( stand , in_symb , lex_pos , target_pos ))
		{
			/* ---------------------------------------------------------
            If no compression, associate this lex_pos with the
            target_pos, put the symbol into the target and increment
            the target_pos. Otherwise, keep the same target_pos and
            discard symbol
			---------------------------------------------------------- */
			orig_pos[lex_pos] = target_pos ;
			p_target[target_pos++] = in_symb ;
		}
	}
	/*-- Terminate symb lists --*/
	p_target[target_pos] = FAIL ;
	/*-- But suppose we only have one symbol, and it is a stopword --*/
	if ( target_pos > TARG_START )
	{
		/*-- Set up the Aho-Corasick registry of output links --*/
		refresh_transducer( stand->registry , p_target , g_function ) ;
	}
	return target_pos ; /* -- return cardinal number of target symbols -- */
}

static int no_break( STAND_PARAM *stand , int n )
{
	int k = stand->lex_vector[n].EndMorph ;
	/* 0 is no break
	1 is set for semicolons, tabs and commas,
	2 for spaces */
	return (( stand->morph_array[k].Term  == 1 )? FALSE : TRUE ) ;
}


static int do_left_combine( STAND_PARAM *stand , int lex_pos , int target_pos )
{
	/*-- A LEFT_COMPRESS left compresses only if a LEFT_COMPRESS there to
		combine with --*/
	if (( target_pos == TARG_START ) || ( stand->target[target_pos - 1] != LEFT_COMPRESS ))
	{
		/*-- A RIGHT_COMPRESS also returns FALSE if it is at the start or
			if the previous token isn't a LEFT_COMPRESS. need_compression will
			deal with this --*/
		return FALSE ;
	}
	/*-- A break in the lex sequence suggests these two words don't
		belong together --*/
	if ( !no_break( stand , lex_pos - 1 ))
	{
		return FALSE ;
	}
	/*-- Okay, left compress it by giving it the same target position as the
		previous symbol --*/
	stand->orig_str_pos[lex_pos] = target_pos - 1 ; /* -- need to associate lex_pos
                            and target_pos for later decompression --*/
	return TRUE ; /*-- Indicate compression was done --*/
}


static int need_compression( STAND_PARAM *stand , SYMB a , int lex_pos , int target_pos )
{
	/*-- No stopwords are accepted, no matter what --*/
	if ( a == RIGHT_COMPRESS )
	{
		/*-- Does it combine with the last target symbol or the next? --*/
		if ( !do_left_combine( stand , lex_pos , target_pos ))
		{
			/* ---------------------------------------------------------------
            do a right combine by giving it the next position. Note that
            this allows the possibility of a STOPWORD with combining with
            TYPE or DIR tokens, but this is what we want in cases like EL
            CAMINO RD -- a RIGHT_COMPRESS may stray into the wrong field --
            deal with this when decompressing
			---------------------------------------------------------------- */
			stand->orig_str_pos[lex_pos] = target_pos ; /* -- target_pos does not
                                              advance if returning TRUE --*/
		}
		return TRUE ;
	}
	/* -----------------------------------------------------------------------
	everything that isn't a WORD must be accepted - we don't want to
	combine words that are used in parsing, - two direction words, for
	instance, one of which may be used as part of a street name, the other
	perhaps as a suffix direction.
	-------------------------------------------------------------------------*/
	if ( a != LEFT_COMPRESS )
	{
		return FALSE ;
	}
	/*-- compress the WORD --*/
	return do_left_combine(stand, lex_pos, target_pos) ;
}

static void scan_clause_tree(STAND_PARAM *stand,int start_state,int start_pos)
{
	int next_state = FAIL ;

	RULE_PARAM *rules = stand->rules ;
	KW ***output_link = rules->output_link ;
	SEG *segments = stand->stz_info->segs ;
	double sum = 0.00 ; /* -- running total for score calculation --*/
	int pos = start_pos ; /* -- one beyond the last symbol -- */
	int state = start_state ; /* --for the tran_table -- */
	int depth = START_DEPTH ; /* --how deep in the clause tree -- */
	int cl = 0 ;
	KW *keyw = NULL ;

	while (TRUE)
	{
        SEG *outer_seg ;
		while (TRUE)
		{
			SEG *inner_seg ;

			check_for_interrupts();
			if (keyw == NULL)
			{
				/*-- when we're out of keys for this class, get next class --*/
				if (++cl == MAX_CL)
				{
					/* -- no more states to transition to, so go up clause tree
					- unless there's nowhere to go -- */
					if (depth == START_DEPTH) return ; /* -- the exit -- */
					depth -- ;
					break ;
				}
				next_state = tran_table[state][cl] ;
				if (next_state == FAIL)
				{
					/*-- no transition, try next clause --*/
					continue ;
				}
				/* The registry is shifted right one node to account for total failure. */
				keyw = output_link[stand->registry[pos]][cl] ;
				if (keyw == NULL)
				{
					continue ;
				}
			} /* end of if keyword is NULL */

			/* -- skip pointless rules -- */
			if ((keyw->Length == pos) && (next_state != EXIT))
			{
				keyw = keyw->OutputNext ; /* -- the next key to check -- */
				continue ;
			}
			/* -- fill in this definition for output if it forms part of a
            completed stz -- */
			inner_seg = segments + depth ;
			inner_seg->End = pos - 1 ; /* -- ordinal numb of last sym in target -- */
			inner_seg->Key = keyw ;
			inner_seg->State = state ;
			inner_seg->Output = keyw->Output ;
			if (rules->collect_statistics)
			{
				keyw->hits ++ ;
				rules->total_key_hits ++ ;
			}
			/* -- running total in sum, segment total in Segment -- */
			sum += (inner_seg->Value = load_value[keyw->Weight] * weight_table[keyw->Type]) ;
			inner_seg->Start = pos - keyw->Length ;
			if (inner_seg->Start == 0)
			{
				/* -- all definitions have been matched: if this is a valid
				state, save the standardization , then head back up
				the tree -- */
				if (next_state == EXIT)
				{
					deposit_stz(stand,sum,depth) ;
				}
				/* -- keep the same cl,  state , depth and pos -- */
				sum -= inner_seg->Value ; /* -- restore the previous sum -- */
				keyw = keyw->OutputNext ; /* -- and get the next rule on the
                                              linked list -- */
				continue ;
			}
			/* -- begin a subtree at the new depth -- */
			pos = inner_seg->Start ;
			state = tran_table[state][cl] ;
			depth ++ ;
			cl = 0 ;
			keyw = NULL ; /* -- new start -- */
		} /* -- end of inner loop -- */
		/* -- restore the previous state from the seg before overwrite -- */
		outer_seg = segments + depth ;
		state = outer_seg->State ;
		if (depth != START_DEPTH)
		{
			sum -= outer_seg->Value ;
			pos = outer_seg->End + 1 ;
		}
		else
		{
			sum = 0.00 ;
			pos = start_pos ;
		}
		keyw = outer_seg->Key ;
		cl = keyw->Type ; /* -- the clause we were working on -- */
		keyw = keyw->OutputNext ; /* -- the next key to check -- */
	} /* -- end of outer loop -- */
}

/* Require a single complete rule for this class; if none matches, fallback
 * standardization handles the input. */
static void shallow_clause_scan(STAND_PARAM *stand , int cl, int pos)
{
	KW *kw ;

	RULE_PARAM *rules = stand->rules ;
	KW ***output_link = rules->output_link ;
	SEG * seg = stand->stz_info->segs ;
	seg->End = pos - 1 ;
	seg->Start = 0 ;
	for (kw = output_link[stand->registry[pos]][cl] ; kw != NULL; kw = kw->OutputNext)
	{
		/*-- once we get a short keyword, depart --*/
		if (kw->Length < pos) return ;
		/*-- fill in the rest of this definition for output if it forms part
         of a completed stz --*/
		seg->Output = kw->Output ;
		if (rules->collect_statistics)
		{
			seg->Key = kw ;
			kw->hits ++ ;
			rules->total_key_hits ++ ;
		}
#ifdef OCCUPANCY_DEBUG
		if (cl == EXTRA_C)
		{
			SYMB *ol ;
			printf( "\nRule is type %d (%s)\n: " , kw->Type , rule_type_names[kw->Type] ) ;
			printf( "Input : " ) ;
			for ( ol = kw->Input ; *ol != FAIL ; ol++ )
			{
				printf( "|%d (%s)|", *ol , in_symb_name( *ol )) ;
			}
			printf("\nOutput: ") ;
			/*-- output the output symbols --*/
			for (ol = kw->Output;*ol != FAIL;ol++)
			{
				printf("|%d (%s)|",*ol,out_symb_name(*ol)) ;
			}
			printf ("\nrank %d ( %f)\n",kw->Weight,load_value[kw->Weight]) ;
		}
#endif
		/* -- don't skew weights with these start states - so the cutoff is
         easier -- */
		deposit_stz(stand,load_value[kw->Weight],START_DEPTH) ;
	}
}

static int select_next_composition( STAND_PARAM *stand )
{
	int pos ;
	int *sym_sel = stand->cur_sym_sel ;
	int *num_defs = stand->def_cnt ;

	for ( pos = stand->LexNum - 1 ; pos >= FIRST_LEX_POS ; pos-- )
	{
		sym_sel[pos]++ ; /*-- Increase selector --*/
		if ( sym_sel[pos] < num_defs[pos] )
		{
			/*-- Not ready yet for turnover --*/
			return TRUE ;
		}
		sym_sel[pos] = 0 ; /*-- Reset selector --*/
	}
	return FALSE ;
}

/* Build a single-position fallback segment without a KW rule (handled by copy_best). */
static void make_singleton( SEG *segments, SYMB sym , int pos, int depth, double score )
{
	/* Segments run left to right while positions run right to left. */
	SEG *seg = segments + depth ;
	seg->Start = pos ;
	seg->End = pos ;
	seg->Value = score ;
	seg->Output = NULL ;
	seg->sub_sym = sym ;
}

static void deposit_stz( STAND_PARAM *stand , double sum , int depth )
{
	STZ_PARAM * stz_info = stand->stz_info ;
    STZ *cur_stz ;

	/*-- calculate the score here --*/
	double cur_score = (sum / (double) (depth + 1)) ;

	/*-- and apply the cutoff before doing all the work of putting it into
		the list --*/
	if ( cur_score < stz_info->stz_list_cutoff ) return ;

	/*-- need the score to get the pointer, need the pointer to copy the
		content --*/
	cur_stz = copy_stz( stand , cur_score ) ;

	/*-- Then add the content, once we have a pointer -- */
	if (stand->rules->collect_statistics && depth == START_DEPTH)
	{
		SEG *seg = stz_info->segs + START_DEPTH ;
		if (seg->Key != NULL)
		{
			cur_stz->build_key = seg->Key ;
		}
	}
	save_current_composition( stand , stz_info->segs,depth , cur_stz->output , cur_stz-> definitions ) ;
}

#define DUP_DECREMENT .0025

static STZ * copy_stz(STAND_PARAM *stand ,double current_score)
{
	/* -- sort it into the list and knock the last one off the list
      if it is MAX_STZ -- */
	/* -- Take the Score of the last remaining item as the new cutoff,
      if it is greater than the current cutoff -- */
	int i ;
	int last_on_list ;
	int n = bounded_lex_count(stand) ;
	STZ *cur_stz ;
	STZ_PARAM *stz_info = stand->stz_info ;
	STZ **stz_list = stz_info->stz_array ;

	/* -- Increase the list size only if it isn't full. If it is full, take
		the score of the last on the list (which we're going to knock off the
		list) as the new cutoff -- */

	if (stz_info->stz_list_size != MAX_STZ)
	{
		stz_info->stz_list_size++ ;
	}

	/* -- Get the pointer of the last on the list if the list is full (to be
      knocked off, or one beyond the previous last item (with undefined
      content) if the list isn't full. -- */
	last_on_list = stz_info->stz_list_size - 1 ;
	cur_stz = stz_list[last_on_list] ; /* -- implicitly discard contents -- */
	cur_stz->score = current_score ;
	cur_stz->raw_score = current_score ;

	/* Initialize the output including its terminator. */
	for (i = FIRST_LEX_POS; i <= n; i++)
	{
		cur_stz->output[i] = FAIL ;
	}
	/* -- boundary condition : last-1   last
                               [ ]     [ ]
      suppose the last - 1 has a score less than the current score - then
        it isn't copied into last, so cur_stz goes back into the slot
        from which it was just removed - nothing moves  -- */
	for (i = last_on_list;i > FIRST_STZ;i --)
	{
		/* -- Get the next pointer on the list and move it back if it has a
         lesser score. Otherwise we put the pointer to the new stz in the
         present position -- */
		STZ *next_stz = stz_list[i-1] ;
		if (current_score > next_stz->raw_score)
		{
			stz_list[i] = next_stz ;
		}
		else
		{
			if (current_score == next_stz->raw_score)
			{
				/* Tie-break by insertion order: first come, first served. */
				cur_stz->score = next_stz->score - DUP_DECREMENT ;
			}
			break ;
		}
	}
	stz_list[i] = cur_stz ;
	if (stz_info->stz_list_size == MAX_STZ)
	{
		stz_info->stz_list_cutoff = stz_list[last_on_list]->score ;
	}
	return cur_stz ; /* -- tell the caller where we put it -- */
}

/* Align current output symbols to lexemes using the active sym_sel composition;
 * must run at deposit time while lexemes and sym_sel still match. */
static void save_current_composition(STAND_PARAM *stand,SEG *segments, int depth, SYMB *best_output , DEF **best_defs)
{
	int lex_pos ;
	int level ;
	int n = bounded_lex_count(stand) ;
	int *sym_sel = stand->cur_sym_sel ;

	/* Record selected definitions because the same input token can standardize
	 * differently by type (for example W as SINGLE vs WEST as DIRECT). */

	for (lex_pos = FIRST_LEX_POS; lex_pos < n; lex_pos++)
	{
		best_defs[lex_pos] = stand->def_array[lex_pos][sym_sel[lex_pos]] ;
	}
	best_defs[lex_pos] = NULL ;

	/* Segments run right to left while each segment's content runs left to right. */

	for (level = depth, lex_pos = FIRST_LEX_POS; level >= START_DEPTH; level--)
	{
		SEG *seg = &segments[level] ;
		SYMB *sym_ptr = seg->Output ;
		if (sym_ptr == NULL)
		{
			lex_pos = copy_best( stand , sym_sel , seg->sub_sym , lex_pos , best_output ) ;
			continue ;
		}
		for ( ; *sym_ptr != FAIL ; sym_ptr ++ )
		{
			lex_pos = copy_best( stand , sym_sel , *sym_ptr , lex_pos , best_output ) ;
		}
   }
}

/* Decompress stopword and word sequences back onto lexeme positions. */
static int copy_best( STAND_PARAM *stand , const int *sym_sel , SYMB output_symb , int beg , SYMB *best_output )
{
	int lex_pos ;
	int next_target_pos ;
	int n = Min(stand->LexNum, MAXLEX) ;
	const int *orig_pos = stand->orig_str_pos ;

	if (beg < FIRST_LEX_POS || beg >= n)
		return beg;

	next_target_pos = orig_pos[beg] + 1 ;
	/* Expand this symbol over the lexemes compressed into its target position. */
	for (lex_pos = beg; lex_pos < n && orig_pos[lex_pos] < next_target_pos; lex_pos++)
	{
		/* Move an errant RIGHT_COMPRESS token back into STREET when possible. */

		if (( lex_pos > FIRST_LEX_POS ) && ( output_symb != STREET ) && ( stand->comp_lex_sym[lex_pos][sym_sel[lex_pos]] == RIGHT_COMPRESS ) && ( best_output[lex_pos - 1] == STREET ))
		{
			best_output[lex_pos] = STREET ;
		}
		else
		{
			best_output[lex_pos] = output_symb ;
		}
	}
	return lex_pos ;
}

/* Scan row i of comp_lex_sym for sym; returns the matching index or FAIL. */
static int lex_has_def(STAND_PARAM *stand, int i, SYMB sym)
{
	int j ;
	int *num_defs = stand->def_cnt ;
	if (i < FIRST_LEX_POS || i >= MAXLEX)
		return FAIL ;
	for (j = 0; j < num_defs[i]; j ++)
	{
		if (stand->comp_lex_sym[i][j] == sym)
		{
			return j ;
		}
	}
	return FAIL ;
}

static int have_schema_symbol(const int *check_dir,SYMB sym)
{
	if (check_dir != NULL)
	{
		if (check_dir[sym])
		{
			return TRUE ;
		}
	}
	return FALSE ;
}

/* When use_default_sym is set, initialize sym_sel to 0 (the first definition,
 * which always exists) so save_current_composition has a valid selection. */
#define DEPTH_POS (num_lexes - 1 - depth)

static void default_seg_val( int *sym_sel, int num_lexes, SEG *segments, int use_default_sym, SYMB sym, double score )
{
	int depth ;
	for (depth = FIRST_LEX_POS ;depth < num_lexes;depth ++)
	{
		if (use_default_sym)
		{
			sym_sel[DEPTH_POS] = 0 ;
		}
		make_singleton(segments,sym,DEPTH_POS,depth,score) ;
	}
}

/* If in_sym is present at pos, assign out_sym as sub_sym at depth in seg. */
static int modify_position(STAND_PARAM *stand, SEG *seg, int depth, int pos, SYMB in_sym, SYMB out_sym)
{
	int sel ;
	if (pos < FIRST_LEX_POS || pos >= MAXLEX || depth < START_DEPTH || depth >= MAXLEX)
		return FALSE ;
	sel = lex_has_def(stand, pos, in_sym) ;
	if (sel != FAIL)
	{
		seg[depth].sub_sym = out_sym ;
		stand->cur_sym_sel[pos] = sel ;
		return TRUE ;
	}
	return FALSE ;
}

/* Modify position only when out_sym is present in the reference dataset schema. */
static int schema_modify_position( STAND_PARAM  *stand , SEG *segments , int depth , int lex_pos , SYMB in_sym , SYMB out_sym )
{
	if (have_schema_symbol(stand->have_ref_att, out_sym))
	{
		return modify_position(stand, segments, depth, lex_pos, in_sym, out_sym) ;
	}
	return FALSE ;
}



/* Force standardization on an arc clause using the reference schema as a guide
 * after first_composition() has populated comp_lex_sym. */
static void force_arc_clause( STAND_PARAM *stand )
{
	int lex_start ;
	int lex_end ;
	int depth ;
	STZ_PARAM * stz_info = stand->stz_info ;
	int num_lexes = stand->LexNum ;
	default_seg_val( stand->cur_sym_sel , num_lexes , stz_info->segs , ARC_C , STREET , VERY_LOW_WEIGHT ) ;
	depth = lex_start = 0 ;
	lex_end = num_lexes -1 ;
	/*-- look for a SUFDIR in the last position --*/
	if (lex_start < lex_end - 1 &&
		schema_modify_position(stand, stz_info->segs, depth, lex_end, DIRECT, SUFDIR))
	{
		lex_end-- ;
		depth ++ ;
	}
	/*-- look for a SUFTYP --*/
	if (lex_start < lex_end - 1 &&
		schema_modify_position(stand, stz_info->segs, depth, lex_end, TYPE, SUFTYP))
	{
		lex_end-- ;
	}
	depth = num_lexes - 1 ;
	if (lex_start < lex_end - 1 &&
		schema_modify_position(stand, stz_info->segs, depth, lex_start, DIRECT, PREDIR))
	{
		lex_start++ ;
		depth -- ;
	}
	if (lex_start < lex_end - 1 &&
		schema_modify_position(stand, stz_info->segs, depth, lex_start, TYPE, PRETYP))
	{
		lex_start++ ;
	}
	force_deposit(stand, (stand->LexNum-1)) ;
}

#ifdef USE_FORCE_MACRO
static void force_macro_clause(STAND_PARAM *stand)
{
	static const struct { SYMB in; SYMB out; } mappings[] = {
		{ PCH,    POSTAL }, { PCT,   POSTAL },
		{ QUINT,  POSTAL }, { QUAD,  POSTAL },
		{ NUMBER, POSTAL }, { MIXED, POSTAL },
		{ NATION, NATION }, { PROV,  PROV },
		{ CITY,   CITY },   { WORD,  CITY }
	};
	SEG *segments = stand->stz_info->segs;
	int n = stand->LexNum;
	int pos;

	default_seg_val(stand->cur_sym_sel, n, segments, MACRO_C, POSTAL, VERY_LOW_WEIGHT);
	for (pos = 0; pos < n; pos++)
	{
		int depth = n - 1 - pos;
		size_t i;

		for (i = 0; i < lengthof(mappings); i++)
		{
			if (modify_position(stand, segments, depth, pos, mappings[i].in, mappings[i].out))
				break;
		}
	}
	force_deposit(stand, n - 1);
}
#endif
/* Fallback for unknown tokens: assign a very low non-zero score. */
static void force_deposit( STAND_PARAM *stand , int depth )
{
	double sum = 0.00 ;
	int level ;
	SEG *segments = stand->stz_info->segs ;
	for (level = depth; level >= START_DEPTH; level--)
	{
		sum += segments[level].Value ;
	}
	deposit_stz( stand , sum , depth ) ;
}

static int non_geocode_address(STAND_PARAM *stand)
{
	int pos;

	for (pos = FIRST_LEX_POS; pos < stand->LexNum; pos++)
	{
		if (lex_has_def(stand, pos, RR) != FAIL || lex_has_def(stand, pos, BOXH) != FAIL)
			return TRUE;
	}
	return FALSE;
}

/* Print the raw token elements. */
void output_raw_elements( STAND_PARAM * stand , ERR_PARAM *err_p )
{
	int stz_no ;
	int n ;
	int lex_pos ;
	DEF *def ;
    STZ **stz_list;

	STZ_PARAM *stz_info = stand->stz_info ;
	if (err_p == NULL)
	{
		printf("Input tokenization candidates:\n") ;
	}
	else
	{
		pagc_error(err_p, "Input tokenization candidates:");
	}
	for (lex_pos = FIRST_LEX_POS;lex_pos < stand->LexNum;lex_pos ++)
	{
		for ( def = stand->lex_vector[lex_pos].DefList; def != NULL; def = def->Next)
		{
			if (err_p == NULL)
			{
				printf("\t(%d) std: %s, tok: %d (%s)\n",lex_pos,((def->Protect )? stand->lex_vector[lex_pos].Text : def->Standard),def->Type,in_symb_name(def->Type));
			}
			else
			{
				snprintf( err_p->error_buf , MAXSTRLEN , "\t(%d) std: %s, tok: %d (%s)\n" , lex_pos , (def->Protect ? stand->lex_vector[lex_pos].Text : def->Standard) , def->Type , in_symb_name( def->Type ));
				register_error( err_p ) ;
			}
		}
	}
	n = stz_info->stz_list_size ;
	stz_list = stz_info->stz_array ;
	for ( stz_no = FIRST_STZ ; stz_no < n ; stz_no ++ )
	{
		STZ *cur_stz = stz_list[stz_no] ;
		if ( err_p == NULL )
		{
			printf( "Raw standardization %d with score %f:\n" , ( stz_no  ) , cur_stz->score ) ;
		}
		else
		{
			pagc_error(err_p, "Raw standardization %d with score %f:\n", stz_no, cur_stz->score);
		}
		for ( lex_pos = FIRST_LEX_POS ; lex_pos < stand->LexNum ; lex_pos ++ )
		{
            SYMB k;
			def = cur_stz->definitions[lex_pos] ;
			/* Handle trailing STOPWORD. */
			k = cur_stz->output[lex_pos] ;
			if ( err_p == NULL )
			{
				printf( "\t(%d) Input %d (%s) text %s mapped to output %d (%s)\n" , lex_pos , def->Type , in_symb_name( def->Type ) , (( def->Protect )? stand->lex_vector[lex_pos].Text : def->Standard ) , k , (( k == FAIL )? "NONE" : out_symb_name( k ))) ;
			}
			else
			{
				snprintf( err_p->error_buf , MAXSTRLEN , "\t(%d) Input %d (%s) text %s mapped to output %d (%s)\n" , lex_pos , def->Type , in_symb_name( def->Type ) , (def->Protect ? stand->lex_vector[lex_pos].Text : def->Standard) , k , (( k == FAIL )? "NONE" : out_symb_name( k ))) ;
				register_error( err_p ) ;
			}
			if ( k == FAIL ) break ;
		}
	}
	fflush( stdout ) ;
}

