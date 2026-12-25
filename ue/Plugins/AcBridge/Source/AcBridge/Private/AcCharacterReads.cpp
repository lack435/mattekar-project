#include "AcCharacterReads.h"

static TArray<UE::Tasks::FTask> AcPendingCharacterReads;

void AcCharacterReads::Add(const UE::Tasks::FTask& Task)
{
	check(IsInGameThread());
	if (AcPendingCharacterReads.Num() >= 64)
	{
		AcPendingCharacterReads.RemoveAll([](const UE::Tasks::FTask& Read) { return Read.IsCompleted(); });
	}
	AcPendingCharacterReads.Add(Task);
}

void AcCharacterReads::FinishAll()
{
	check(IsInGameThread());
	UE::Tasks::Wait(AcPendingCharacterReads);
	AcPendingCharacterReads.Reset();
}
