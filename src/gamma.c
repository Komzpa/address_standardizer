/* -- gamma.c

This file reads the rules file into memory and sets up the rule
lookup structures. These are based on the optimized Aho-Corasick
algorithms in Watson (1994).

Copyright (c) 2008 Walter Bruce Sinclair

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

*/
/* For pagc-0.4.0 : last revised 2010-11-01 */

#undef DEBUG
//#define DEBUG

#include <stdlib.h>
#include <stdio.h>
#include <stddef.h>
#include "pagc_api.h"
#include "gamma.h"

#ifdef BUILD_API
#include "pagc_std_api.h"
#endif

/* -- local prototypes -- */
static int initialize_link( ERR_PARAM *, KW *** , NODE ) ;
static void classify_link( KW ***, KW *, NODE , SYMB , SYMB  ) ;
static void add_failure_linkage( KW ***, NODE , NODE  ) ;
static NODE **precompute_gamma_function( ERR_PARAM *, NODE ** , KW ***, NODE  ) ;

static double load_value[ NUMBER_OF_WEIGHTS ] = {
   0.00, 0.325, 0.35 , 0.375 , 0.4 ,
   0.475 , 0.55, 0.6 , 0.65 , 0.675 ,
   0.7 , 0.75 , 0.8 , 0.825 , 0.85 ,
   0.9 , 0.95 , 1.00 } ;

/*---------------------------------------------------------------------------
gamma.c (refresh_transducer)
called by analyze.c (prepare_target_pattern)
The registry of matching keywords is regenerated with the use of the
precomputed Gamma function, Output Links and the current target.
----------------------------------------------------------------------------*/
void refresh_transducer( NODE *r ,
                         const SYMB *S ,
                         NODE **gamma_function ) {
   NODE q ;
   int i ;

   i = 0 ;
   q = r[ i ] = EPSILON ;
   while ( S[ i ] != FAIL ) {
      q = gamma_function[ q ][ S[ i ] ] ;
      i++ ;
      r[ i ] = q ;
   }
}

/*---------------------------------------------------------------------------
gamma.c (is_input_symbol)
called by gamma.c (create_rules)
----------------------------------------------------------------------------*/
int is_input_symbol( SYMB sym ) {

   if ( sym >= MAXINSYM ||
        sym < 0 )
      return FALSE ;
   return TRUE ;
}

/*---------------------------------------------------------------------------
gamma.c (is_output_symbol)
called by gamma.c (create_rules)
----------------------------------------------------------------------------*/
int is_output_symbol( SYMB sym ) {
   if ( sym > MAXOUTSYM ||
        sym < 0 )
      return FALSE ;
   return TRUE ;
}

static NODE *create_trie_node(ERR_PARAM *err_p) {
   NODE *node = pagc_calloc(MAXINSYM, sizeof(*node), err_p);
   SYMB a;

   if (!node)
      return NULL;
   for (a = 0; a < MAXINSYM; a++)
      node[a] = FAIL;
   return node;
}

/* The caller owns the storage, including any partial allocation. */
static int init_rule_storage(RULE_PARAM *r_p, NODE ***trie, ERR_PARAM *err_p) {
   r_p->rule_space = pagc_calloc(RULESPACESIZE, sizeof(*r_p->rule_space), err_p);
   if (!r_p->rule_space)
      return FALSE;

   *trie = pagc_calloc(MAXNODES, sizeof(**trie), err_p);
   if (!*trie)
      return FALSE;

   (*trie)[EPSILON] = create_trie_node(err_p);
   if (!(*trie)[EPSILON])
      return FALSE;
   r_p->num_nodes = EPSILON + 1;

   r_p->output_link = pagc_calloc(MAXNODES, sizeof(*r_p->output_link), err_p);
   if (!r_p->output_link)
      return FALSE;
   r_p->key_space = pagc_calloc(MAXRULES, sizeof(*r_p->key_space), err_p);
   return r_p->key_space && initialize_link(err_p, r_p->output_link, EPSILON);
}

