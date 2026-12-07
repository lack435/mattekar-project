#pragma once

// Definitions shared across the three translation units that MattekarRenditionSubsystem.cpp was
// split into: the coordinator (MattekarRenditionCoordinator.cpp), the provider-plan resolver
// (MattekarRenditionProviderPlan.cpp), and the subsystem itself (MattekarRenditionSubsystem.cpp).
// The LogMattekarRendition category (formerly a file-local DEFINE_LOG_CATEGORY_STATIC in the
// monolith) is declared here and defined once, in MattekarRenditionSubsystem.cpp. The file-local
// helpers live in namespace MattekarRenditionSubsystemInternal because more than one of the units
// use them: FamilyCount and IsChoiceValid are used by the coordinator and the provider plan, and
// ParseAcPortalSetupKeyImpl by the provider plan and the subsystem's representative-runtime route.
// The module uses unity builds, so callers qualify these explicitly rather than a file-scope
// using-directive (a shared anonymous-namespace copy would redefine across the unity blob).

#include "CoreMinimal.h"
#include "MattekarRenditionSubsystem.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMattekarRendition, Log, All);

/** Immutable discovery + provider-index snapshot shared across UMattekarRenditionSubsystem instances. */
struct FMattekarRenditionDiscoverySnapshot
{
	bool bDiscoveryAccepted = false;
	FString DiscoveryError;
	FMattekarRenditionStatusSnapshot DiscoveryStatus;
	FMattekarRepresentationPolicyV1 RepresentationPolicy;
	TArray<FMattekarRenditionProviderRecord> PortalSpaceProviders;
	TMap<uint64, FMattekarRenditionProviderRecord> AcPortalIconProviders;
	TMap<uint64, FMattekarRenditionProviderRecord> AcPortalWaveProviders;
	TMap<uint64, FMattekarRenditionProviderRecord> AcPortalParticleTextureProviders;
	TMap<uint64, FMattekarRenditionProviderRecord> AcPortalCelestialTextureProviders;
	TMap<uint64, FMattekarRenditionProviderRecord> AcPortalCharacterSkinProviders;
	TMap<FMattekarRenditionSetupMeshIndexKey, FMattekarRenditionProviderRecord> AcPortalSetupMeshProviders;
	TMap<FMattekarRenditionContextualMeshIndexKey, FMattekarRenditionProviderRecord> ContextualMeshProviders;
	TMap<FMattekarRenditionPreWorldArtIndexKey, FMattekarRenditionProviderRecord> PreWorldArtProviders;
	TMap<FString, TArray<FMattekarRenditionProviderRecord>> WaterPresentationProviders;
	TMap<FString, TArray<FMattekarRenditionProviderRecord>> BiomePresentationProviders;

	int32 TotalIndexedEntries() const
	{
		return AcPortalIconProviders.Num() + AcPortalWaveProviders.Num() +
			AcPortalParticleTextureProviders.Num() + AcPortalCelestialTextureProviders.Num() +
			AcPortalSetupMeshProviders.Num() + ContextualMeshProviders.Num() +
			PreWorldArtProviders.Num() + WaterPresentationProviders.Num() +
			BiomePresentationProviders.Num() + PortalSpaceProviders.Num();
	}
};

namespace MattekarRenditionSubsystemInternal
{
	void StartStartupDiscoveryPrewarm();
	void ShutdownStartupDiscoveryPrewarm();
	// Number of rendition families in EMattekarRenditionFamily.
	constexpr int32 FamilyCount = 8;

