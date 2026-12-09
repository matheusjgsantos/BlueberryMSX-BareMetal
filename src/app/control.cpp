//
// control.cpp
//
// BlueberryMSX - bare-metal MSX emulator for Raspberry Pi (Circle)
//
// Transport-independent control protocol helpers (see control.h).
//

#include "control.h"

#include <string.h>

extern "C"
{
#include <msx.h>
}

void ControlParser_Init (CONTROL_PARSER *pParser)
{
	if (pParser == 0)
	{
		return;
	}
	pParser->line[0] = '\0';
	pParser->nLen = 0;
	pParser->nDropped = 0;
	pParser->bDiscarding = 0;
}

static char ctrl_lower (char c)
{
	if (c >= 'A' && c <= 'Z')
	{
		return (char) (c - 'A' + 'a');
	}
	return c;
}

static int ctrl_streqi (const char *a, const char *b)
{
	if (a == 0 || b == 0)
	{
		return 0;
	}
	while (*a != '\0' && *b != '\0')
	{
		if (ctrl_lower (*a) != ctrl_lower (*b))
		{
			return 0;
		}
		a++;
		b++;
	}
	return *a == *b;
}

unsigned ControlParser_Feed (CONTROL_PARSER *pParser, const void *pData,
			     unsigned nLength,
			     void (*pHandler) (const char *pLine, void *pArg),
			     void *pArg)
{
	if (pParser == 0 || pData == 0)
	{
		return 0;
	}

	const unsigned char *p = (const unsigned char *) pData;
	unsigned nLines = 0;
	for (unsigned i = 0; i < nLength; i++)
	{
		char c = (char) p[i];
		if (pParser->bDiscarding)
		{
			if (c == '\n')
			{
				pParser->bDiscarding = 0;
			}
			continue;
		}
		if (c == '\r')
		{
			continue;
		}
		if (c == '\n')
		{
			if (pParser->nLen > 0)
			{
				pParser->line[pParser->nLen] = '\0';
				if (pHandler != 0)
				{
					pHandler (pParser->line, pArg);
				}
				nLines++;
				pParser->nLen = 0;
			}
			continue;
		}
		if (pParser->nLen + 1 < CONTROL_LINE_MAX)
		{
			pParser->line[pParser->nLen++] = c;
		}
		else
		{
			// Drop the entire line, including bytes received in later reads.
			pParser->nLen = 0;
			pParser->nDropped++;
			pParser->bDiscarding = 1;
		}
	}
	return nLines;
}

struct KeyName
{
	const char *name;
	int ec;
};

