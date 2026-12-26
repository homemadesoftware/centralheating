#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "DesiredStateParser.h"
#include "MyLittleParser.h"

#define MAX_BOOT_ID_LENGTH 64
#define NUMERIC_VALUE_BUFFER_SIZE 32

typedef struct tagDesiredStateBlockParsingState
{
	unsigned char* parsedDesiredStateId;
	int parsedDesiredStateIdMaxLength;
	unsigned char* parsedDesiredState;
	int parsedDesiredStateMaxLength;
	unsigned char parsedBootId[MAX_BOOT_ID_LENGTH];
	long* parsedZoneBoostDurationsMs;
	long* parsedHotWaterDurationMs;
	long* parsedClockAdjustSeconds;

} DesiredStateBlockParsingState;

void ParseLine(unsigned char* line, DesiredStateBlockParsingState* parsingState);


bool ParseDesiredStateBlock(
	const unsigned char* desiredStateBlock,
	const unsigned char* myBootId,
	const unsigned char* lastDesiredStateId,
	unsigned char* parsedDesiredStateId,
	int parsedDesiredStateIdMaxLength,
	unsigned char* parsedDesiredState,
	int parsedDesiredStateMaxLength,
	long* parsedZoneBoostDurationsMs,
	long* parsedHotWaterDurationMs,
	long* parsedClockAdjustSeconds)
{
	DesiredStateBlockParsingState blockParsingState;
	blockParsingState.parsedDesiredStateId = parsedDesiredStateId;
	blockParsingState.parsedDesiredStateIdMaxLength = parsedDesiredStateIdMaxLength;
	blockParsingState.parsedDesiredState = parsedDesiredState;
	blockParsingState.parsedDesiredStateMaxLength = parsedDesiredStateMaxLength;
	blockParsingState.parsedZoneBoostDurationsMs = parsedZoneBoostDurationsMs;
	blockParsingState.parsedHotWaterDurationMs = parsedHotWaterDurationMs;
	blockParsingState.parsedClockAdjustSeconds = parsedClockAdjustSeconds;

	// Initialise these in case we cannot parse anything.
	blockParsingState.parsedDesiredState[0] = 0;
	blockParsingState.parsedDesiredStateId[0] = 0;
	blockParsingState.parsedBootId[0] = 0;
	*blockParsingState.parsedHotWaterDurationMs = 0;
	*blockParsingState.parsedClockAdjustSeconds = 0;
	for (int i = 0; i < DESIRED_STATE_ZONE_COUNT; ++i)
	{
		blockParsingState.parsedZoneBoostDurationsMs[i] = 0;
	}

	const unsigned char* delimiters = "\n\r";
	ParserState s;
	StartParsing(desiredStateBlock, delimiters, &s);
	while (Next(&s))
	{
		unsigned char* line = malloc(s.currentTokenLength + 1);
		snprintf(line, s.currentTokenLength + 1, "%.*s", s.currentTokenLength, s.currentToken);

		// Further parse the line
		ParseLine(line, &blockParsingState);

		free(line);
	}

	// Not for this boot - either a stale command from before the last
	// reboot, or a block with no boot-id at all (e.g. an empty/404 bucket).
	// Either way, there is nothing here to act on.
	if (strcmp(blockParsingState.parsedBootId, myBootId) != 0)
	{
		return false;
	}

	if (strcmp(lastDesiredStateId, parsedDesiredStateId) < 0)
	{
		return true;
	}

	return false;
}

