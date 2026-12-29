#include "AcSetupPartTable.h"

#include "AcBoundMeshCorpus.h"
#include "AcBridgeLog.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeRigidAnimation.h"

// By Setup; a null value marks a checked-absent table, so a Setup without one is read once.
static TMap<uint32, TSharedPtr<FAcRuntimeRigidRigData>> SetupPartTables;

FTransform AcSetupPartTable::PartTransform(const FAcRuntimeRigidPart& Part)
{
	return FTransform(FQuat(Part.BindTransform.GetRotation()), FVector(Part.BindTransform.GetTranslation()), FVector(Part.Scale));
}

const FAcRuntimeRigidRigData* AcSetupPartTable::Find(uint32 SetupId)
{
	check(IsInGameThread());
	if (const TSharedPtr<FAcRuntimeRigidRigData>* Cached = SetupPartTables.Find(SetupId))
	{
		return Cached->Get();
	}
	TSharedPtr<FAcRuntimeRigidRigData> Decoded;
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive = AcBoundMeshCorpus::Get();
	if (Archive && Archive->Contains(EAcRuntimeContentKind::SetupParts, SetupId, 0))
	{
		TArray<uint8> Payload;
		FString Error;
		FAcRuntimeRigidRigData Parts;
		if (Archive->Read(EAcRuntimeContentKind::SetupParts, SetupId, 0, Payload, Error) &&
			FAcRuntimeRigidAnimation::DecodeRig(Payload, Parts, Error) && Parts.SetupId == SetupId)
		{
			Decoded = MakeShared<FAcRuntimeRigidRigData>(MoveTemp(Parts));
		}
		else
		{
			UE_LOG(LogAcRuntimeContent, Warning, TEXT("setup 0x%08X part table rejected: %s"), SetupId, *Error);
		}
	}
	SetupPartTables.Add(SetupId, Decoded);
	return Decoded.Get();
}

void AcSetupPartTable::Reset()
{
	check(IsInGameThread());
	SetupPartTables.Reset();
}