static const KeyName s_aKeyNames[] =
{
	{ "f1", MSX_EC_F1 },
	{ "f2", MSX_EC_F2 },
	{ "f3", MSX_EC_F3 },
	{ "f4", MSX_EC_F4 },
	{ "f5", MSX_EC_F5 },
	{ "stop", MSX_EC_STOP },
	{ "cls", MSX_EC_CLS },
	{ "home", MSX_EC_CLS },
	{ "select", MSX_EC_SELECT },
	{ "ins", MSX_EC_INS },
	{ "insert", MSX_EC_INS },
	{ "del", MSX_EC_DEL },
	{ "delete", MSX_EC_DEL },
	{ "esc", MSX_EC_ESC },
	{ "escape", MSX_EC_ESC },
	{ "1", MSX_EC_1 }, { "2", MSX_EC_2 }, { "3", MSX_EC_3 },
	{ "4", MSX_EC_4 }, { "5", MSX_EC_5 }, { "6", MSX_EC_6 },
	{ "7", MSX_EC_7 }, { "8", MSX_EC_8 }, { "9", MSX_EC_9 },
	{ "0", MSX_EC_0 },
	{ "-", MSX_EC_NEG }, { "minus", MSX_EC_NEG }, { "neg", MSX_EC_NEG },
	{ "^", MSX_EC_CIRCFLX }, { "circumflex", MSX_EC_CIRCFLX },
	{ "\\", MSX_EC_BKSLASH }, { "backslash", MSX_EC_BKSLASH },
	{ "backspace", MSX_EC_BKSPACE }, { "bs", MSX_EC_BKSPACE },
	{ "tab", MSX_EC_TAB },
	{ "q", MSX_EC_Q }, { "w", MSX_EC_W }, { "e", MSX_EC_E },
	{ "r", MSX_EC_R }, { "t", MSX_EC_T }, { "y", MSX_EC_Y },
	{ "u", MSX_EC_U }, { "i", MSX_EC_I }, { "o", MSX_EC_O },
	{ "p", MSX_EC_P },
	{ "@", MSX_EC_AT }, { "at", MSX_EC_AT },
	{ "[", MSX_EC_LBRACK }, { "lbrack", MSX_EC_LBRACK },
	{ "return", MSX_EC_RETURN }, { "enter", MSX_EC_RETURN }, { "cr", MSX_EC_RETURN },
	{ "ctrl", MSX_EC_CTRL }, { "control", MSX_EC_CTRL },
	{ "a", MSX_EC_A }, { "s", MSX_EC_S }, { "d", MSX_EC_D },
	{ "f", MSX_EC_F }, { "g", MSX_EC_G }, { "h", MSX_EC_H },
	{ "j", MSX_EC_J }, { "k", MSX_EC_K }, { "l", MSX_EC_L },
	{ ";", MSX_EC_SEMICOL }, { "semicolon", MSX_EC_SEMICOL },
	{ ":", MSX_EC_COLON }, { "colon", MSX_EC_COLON },
	{ "]", MSX_EC_RBRACK }, { "rbrack", MSX_EC_RBRACK },
	{ "shift", MSX_EC_LSHIFT }, { "lshift", MSX_EC_LSHIFT },
	{ "rshift", MSX_EC_RSHIFT },
	{ "z", MSX_EC_Z }, { "x", MSX_EC_X }, { "c", MSX_EC_C },
	{ "v", MSX_EC_V }, { "b", MSX_EC_B }, { "n", MSX_EC_N },
	{ "m", MSX_EC_M },
	{ ",", MSX_EC_COMMA }, { "comma", MSX_EC_COMMA },
	{ ".", MSX_EC_PERIOD }, { "period", MSX_EC_PERIOD }, { "dot", MSX_EC_PERIOD },
	{ "/", MSX_EC_DIV }, { "slash", MSX_EC_DIV },
	{ "_", MSX_EC_UNDSCRE }, { "underscore", MSX_EC_UNDSCRE },
	{ "caps", MSX_EC_CAPS }, { "capslock", MSX_EC_CAPS },
	{ "graph", MSX_EC_GRAPH },
	{ "code", MSX_EC_CODE },
	{ "space", MSX_EC_SPACE },
	{ "up", MSX_EC_UP },
	{ "down", MSX_EC_DOWN },
	{ "left", MSX_EC_LEFT },
	{ "right", MSX_EC_RIGHT },
	{ "num0", MSX_EC_NUM0 }, { "num1", MSX_EC_NUM1 },
	{ "num2", MSX_EC_NUM2 }, { "num3", MSX_EC_NUM3 },
	{ "num4", MSX_EC_NUM4 }, { "num5", MSX_EC_NUM5 },
	{ "num6", MSX_EC_NUM6 }, { "num7", MSX_EC_NUM7 },
	{ "num8", MSX_EC_NUM8 }, { "num9", MSX_EC_NUM9 },
	{ "numadd", MSX_EC_NUMADD }, { "numsub", MSX_EC_NUMSUB },
	{ "nummul", MSX_EC_NUMMUL }, { "numdiv", MSX_EC_NUMDIV },
	{ "numcomma", MSX_EC_NUMCOM }, { "numperiod", MSX_EC_NUMPER },
	{ "pause", MSX_EC_PAUSE },
	{ 0, 0 }
};