#ifdef BUILD_API

RULES *rules_init(ERR_PARAM *err_p) {
   RULES *rules = pagc_calloc(1, sizeof(*rules), err_p);

   if (!rules)
      return NULL;
   rules->err_p = err_p;
   rules->last_node = EPSILON;
   rules->r_p = pagc_calloc(1, sizeof(*rules->r_p), err_p);
   if (!rules->r_p || !init_rule_storage(rules->r_p, &rules->Trie, err_p)) {
      rules_free(rules);
      return NULL;
   }

   rules->r = rules->r_p->rule_space;
   rules->rule_end = rules->r + RULESPACESIZE;
   return rules;
}

int rules_add_rule(RULES *rules, int num, const int *rule) {
   int i;
   int w;
   SYMB t;
   SYMB *rule_start;
   SYMB *r;
   NODE u;
   NODE **trie;
   KW *key;
   KW ***links;

   if (!rules)
      return 1;
   if (!rules->r_p)
      return 2;
   if (rules->ready)
      return 3;
   if (rules->rule_number >= MAXRULES) {
      pagc_error(rules->err_p, "rules_add_rule: Too many rules are being added.");
      return 4;
   }

   links = rules->r_p->output_link;
   trie = rules->Trie;
   r = rules->r;
   key = &rules->r_p->key_space[rules->rule_number];
   u = EPSILON;
   rule_start = r;
   if (rule_start > rules->rule_end) {
      pagc_error(rules->err_p, "rules_add_rule: Too many rules for allocated memory.");
      return 5;
   }

   for (i = 0;; i++, r++) {
      if (i >= num) {
         pagc_error(rules->err_p, "rules_add_rule: invalid rule structure.");
         return 6;
      }

      *r = rule[i];
      if (*r == FAIL) {
         if (i == 0)
            return 0;
         break;
      }
      if (!is_input_symbol(*r)) {
         pagc_error(rules->err_p, "rules_add_rule: Bad Input Token %d at rule %d", *r,
                    rules->rule_number);
         return 7;
      }

      if (trie[u][*r] == FAIL) {
         if (++rules->last_node >= MAXNODES) {
            pagc_error(rules->err_p, "rules_add_rule: Too many nodes in gamma function");
            return 8;
         }
         trie[u][*r] = rules->last_node;
         trie[rules->last_node] = create_trie_node(rules->err_p);
         if (!trie[rules->last_node])
            return 9;
         rules->r_p->num_nodes = rules->last_node + 1;
         if (!initialize_link(rules->err_p, links, rules->last_node)) {
            return 10;
         }
      }
      u = trie[u][*r];
   }

   key->Input = rule_start;
   key->Length = i;
   if (key->Length == 0) {
      pagc_error(rules->err_p, "rules_add_rule: Error 0 length rule #%d", rules->rule_number);
      return 11;
   }

   /* Output tokens follow the input terminator. */
   r++;
   rule_start = r;
   while (TRUE) {
      i++;
      if (i >= num) {
         pagc_error(rules->err_p, "rules_add_rule: invalid rule structure.");
         return 6;
      }
      *r = rule[i];
      if (*r == FAIL)
         break;
      if (!is_output_symbol(*r)) {
         pagc_error(rules->err_p, "rules_add_rule: Rule File: Non-Token %d in Rule #%d\n", *r,
                    rules->rule_number);
         return 7;
      }
      r++;
   }
   key->Output = rule_start;

   /* The final two tokens are the rule type and weight. */
   if (i + 2 >= num) {
      pagc_error(rules->err_p, "rules_add_rule: rule too short, missing type/weight tokens.");
      return 6;
   }
   t = rule[i + 1];
   w = rule[i + 2];
   if (t < 0 || t >= MAX_CL) {
      pagc_error(rules->err_p, "rules_add_rule: Rule File: Bad Type %d in Rule #%d\n", t,
                 rules->rule_number);
      return 7;
   }
   if (w < 0 || w >= NUMBER_OF_WEIGHTS) {
      pagc_error(rules->err_p, "rules_add_rule: Rule File: Bad Weight %d in Rule #%d\n", w,
                 rules->rule_number);
      return 7;
   }

   classify_link(links, key, u, w, t);

   rules->rule_number++;
   rules->r = r + 1;
   return 0;
}

