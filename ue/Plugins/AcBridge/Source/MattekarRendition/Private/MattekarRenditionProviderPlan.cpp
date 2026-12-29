// FMattekarRenditionProviderPlan portal-resolver and character-presentation domain.
// Portal icon/wave/particle-texture/setup-mesh resolvers plus the character bundle
// index/resolve/parity methods. Split from the original MattekarRenditionProviderPlan.cpp.

#include "MattekarRenditionSubsystem.h"
#include "MattekarContentBootstrap.h"

#include "Algo/Sort.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "RenderUtils.h"
#include "SceneManagement.h"
#include "MattekarRenditionSubsystemInternal.h"
#include "MattekarRenditionProviderPlanInternal.h"

namespace
{
	bool ParseAcPortalIconKeyImpl(
		TArrayView<const uint8> Key,
		uint32& OutIconDid,
		EMattekarRenditionIconUsage& OutUsage)
	{
		if (Key.Num() < 20 || Key[0] != 1 || Key[1] != 0 ||
			Key[2] != 0 || Key[3] != 7 || Key[4] != 0 || Key[5] != 0 ||
			Key[6] != 1 || Key[7] != 0 || Key[8] != 0 || Key[9] != 0 ||
			Key[14] != 6 || Key[15] != 0 || Key[16] != 2 || Key[17] != 0)
		{
			return false;
		}
		const uint16 UsageBytes = Key[18] | (static_cast<uint16>(Key[19]) << 8);
		if (Key.Num() != 20 + UsageBytes)
		{
			return false;
		}
		const FString Usage = FString(UsageBytes,
			reinterpret_cast<const UTF8CHAR*>(Key.GetData() + 20));
		if (Usage == TEXT("spell"))
		{
			OutUsage = EMattekarRenditionIconUsage::Spell;
		}
		else if (Usage == TEXT("item"))
		{
			OutUsage = EMattekarRenditionIconUsage::Item;
		}
		else
		{
			return false;
		}
		OutIconDid = static_cast<uint32>(Key[10]) |
			(static_cast<uint32>(Key[11]) << 8) |
			(static_cast<uint32>(Key[12]) << 16) |
			(static_cast<uint32>(Key[13]) << 24);
		return OutIconDid != 0;
	}

	bool ParseAcPortalWaveKeyImpl(TArrayView<const uint8> Key, uint32& OutWaveDid)
	{
		OutWaveDid = 0;
		if (Key.Num() != 14 || Key[0] != 1 || Key[1] != 0 ||
			Key[2] != 0 || Key[3] != 6 || Key[4] != 0 || Key[5] != 0 ||
			Key[6] != 0 || Key[7] != 0 || Key[8] != 0 || Key[9] != 0)
		{
			return false;
		}
		OutWaveDid = static_cast<uint32>(Key[10]) |
			(static_cast<uint32>(Key[11]) << 8) |
			(static_cast<uint32>(Key[12]) << 16) |
			(static_cast<uint32>(Key[13]) << 24);
		return (OutWaveDid >> 24) == 0x0A;
	}

	// AC_PORTAL/TEXTURE/did32(GfxObj) qualified by one USAGE_ROLE: the Texture2D a GfxObj's
	// single surface presents as. The particle and celestial owners share the layout and
	// differ only in the usage string (tools/effects/restored_particles_catalog.py,
	// tools/environment/restored_sky_catalog.py).
	constexpr ANSICHAR ParticleTextureUsage[] = "particle-assets-tex";
	constexpr ANSICHAR CelestialTextureUsage[] = "celestial-tex";

	template <int32 UsageCount>
	bool ParseAcPortalGfxTextureKeyImpl(
		TArrayView<const uint8> Key, const ANSICHAR (&Usage)[UsageCount], uint32& OutGfxDid)
	{
		OutGfxDid = 0;
		constexpr int32 UsageBytes = UsageCount - 1;
		if (Key.Num() != 20 + UsageBytes || Key[0] != 1 || Key[1] != 0 ||
			Key[2] != 0 || Key[3] != 3 || Key[4] != 0 || Key[5] != 0 ||
			Key[6] != 1 || Key[7] != 0 || Key[8] != 0 || Key[9] != 0 ||
			Key[14] != 6 || Key[15] != 0 || Key[16] != 2 || Key[17] != 0 ||
			Key[18] != UsageBytes || Key[19] != 0 ||
			FMemory::Memcmp(Key.GetData() + 20, Usage, UsageBytes) != 0)
		{
			return false;
		}
		OutGfxDid = static_cast<uint32>(Key[10]) |
			(static_cast<uint32>(Key[11]) << 8) |
			(static_cast<uint32>(Key[12]) << 16) |
			(static_cast<uint32>(Key[13]) << 24);
		return (OutGfxDid >> 24) == 0x01;
	}

