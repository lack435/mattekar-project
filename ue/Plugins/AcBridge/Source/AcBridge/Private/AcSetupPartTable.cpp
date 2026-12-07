#include "AcSetupPartTable.h"

#include "AcBridgeLog.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeRigidAnimation.h"
#include "Util/AcManifest.h"

// The bound-mesh corpus, opened once (an absent corpus is not retried: the Local set is fixed for the session).
static FAcRuntimeContentArchive* SetupPartArchive()
{
	static TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive;
	static bool bTried = false;
	if (!bTried)
	{
		bTried = true;
		const FString Path = AcUtil::AcLooseArtifactPath(TEXT("runtime-bound-mesh-corpus.accontent"));
		FString Error;
		Archive = Path.IsEmpty() ? nullptr : FAcRuntimeContentArchive::Load(Path, Error);
		if (!Archive.IsValid())
		{
			UE_LOG(LogAcRuntimeContent, Warning, TEXT("Setup part tables unavailable (%s): %s"), *Path, *Error);
		}
		else
		{
			// A corpus exported before the part tables draws composites merged and mounts every bare part and twin
			// in its own frame: say so once, rather than leave kits silently misplaced.
			TArray<TPair<uint32, uint32>> Tables;
			Archive->EnumerateRecords(EAcRuntimeContentKind::SetupParts, Tables);
			if (Tables.IsEmpty())
			{
				UE_LOG(LogAcRuntimeContent, Warning, TEXT("The bound-mesh corpus (%s) carries no Setup part tables: "
					"re-export the Local set (cookless_content_pack_v1). Until then kits on bare parts and twin Setups "
					"mount in their own frames and composite Setups draw retail."), *Path);
			}
		}
	}
	return Archive.Get();
}

FTransform AcSetupPartTable::PartTransform(const FAcRuntimeRigidPart& Part)
{
	return FTransform(FQuat(Part.BindTransform.GetRotation()), FVector(Part.BindTransform.GetTranslation()), FVector(Part.Scale));
}

const FAcRuntimeRigidRigData* AcSetupPartTable::Find(uint32 SetupId)
{
	check(IsInGameThread());
	// A null value marks a checked-absent table, so a Setup without one is read once.
	static TMap<uint32, TSharedPtr<FAcRuntimeRigidRigData>> Cache;
	if (const TSharedPtr<FAcRuntimeRigidRigData>* Cached = Cache.Find(SetupId))
	{
		return Cached->Get();
	}
	TSharedPtr<FAcRuntimeRigidRigData> Decoded;
	FAcRuntimeContentArchive* Archive = SetupPartArchive();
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
	Cache.Add(SetupId, Decoded);
	return Decoded.Get();
}
