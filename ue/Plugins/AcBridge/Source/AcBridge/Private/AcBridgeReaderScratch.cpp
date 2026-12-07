#include "AcBridgeReaderScratch.h"

FAcBridgeReaderScratch& FAcBridgeReader::GetScratch() const
{
	if (!Scratch.IsValid())
	{
		Scratch = MakeUnique<FAcBridgeReaderScratch>();
	}
	return *Scratch;
}