	uint64 AcPortalWaveIndexKey(uint32 WaveDid, EMattekarRenditionChoiceV1 Rendition)
	{
		return static_cast<uint64>(WaveDid) |
			(static_cast<uint64>(static_cast<uint8>(Rendition)) << 32);
	}

	// One Texture2D owner per (GfxObj, rendition) for a family and usage; ambiguous buckets are
	// quarantined and reported, never guessed.
	template <int32 UsageCount>
	void BuildAcPortalGfxTextureIndexImpl(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		EMattekarRenditionFamily Family, const ANSICHAR (&Usage)[UsageCount], const TCHAR* Label,
		TMap<uint64, FMattekarRenditionProviderRecord>& OutIndex, FString& OutError)
	{
		OutIndex.Reset();
		OutError.Reset();
		TMap<uint64, TArray<const FMattekarRenditionProviderRecord*>> Buckets;
		for (const FMattekarRenditionProviderRecord& Provider : Providers)
		{
			uint32 GfxDid = 0;
			if (Provider.Family != Family ||
				Provider.ObjectPaths.Num() != 1 || Provider.BundleObjects.Num() != 1 ||
				Provider.ExpectedClass != TEXT("/Script/Engine.Texture2D") ||
				MattekarRenditionProviderPlanPrivate::ProviderRolePriority(Provider.Role) < 0 ||
				!MattekarRenditionSubsystemInternal::IsChoiceValid(Provider.Rendition) ||
				!ParseAcPortalGfxTextureKeyImpl(Provider.TargetKey, Usage, GfxDid))
			{
				continue;
			}
			Buckets.FindOrAdd(AcPortalWaveIndexKey(GfxDid, Provider.Rendition)).Add(&Provider);
		}
		TArray<uint64> Keys;
		Buckets.GetKeys(Keys);
		Keys.Sort();
		for (uint64 Key : Keys)
		{
			const TArray<const FMattekarRenditionProviderRecord*>& Bucket = Buckets.FindChecked(Key);
			int32 WinningPriority = -1;
			for (const FMattekarRenditionProviderRecord* Provider : Bucket)
			{
				WinningPriority = FMath::Max(WinningPriority, MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(*Provider));
			}
			const FMattekarRenditionProviderRecord* Selected = nullptr;
			int32 WinningCount = 0;
			for (const FMattekarRenditionProviderRecord* Provider : Bucket)
			{
				if (MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(*Provider) == WinningPriority)
				{
					Selected = Provider;
					++WinningCount;
				}
			}
			if (WinningCount != 1 || Selected == nullptr)
			{
				if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
				OutError += FString::Printf(
					TEXT("quarantined ambiguous %s Texture2D provider for 0x%08X rendition %u"),
					Label, static_cast<uint32>(Key), static_cast<uint8>(Key >> 32));
				continue;
			}
			OutIndex.Add(Key, *Selected);
		}
	}

	// Walk the request downward (never upward) to the first indexed owner.
	bool ResolveAcPortalGfxTextureImpl(
		const TMap<uint64, FMattekarRenditionProviderRecord>& ProviderIndex,
		uint64 CatalogEpoch, uint32 GfxDid, EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution)
	{
		OutResolution = {};
		if (CatalogEpoch == 0 || (GfxDid >> 24) != 0x01 ||
			!MattekarRenditionSubsystemInternal::IsChoiceValid(Requested))
		{
			return false;
		}
		const FMattekarRenditionProviderRecord* Selected = nullptr;
		for (int32 Rendition = static_cast<int32>(Requested); Rendition >= 0; --Rendition)
		{
			Selected = ProviderIndex.Find(AcPortalWaveIndexKey(
				GfxDid, static_cast<EMattekarRenditionChoiceV1>(Rendition)));
			if (Selected != nullptr) { break; }
		}
		if (Selected == nullptr) { return false; }
		OutResolution.ObjectPath = Selected->ObjectPaths[0];
		OutResolution.ExpectedClass = Selected->ExpectedClass;
		OutResolution.ProviderCandidateId = Selected->ProviderCandidateId;
		OutResolution.PackId = Selected->PackId;
		Selected->BundleObjects.CopyTo(OutResolution.BundleObjects);
		OutResolution.CatalogEpoch = CatalogEpoch;
		OutResolution.ProviderRole = Selected->Role;
		OutResolution.EffectiveRendition = Selected->Rendition;
		OutResolution.RepresentationCandidates = Selected->Representations;
		OutResolution.TargetKey = Selected->TargetKey;
		OutResolution.Family = Selected->Family;
		OutResolution.SemanticCandidateCoreId = Selected->SemanticCandidateCoreId;
		return true;
	}

