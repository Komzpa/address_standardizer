/* -- export.c

This file contains the routines for extracting the sequence of
postal attributes and definitions produced by the standardizer
into strings of text (in standard_fields).

Prototype 7H08 (This file was written by Walter Sinclair).

Copyright (c) 2009 Walter Bruce Sinclair
Copyright (c) 2026 Darafei Praliaskouski <me@komzpa.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

*/

/* For pagc-0.4.0 : last revised 2009-10-03 */

#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "pagc_api.h"
#include "pagc_tools.h"

#define ORDER_DISPLACEMENT 2

/* -- local prototypes -- */
static void copy_standard( STAND_PARAM * , SYMB , int , int , int  ) ;
static void scan_target( STAND_PARAM * , SYMB , int  ) ;
static void scan_unit_target( STAND_PARAM * , int  ) ;
static char *get_standard( STAND_PARAM * , int , int ) ;
static char *get_definition_text( STAND_PARAM * , int ) ;

//#ifndef BUILD_API

/* -- local storage -- */
static const char *field_start_tag[][3] = {
   { "    <Build>",  "\"", "Building:         " },
   { "    <Civic>",  "\"", "House Address:    " },
   { "    <PreDir>", "\"", "Prefix Direction: " },
   { "    <Qualif>", "\"", "Qualifier:        " },
   { "    <PreTyp>", "\"", "Prefix Type:      " },
   { "    <Street>", "\"", "Street Name:      " },
   { "    <SufTyp>", "\"", "Suffix Type:      " },
   { "    <SufDir>", "\"", "Suffix Direction: " },
   { "    <Rural>",  "\"", "Rural Route:      " },
   { "    <Extra>",  "\"", "Additional Info:  " },
   { "    <City>",   "\"", "Municipal:        " },
   { "    <Prov>",   "\"", "Province/State:   " },
   { "    <Nation>", "\"", "Country:          " },
   { "    <Postal>", "\"", "Postal/Zip Code:  " },
   { "    <Box>",    "\"", "Box:              " },
   { "    <Unit>",   "\"", "Unit:             " }
} ;
static const char *land_field_start_tag[][3] = {
   { "<FeatureName>",  "\"", "FeatureName       " },
   { "<FeatureType>",  "\"", "FeatureType       " },
   { "<FeatureArea>", "\"", "FeatureArea       " }
} ;
static const char *land_field_tag_end[][3] = {
   { "</FeatureName>\n",  "\",", "\n" },
   { "</FeatureType>\n",  "\",", "\n" },
   { "</FeatureArea>\n", "\",", "\n" }
} ;
static const char *field_tag_end[][3] = {
   { "</Build>\n",  "\",", "\n" },
   { "</Civic>\n",  "\",", "\n" },
   { "</PreDir>\n", "\",", "\n" },
   { "</Qualif>\n", "\",", "\n" },
   { "</PreTyp>\n", "\",", "\n" },
   { "</Street>\n", "\",", "\n" },
   { "</SufTyp>\n", "\",", "\n" },
   { "</SufDir>\n", "\",", "\n" },
   { "</Rural>\n",  "\",", "\n" },
   { "</Extra>\n",  "\",", "\n" },
   { "</City>\n",   "\",", "\n" },
   { "</Prov>\n",   "\",", "\n" },
   { "</Nation>\n", "\",", "\n" },
   { "</Postal>\n", "\",", "\n" },
   { "</Box>\n",    "\",", "\n" },
   { "</Unit>\n",   "\",", "\n" }
} ;
static const char *record_start_tag[ ] = {
   "   <address>\n" , "\n", "\n"
} ;
static const char *landmark_record_start_tag[ ] = {
   "   <landmark>\n" , "\n", "\n"
} ;
static const char *record_end_tag[ ] = {
  "   </address>\n", "\n", "\n"
} ;
static const char *landmark_record_end_tag[ ] = {
   "   </landmark>\n" , "\n", "\n"
} ;

