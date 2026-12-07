// FMattekarRenditionProviderPlan content (contextual-mesh + pre-world-art) domain.
// Contextual-mesh and pre-world-art parse/index/resolve methods and their preimage helpers.
// Split from the original MattekarRenditionProviderPlan.cpp.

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
	bool ParseContextualMeshPreimageImpl(
		TArrayView<const uint8> Preimage,
		EMattekarRenditionContextualMeshKind& OutKind,
		uint32& OutSource)
	{
		static constexpr ANSICHAR Domain[] = "MattekarCompositeKeyV1";
		if (Preimage.Num() < UE_ARRAY_COUNT(Domain) ||
			FMemory::Memcmp(Preimage.GetData(), Domain, UE_ARRAY_COUNT(Domain)) != 0)
		{
			return false;
		}
		int32 Offset = UE_ARRAY_COUNT(Domain);
		auto ReadU16 = [&Preimage, &Offset](uint16& Out) -> bool
		{
			if (Offset > Preimage.Num() - 2) { return false; }
			Out = static_cast<uint16>(Preimage[Offset]) |
				(static_cast<uint16>(Preimage[Offset + 1]) << 8);
			Offset += 2;
			return true;
		};
		auto ReadU32 = [&Preimage, &Offset](uint32& Out) -> bool
		{
			if (Offset > Preimage.Num() - 4) { return false; }
			Out = static_cast<uint32>(Preimage[Offset]) |
				(static_cast<uint32>(Preimage[Offset + 1]) << 8) |
				(static_cast<uint32>(Preimage[Offset + 2]) << 16) |
				(static_cast<uint32>(Preimage[Offset + 3]) << 24);
			Offset += 4;
			return true;
		};
		auto ReadString = [&Preimage, &Offset, &ReadU16](FString& Out) -> bool
		{
			uint16 Length = 0;
			if (!ReadU16(Length) || Offset > Preimage.Num() - Length) { return false; }
			Out = FString(Length,
				reinterpret_cast<const UTF8CHAR*>(Preimage.GetData() + Offset));
			Offset += Length;
			return true;
		};

		FString Recipe;
		uint32 Revision = 0;
		uint32 ComponentCount = 0;
		if (!ReadString(Recipe) || !ReadU32(Revision) || !ReadU32(ComponentCount) ||
			Revision != 1 || ComponentCount != 0)
		{
			return false;
		}
		uint32 ParameterCount = 0;
		if (!ReadU32(ParameterCount) || ParameterCount != 1)
		{
			return false;
		}
		FString ParameterName;
		FString SourceText;
		if (!ReadString(ParameterName) || !ReadString(SourceText) ||
			Offset != Preimage.Num() || ParameterName != TEXT("source"))
		{
			return false;
		}
		int32 ExpectedDigits = 0;
		if (Recipe == TEXT("landblock-mesh"))
		{
			OutKind = EMattekarRenditionContextualMeshKind::Landblock;
			ExpectedDigits = 4;
		}
		else if (Recipe == TEXT("envcell-shape"))
		{
			OutKind = EMattekarRenditionContextualMeshKind::EnvCellShape;
			ExpectedDigits = 8;
		}
		else
		{
			return false;
		}
		if (SourceText.Len() != ExpectedDigits + 2 || !SourceText.StartsWith(TEXT("0x")))
		{
			return false;
		}
		for (int32 Index = 2; Index < SourceText.Len(); ++Index)
		{
			const TCHAR Ch = SourceText[Index];
			if (!((Ch >= '0' && Ch <= '9') || (Ch >= 'a' && Ch <= 'f')))
			{
				return false;
			}
		}
		OutSource = static_cast<uint32>(FCString::Strtoui64(*SourceText + 2, nullptr, 16));
		return true;
	}

	bool ParsePreWorldArtPreimageImpl(
		TArrayView<const uint8> Preimage,
		FString& OutPointerHash)
	{
		OutPointerHash.Reset();
		static constexpr ANSICHAR Domain[] = "MattekarCompositeKeyV1";
		if (Preimage.Num() < UE_ARRAY_COUNT(Domain) ||
			FMemory::Memcmp(Preimage.GetData(), Domain, UE_ARRAY_COUNT(Domain)) != 0)
		{
			return false;
		}
		int32 Offset = UE_ARRAY_COUNT(Domain);
		auto ReadU16 = [&Preimage, &Offset](uint16& Out) -> bool
		{
			if (Offset > Preimage.Num() - 2) { return false; }
			Out = static_cast<uint16>(Preimage[Offset]) |
				(static_cast<uint16>(Preimage[Offset + 1]) << 8);
			Offset += 2;
			return true;
		};
		auto ReadU32 = [&Preimage, &Offset](uint32& Out) -> bool
		{
			if (Offset > Preimage.Num() - 4) { return false; }
			Out = static_cast<uint32>(Preimage[Offset]) |
				(static_cast<uint32>(Preimage[Offset + 1]) << 8) |
				(static_cast<uint32>(Preimage[Offset + 2]) << 16) |
				(static_cast<uint32>(Preimage[Offset + 3]) << 24);
			Offset += 4;
			return true;
		};
		auto ReadString = [&Preimage, &Offset, &ReadU16](FString& Out) -> bool
		{
			uint16 Length = 0;
			if (!ReadU16(Length) || Offset > Preimage.Num() - Length) { return false; }
			Out = FString(Length,
				reinterpret_cast<const UTF8CHAR*>(Preimage.GetData() + Offset));
			Offset += Length;
			return true;
		};

		FString Recipe;
		uint32 Revision = 0;
		uint32 ComponentCount = 0;
		if (!ReadString(Recipe) || Recipe != TEXT("preworld-art") ||
			!ReadU32(Revision) || Revision != 1 ||
			!ReadU32(ComponentCount) || ComponentCount > 1)
		{
			return false;
		}
		for (uint32 ComponentIndex = 0; ComponentIndex < ComponentCount; ++ComponentIndex)
		{
			uint32 ComponentBytes = 0;
			if (!ReadU32(ComponentBytes) || ComponentBytes == 0 ||
				ComponentBytes > static_cast<uint32>(Preimage.Num()) ||
				Offset > Preimage.Num() - static_cast<int32>(ComponentBytes))
			{
				return false;
			}
			Offset += static_cast<int32>(ComponentBytes);
		}
		uint32 ParameterCount = 0;
		FString ParameterName;
		if (!ReadU32(ParameterCount) || ParameterCount != 1 ||
			!ReadString(ParameterName) || ParameterName != TEXT("pointer") ||
			!ReadString(OutPointerHash) || Offset != Preimage.Num() ||
			OutPointerHash.Len() != 64)
		{
			OutPointerHash.Reset();
			return false;
		}
		for (TCHAR Ch : OutPointerHash)
		{
			if (!((Ch >= '0' && Ch <= '9') || (Ch >= 'a' && Ch <= 'f')))
			{
				OutPointerHash.Reset();
				return false;
			}
		}
		return true;
	}
}