	uint64 AcPortalIconIndexKey(
		uint32 IconDid,
		EMattekarRenditionIconUsage Usage,
		EMattekarRenditionChoiceV1 Rendition)
	{
		return static_cast<uint64>(IconDid) |
			(static_cast<uint64>(Usage) << 32) |
			(static_cast<uint64>(Rendition) << 40);
	}

	FMattekarRenditionSetupMeshIndexKey AcPortalSetupMeshIndexKey(
		uint32 SetupDid,
		TOptional<uint32> PlacementVariant,
		EMattekarRenditionChoiceV1 Rendition)
	{
		FMattekarRenditionSetupMeshIndexKey Key;
		Key.SetupDid = SetupDid;
		Key.Rendition = Rendition;
		Key.bHasPlacementVariant = PlacementVariant.IsSet();
		Key.PlacementVariant = PlacementVariant.Get(0);
		return Key;
	}
}

bool FMattekarRenditionProviderPlan::ParseAcPortalIconKey(
	TArrayView<const uint8> Key,
	uint32& OutIconDid,
	EMattekarRenditionIconUsage& OutUsage)
{
	return ParseAcPortalIconKeyImpl(Key, OutIconDid, OutUsage);
}

bool FMattekarRenditionProviderPlan::ParseAcPortalWaveKey(
	TArrayView<const uint8> Key,
	uint32& OutWaveDid)
{
	return ParseAcPortalWaveKeyImpl(Key, OutWaveDid);
}

bool FMattekarRenditionProviderPlan::ParseAcPortalParticleTextureKey(
	TArrayView<const uint8> Key, uint32& OutGfxDid)
{
	return ParseAcPortalGfxTextureKeyImpl(Key, ParticleTextureUsage, OutGfxDid);
}

bool FMattekarRenditionProviderPlan::ParseAcPortalCelestialTextureKey(
	TArrayView<const uint8> Key, uint32& OutGfxDid)
{
	return ParseAcPortalGfxTextureKeyImpl(Key, CelestialTextureUsage, OutGfxDid);
}

void FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(
	TConstArrayView<FMattekarRenditionProviderRecord> Providers,
	TMap<uint64, FMattekarRenditionProviderRecord>& OutIndex,
	FString& OutError)
{
	OutIndex.Reset();
	OutError.Reset();
	TMap<uint64, TArray<const FMattekarRenditionProviderRecord*>> Buckets;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		uint32 IconDid = 0;
		EMattekarRenditionIconUsage Usage = EMattekarRenditionIconUsage::Item;
		if (Provider.Family != EMattekarRenditionFamily::InterfaceArt ||
			Provider.ObjectPaths.Num() != 1 ||
			Provider.BundleObjects.Num() != 1 ||
			Provider.ExpectedClass != TEXT("/Script/Engine.Texture2D") ||
			MattekarRenditionProviderPlanPrivate::ProviderRolePriority(Provider.Role) < 0 ||
			!MattekarRenditionSubsystemInternal::IsChoiceValid(Provider.Rendition) ||
			!ParseAcPortalIconKey(Provider.TargetKey, IconDid, Usage))
		{
			continue;
		}
		const uint64 Key = AcPortalIconIndexKey(IconDid, Usage, Provider.Rendition);
		Buckets.FindOrAdd(Key).Add(&Provider);
	}

	TArray<uint64> Keys;
	Buckets.GetKeys(Keys);
	Keys.Sort();
	for (uint64 Key : Keys)
	{
		const TArray<const FMattekarRenditionProviderRecord*>& Bucket =
			Buckets.FindChecked(Key);
		int32 WinningPriority = -1;
		for (const FMattekarRenditionProviderRecord* Provider : Bucket)
		{
			WinningPriority = FMath::Max(
				WinningPriority, MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(*Provider));
		}
		const FMattekarRenditionProviderRecord* Selected = nullptr;
		int32 WinningCount = 0;
		int32 CountsByPriority[3] = {};
		for (const FMattekarRenditionProviderRecord* Provider : Bucket)
		{
			const int32 Priority = MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(*Provider);
			++CountsByPriority[Priority];
			if (Priority == WinningPriority)
			{
				Selected = Provider;
				++WinningCount;
			}
		}
		if (WinningCount != 1 || !Selected)
		{
			if (!OutError.IsEmpty())
			{
				OutError += TEXT("; ");
			}
			OutError += FString::Printf(
				TEXT("quarantined ambiguous role %u icon provider for 0x%08X rendition %u"),
				Selected ? static_cast<uint8>(Selected->Role) : 0,
				static_cast<uint32>(Key), static_cast<uint8>(Key >> 40));
			continue;
		}
		for (int32 Priority = 0; Priority < WinningPriority; ++Priority)
		{
			if (CountsByPriority[Priority] > 1)
			{
				if (!OutError.IsEmpty())
				{
					OutError += TEXT("; ");
				}
				OutError += FString::Printf(
					TEXT("ignored ambiguous lower-priority role %d icon provider for "
						 "0x%08X usage %u rendition %u"),
					Priority, static_cast<uint32>(Key),
					static_cast<uint8>(Key >> 32), static_cast<uint8>(Key >> 40));
			}
		}
		OutIndex.Add(Key, *Selected);
	}
}

bool FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
	const TMap<uint64, FMattekarRenditionProviderRecord>& ProviderIndex,
	uint64 CatalogEpoch,
	uint32 IconDid,
	EMattekarRenditionIconUsage Usage,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution)
{
	OutResolution = {};
	if (CatalogEpoch == 0 || IconDid == 0 || !MattekarRenditionSubsystemInternal::IsChoiceValid(Requested))
	{
		return false;
	}
	const FMattekarRenditionProviderRecord* Selected = nullptr;
	for (int32 Rendition = static_cast<int32>(Requested); Rendition >= 0; --Rendition)
	{
		Selected = ProviderIndex.Find(AcPortalIconIndexKey(
			IconDid, Usage, static_cast<EMattekarRenditionChoiceV1>(Rendition)));
		if (Selected)
		{
			break;
		}
	}
	if (!Selected)
	{
		return false;
	}
	OutResolution.ObjectPath = Selected->ObjectPaths[0];
	OutResolution.ExpectedClass = Selected->ExpectedClass;
	OutResolution.ProviderCandidateId = Selected->ProviderCandidateId;
	OutResolution.PackId = Selected->PackId;
	Selected->BundleObjects.CopyTo(OutResolution.BundleObjects);
	OutResolution.CatalogEpoch = CatalogEpoch;
	OutResolution.ProviderRole = Selected->Role;
	OutResolution.EffectiveRendition = Selected->Rendition;
	OutResolution.RepresentationCandidates = Selected->Representations;
	OutResolution.TargetKey = Selected->TargetKey;
	OutResolution.Family = Selected->Family;
	OutResolution.SemanticCandidateCoreId = Selected->SemanticCandidateCoreId;
	return true;
}