int rules_ready(RULES *rules) {
   if (!rules)
      return 1;
   if (!rules->r_p)
      return 2;
   if (rules->ready)
      return 3;

   rules->r_p->rules_read = rules->rule_number;

   if (++rules->last_node >= MAXNODES) {
      pagc_error(rules->err_p, "rules_ready: Too many nodes in gamma function");
      return 4;
   }

   rules->r_p->num_nodes = rules->last_node;

   rules->r_p->gamma_matrix = precompute_gamma_function(
       rules->err_p, rules->Trie, rules->r_p->output_link, rules->last_node);
   pagc_free_2d(rules->Trie, rules->last_node);
   rules->Trie = NULL;
   if (!rules->r_p->gamma_matrix)
      return 5;

   rules->ready = 1;
   return 0;
}

void rules_free(RULES *rules) {
   int num_nodes = 0;

   if (!rules)
      return;

   if (rules->r_p != NULL) {
      num_nodes = rules->r_p->num_nodes;
      if (num_nodes < 0)
         num_nodes = 0;
      else if (num_nodes > MAXNODES)
         num_nodes = MAXNODES;
      rules->r_p->num_nodes = num_nodes;
   }

   pagc_free_2d(rules->Trie, num_nodes);
   destroy_rules(rules->r_p);
   free(rules);
}

#else

/* The file contains input tokens, -1, output tokens, -1, type and weight. */
static int read_rule_file(FILE *rule_file, RULE_PARAM *r_p, NODE **trie, ERR_PARAM *err_p) {
   SYMB t;
   NODE u;
   int i;
   int w;
   int rule_number = 0;
   int last_node = EPSILON;
   SYMB *rule_start;
   SYMB *r;
   SYMB *rule_end = r_p->rule_space + RULESPACESIZE;
   KW *key;
   KW ***links = r_p->output_link;

   for (r = r_p->rule_space; !feof(rule_file); r++, rule_number++) {
      if (rule_number >= MAXRULES) {
         CLIENT_ERR(err_p);
         pagc_error(err_p, "create_rules: Too many rules in file");
         return FALSE;
      }
      key = r_p->key_space + rule_number;
      u = EPSILON;
      rule_start = r;
      if (rule_start > rule_end) {
         pagc_error(err_p, "create_rules: Too many rules for allocated memory");
         return FALSE;
      }
      for (i = 0;; i++, r++) {
         fscanf(rule_file, "%d", r);
         if (*r == FAIL)
            break;
         if (!is_input_symbol(*r)) {
            CLIENT_ERR(err_p);
            pagc_error(err_p, "create_rules: Rule file: Bad Input Token %d at rule %d", *r,
                       rule_number);
            return FALSE;
         }

         if (trie[u][*r] == FAIL) {
            if (++last_node >= MAXNODES) {
               pagc_error(err_p, "create_rules: Too many nodes in gamma function");
               return FALSE;
            }
            r_p->num_nodes = last_node + 1;
            trie[u][*r] = last_node;
            trie[last_node] = create_trie_node(err_p);
            if (!trie[last_node])
               return FALSE;
            if (!initialize_link(err_p, links, last_node)) {
               return FALSE;
            }
         }
         u = trie[u][*r];
      }
      if (i == 0) /* A leading FAIL marks the end of the file. */
         break;
      key->Input = rule_start;
      key->Length = i;
      if (key->Length == 0) {
         CLIENT_ERR(err_p);
         pagc_error(err_p, "create_rules: Error Rule File: 0 length rule #%d", rule_number);
         return FALSE;
      }

      /* Output tokens follow the input terminator. */
      r++;
      rule_start = r;
      while (TRUE) {
         fscanf(rule_file, "%d", r);
         if (*r == FAIL)
            break;
         if (!is_output_symbol(*r)) {
            pagc_error(err_p, "create_rules: Rule File: Non-Token %d in Rule #%d\n", *r,
                       rule_number);
            return FALSE;
         }
         r++;
      }
      key->Output = rule_start;

      /* The final two tokens are the rule type and weight. */
      fscanf(rule_file, "%d", &t);
      fscanf(rule_file, "%d", &w);

      classify_link(links, key, u, w, t);
   }

   r_p->rules_read = rule_number;
   return TRUE;
}