bool FMattekarRenditionProviderPlan::ParseContextualMeshPreimage(
	TArrayView<const uint8> Preimage,
	EMattekarRenditionContextualMeshKind& OutKind,
	uint32& OutSource)
{
	return ParseContextualMeshPreimageImpl(Preimage, OutKind, OutSource);
}

void FMattekarRenditionProviderPlan::BuildContextualMeshIndex(
	TConstArrayView<FMattekarRenditionProviderRecord> Providers,
	TMap<FMattekarRenditionContextualMeshIndexKey,
		FMattekarRenditionProviderRecord>& OutIndex,
	FString& OutError)
{
	OutIndex.Reset();
	OutError.Reset();
	TMap<FMattekarRenditionContextualMeshIndexKey,
		TArray<const FMattekarRenditionProviderRecord*>> Buckets;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		EMattekarRenditionContextualMeshKind Kind =
			EMattekarRenditionContextualMeshKind::Landblock;
		uint32 Source = 0;
		if (Provider.Family != EMattekarRenditionFamily::WorldArt ||
			Provider.ObjectPaths.Num() != 1 || Provider.BundleObjects.IsEmpty() ||
			Provider.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
			MattekarRenditionProviderPlanPrivate::ProviderRolePriority(Provider.Role) < 0 || !MattekarRenditionSubsystemInternal::IsChoiceValid(Provider.Rendition) ||
			!ParseContextualMeshPreimage(Provider.TargetCompositePreimage, Kind, Source))
		{
			continue;
		}
		Buckets.FindOrAdd({Source, Provider.Rendition, Kind}).Add(&Provider);
	}

	TArray<FMattekarRenditionContextualMeshIndexKey> Keys;
	Buckets.GetKeys(Keys);
	Keys.Sort([](const FMattekarRenditionContextualMeshIndexKey& A,
		const FMattekarRenditionContextualMeshIndexKey& B)
	{
		if (A.Kind != B.Kind) { return static_cast<uint8>(A.Kind) < static_cast<uint8>(B.Kind); }
		if (A.Source != B.Source) { return A.Source < B.Source; }
		return static_cast<uint8>(A.Rendition) < static_cast<uint8>(B.Rendition);
	});
	for (const FMattekarRenditionContextualMeshIndexKey& Key : Keys)
	{
		const TArray<const FMattekarRenditionProviderRecord*>& Bucket =
			Buckets.FindChecked(Key);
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
		if (WinningCount != 1 || !Selected)
		{
			if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
			OutError += FString::Printf(
				TEXT("quarantined ambiguous contextual mesh provider for kind %u source 0x%08X rendition %u"),
				static_cast<uint8>(Key.Kind), Key.Source, static_cast<uint8>(Key.Rendition));
			continue;
		}
		OutIndex.Add(Key, *Selected);
	}
}