void FMattekarRenditionProviderPlan::BuildAcPortalWaveIndex(
	TConstArrayView<FMattekarRenditionProviderRecord> Providers,
	TMap<uint64, FMattekarRenditionProviderRecord>& OutIndex,
	FString& OutError)
{
	OutIndex.Reset();
	OutError.Reset();
	TMap<uint64, TArray<const FMattekarRenditionProviderRecord*>> Buckets;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		uint32 WaveDid = 0;
		if (Provider.Family != EMattekarRenditionFamily::AudioSources ||
			Provider.ObjectPaths.Num() != 1 || Provider.BundleObjects.Num() != 1 ||
			Provider.ExpectedClass != TEXT("/Script/Engine.SoundWave") ||
			MattekarRenditionProviderPlanPrivate::ProviderRolePriority(Provider.Role) < 0 || !MattekarRenditionSubsystemInternal::IsChoiceValid(Provider.Rendition) ||
			!ParseAcPortalWaveKey(Provider.TargetKey, WaveDid))
		{
			continue;
		}
		Buckets.FindOrAdd(AcPortalWaveIndexKey(WaveDid, Provider.Rendition)).Add(&Provider);
	}
	TArray<uint64> Keys;
	Buckets.GetKeys(Keys);
	Keys.Sort();
	for (uint64 Key : Keys)
	{
		const TArray<const FMattekarRenditionProviderRecord*>& Bucket = Buckets.FindChecked(Key);
		int32 WinningPriority = -1;
		for (const FMattekarRenditionProviderRecord* Provider : Bucket)
		{
			WinningPriority = FMath::Max(WinningPriority, MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(*Provider));
		}
		const FMattekarRenditionProviderRecord* Selected = nullptr;
		int32 WinningCount = 0;
		for (const FMattekarRenditionProviderRecord* Provider : Bucket)
		{
			if (MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(*Provider) == WinningPriority)
			{
				Selected = Provider;
				++WinningCount;
			}
		}
		if (WinningCount != 1 || Selected == nullptr)
		{
			if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
			OutError += FString::Printf(
				TEXT("quarantined ambiguous Wave provider for 0x%08X rendition %u"),
				static_cast<uint32>(Key), static_cast<uint8>(Key >> 32));
			continue;
		}
		OutIndex.Add(Key, *Selected);
	}
}

bool FMattekarRenditionProviderPlan::ResolveAcPortalWave(
	const TMap<uint64, FMattekarRenditionProviderRecord>& ProviderIndex,
	uint64 CatalogEpoch,
	uint32 WaveDid,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds)
{
	OutResolution = {};
	if (CatalogEpoch == 0 || (WaveDid >> 24) != 0x0A || !MattekarRenditionSubsystemInternal::IsChoiceValid(Requested))
	{
		return false;
	}
	const FMattekarRenditionProviderRecord* Selected = nullptr;
	for (int32 Rendition = static_cast<int32>(Requested); Rendition >= 0; --Rendition)
	{
		const FMattekarRenditionProviderRecord* Candidate = ProviderIndex.Find(
			AcPortalWaveIndexKey(WaveDid, static_cast<EMattekarRenditionChoiceV1>(Rendition)));
		if (Candidate != nullptr &&
			(ExcludedCandidateIds == nullptr ||
			 !ExcludedCandidateIds->Contains(Candidate->ProviderCandidateId)))
		{
			Selected = Candidate;
			break;
		}
	}
	if (Selected == nullptr) { return false; }
	OutResolution.ObjectPath = Selected->ObjectPaths[0];
	OutResolution.ExpectedClass = Selected->ExpectedClass;
	OutResolution.ProviderCandidateId = Selected->ProviderCandidateId;
	OutResolution.PackId = Selected->PackId;
	Selected->BundleObjects.CopyTo(OutResolution.BundleObjects);
	OutResolution.CatalogEpoch = CatalogEpoch;
	OutResolution.ProviderRole = Selected->Role;
	OutResolution.EffectiveRendition = Selected->Rendition;
	OutResolution.RepresentationCandidates = Selected->Representations;
	OutResolution.TargetKey = Selected->TargetKey;
	OutResolution.Family = Selected->Family;
	return true;
}

void FMattekarRenditionProviderPlan::BuildAcPortalParticleTextureIndex(
	TConstArrayView<FMattekarRenditionProviderRecord> Providers,
	TMap<uint64, FMattekarRenditionProviderRecord>& OutIndex,
	FString& OutError)
{
	BuildAcPortalGfxTextureIndexImpl(Providers, EMattekarRenditionFamily::Effects,
		ParticleTextureUsage, TEXT("particle"), OutIndex, OutError);
}

bool FMattekarRenditionProviderPlan::ResolveAcPortalParticleTexture(
	const TMap<uint64, FMattekarRenditionProviderRecord>& ProviderIndex,
	uint64 CatalogEpoch, uint32 GfxDid, EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution)
{
	return ResolveAcPortalGfxTextureImpl(ProviderIndex, CatalogEpoch, GfxDid, Requested, OutResolution);
}

