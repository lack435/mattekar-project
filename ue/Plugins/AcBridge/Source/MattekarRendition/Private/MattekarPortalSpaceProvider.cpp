#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionSubsystemInternal.h"

bool FMattekarRenditionProviderPlan::HasPortalSpaceProvider(
	TConstArrayView<FMattekarRenditionProviderRecord> Providers,
	TConstArrayView<FString> AssetPaths)
{
	// Match the existing five-field portal sidecar atomically. This does not elevate
	// unrelated Effects targets or let a loose preview row claim provider availability.
	static const TCHAR* Contracts[] = {
		TEXT("PortalSpaceTunnelV1"), TEXT("PortalSpaceBackdropV1"),
		TEXT("PortalSpaceCompositeV1"), TEXT("PortalSpaceWarpV1"), TEXT("PortalSpaceDissolveV1")
	};
	if (AssetPaths.Num() != UE_ARRAY_COUNT(Contracts))
	{
		return false;
	}
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		if (Provider.Family != EMattekarRenditionFamily::Effects ||
			Provider.Rendition != EMattekarRenditionChoiceV1::Remastered ||
			Provider.ProvidesContract != Contracts[0] || Provider.ProvidesContractRevision != 1 ||
			Provider.Relation != 2 || Provider.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
			Provider.ObjectPaths.Num() != 1 || Provider.ObjectPaths[0] != AssetPaths[0] ||
			Provider.ProviderCandidateId.IsEmpty() ||
			Provider.BundleFamilyMask != (1u << static_cast<uint8>(EMattekarRenditionFamily::Effects)))
		{
			continue;
		}
		bool bCompatible = false;
		for (const FMattekarRenditionCompatibilityTuple& Tuple : Provider.Compatibility)
		{
			bCompatible |= Tuple.Requested.IsValid() && Tuple.Effective.IsValid() &&
				Tuple.Requested.Get(EMattekarRenditionFamily::Effects) == Provider.Rendition &&
				Tuple.Effective.Get(EMattekarRenditionFamily::Effects) == Provider.Rendition;
		}
		bool bComplete = bCompatible;
		for (int32 Index = 0; bComplete && Index < AssetPaths.Num(); ++Index)
		{
			const TCHAR* ExpectedClass = Index == 0
				? TEXT("/Script/Engine.StaticMesh") : TEXT("/Script/Engine.MaterialInterface");
			int32 Matches = 0;
			for (const FMattekarRenditionProviderObject& Object : Provider.BundleObjects)
			{
				if (Object.ProvidesContract == Contracts[Index] && Object.ProvidesContractRevision == 1 &&
					Object.bRequired && Object.Relation == 2 && Object.Family == Provider.Family &&
					Object.Rendition == Provider.Rendition && Object.ExpectedClass == ExpectedClass &&
					Object.ObjectPaths.Num() == 1 && Object.ObjectPaths[0] == AssetPaths[Index] &&
					!AssetPaths[Index].IsEmpty())
				{
					++Matches;
				}
			}
			bComplete = Matches == 1;
		}
		if (bComplete)
		{
			return true;
		}
	}
	return false;
}

bool UMattekarRenditionSubsystem::HasPortalSpaceProvider(TConstArrayView<FString> AssetPaths) const
{
	return DiscoverySnapshot.IsValid() &&
		FMattekarRenditionProviderPlan::HasPortalSpaceProvider(
			DiscoverySnapshot->PortalSpaceProviders, AssetPaths);
}
