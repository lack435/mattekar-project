#pragma once

#include "Tasks/Task.h"

/** The archive reads new characters wait for (#9434), each a small task of its own at high priority. Game thread only. */
namespace AcCharacterReads
{
	/** Count Task among them. */
	void Add(const UE::Tasks::FTask& Task);

	/** Hold the frame until every read so far has ended: for a character that has waited as long as it may. */
	void FinishAll();
}