void FMattekarRenditionProviderPlan::BuildAcPortalCelestialTextureIndex(
	TConstArrayView<FMattekarRenditionProviderRecord> Providers,
	TMap<uint64, FMattekarRenditionProviderRecord>& OutIndex,
	FString& OutError)
{
	BuildAcPortalGfxTextureIndexImpl(Providers, EMattekarRenditionFamily::Environment,
		CelestialTextureUsage, TEXT("celestial"), OutIndex, OutError);
}

bool FMattekarRenditionProviderPlan::ResolveAcPortalCelestialTexture(
	const TMap<uint64, FMattekarRenditionProviderRecord>& ProviderIndex,
	uint64 CatalogEpoch, uint32 GfxDid, EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution)
{
	return ResolveAcPortalGfxTextureImpl(ProviderIndex, CatalogEpoch, GfxDid, Requested, OutResolution);
}

void FMattekarRenditionProviderPlan::BuildAcPortalCharacterSkinIndex(
	TConstArrayView<FMattekarRenditionProviderRecord> Providers,
	TMap<uint64, FMattekarRenditionProviderRecord>& OutIndex,
	FString& OutError)
{
	OutIndex.Reset();
	OutError.Reset();
	TMap<uint64, TArray<const FMattekarRenditionProviderRecord*>> Buckets;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		uint32 SetupDid = 0;
		TOptional<uint32> PlacementVariant;
		if (Provider.Family != EMattekarRenditionFamily::Characters ||
			Provider.ObjectPaths.Num() != 1 || Provider.BundleObjects.Num() != 1 ||
			Provider.ExpectedClass != TEXT("/Script/Engine.SkeletalMesh") ||
			MattekarRenditionProviderPlanPrivate::ProviderRolePriority(Provider.Role) < 0 ||
			!MattekarRenditionSubsystemInternal::IsChoiceValid(Provider.Rendition) ||
			!ParseAcPortalSetupKey(Provider.TargetKey, SetupDid, PlacementVariant) ||
			PlacementVariant.IsSet())
		{
			continue;
		}
		Buckets.FindOrAdd(static_cast<uint64>(SetupDid) |
			(static_cast<uint64>(Provider.Rendition) << 32)).Add(&Provider);
	}
	TArray<uint64> Keys;
	Buckets.GetKeys(Keys);
	Keys.Sort();
	for (uint64 Key : Keys)
	{
		const TArray<const FMattekarRenditionProviderRecord*>& Bucket = Buckets.FindChecked(Key);
		int32 WinningPriority = -1;
		for (const FMattekarRenditionProviderRecord* Provider : Bucket)
		{
			WinningPriority = FMath::Max(WinningPriority,
				MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(*Provider));
		}
		const FMattekarRenditionProviderRecord* Selected = nullptr;
		int32 WinningCount = 0;
		for (const FMattekarRenditionProviderRecord* Provider : Bucket)
		{
			if (MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(*Provider) == WinningPriority)
			{
				Selected = Provider;
				++WinningCount;
			}
		}
		if (WinningCount != 1 || Selected == nullptr)
		{
			if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
			OutError += FString::Printf(
				TEXT("quarantined ambiguous character skin provider for 0x%08X rendition %u"),
				static_cast<uint32>(Key), static_cast<uint8>(Key >> 32));
			continue;
		}
		OutIndex.Add(Key, *Selected);
	}
}