RULE_PARAM *create_rules(const char *rule_name, PAGC_GLOBAL *glo_p) {
   ERR_PARAM *err_p = glo_p->process_errors;
   RULE_PARAM *r_p = pagc_calloc(1, sizeof(*r_p), err_p);
   NODE **trie = NULL;
   FILE *rule_file;
   int loaded;

   if (!r_p)
      return NULL;

   rule_file = open_aux_file(glo_p, rule_name);
   if (rule_file == NULL) {
      free(r_p);
      return NULL;
   }

   r_p->num_nodes = EPSILON + 1;
   loaded = init_rule_storage(r_p, &trie, err_p) && read_rule_file(rule_file, r_p, trie, err_p);
   fclose(rule_file);

   if (loaded && r_p->num_nodes >= MAXNODES) {
      pagc_error(err_p, "create_rules: Too many nodes in gamma function");
      loaded = FALSE;
   }
   if (loaded) {
      r_p->gamma_matrix =
          precompute_gamma_function(err_p, trie, r_p->output_link, r_p->num_nodes);
   }
   pagc_free_2d(trie, r_p->num_nodes);
   if (r_p->gamma_matrix == NULL) {
      destroy_rules(r_p);
      return NULL;
   }

   if (glo_p->log_init) {
      CLIENT_ERR(err_p);
      pagc_error(err_p, "create_rules: Rules installed with %d nodes and %d rules",
                 r_p->num_nodes, r_p->rules_read);
   }
   return r_p;
}

#endif

/*---------------------------------------------------------------------------
gamma.c (destroy_rules)
----------------------------------------------------------------------------*/
void destroy_rules(RULE_PARAM *r_p) {
   if (!r_p)
      return;

   DBG("destroy_rules 1");
   free(r_p->rule_space);
   DBG("destroy_rules 2");
   free(r_p->key_space);
   DBG("destroy_rules 3");
   pagc_free_2d(r_p->output_link, r_p->num_nodes);
   DBG("destroy_rules 4");
   pagc_free_2d(r_p->gamma_matrix, r_p->num_nodes);
   DBG(" destroy_rules 5");
   free(r_p);
}

static int initialize_link(ERR_PARAM *err_p, KW ***links, NODE node) {
   links[node] = pagc_calloc(MAX_CL, sizeof(KW *), err_p);
   return links[node] != NULL;
}

/*---------------------------------------------------------------------------
gamma.c (classify_link)
called by gamma.c (create_rules)
----------------------------------------------------------------------------*/
static void classify_link( KW ***o_l , /* -- 2006-11-02 : arg -- */
                           KW *k ,
                           NODE u ,
                           SYMB w ,
                           SYMB c ) {

   /* -- classification by clause type -- */
   KW * last_key ;
   KW * penult ;

   k -> hits = 0 ;
   k -> best = 0 ;
   k -> Type = c ;
   k -> Weight = w ;
   last_key = o_l[ u ][ c ] ; /* -- 2006-11-02 : arg -- */
   if ( last_key == NULL ) {
      o_l[ u ][ c ] = k ; /* -- 2006-11-02 : arg -- */

   } else {
      /* -- if the same input symbols are used... -- */
      while ( ( penult = last_key -> OutputNext ) != NULL )
          last_key = penult ;
      last_key -> OutputNext = k ;
   }
   /* -- initialize in anticipation of failure extensions -- */
   k -> OutputNext = NULL ;

}