//#endif

static const SYMB ord_list[] = { ORD } ;

/*----------------------------------------------------------------
export.c (init_output_fields)
----------------------------------------------------------------*/
void init_output_fields( STAND_PARAM *stand , int which_fields )
{
	/* -- called with BOTH to erase both the micro and macro fields
		called with RIGHT to erase only the macro fields, and
		LEFT to erase only the micro fields -- */
	int i  ;
	char **standard_fields = stand->standard_fields ;
	/*-- Decide which set of fields to initialize --*/
	if ( which_fields == BOTH )
	{
		for ( i = 0 ; i < MAXOUTSYM ; i++ )
		{
			standard_fields[i][0] = SENTINEL ;
		}
	}
	else
	{
		/*-- Clean only one set --*/
		if ( which_fields == RIGHT )
		{
			/*-- Erase the macro fields only --*/
			for ( i = CITY ; i < NEEDHEAD ; i++ )
			{
				standard_fields[i][0] = SENTINEL ;
			}
		}
		else
		{
			/*-- Erase the micro fields only --*/
			for ( i = BLDNG ; i < CITY ; i++ )
			{
				standard_fields[i][0] = SENTINEL ;
			}
			for ( i = NEEDHEAD ; i < MAXOUTSYM ; i++ )
			{
				standard_fields[i][0] = SENTINEL ;
			}
		}
	}
}

/*-----------------------------------------
export.c (sym_to_field)
-------------------------------------------*/
int sym_to_field( SYMB sym )
{
	int fld = NEEDHEAD ;
	if ( sym == BOXH || sym == BOXT ) return fld ;
	fld++ ;
	if ( sym == UNITH || sym == UNITT ) return fld ;
	if ( sym >= BLDNG && sym < MAXOUTSYM ) return sym ;
	return FAIL ;
}

/*--------------------------------------------------
export.c (get_definition_text)
-- called by export.c (get_standard)
---------------------------------------------------*/
static char *get_definition_text( STAND_PARAM *stand , int lex_pos )
{
	DEF *best_def = stand->best_defs[lex_pos] ;
	if (! best_def->Protect )
	{
		return best_def->Standard ;
	}
	return stand->lex_vector[lex_pos].Text ;
}

/*-----------------------------------------
export.c (stuff_fields)
--calls export.c (scan_target)
-------------------------------------------*/
void stuff_fields( STAND_PARAM *stand )
{
	int fld ;
	/*-- Translate the symbols and definitions of the standardization into
		the standard_fields for output --*/
	for (fld = 0 ;fld < NEEDHEAD ;fld++)
	{
		/*-- Fields that correspond one to one with the symbols --*/
		scan_target(stand ,fld,fld) ;
	}
	/*-- These two fields have two tokens for each field --*/
	scan_target( stand , BOXH, NEEDHEAD ) ;
	scan_target( stand , BOXT, NEEDHEAD ) ;
	scan_unit_target( stand , NEEDHEAD+1 ) ;
}

//#ifndef BUILD_API