bool FMattekarRenditionProviderPlan::ResolveAcPortalCharacterSkin(
	const TMap<uint64, FMattekarRenditionProviderRecord>& ProviderIndex,
	uint64 CatalogEpoch,
	uint32 SetupDid,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution)
{
	OutResolution = {};
	if (CatalogEpoch == 0 || (SetupDid >> 24) != 0x02 ||
		!MattekarRenditionSubsystemInternal::IsChoiceValid(Requested))
	{
		return false;
	}
	// Fallback never promotes upward: walk down from the request (ADR 0027 section 4).
	const FMattekarRenditionProviderRecord* Selected = nullptr;
	for (int32 Rendition = static_cast<int32>(Requested); Rendition >= 0 && !Selected; --Rendition)
	{
		Selected = ProviderIndex.Find(static_cast<uint64>(SetupDid) | (static_cast<uint64>(Rendition) << 32));
	}
	if (Selected == nullptr) { return false; }
	OutResolution.ObjectPath = Selected->ObjectPaths[0];
	OutResolution.ExpectedClass = Selected->ExpectedClass;
	OutResolution.ProviderCandidateId = Selected->ProviderCandidateId;
	OutResolution.PackId = Selected->PackId;
	Selected->BundleObjects.CopyTo(OutResolution.BundleObjects);
	OutResolution.CatalogEpoch = CatalogEpoch;
	OutResolution.ProviderRole = Selected->Role;
	OutResolution.EffectiveRendition = Selected->Rendition;
	OutResolution.RepresentationCandidates = Selected->Representations;
	OutResolution.TargetKey = Selected->TargetKey;
	OutResolution.Family = Selected->Family;
	OutResolution.SemanticCandidateCoreId = Selected->SemanticCandidateCoreId;
	return true;
}

bool FMattekarRenditionProviderPlan::ParseAcPortalSetupKey(
	TArrayView<const uint8> Key,
	uint32& OutSetupDid,
	TOptional<uint32>& OutPlacementVariant)
{
	return MattekarRenditionSubsystemInternal::ParseAcPortalSetupKeyImpl(Key, OutSetupDid, OutPlacementVariant);
}

void FMattekarRenditionProviderPlan::BuildAcPortalSetupMeshIndex(
	TConstArrayView<FMattekarRenditionProviderRecord> Providers,
	TMap<FMattekarRenditionSetupMeshIndexKey,
		FMattekarRenditionProviderRecord>& OutIndex,
	FString& OutError)
{
	OutIndex.Reset();
	OutError.Reset();
	TMap<FMattekarRenditionSetupMeshIndexKey,
		TArray<const FMattekarRenditionProviderRecord*>> Buckets;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		uint32 SetupDid = 0;
		TOptional<uint32> PlacementVariant;
		if (Provider.Family != EMattekarRenditionFamily::WorldArt ||
			Provider.ObjectPaths.Num() != 1 ||
			Provider.BundleObjects.Num() != 1 ||
			Provider.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
			MattekarRenditionProviderPlanPrivate::ProviderRolePriority(Provider.Role) < 0 ||
			!MattekarRenditionSubsystemInternal::IsChoiceValid(Provider.Rendition) ||
			!MattekarRenditionSubsystemInternal::ParseAcPortalSetupKeyImpl(
				Provider.TargetKey, SetupDid, PlacementVariant, /*bAllowDirectMesh=*/true))
		{
			continue;
		}
		Buckets.FindOrAdd(AcPortalSetupMeshIndexKey(
			SetupDid, PlacementVariant, Provider.Rendition)).Add(&Provider);
	}

	TArray<FMattekarRenditionSetupMeshIndexKey> Keys;
	Buckets.GetKeys(Keys);
	Keys.Sort([](const FMattekarRenditionSetupMeshIndexKey& A,
		const FMattekarRenditionSetupMeshIndexKey& B)
	{
		if (A.SetupDid != B.SetupDid) { return A.SetupDid < B.SetupDid; }
		if (A.bHasPlacementVariant != B.bHasPlacementVariant)
		{
			return !A.bHasPlacementVariant;
		}
		if (A.PlacementVariant != B.PlacementVariant)
		{
			return A.PlacementVariant < B.PlacementVariant;
		}
		return static_cast<uint8>(A.Rendition) < static_cast<uint8>(B.Rendition);
	});
	for (const FMattekarRenditionSetupMeshIndexKey& Key : Keys)
	{
		const TArray<const FMattekarRenditionProviderRecord*>& Bucket =
			Buckets.FindChecked(Key);
		int32 WinningPriority = -1;
		for (const FMattekarRenditionProviderRecord* Provider : Bucket)
		{
			WinningPriority = FMath::Max(
				WinningPriority, MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(*Provider));
		}
		const FMattekarRenditionProviderRecord* Selected = nullptr;
		int32 WinningCount = 0;
		int32 CountsByPriority[3] = {};
		for (const FMattekarRenditionProviderRecord* Provider : Bucket)
		{
			const int32 Priority = MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(*Provider);
			++CountsByPriority[Priority];
			if (Priority == WinningPriority)
			{
				Selected = Provider;
				++WinningCount;
			}
		}
		const FString Target = Key.bHasPlacementVariant
			? FString::Printf(TEXT("0x%08X placement %u"), Key.SetupDid, Key.PlacementVariant)
			: FString::Printf(TEXT("0x%08X canonical"), Key.SetupDid);
		if (WinningCount != 1 || !Selected)
		{
			if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
			OutError += FString::Printf(
				TEXT("quarantined ambiguous role %u Setup mesh provider for %s rendition %u"),
				Selected ? static_cast<uint8>(Selected->Role) : 0,
				*Target, static_cast<uint8>(Key.Rendition));
			continue;
		}
		for (int32 Priority = 0; Priority < WinningPriority; ++Priority)
		{
			if (CountsByPriority[Priority] > 1)
			{
				if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
				OutError += FString::Printf(
					TEXT("ignored ambiguous lower-priority role %d Setup mesh provider for %s rendition %u"),
					Priority, *Target, static_cast<uint8>(Key.Rendition));
			}
		}
		OutIndex.Add(Key, *Selected);
	}
}