void ParseLine(unsigned char* line, DesiredStateBlockParsingState* parsingState)
{
	const unsigned char* delimiters = " ";
	ParserState s;
	StartParsing(line, delimiters, &s);

	bool nextTokenIsState = false;
	bool nextTokenIsStateId = false;
	bool nextTokenIsBootId = false;
	bool nextTokenIsHotWaterDuration = false;
	bool nextTokenIsClockAdjust = false;
	int nextTokenIsZoneBoostIndex = 0; // 1-based zone awaiting its value; 0 = none pending

	while (Next(&s))
	{
		// Two-letter keys (see DesiredStateDocument.cs's matching comment) -
		// an explicit length check alongside strncmp, since strncmp alone
		// would treat a shorter token as a match too (it stops comparing as
		// soon as either string hits its own null terminator).
		if (s.currentTokenLength == 2 && strncmp("hw", s.currentToken, 2) == 0)
		{
			nextTokenIsState = true;
		}
		// Three letters, not two - "hwd" (hot-water duration) is the one
		// deliberate exception to the inbound table's two-letter convention,
		// since it needs to read unambiguously next to "hw" rather than
		// colliding with the single-digit zone-boost keys' "z" + digit shape.
		else if (s.currentTokenLength == 3 && strncmp("hwd", s.currentToken, 3) == 0)
		{
			nextTokenIsHotWaterDuration = true;
		}
		else if (s.currentTokenLength == 2 && strncmp("id", s.currentToken, 2) == 0)
		{
			nextTokenIsStateId = true;
		}
		else if (s.currentTokenLength == 2 && strncmp("bi", s.currentToken, 2) == 0)
		{
			nextTokenIsBootId = true;
		}
		else if (s.currentTokenLength == 2 && strncmp("ca", s.currentToken, 2) == 0)
		{
			nextTokenIsClockAdjust = true;
		}
		// "z" + a single digit, e.g. "z1" - a prefix match since the digit
		// varies; the length check keeps it to one digit, which comfortably
		// covers DESIRED_STATE_ZONE_COUNT today.
		else if (s.currentTokenLength == 2
			&& s.currentToken[0] == 'z'
			&& s.currentToken[1] >= '1' && s.currentToken[1] <= '9')
		{
			nextTokenIsZoneBoostIndex = s.currentToken[1] - '0';
		}
		else if (nextTokenIsState)
		{
			snprintf(
				parsingState->parsedDesiredState,
				parsingState->parsedDesiredStateMaxLength,
				"%.*s", s.currentTokenLength, s.currentToken);
			nextTokenIsState = false;
		}
		else if (nextTokenIsStateId)
		{
			snprintf(
				parsingState->parsedDesiredStateId,
				parsingState->parsedDesiredStateIdMaxLength,
				"%.*s", s.currentTokenLength, s.currentToken);
			nextTokenIsStateId = false;
		}
		else if (nextTokenIsBootId)
		{
			snprintf(
				parsingState->parsedBootId,
				MAX_BOOT_ID_LENGTH,
				"%.*s", s.currentTokenLength, s.currentToken);
			nextTokenIsBootId = false;
		}
		else if (nextTokenIsHotWaterDuration)
		{
			unsigned char valueBuffer[NUMERIC_VALUE_BUFFER_SIZE];
			snprintf(valueBuffer, sizeof(valueBuffer), "%.*s", s.currentTokenLength, s.currentToken);
			*parsingState->parsedHotWaterDurationMs = atol((char*)valueBuffer);
			nextTokenIsHotWaterDuration = false;
		}
		else if (nextTokenIsClockAdjust)
		{
			// Signed - atol already handles a leading '-' correctly, same as
			// every other numeric field here.
			unsigned char valueBuffer[NUMERIC_VALUE_BUFFER_SIZE];
			snprintf(valueBuffer, sizeof(valueBuffer), "%.*s", s.currentTokenLength, s.currentToken);
			*parsingState->parsedClockAdjustSeconds = atol((char*)valueBuffer);
			nextTokenIsClockAdjust = false;
		}
		else if (nextTokenIsZoneBoostIndex > 0)
		{
			if (nextTokenIsZoneBoostIndex <= DESIRED_STATE_ZONE_COUNT)
			{
				unsigned char valueBuffer[NUMERIC_VALUE_BUFFER_SIZE];
				snprintf(valueBuffer, sizeof(valueBuffer), "%.*s", s.currentTokenLength, s.currentToken);
				parsingState->parsedZoneBoostDurationsMs[nextTokenIsZoneBoostIndex - 1] = atol((char*)valueBuffer);
			}
			nextTokenIsZoneBoostIndex = 0;
		}
	}
}

