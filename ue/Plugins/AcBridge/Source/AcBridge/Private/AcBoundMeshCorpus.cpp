#include "AcBoundMeshCorpus.h"

#include "AcBridgeLog.h"
#include "AcItemReplacement.h"
#include "AcRuntimeContentArchive.h"
#include "AcSetupPartTable.h"
#include "Util/AcManifest.h"

static TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> OpenCorpus;
static bool bTriedCorpus = false;
#if WITH_DEV_AUTOMATION_TESTS
static FString CorpusPathForTesting;

void AcBoundMeshCorpus::SetPathForTesting(const FString& Path)
{
	CorpusPathForTesting = Path;
}
#endif

static FString GetCorpusPath()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (!CorpusPathForTesting.IsEmpty())
	{
		return CorpusPathForTesting;
	}
#endif
	return AcUtil::AcLooseArtifactPath(TEXT("runtime-bound-mesh-corpus.accontent"));
}

const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& AcBoundMeshCorpus::Get()
{
	check(IsInGameThread());
	if (!bTriedCorpus)
	{
		bTriedCorpus = true;
		const FString Path = GetCorpusPath();
		FString Error;
		OpenCorpus = Path.IsEmpty() ? nullptr : FAcRuntimeContentArchive::Load(Path, Error);
		if (!OpenCorpus.IsValid())
		{
			UE_LOG(LogAcRuntimeContent, Warning, TEXT("No bound-mesh corpus (%s): %s. Setup part tables and items' "
				"Classic meshes are unavailable"), *Path, *Error);
		}
		else
		{
			// A corpus exported before the part tables draws composites merged and mounts every bare part and twin
			// in its own frame: say so once, rather than leave kits silently misplaced.
			TArray<TPair<uint32, uint32>> Tables;
			OpenCorpus->EnumerateRecords(EAcRuntimeContentKind::SetupParts, Tables);
			if (Tables.IsEmpty())
			{
				UE_LOG(LogAcRuntimeContent, Warning, TEXT("The bound-mesh corpus (%s) carries no Setup part tables: "
					"re-export the Local set (cookless_content_pack_v1). Until then kits on bare parts and twin Setups "
					"mount in their own frames and composite Setups draw retail."), *Path);
			}
		}
	}
	return OpenCorpus;
}

void AcBoundMeshCorpus::Reload()
{
	check(IsInGameThread());
	OpenCorpus.Reset();
	bTriedCorpus = false;
	AcSetupPartTable::Reset();
	AcItemReplacement::ForgetClassic();
}