bool FMattekarRenditionProviderPlan::ResolveAcPortalSetupMesh(
	const TMap<FMattekarRenditionSetupMeshIndexKey,
		FMattekarRenditionProviderRecord>& ProviderIndex,
	uint64 CatalogEpoch,
	uint32 SetupDid,
	TOptional<uint32> PlacementVariant,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds)
{
	OutResolution = {};
	if (CatalogEpoch == 0 || SetupDid == 0 || !MattekarRenditionSubsystemInternal::IsChoiceValid(Requested))
	{
		return false;
	}
	const FMattekarRenditionProviderRecord* Selected = nullptr;
	for (int32 Rendition = static_cast<int32>(Requested); Rendition >= 0; --Rendition)
	{
		Selected = ProviderIndex.Find(AcPortalSetupMeshIndexKey(
			SetupDid, PlacementVariant,
			static_cast<EMattekarRenditionChoiceV1>(Rendition)));
		if (Selected && (!ExcludedCandidateIds ||
			!ExcludedCandidateIds->Contains(Selected->ProviderCandidateId)))
		{
			break;
		}
		Selected = nullptr;
	}
	if (!Selected)
	{
		return false;
	}
	OutResolution.ObjectPath = Selected->ObjectPaths[0];
	OutResolution.ExpectedClass = Selected->ExpectedClass;
	OutResolution.ProviderCandidateId = Selected->ProviderCandidateId;
	OutResolution.PackId = Selected->PackId;
	Selected->BundleObjects.CopyTo(OutResolution.BundleObjects);
	OutResolution.CatalogEpoch = CatalogEpoch;
	OutResolution.ProviderRole = Selected->Role;
	OutResolution.EffectiveRendition = Selected->Rendition;
	OutResolution.RepresentationCandidates = Selected->Representations;
	OutResolution.SemanticCandidateCoreId = Selected->SemanticCandidateCoreId;
	OutResolution.TargetKey = Selected->TargetKey;
	OutResolution.Family = Selected->Family;
	return true;
}

uint32 FMattekarRenditionProviderPlan::CountAcPortalSetupMeshVariants(
	const TMap<FMattekarRenditionSetupMeshIndexKey,
		FMattekarRenditionProviderRecord>& ProviderIndex,
	uint32 SetupDid,
	EMattekarRenditionChoiceV1 Requested)
{
	if (SetupDid == 0 || Requested != EMattekarRenditionChoiceV1::Remastered)
	{
		return 1u;
	}
	const FMattekarRenditionProviderRecord* Canonical = ProviderIndex.Find(
		AcPortalSetupMeshIndexKey(SetupDid, {}, EMattekarRenditionChoiceV1::Remastered));
	if (!Canonical)
	{
		return 1u;
	}
	constexpr uint32 MaxAuthoredPlacementVariants = 16u;
	uint32 VariantCount = 1u;
	for (uint32 Variant = 1u; Variant < MaxAuthoredPlacementVariants; ++Variant)
	{
		if (!ProviderIndex.Contains(AcPortalSetupMeshIndexKey(
			SetupDid, TOptional<uint32>(Variant), EMattekarRenditionChoiceV1::Remastered)))
		{
			break;
		}
		++VariantCount;
	}
	return VariantCount;
}
