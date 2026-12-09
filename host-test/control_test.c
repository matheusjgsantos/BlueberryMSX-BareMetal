//
// control_test.c
//
// Host test for the control-channel helpers (src/app/control.cpp):
// LF/CRLF line framing, overlong-line drop, key-name parsing and the
// TYPE ASCII mapping.
//

#include <stdio.h>
#include <string.h>

#include "control.h"

#include <msx.h>

static int s_nChecks = 0;
static int s_nFail = 0;

static void check (int bCond, const char *pWhat)
{
	s_nChecks++;
	if (!bCond)
	{
		s_nFail++;
		printf ("FAIL: %s\n", pWhat);
	}
}

static char s_aLines[8][CONTROL_LINE_MAX];
static unsigned s_nLines;

static void collect (const char *pLine, void *pArg)
{
	(void) pArg;
	if (s_nLines < 8)
	{
		strncpy (s_aLines[s_nLines], pLine, CONTROL_LINE_MAX - 1);
		s_aLines[s_nLines][CONTROL_LINE_MAX - 1] = '\0';
	}
	s_nLines++;
}

static void feed (CONTROL_PARSER *pParser, const char *pText)
{
	ControlParser_Feed (pParser, pText, (unsigned) strlen (pText),
			    collect, 0);
}

int main (void)
{
	CONTROL_PARSER parser;

	// Plain LF, CRLF, blank lines and a partial tail.
	ControlParser_Init (&parser);
	s_nLines = 0;
	feed (&parser, "PING\nSTATUS\r\n\nKEY a down\n");
	check (s_nLines == 3, "three complete lines");
	check (strcmp (s_aLines[0], "PING") == 0, "line 0 = PING");
	check (strcmp (s_aLines[1], "STATUS") == 0, "line 1 = STATUS (CR stripped)");
	check (strcmp (s_aLines[2], "KEY a down") == 0, "line 2 = KEY a down");

	// A partial line stays buffered until LF.
	s_nLines = 0;
	feed (&parser, "TY");
	check (s_nLines == 0, "no line before LF");
	feed (&parser, "PE hi\n");
	check (s_nLines == 1 && strcmp (s_aLines[0], "TYPE hi") == 0,
	       "split line reassembled");

	// An overlong line is dropped as one unit, not split into commands.
	ControlParser_Init (&parser);
	s_nLines = 0;
	char sBig[CONTROL_LINE_MAX + 64];
	memset (sBig, 'A', sizeof sBig);
	feed (&parser, sBig);
	feed (&parser, "STILL-DROPPED\nPING\n");
	check (parser.nDropped == 1, "overlong line dropped");
	check (s_nLines == 1 && strcmp (s_aLines[0], "PING") == 0,
	       "next line still parsed");

	// Key names and aliases.
	check (ControlKey_FromName ("space") == MSX_EC_SPACE, "space");
	check (ControlKey_FromName ("ENTER") == MSX_EC_RETURN, "enter alias");
	check (ControlKey_FromName ("return") == MSX_EC_RETURN, "return");
	check (ControlKey_FromName ("shift") == MSX_EC_LSHIFT, "shift alias");
	check (ControlKey_FromName ("bs") == MSX_EC_BKSPACE, "bs alias");
	check (ControlKey_FromName ("F2") == MSX_EC_F2, "F2 case-insensitive");
	check (ControlKey_FromName ("up") == MSX_EC_UP, "up");
	check (ControlKey_FromName ("num7") == MSX_EC_NUM7, "num7");
	check (ControlKey_FromName ("nonsense") == -1, "unknown key");

	// TYPE mapping: letters must follow the MSX keyboard enum, not alphabet
	// order (the enum is A,S,D,F,...).
	int nShift = -1;
	check (ControlKey_FromAscii ('a', &nShift) == MSX_EC_A && nShift == 0,
	       "ascii a");
	check (ControlKey_FromAscii ('b', &nShift) == MSX_EC_B && nShift == 0,
	       "ascii b");
	check (ControlKey_FromAscii ('z', &nShift) == MSX_EC_Z && nShift == 0,
	       "ascii z");
	check (ControlKey_FromAscii ('A', &nShift) == MSX_EC_A && nShift == 1,
	       "ascii A shifted");
	check (ControlKey_FromAscii ('0', &nShift) == MSX_EC_0, "ascii 0");
	check (ControlKey_FromAscii ('9', &nShift) == MSX_EC_9, "ascii 9");
	check (ControlKey_FromAscii (' ', &nShift) == MSX_EC_SPACE, "ascii space");
	check (ControlKey_FromAscii ('\n', &nShift) == MSX_EC_RETURN, "ascii LF");
	check (ControlKey_FromAscii ('-', &nShift) == MSX_EC_NEG, "ascii minus");
	check (ControlKey_FromAscii ('/', &nShift) == MSX_EC_DIV, "ascii slash");
	check (ControlKey_FromAscii ('"', &nShift) == MSX_EC_2 && nShift == 1,
	       "ascii quote shifted");
	check (ControlKey_FromAscii ('~', &nShift) == -1, "ascii tilde unsupported");

	printf ("control_test: %d checks, %d failed\n", s_nChecks, s_nFail);
	return s_nFail == 0 ? 0 : 1;
}