/*---------------------------------------------------------------------------
gamma.c (add_failure_linkage)
called by gamma.c (precompute_gamma_function)
----------------------------------------------------------------------------*/
static void add_failure_linkage( KW ***o_l ,
                                 NODE x ,
                                 NODE u ) {
   /* -- called by precompute_gamma_function
      -- x is the node in the failure function of the node u
      -- classification by clause type -- */
   KW *k ;
   KW *fk ;
   int cl ;

   for ( cl = 0 ;
         cl < MAX_CL ;
         cl++ ) {
      /* -- append the failure keys for each class to the end of the
         appropriate chain -- */
      fk = o_l[ x ][ cl ] ;
      k = o_l[ u ][ cl ] ;
      if ( k == NULL ) {
         o_l[ u ][ cl ] = fk ;
      } else {
         /* -- since the chain will be already null-terminated, we only find
            the end of the chain if fk is non-null -- */
         if ( fk != NULL ) {
            /* -- append to the end of the list and make sure that the longer
               lengths go first - this is probably redundant. -- */
            while ( k -> OutputNext != NULL ) {
               k = k -> OutputNext ;
            }
            k -> OutputNext = fk ;
         }
      }
   }
}

/* Visit each trie node after its failure transition has been computed. */
static int populate_gamma(NODE **gamma, NODE **trie, KW ***links,
                          NODE *failure, NODE *queue, NODE n) {
   int head = 0;
   int tail = 0;
   SYMB a;

   for (a = 0; a < MAXINSYM; a++) {
      NODE child = trie[EPSILON][a];

      if (child == FAIL)
         child = EPSILON;
      if (child < EPSILON || child >= n)
         return FALSE;
      gamma[EPSILON][a] = child;
      failure[child] = EPSILON;
      if (child != EPSILON) {
         if (tail >= n)
            return FALSE;
         queue[tail++] = child;
      }
   }

   while (head < tail) {
      NODE node = queue[head++];
      NODE fallback = failure[node];

      add_failure_linkage(links, fallback, node);
      for (a = 0; a < MAXINSYM; a++) {
         NODE child = trie[node][a];

         if (child == FAIL) {
            gamma[node][a] = gamma[fallback][a];
         } else {
            if (child < EPSILON || child >= n || tail >= n)
               return FALSE;
            queue[tail++] = child;
            gamma[node][a] = child;
            failure[child] = gamma[fallback][a];
         }
      }
   }
   return TRUE;
}

static NODE **precompute_gamma_function(ERR_PARAM *err_p, NODE **trie,
                                         KW ***links, NODE n) {
   NODE **gamma = NULL;
   NODE *failure;
   NODE *queue;

   if (n <= EPSILON)
      return NULL;
   failure = pagc_calloc(n, sizeof(*failure), err_p);
   if (!failure)
      return NULL;
   queue = pagc_calloc(n, sizeof(*queue), err_p);
   if (queue)
      gamma = pagc_calloc_2d(n, MAXINSYM, sizeof(**gamma), err_p);
   if (gamma && !populate_gamma(gamma, trie, links, failure, queue, n)) {
      pagc_free_2d(gamma, n);
      gamma = NULL;
   }

   free(queue);
   free(failure);
   return gamma;
}

static const char *rule_type_names[] = {
   "MACRO" , "MICRO" , "ARC" , "CIVIC" , "EXTRA"
} ;

