/* -- err_param.c

This file handles the buffering and output of errors

Prototype 7H08 (This file was written by Walter Sinclair).

Copyright (c) 2009 Walter Bruce Sinclair

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.


*/

/* For pagc-0.4.0 : last revised 2010-11-01 */

#undef DEBUG
//#define DEBUG

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pagc_api.h"

static FILE *open_error_log(const char *, DS_Handle, ERR_PARAM *);
static int turn_off_error_log(ERR_PARAM *);

static void
reset_errors(ERR_PARAM *err_p)
{
   err_p->first_err = 0;
   err_p->last_err = 0;
   err_p->next_fatal = TRUE;
   err_p->err_array[0].is_fatal = TRUE;
   err_p->error_buf = err_p->err_array[0].content_buf;
   err_p->error_buf[0] = SENTINEL;
}

ERR_PARAM *
init_errors(PAGC_GLOBAL *global, const char *log_name)
{
   ERR_PARAM *err_p = malloc(sizeof(*err_p));

   if (!err_p) {
#ifndef NO_STDERR_OUTPUT
      DBG("%s\n", "FATAL ERROR : Could not allocate memory for pagc_init_errors");
#endif
      return NULL;
   }

   reset_errors(err_p);
   err_p->stream = NULL;
   if (log_name) {
      err_p->stream = open_error_log(log_name, global->_file_sys, err_p);
      if (!err_p->stream) {
#ifndef NO_STDERR_OUTPUT
         DBG("Could not create error log for pathname: %s\n", log_name);
#endif
         free(err_p);
         return NULL;
      }
   }
   return err_p;
}

void
close_errors(ERR_PARAM *err_p)
{
   int fatal;
   char message[MAXSTRLEN] = "";

   if (!err_p)
      return;
   while (empty_errors(err_p, &fatal, message)) {
#ifndef NO_STDERR_OUTPUT
      if (fatal)
         DBG("ERROR: %s\n", message);
      else
         DBG("%s\n", message);
#endif
      message[0] = SENTINEL;
   }
   free(err_p);
}

static int
turn_off_error_log(ERR_PARAM *err_p)
{
   if (!err_p || !err_p->stream)
      return FALSE;
   fclose(err_p->stream);
   err_p->stream = NULL;
   reset_errors(err_p);
   return TRUE;
}

/* ----------------------------------------------------------
err_param.c (empty_errors)
calls : err_param.c (turn_off_error_log)
returns FALSE when all errors have been reported.
TRUE otherwise
------------------------------------------------------------*/
int empty_errors( ERR_PARAM *err_p ,
                  int *is_fatal ,
                  char *err_dest ) {

   ERR_REC *err_mem ;

   if ( err_p == NULL ) {
      return FALSE ;
   }

   if ( err_p -> first_err >= err_p -> last_err ) {
      /* -- reset the counters -- */
      reset_errors(err_p);
      return FALSE ; /* -- indicate empty -- */
   }

   /* -- if logging, turn it off and indicate empty -- */
   if ( turn_off_error_log( err_p ) ) {
      return FALSE ;
   }

   /* -- output the current lowest record -- */
   err_mem = err_p -> err_array + err_p -> first_err ;
   append_string_to_max( err_dest ,
                         err_mem -> content_buf ,
                         MAXSTRLEN ) ;
   *is_fatal = err_mem -> is_fatal ;

   /* -- update the low mark -- */
   err_p -> first_err ++ ;
   return TRUE ; /* indicate error there */
}

static FILE *
open_error_log(const char *name, DS_Handle file_sys, ERR_PARAM *err_p)
{
#ifdef BUILD_API
   (void)name;
   (void)file_sys;
   (void)err_p;
   return NULL;
#else
   return pagc_open_allocated_file("err", name, "wb+", file_sys, err_p);
#endif
}

void
pagc_error(ERR_PARAM *err_p, const char *fmt, ...)
{
   va_list args;

   va_start(args, fmt);
   vsnprintf(err_p->error_buf, MAXSTRLEN, fmt, args);
   va_end(args);
   register_error(err_p);
}

/* -----------------------------------------------------------
err_param.c (register_error)
called after the error is written to the error_buf
stdlib.h (malloc) stdio.h (fprintf,fflush) string.h (strcpy)
------------------------------------------------------------ */
void register_error( ERR_PARAM *err_p ) {
   int i ;
   ERR_REC *err_mem ;


   /* -- check if there is anything in the error_buf -- */
   if ( err_p -> error_buf[ 0 ] == SENTINEL ) {
      return ;
   }
   if ( strlen( err_p -> error_buf ) > MAXSTRLEN ) {
#ifndef NO_STDERR_OUTPUT
      DBG("Error message %s is too long", err_p->error_buf);
#endif
      return ;
   }
   /* -- print it out immediately, if we're logging -- */
   if ( err_p -> stream != NULL ) {
      fprintf( err_p -> stream ,
               "%s\n" ,
               err_p -> error_buf ) ;
      fflush( err_p -> stream ) ;
      /* -- set up for next error -- */
      BLANK_STRING( err_p -> error_buf ) ;
      return ;
   }
   /* -- update the current error record -- */
   err_mem = err_p -> err_array + err_p -> last_err ;
   err_mem -> is_fatal = err_p -> next_fatal ;

   if ( err_p -> last_err == ( MAX_ERRORS - 1 ) ) {
#ifndef NO_STDERR_OUTPUT
      DBG("%s is too many errors - losing old ones", err_p->error_buf);
#endif
      /* -- move the whole array down a slot to make room for
         the next error. The first in the array disappears -- */
      for ( i = err_p -> first_err ;
            i < err_p -> last_err ;
            i++ ) {
         err_p -> err_array[ i ] . is_fatal = err_p -> err_array[ i + 1 ] . is_fatal ;
         strcpy( err_p -> err_array[ i ] . content_buf ,
                 err_p -> err_array[ i + 1 ] . content_buf ) ;
      }
   } else {
      /* -- last_err points to the next one to fill -- */
      err_p -> last_err ++ ;
      err_mem = err_p -> err_array + err_p -> last_err  ;
   }

   /* -- reset error_buf to the new content_buf -- */
   err_p -> error_buf = err_mem -> content_buf ;
   BLANK_STRING( err_mem -> content_buf ) ;
   err_p -> next_fatal = TRUE ;
}


/*==========================================
2006-11-02 add new arg
===========================================*/
void send_fields_to_error( ERR_PARAM *err_p ,
                           char **s_fields ) {

   send_fields_to_stream( s_fields , /* 2006-11-02 */
                          err_p -> stream ,
                          SCREEN , FALSE ) ;
}