	// True when Choice is a defined EMattekarRenditionChoiceV1 (Classic..Remastered).
	inline bool IsChoiceValid(EMattekarRenditionChoiceV1 Choice)
	{
		return static_cast<uint8>(Choice) <=
			static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered);
	}

	// Build the canonical AC-Portal key for a static world-art model. The bound-mesh corpus carries
	// both 0x02 Setups and 0x01 GfxObjs; keeping the asset kind honest is load-bearing because the
	// representation policy scopes those two kinds independently within the AC-Portal namespace.
	inline bool TryMakeAcPortalWorldArtModelKey(uint32 ModelDid, TArray<uint8>& OutKey,
		TOptional<uint32> PlacementVariant = TOptional<uint32>())
	{
		OutKey.Reset();
		const uint8 DidFamily = static_cast<uint8>(ModelDid >> 24);
		const uint8 AssetKind = DidFamily == 0x02 ? 0 : DidFamily == 0x01 ? 1 : 0xFF;
		if (AssetKind == 0xFF)
		{
			return false;
		}
		// A wield placement variant (issue #1515) carries one qualifier: 4 reserved zero bytes then the
		// placement id, little-endian -- the 22-byte form ParseAcPortalSetupKeyImpl below decodes.
		const uint8 QualifierCount = PlacementVariant.IsSet() ? 1 : 0;
		const uint8 Prefix[10] = {1, 0, 0, AssetKind, 0, 0, QualifierCount, 0, 0, 0};
		OutKey.Append(Prefix, UE_ARRAY_COUNT(Prefix));
		OutKey.Add(static_cast<uint8>(ModelDid));
		OutKey.Add(static_cast<uint8>(ModelDid >> 8));
		OutKey.Add(static_cast<uint8>(ModelDid >> 16));
		OutKey.Add(static_cast<uint8>(ModelDid >> 24));
		if (PlacementVariant.IsSet())
		{
			const uint32 Placement = PlacementVariant.GetValue();
			const uint8 Qualifier[8] = {0, 0, 0, 0,
				static_cast<uint8>(Placement), static_cast<uint8>(Placement >> 8),
				static_cast<uint8>(Placement >> 16), static_cast<uint8>(Placement >> 24)};
			OutKey.Append(Qualifier, UE_ARRAY_COUNT(Qualifier));
		}
		return true;
	}

	// Canonical asset keys begin with {schema:u16, namespace:u8, semantic-kind:u8, ...}. Keep the
	// representation-policy field extraction in one place so non-Setup kinds cannot silently resolve
	// against a different scope.
	inline EMattekarRepresentationPreference ResolveRepresentationPolicyForAssetKey(
		const FMattekarRepresentationPolicyV1& Policy,
		TArrayView<const uint8> TargetKey,
		uint8 Family,
		uint8 Rendition)
	{
		return TargetKey.Num() >= 4
			? Policy.Resolve(TargetKey, TargetKey[2], TargetKey[3], Family, Rendition)
			: EMattekarRepresentationPreference::CookedOnly;
	}

	inline bool ParseAcPortalSetupKeyImpl(
		TArrayView<const uint8> Key,
		uint32& OutSetupDid,
		TOptional<uint32>& OutPlacementVariant,
		bool bAllowDirectMesh = false)
	{
		OutSetupDid = 0;
		OutPlacementVariant.Reset();
		if (Key.Num() < 14 || Key[0] != 1 || Key[1] != 0 ||
			Key[2] != 0 || (Key[3] != 0 && !(bAllowDirectMesh && Key[3] == 1)) ||
			Key[4] != 0 || Key[5] != 0 ||
			Key[8] != 0 || Key[9] != 0)
		{
			return false;
		}
		const uint16 QualifierCount = Key[6] |
			(static_cast<uint16>(Key[7]) << 8);
		OutSetupDid = static_cast<uint32>(Key[10]) |
			(static_cast<uint32>(Key[11]) << 8) |
			(static_cast<uint32>(Key[12]) << 16) |
			(static_cast<uint32>(Key[13]) << 24);
		if (OutSetupDid == 0)
		{
			return false;
		}
		// GfxObj scenery has its own semantic kind and cannot take a Setup
		// placement qualifier. Character-skin callers retain Setup-only parsing.
		if (Key[3] == 1 && ((OutSetupDid >> 24) != 1 || QualifierCount != 0))
		{
			return false;
		}
		if (QualifierCount == 0)
		{
			return Key.Num() == 14;
		}
		if (QualifierCount != 1 || Key.Num() != 22 ||
			Key[14] != 0 || Key[15] != 0 ||
			Key[16] != 0 || Key[17] != 0)
		{
			return false;
		}
		OutPlacementVariant = static_cast<uint32>(Key[18]) |
			(static_cast<uint32>(Key[19]) << 8) |
			(static_cast<uint32>(Key[20]) << 16) |
			(static_cast<uint32>(Key[21]) << 24);
		return true;
	}
}