int ControlKey_FromName (const char *pName)
{
	if (pName == 0 || pName[0] == '\0')
	{
		return -1;
	}
	for (const KeyName *p = s_aKeyNames; p->name != 0; p++)
	{
		if (ctrl_streqi (pName, p->name))
		{
			return p->ec;
		}
	}
	return -1;
}

static const int s_aLetterEc[26] =
{
	MSX_EC_A, MSX_EC_B, MSX_EC_C, MSX_EC_D, MSX_EC_E, MSX_EC_F,
	MSX_EC_G, MSX_EC_H, MSX_EC_I, MSX_EC_J, MSX_EC_K, MSX_EC_L,
	MSX_EC_M, MSX_EC_N, MSX_EC_O, MSX_EC_P, MSX_EC_Q, MSX_EC_R,
	MSX_EC_S, MSX_EC_T, MSX_EC_U, MSX_EC_V, MSX_EC_W, MSX_EC_X,
	MSX_EC_Y, MSX_EC_Z
};

int ControlKey_FromAscii (unsigned char ch, int *pShift)
{
	if (pShift != 0)
	{
		*pShift = 0;
	}
	if (ch >= 'a' && ch <= 'z')
	{
		return s_aLetterEc[ch - 'a'];
	}
	if (ch >= 'A' && ch <= 'Z')
	{
		if (pShift != 0) { *pShift = 1; }
		return s_aLetterEc[ch - 'A'];
	}
	if (ch >= '1' && ch <= '9')
	{
		return MSX_EC_1 + (int) (ch - '1');
	}
	switch (ch)
	{
	case '0': return MSX_EC_0;
	case ' ': return MSX_EC_SPACE;
	case '\n': case '\r': return MSX_EC_RETURN;
	case '\t': return MSX_EC_TAB;
	case '\b': case 127: return MSX_EC_BKSPACE;
	case '-': return MSX_EC_NEG;
	case '^': return MSX_EC_CIRCFLX;
	case '\\': return MSX_EC_BKSLASH;
	case '@': return MSX_EC_AT;
	case '[': return MSX_EC_LBRACK;
	case ';': return MSX_EC_SEMICOL;
	case ':': return MSX_EC_COLON;
	case ']': return MSX_EC_RBRACK;
	case ',': return MSX_EC_COMMA;
	case '.': return MSX_EC_PERIOD;
	case '/': return MSX_EC_DIV;
	case '_': return MSX_EC_UNDSCRE;
	// Common shifted US-layout symbols mapped to the closest MSX key.
	case '!': if (pShift != 0) { *pShift = 1; } return MSX_EC_1;
	case '"': if (pShift != 0) { *pShift = 1; } return MSX_EC_2;
	case '#': if (pShift != 0) { *pShift = 1; } return MSX_EC_3;
	case '$': if (pShift != 0) { *pShift = 1; } return MSX_EC_4;
	case '%': if (pShift != 0) { *pShift = 1; } return MSX_EC_5;
	case '&': if (pShift != 0) { *pShift = 1; } return MSX_EC_6;
	case '\'': if (pShift != 0) { *pShift = 1; } return MSX_EC_7;
	case '(': if (pShift != 0) { *pShift = 1; } return MSX_EC_8;
	case ')': if (pShift != 0) { *pShift = 1; } return MSX_EC_9;
	case '=': if (pShift != 0) { *pShift = 1; } return MSX_EC_NEG;
	case '+': if (pShift != 0) { *pShift = 1; } return MSX_EC_SEMICOL;
	case '*': if (pShift != 0) { *pShift = 1; } return MSX_EC_COLON;
	case '<': if (pShift != 0) { *pShift = 1; } return MSX_EC_COMMA;
	case '>': if (pShift != 0) { *pShift = 1; } return MSX_EC_PERIOD;
	case '?': if (pShift != 0) { *pShift = 1; } return MSX_EC_DIV;
	default: return -1;
	}
}