/*---------------------------------------------------------------------
export.c (send_fields_to_stream)
uses BLANK_STRING
2009-09-27 modify to display landmark fields
----------------------------------------------------------------------*/
#define STREAM_BUF_SIZE MAXSTRLEN
void send_fields_to_stream( char **standard_fields , FILE *dest_file , int opt , int is_landmark)
{
	int output_order ;
	if (opt < NO_FORMAT)
	{
		if (dest_file != NULL)
		{
			fprintf(dest_file,"%s\n",(is_landmark? landmark_record_start_tag[opt] : record_start_tag[opt])) ;
		}
		else
		{
			printf("%s\n",(is_landmark? landmark_record_start_tag[opt] : record_start_tag[opt])) ;
		}
	}
	/*-- We want to rearrange so that unit and box come first --*/
	for (output_order = 0; output_order < (NEEDHEAD + ORDER_DISPLACEMENT); output_order++)
	{
		char line_buf[STREAM_BUF_SIZE] ;
		int loc = ((output_order < ORDER_DISPLACEMENT)? (NEEDHEAD + output_order) : (output_order - ORDER_DISPLACEMENT)) ;
		char *field_string = standard_fields[loc] ;
		BLANK_STRING(line_buf) ;
		if (*field_string != SENTINEL)
		{
			const char *start_tag = NULL ;
			const char *end_tag = NULL ;

			if (opt < NO_FORMAT)
			{
				int feature = FAIL ;

				if (is_landmark)
				{
					switch (loc)
					{
					case FEATNAME: feature = 0; break;
					case FEATTYPE: feature = 1; break;
					case FEATAREA: feature = 2; break;
					}
				}
				if (feature != FAIL)
				{
					start_tag = land_field_start_tag[feature][opt] ;
					end_tag = land_field_tag_end[feature][opt] ;
				}
				else
				{
					start_tag = field_start_tag[loc][opt] ;
					end_tag = field_tag_end[loc][opt] ;
				}
				append_string_to_max(line_buf, start_tag, STREAM_BUF_SIZE) ;
			}
			append_string_to_max(line_buf, field_string, STREAM_BUF_SIZE) ;
			if (end_tag)
				append_string_to_max(line_buf, end_tag, STREAM_BUF_SIZE) ;
			if ( dest_file != NULL )
			{
				fprintf( dest_file , "%s" , line_buf ) ;
			}
			else
			{
				printf( "%s" , line_buf ) ;
			}
		}
	}
	if ( opt < NO_FORMAT )
	{
		if ( dest_file != NULL )
		{
			fprintf( dest_file , "%s\n", ( is_landmark? landmark_record_end_tag[ opt ] : record_end_tag[ opt ]));
		}
		else
		{
			printf( "%s\n" , ( is_landmark? landmark_record_end_tag[ opt ] :  record_end_tag[ opt ] ) );
		}
	}
	if ( dest_file != NULL )
	{
		fflush( dest_file ) ;
	}
	else
	{
		fflush( stdout ) ;
	}
}

//#endif

/*-----------------------------------------
export.c (get_standard)
-- called by export.c (copy_standard)
-- calls get_definition_text , find_def_type
uses MACRO BLANK_STRING
-------------------------------------------*/
static char *get_standard(STAND_PARAM *stand ,int lex_pos, int output_sym)
{
	char *selected_standardization ;
	DEF *best_def = stand->best_defs[lex_pos] ;
	if ((output_sym == STREET) && find_def_type(best_def,ord_list,lengthof(ord_list)) && (best_def->Type == WORD))
	{
		/*-- <remarks> If the best definition is a streetname typed as a word, but also
			including an ordinal type, then substitute the ordinal
			standardization - however, the lexicon should take care of most
			cases of this. </remarks> --*/

		DEF *scan_def ;

		for (scan_def = stand->lex_vector[lex_pos].DefList;scan_def != NULL;scan_def = scan_def->Next)
		{
			if (scan_def->Type == ORD)
			{
				selected_standardization = scan_def->Standard ;
				if (selected_standardization != NULL)
				{
					return selected_standardization ;
				}
				break ;
			}
		}
	}

	/*-- If it is in the lexicon, use the standardization there, otherwise
		use the form that emerged from tokenization --*/

	selected_standardization = get_definition_text(stand,lex_pos) ;
	if ((output_sym == HOUSE) && (*selected_standardization == '0'))
	{
		/*-- Remove leading zeroes to simplify match comparisons
			on the house number that use strings rather than integers -
			we won't do this on zip codes. There may arise some need to
			do it for unit and box numbers in the future. --*/
		char *zero_pointer ;
		char *buffer_pointer = zero_pointer = selected_standardization ;
		while ( *zero_pointer == '0' ) zero_pointer++ ; /*-- Move to first nonzero character --*/
		while ( *zero_pointer != SENTINEL ) *buffer_pointer++ = *zero_pointer++ ; /*-- Move down in buffer --*/
		/*-- Trim down all-zeroes to a single zero: if deleting all
			the zeros leaves an empty buffer, put a zero back --*/
		if ( buffer_pointer == selected_standardization ) *buffer_pointer++ = '0' ;
		BLANK_STRING( buffer_pointer ) ;
	}
	return selected_standardization ;
}

