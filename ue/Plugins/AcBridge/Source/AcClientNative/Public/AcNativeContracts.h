#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"

/** #5403: one of the player's contract trackers, as the server's 0x0314 and 0x0315 game events left it. */
struct FAcNativeContractRow
{
	uint32 ContractId = 0;
	uint32 Stage = 0;
	double TimeWhenDone = 0.0;
	double TimeWhenRepeats = 0.0;
	/** When the row last arrived, on the synchronised game clock (retail's time_of_server_update). */
	double TimeOfServerUpdate = 0.0;
};

/** The native player's contract trackers, by id, with the game clock they were copied at. */
struct FAcNativeContracts
{
	uint32 PlayerId = 0;
	double ClientTime = 0.0;
	/** The login's whole table (0x0314) has arrived: before it, the rows are only the updates seen so far. */
	bool bHasTable = false;
	TArray<FAcNativeContractRow> Rows;
};
