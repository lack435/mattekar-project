#pragma once

// The file-local provider-plan helpers shared across the split FMattekarRenditionProviderPlan
// translation units. FMattekarRenditionProviderPlan is declared once in the public
// MattekarRenditionSubsystem.h and implemented across several .cpp files (the portal/character
// resolvers, the water/biome environment resolvers, and the contextual-mesh/pre-world-art
// resolvers); the compatibility match, the water target-index key, and the provider role/selection
// priorities are read by more than one of those TUs, so they live here in namespace
// MattekarRenditionProviderPlanPrivate rather than as file-local statics duplicated per TU. The
// module uses unity builds, so callers qualify them explicitly instead of a file-scope
// using-directive.

#include "CoreMinimal.h"
#include "Misc/SecureHash.h" // BytesToHex, for WaterTargetIndexKey (self-contained, not include-order-dependent)
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionSubsystemInternal.h"

namespace MattekarRenditionProviderPlanPrivate
{
	inline bool MatchesCompatibility(
		const FMattekarRenditionProviderRecord& Provider,
		const FMattekarRenditionRequestVector& Requested,
		FMattekarRenditionRequestVector& OutEffective)
	{
		if (!Requested.IsValid())
		{
			return false;
		}
		const FMattekarRenditionCompatibilityTuple* Match = nullptr;
		for (const FMattekarRenditionCompatibilityTuple& Tuple : Provider.Compatibility)
		{
			bool bMatches = Tuple.Requested.IsValid() && Tuple.Effective.IsValid();
			for (int32 Family = 0; bMatches && Family < MattekarRenditionSubsystemInternal::FamilyCount; ++Family)
			{
				if ((Provider.BundleFamilyMask & (1u << Family)) != 0)
				{
					bMatches = Tuple.Requested.Families[Family] == Requested.Families[Family] &&
						static_cast<uint8>(Tuple.Effective.Families[Family]) <=
						static_cast<uint8>(Requested.Families[Family]);
				}
			}
			if (!bMatches)
			{
				continue;
			}
			if (Match != nullptr)
			{
				return false;
			}
			Match = &Tuple;
		}
		if (Match == nullptr)
		{
			return false;
		}
		OutEffective = Match->Effective;
		return true;
	}

	inline FString WaterTargetIndexKey(TArrayView<const uint8> TargetKey)
	{
		return TargetKey.IsEmpty()
			? FString()
			: BytesToHex(TargetKey.GetData(), TargetKey.Num());
	}

	inline int32 ProviderRolePriority(EMattekarRenditionPackRole Role)
	{
		switch (Role)
		{
		case EMattekarRenditionPackRole::Development: return 2;
		case EMattekarRenditionPackRole::Local: return 1;
		case EMattekarRenditionPackRole::Base: return 0;
		default: return -1;
		}
	}

	inline int32 ProviderSelectionPriority(const FMattekarRenditionProviderRecord& Provider)
	{
		return Provider.AuthorityPriority >= 0
			? Provider.AuthorityPriority : ProviderRolePriority(Provider.Role);
	}
}