/*-----------------------------------------
export.c (scan_target )
-- calls export.c (copy_standard)
-- called by export.c (stuff_fields)
-------------------------------------------*/
static void scan_target(STAND_PARAM *stand,SYMB sym , int dest)
{
	int i ;

	int n = stand->LexNum ;
	SYMB *output_syms = stand->best_output ;
	/*-- <remarks> Probe the array of output symbols in the best output and find
      the position of a matching symbol and send it to be copied to
      the output string fields. The order of the words in each field
      will therefore follow the order that they appear in the input </remarks> --*/
	for (i = FIRST_LEX_POS;i < n;i++)
	{
		if (output_syms[i] == sym)
		{
			copy_standard(stand,sym,dest,i,0) ;
		}
	}
}

/*-----------------------------------------
export.c (scan_unit_target )
-- calls export.c (copy_standard)
-------------------------------------------*/
static void scan_unit_target(STAND_PARAM *stand, int dest)
{
	int i ;
	int n = stand->LexNum ;
	int has_unit_header = 0 ;
	SYMB *output_syms = stand->best_output ;

	/* Unit headers and identifiers share one field.  Scan both symbols in
	 * lexical order so repeated pairs stay associated in the output.  Detect
	 * headers first because an identifier can precede its header, as in
	 * "REAR APARTMENT 2". */
	for (i = FIRST_LEX_POS; i < n; i++)
	{
		if (output_syms[i] == UNITH)
		{
			has_unit_header = 1 ;
			break ;
		}
	}

	for (i = FIRST_LEX_POS; i < n; i++)
	{
		SYMB sym = output_syms[i] ;

		if ((sym == UNITH) || (sym == UNITT))
		{
			copy_standard(stand,sym,dest,i,has_unit_header) ;
		}
	}
}

static void copy_standard(STAND_PARAM *stand, SYMB output_sym, int fld,
                            int lex_pos, int has_unit_header)
{
	char *text;
	char *dest;

	if (lex_pos < FIRST_LEX_POS || lex_pos >= MAXLEX)
		return;
	text = get_standard(stand, lex_pos, output_sym);
	dest = stand->standard_fields[fld];
	if (strlen(text) + strlen(dest) > MAXFLDLEN)
		return;

	if (*dest != SENTINEL)
	{
		const char *separator = " ";
		DEF *prev = NULL;

		if ((output_sym == POSTAL || output_sym == STREET) && lex_pos > FIRST_LEX_POS)
			prev = stand->best_defs[lex_pos - 1];

		if (output_sym == POSTAL)
		{
			DEF *curr = stand->best_defs[lex_pos];

			/* Only a PCH/PCT postal pair is separated by a space. */
			if (!prev || !curr || prev->Type != PCH || curr->Type != PCT)
				separator = "-";
		}
		else if (output_sym == STREET && prev && prev->Type == ROAD &&
		         stand->best_output[lex_pos - 1] == STREET) {
			separator = "-";
		}
		char_append(separator, dest, text, MAXFLDLEN);
	}
	else if (output_sym == UNITT && !has_unit_header)
	{
		strcpy(dest, "# ");
		append_string_to_max(dest, text, MAXFLDLEN);
	}
	else if (output_sym == BOXT)
	{
		strcpy(dest, "BOX ");
		append_string_to_max(dest, text, MAXFLDLEN);
	}
	else {
		strcpy(dest, text);
	}
}
