//
// control.h
//
// BlueberryMSX - bare-metal MSX emulator for Raspberry Pi (Circle)
//
// Transport-independent control protocol helpers. The command channel is a
// line-oriented text protocol (one command per LF-terminated line); these
// helpers handle line framing and the MSX key-name map so they can be unit
// tested on the host without Circle.
//

#ifndef _msx_control_h
#define _msx_control_h

#ifdef __cplusplus
extern "C" {
#endif

#define CONTROL_LINE_MAX	256

typedef struct
{
	char line[CONTROL_LINE_MAX];
	unsigned nLen;
	unsigned nDropped;		// lines truncated because they were too long
	unsigned bDiscarding;		// discard an overlong line across input chunks
} CONTROL_PARSER;

void ControlParser_Init (CONTROL_PARSER *pParser);

// Feed bytes from the serial transport. Every complete LF-terminated line
// is passed to pHandler (which may be 0). CR is stripped; blank lines are
// ignored. Returns the number of complete lines seen.
unsigned ControlParser_Feed (CONTROL_PARSER *pParser, const void *pData,
			     unsigned nLength,
			     void (*pHandler) (const char *pLine, void *pArg),
			     void *pArg);

// Resolve a key name (case-insensitive) to an MSX_EC_* code (include/msx.h).
// Returns -1 when unknown. Aliases: enter, shift, bs, and the keycap symbols.
int ControlKey_FromName (const char *pName);

// Map a printable ASCII character to an MSX key code for the TYPE command.
// *pShift is set to 1 when SHIFT must be held with the key. Returns -1 for
// characters that have no MSX keyboard equivalent.
int ControlKey_FromAscii (unsigned char ch, int *pShift);

#ifdef __cplusplus
}
#endif

#endif