/* =========================================
gamma.c (output_rule_statistics)
stdio.h (printf,fprintf,fflush,fclose)
===========================================*/
#ifdef BUILD_API
int output_rule_statistics( RULE_PARAM *r_p, ERR_PARAM *err_p ) {
#else
int output_rule_statistics( RULE_PARAM *r_p ,
                            ERR_PARAM *err_p ,
                            char *name ,
                            DS_Handle _file_sys_p ) {
#endif
   int i ;
   int found_count ;
   int n ;
   SYMB *OL ;
   FILE *sts_file = NULL ;
   KW * k ;
   KW * k_s ;
   double hit_frequency ;
   double best_frequency ;

#ifdef BUILD_API
   (void)err_p;
#endif
   if ( !r_p -> collect_statistics ) {
      printf( "Statistics were not collected\n" ) ;
      return FALSE ;
   }

#ifndef BUILD_API
   if ( name != NULL && name[ 0 ] != SENTINEL ) {
      sts_file = pagc_open_allocated_file("sts", name, "wb+", _file_sys_p, err_p);
      if (sts_file == NULL) {
         return FALSE;
      }
   }
#endif

   /* -- cycle through the keys -- */
   n = r_p -> rules_read ;
   k_s = r_p -> key_space ;
   for ( i = 0 , found_count = 0 ;
         i < n ;
         i++ ) {
      k = k_s + i ;
      if ( k -> hits == 0 ) {
         continue ;
      }

      found_count++ ;
      if ( sts_file == NULL ) {
         printf( "\nRule %d is of type %d (%s)\n: " ,
                 i ,
                 k -> Type ,
                 rule_type_names[ k -> Type ] ) ;
         printf( "Input : " ) ;
      } else {
         fprintf( sts_file ,
                  "\nRule %d is of type %d (%s)\n: " ,
                  i ,
                  k -> Type ,
                  rule_type_names[ k -> Type ]  ) ;
         fprintf( sts_file ,
                  "Input : " ) ;
      }
      for ( OL = k -> Input ;
            *OL != FAIL ;
            OL++ ) {
         if ( sts_file == NULL ) {
             printf( "|%d (%s)|" ,
                     *OL ,
                     in_symb_name( *OL ) ) ;
         } else {
             fprintf( sts_file ,
                      "|%d (%s)|" ,
                      *OL ,
                      in_symb_name( *OL ) ) ;
         }
      }
      if ( sts_file == NULL ) {
         printf( "\nOutput: " ) ;

      } else {
         fprintf( sts_file ,
                  "\nOutput: " ) ;
      }
      /* -- output the output symbols -- */
      for ( OL = k -> Output ;
            *OL != FAIL ;
            OL++ ) {
         if ( sts_file == NULL ) {
            printf( "|%d (%s)|" ,
                    *OL ,
                    out_symb_name( *OL ) ) ;
         } else {
            fprintf( sts_file ,
                     "|%d (%s)|" ,
                     *OL ,
                     out_symb_name( *OL ) ) ;
         }
      }
      if ( sts_file == NULL ) {
         printf ( "\nrank %d ( %f): hits %d out of %d\n" ,
                  k -> Weight ,
                  load_value[ k -> Weight ] ,
                  k->hits,
                  r_p -> total_key_hits ) ;
      } else {
         hit_frequency = ( ( double ) k -> hits ) / ( ( double ) r_p -> total_key_hits ) ;
         best_frequency = ( ( double )  k -> best ) / ( ( double ) r_p -> total_best_keys ) ;
         fprintf( sts_file ,
                  "\nrank %d ( %f): hit frequency: %f, best frequency: %f" ,
                  k -> Weight ,
                  load_value[ k -> Weight ] ,
                  hit_frequency ,
                  best_frequency ) ;
         fprintf ( sts_file ,
                   "\n%d hits out of %d, best %d out of %d\n" ,
                   k->hits, r_p -> total_key_hits, k-> best, r_p -> total_best_keys ) ;
      }
      k -> hits = 0 ;
      k -> best = 0 ;
   }
   if ( sts_file == NULL ) {
      printf( "Found %d rules hit\n" , found_count ) ;
   } else {
      fprintf( sts_file ,
               "Found %d rules hit\n" ,
               found_count ) ;
   }
   /* -- start over -- */
   r_p -> total_key_hits = 0 ;
   r_p -> total_best_keys = 0 ;
   if ( sts_file != NULL ) {
      fflush( sts_file ) ;
      fclose( sts_file ) ;
   } else {
      fflush( stdout ) ;
   }
   return TRUE ;
}