bool FMattekarRenditionProviderPlan::ResolveContextualMesh(
	const TMap<FMattekarRenditionContextualMeshIndexKey,
		FMattekarRenditionProviderRecord>& ProviderIndex,
	uint64 CatalogEpoch,
	EMattekarRenditionContextualMeshKind Kind,
	uint32 Source,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds)
{
	OutResolution = {};
	if (CatalogEpoch == 0 || !MattekarRenditionSubsystemInternal::IsChoiceValid(Requested)) { return false; }
	const FMattekarRenditionProviderRecord* Selected = nullptr;
	for (int32 Rendition = static_cast<int32>(Requested); Rendition >= 0; --Rendition)
	{
		Selected = ProviderIndex.Find({
			Source, static_cast<EMattekarRenditionChoiceV1>(Rendition), Kind});
		if (Selected && (!ExcludedCandidateIds ||
			!ExcludedCandidateIds->Contains(Selected->ProviderCandidateId)))
		{
			break;
		}
		Selected = nullptr;
	}
	if (!Selected) { return false; }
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

bool FMattekarRenditionProviderPlan::ParsePreWorldArtPreimage(
	TArrayView<const uint8> Preimage,
	FString& OutPointerHash)
{
	return ParsePreWorldArtPreimageImpl(Preimage, OutPointerHash);
}

void FMattekarRenditionProviderPlan::BuildPreWorldArtIndex(
	TConstArrayView<FMattekarRenditionProviderRecord> Providers,
	TMap<FMattekarRenditionPreWorldArtIndexKey,
		FMattekarRenditionProviderRecord>& OutIndex,
	FString& OutError)
{
	OutIndex.Reset();
	OutError.Reset();
	TMap<FMattekarRenditionPreWorldArtIndexKey,
		TArray<const FMattekarRenditionProviderRecord*>> Buckets;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		FString PointerHash;
		if (Provider.Family != EMattekarRenditionFamily::InterfaceArt ||
			Provider.ObjectPaths.Num() != 1 || Provider.BundleObjects.IsEmpty() ||
			Provider.ExpectedClass != TEXT("/Script/Engine.Texture2D") ||
			MattekarRenditionProviderPlanPrivate::ProviderRolePriority(Provider.Role) < 0 || !MattekarRenditionSubsystemInternal::IsChoiceValid(Provider.Rendition) ||
			!ParsePreWorldArtPreimage(Provider.TargetCompositePreimage, PointerHash))
		{
			continue;
		}
		Buckets.FindOrAdd({PointerHash, Provider.Rendition}).Add(&Provider);
	}

	TArray<FMattekarRenditionPreWorldArtIndexKey> Keys;
	Buckets.GetKeys(Keys);
	Keys.Sort([](const FMattekarRenditionPreWorldArtIndexKey& A,
		const FMattekarRenditionPreWorldArtIndexKey& B)
	{
		if (A.PointerHash != B.PointerHash) { return A.PointerHash < B.PointerHash; }
		return static_cast<uint8>(A.Rendition) < static_cast<uint8>(B.Rendition);
	});
	for (const FMattekarRenditionPreWorldArtIndexKey& Key : Keys)
	{
		const TArray<const FMattekarRenditionProviderRecord*>& Bucket =
			Buckets.FindChecked(Key);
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
		if (WinningCount != 1 || !Selected)
		{
			if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
			OutError += FString::Printf(
				TEXT("quarantined ambiguous pre-world art provider for pointer %s rendition %u"),
				*Key.PointerHash, static_cast<uint8>(Key.Rendition));
			continue;
		}
		OutIndex.Add(Key, *Selected);
	}
}

bool FMattekarRenditionProviderPlan::ResolvePreWorldArt(
	const TMap<FMattekarRenditionPreWorldArtIndexKey,
		FMattekarRenditionProviderRecord>& ProviderIndex,
	uint64 CatalogEpoch,
	const FString& PointerHash,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds)
{
	OutResolution = {};
	if (CatalogEpoch == 0 || PointerHash.Len() != 64 || !MattekarRenditionSubsystemInternal::IsChoiceValid(Requested))
	{
		return false;
	}
	const FMattekarRenditionProviderRecord* Selected = nullptr;
	for (int32 Rendition = static_cast<int32>(Requested); Rendition >= 0; --Rendition)
	{
		Selected = ProviderIndex.Find({
			PointerHash, static_cast<EMattekarRenditionChoiceV1>(Rendition)});
		if (Selected && (!ExcludedCandidateIds ||
			!ExcludedCandidateIds->Contains(Selected->ProviderCandidateId)))
		{
			break;
		}
		Selected = nullptr;
	}
	if (!Selected) { return false; }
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
