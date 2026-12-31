// Pure biome planning over immutable artifact and game-thread settings snapshots.
// Expansion, filtering, classification, grouping and sorting run together on one worker.
#include "AcBiomeDressingDomain.h"
#include "AcBiomeHillsideOutcropProfiles.h"
#include "AcBiomeAuthoredMotion.h"
#include "AcBiomeCoverageVariants.h"
#include "AcBiomeGroundFields.h"
#include "AcBiomeLawnClumps.h"
#include "AcBridgeLog.h"
#include "AcTownWearArtifact.h"
#include "AcTerrainGroundCoverage.h"
#include "AcVegetationWind.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/CsvProfiler.h"

namespace
{
	FCriticalSection UnresolvedSpeciesWarnLock;
	TSet<FString> WarnedUnresolvedSpecies;

	void WarnUnresolvedSpeciesOnce(const FString& SpeciesKey)
	{
		bool bAlreadyWarned = false;
		{
			FScopeLock Scope(&UnresolvedSpeciesWarnLock);
			WarnedUnresolvedSpecies.Add(SpeciesKey, &bAlreadyWarned);
		}
		if (!bAlreadyWarned)
		{
			UE_LOG(LogAcWorldStream, Warning,
				TEXT("biome species '%s' is unresolved; skipping its placements"), *SpeciesKey);
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcBiomeDressingDomain::ResetUnresolvedSpeciesWarningsForTesting()
{
	FScopeLock Scope(&UnresolvedSpeciesWarnLock);
	WarnedUnresolvedSpecies.Reset();
}
#endif

static constexpr int32 MaximumComponentsPerLandblock = 128;
// One cap for every block (ADR 0049). It leaves room for a region's lawn (about 150k roots in a
// town block); a block no region steers holds well under a third of it.
static constexpr int32 MaximumInstancesPerLandblock = 196608;
static constexpr int32 WindCellMinimumInstances = 1024;
static constexpr int32 WindCellsPerAxis = 4;
static constexpr int32 WindCellCm = 4800;

void UAcBiomeDressingDomain::SplitDenseGroupsIntoWindCells(TArray<FGroupPlan>& Groups,
	int32 ComponentLimit)
{
	constexpr int32 CellCount = WindCellsPerAxis * WindCellsPerAxis;
	int32 Spare = ComponentLimit - Groups.Num();
	TArray<FGroupPlan> Result;
	Result.Reserve(Groups.Num());
	for (FGroupPlan& Group : Groups)
	{
		const bool bSways = !Group.Placements.IsEmpty() && AcVegetationWind::HasVisibleMotion(
			FAcBiomeAuthoredMotion::ForSpecies(Group.Placements[0].SpeciesKey).Strength);
		if (!bSways || Group.FlowerSlot != INDEX_NONE ||
			Group.Placements.Num() < WindCellMinimumInstances || Spare < CellCount - 1)
		{
			Result.Add(MoveTemp(Group));
			continue;
		}
		const int32 First = Result.Num();
		for (int32 Cell = 0; Cell < CellCount; ++Cell)
		{
			FGroupPlan& Split = Result.AddDefaulted_GetRef();
			Split.Binding = Group.Binding;
			Split.BindingIndex = Group.BindingIndex;
			Split.ZoneId = Group.ZoneId;
			Split.Layer = Group.Layer;
			Split.ResponseClass = Group.ResponseClass;
			Split.WindCell = Cell;
			Split.ClumpVariant = Group.ClumpVariant;
			Split.ShapeIndex = Group.ShapeIndex;
		}
		for (FAcBiomeDressingPlacement& Placement : Group.Placements)
		{
			const int32 X = FMath::Clamp(Placement.LocalXcm / WindCellCm, 0, WindCellsPerAxis - 1);
			const int32 Y = FMath::Clamp(Placement.LocalYcm / WindCellCm, 0, WindCellsPerAxis - 1);
			Result[First + Y * WindCellsPerAxis + X].Placements.Add(MoveTemp(Placement));
		}
		int32 Used = 0;
		for (int32 Index = Result.Num() - 1; Index >= First; --Index)
		{
			if (Result[Index].Placements.IsEmpty())
			{
				Result.RemoveAt(Index);
			}
			else
			{
				++Used;
			}
		}
		Spare -= Used - 1;
	}
	Groups = MoveTemp(Result);
}

bool UAcBiomeDressingDomain::GatherBlockPlacements(const FBlockPlanInput& Input,
	TArray<FAcBiomeDressingPlacement>& OutPlacements,
	TArray<FAcBiomeDressingPlacement>& OutCompactPlacements, FString& OutError)
{
	const uint32 Landblock = Input.Landblock;
	const auto& Artifact = Input.Artifact;
	const auto& SpeciesBindings = Input.SpeciesBindings;
	const FAcBiomeDressingBlock* Block = Artifact ? Artifact->FindBlock(Landblock) : nullptr;
	const bool bSparseBlockValid = Block &&
		Block->Status != EAcBiomeDressingBlockStatus::FailedEmpty &&
		Block->Status != EAcBiomeDressingBlockStatus::ExclusionIncomplete;
	const bool bCompactBlockAvailable = Input.CompactCoverage.IsValid();
	const bool bFamilyBlockAvailable = Input.FamilyDressing.IsValid();
	if (!bSparseBlockValid && !bCompactBlockAvailable && !bFamilyBlockAvailable)
	{
		OutError = TEXT("biome block is absent or fail-empty");
		return false;
	}
	if (bSparseBlockValid)
	{
		OutPlacements.Reserve(Block->Placements.Num());
		for (const FAcBiomeDressingPlacement& Placement : Block->Placements)
		{
			if (!bCompactBlockAvailable ||
				!FAcBiomeCompactCoverageArtifact::ReplacesSparseSpecies(Placement.SpeciesKey))
			{
				OutPlacements.Add(Placement);
			}
		}
	}
	if (bCompactBlockAvailable || bFamilyBlockAvailable)
	{
		TArray<FAcBiomeDressingPlacement> FamilyPlacements;
		if ((bCompactBlockAvailable &&
			!Input.CompactCoverage->ExpandBlock(Landblock, OutCompactPlacements, OutError)) ||
			(bFamilyBlockAvailable &&
			!Input.FamilyDressing->ExpandBlock(Landblock, FamilyPlacements, OutError)))
		{
			return false;
		}

		// World family rows join the sparse rows and take the same layer/flag classification
		// below. A species the active profile does not bind is skipped, not fatal: a Restored
		// or partial Remastered bundle keeps the rows it can realize.
		OutPlacements.Reserve(OutPlacements.Num() + FamilyPlacements.Num());
		for (FAcBiomeDressingPlacement& Placement : FamilyPlacements)
		{
			const bool bBound = SpeciesBindings.ContainsByPredicate(
				[&Placement](const FBlockPlanInput::FSpecies& Candidate)
				{
					return Candidate.SpeciesKey == Placement.SpeciesKey;
				});
			if (bBound)
			{
				OutPlacements.Add(MoveTemp(Placement));
			}
		}
	}
	return true;
}

void UAcBiomeDressingDomain::ApplyGroundCutout(const FBlockPlanInput& Input,
	TArray<FAcBiomeDressingPlacement>& Placements, TArray<FAcBiomeDressingPlacement>& CompactPlacements)
{
	FAcTerrainGroundNeighborhood Ground;
	for (int32 Index = 0; Index < 9; ++Index)
	{
		Ground.Blocks[Index / 3][Index % 3] = Input.Ground[Index / 3][Index % 3];
	}
	if (!Ground.HasCut())
	{
		return;
	}
	TMap<FString, float> Reaches;
	for (const FBlockPlanInput::FSpecies& Species : Input.SpeciesBindings)
	{
		Reaches.Add(Species.SpeciesKey, Species.FootprintRadiusCm);
	}
	// A tuft's root beside a floor is not enough: its blades lean through the wall above it, including a
	// wall across the block edge. A shrub or stone (Meso) may stand against a wall, so only its root counts.
	const auto IsUnsupported = [&Ground, &Reaches](const FAcBiomeDressingPlacement& Placement)
	{
		if (Placement.Layer != EAcBiomeDressingLayer::Micro)
		{
			return !Ground.CoversDisc(Placement.LocalXcm, Placement.LocalYcm, 0.0);
		}
		const float* Reach = Reaches.Find(Placement.SpeciesKey);
		const double Scale = static_cast<double>(Placement.ScaleQ16_16) / 65536.0;
		const double RadiusCm = Reach ? *Reach * Scale * Placement.FieldScale : 0.0;
		return !Ground.CoversDisc(Placement.LocalXcm, Placement.LocalYcm, RadiusCm);
	};
	Placements.RemoveAll(IsUnsupported);
	CompactPlacements.RemoveAll(IsUnsupported);
}

void UAcBiomeDressingDomain::ApplyGroundFieldShape(const FBlockPlanInput& Input,
	TArray<FAcBiomeDressingPlacement>& Placements, TArray<FAcBiomeDressingPlacement>& CompactPlacements)
{
	// A block no region stores still samples: each channel then reads its neutral, which need not
	// be the placement's default (the lawn's height and tint neutrals are the town look, #2708).
	if (!Input.GroundFields)
	{
		return;
	}
	const FAcBiomeGroundFields& Fields = *Input.GroundFields;
	struct FShapeChannels
	{
		int32 Scale = INDEX_NONE;
		int32 Height = INDEX_NONE;
		int32 HeightVariation = INDEX_NONE;
		int32 Tint = INDEX_NONE;
	};
	const auto Resolve = [&Fields](const FString& Kit)
	{
		FShapeChannels Channels;
		Channels.Scale = Fields.FindChannel(Kit + TEXT(".scale"));
		Channels.Height = Fields.FindChannel(Kit + TEXT(".height"));
		Channels.HeightVariation = Fields.FindChannel(Kit + TEXT(".height_variation"));
		Channels.Tint = Fields.FindChannel(Kit + TEXT(".tint"));
		return Channels;
	};
	// Fields are sampled at AC-absolute centimetres, as the bake samples them.
	const double OriginXcm = static_cast<double>(Input.Landblock >> 8) * FAcBiomeGroundFields::BlockCm;
	const double OriginYcm = static_cast<double>(Input.Landblock & 0xFF) * FAcBiomeGroundFields::BlockCm;
	const auto Apply = [&Fields, OriginXcm, OriginYcm](FAcBiomeDressingPlacement& Placement,
		const FShapeChannels& Channels)
	{
		const double Xcm = OriginXcm + Placement.LocalXcm;
		const double Ycm = OriginYcm + Placement.LocalYcm;
		if (Channels.Scale != INDEX_NONE)
		{
			Placement.FieldScale = static_cast<float>(Fields.Sample(Channels.Scale, Xcm, Ycm));
		}
		if (Channels.Height != INDEX_NONE)
		{
			Placement.FieldHeight = static_cast<float>(Fields.Sample(Channels.Height, Xcm, Ycm));
		}
		if (Channels.HeightVariation != INDEX_NONE)
		{
			Placement.FieldHeightVariation = static_cast<float>(Fields.Sample(Channels.HeightVariation, Xcm, Ycm));
		}
		if (Channels.Tint != INDEX_NONE)
		{
			Placement.FieldTint = static_cast<float>(Fields.Sample(Channels.Tint, Xcm, Ycm));
		}
	};
	const FShapeChannels Coverage = Resolve(TEXT("coverage"));
	for (FAcBiomeDressingPlacement& Placement : CompactPlacements)
	{
		Apply(Placement, Coverage);
	}
	const TArray<FAcBiomeFamilyDressingKit>* KitTable =
		Input.FamilyDressing ? Input.FamilyDressing->FindKits(Input.Landblock) : nullptr;
	if (!KitTable)
	{
		return;
	}
	TArray<FShapeChannels> Kits;
	TArray<int32> ClumpShares;
	for (const FAcBiomeFamilyDressingKit& Kit : *KitTable)
	{
		Kits.Add(Resolve(Kit.Key));
		const FString ShareChannel = AcBiomeLawnClumps::ShareChannel(Kit.Key);
		ClumpShares.Add(ShareChannel.IsEmpty() ? INDEX_NONE : Fields.FindChannel(ShareChannel));
	}
	for (FAcBiomeDressingPlacement& Placement : Placements)
	{
		if (!Kits.IsValidIndex(Placement.FamilyKitIndex))
		{
			continue;
		}
		Apply(Placement, Kits[Placement.FamilyKitIndex]);
		const int32 ClumpShare = ClumpShares[Placement.FamilyKitIndex];
		if (ClumpShare != INDEX_NONE && AcBiomeLawnClumps::IsClumpSpecies(Placement.SpeciesKey))
		{
			Placement.ClumpVariant = AcBiomeLawnClumps::Choose(Placement.PlacementKey,
				Fields.Sample(ClumpShare, OriginXcm + Placement.LocalXcm, OriginYcm + Placement.LocalYcm));
		}
	}
}

void UAcBiomeDressingDomain::ApplyTownWear(const FBlockPlanInput& Input,
	TArray<FAcBiomeDressingPlacement>& Placements, TArray<FAcBiomeDressingPlacement>& CompactPlacements)
{
	if (!Input.TownWear || !Input.TownWear->Find(Input.Landblock))
	{
		return;
	}
	const TArray<FAcBiomeFamilyDressingKit>* KitTable =
		Input.FamilyDressing ? Input.FamilyDressing->FindKits(Input.Landblock) : nullptr;
	const int32 HillsideOutcropKit = KitTable ? KitTable->IndexOfByPredicate(
		[](const FAcBiomeFamilyDressingKit& Kit) { return Kit.Key == TEXT("kit/temperate-hillside-outcrop"); }) : INDEX_NONE;
	const FAcTownWearArtifact& Wear = *Input.TownWear;
	const auto Worn = [&Wear, HillsideOutcropKit](FAcBiomeDressingPlacement& Placement)
	{
		if (HillsideOutcropKit != INDEX_NONE && Placement.FamilyKitIndex == HillsideOutcropKit)
		{
			return false;
		}
		const float Sampled = Wear.Sample(Placement.Landblock, Placement.LocalXcm, Placement.LocalYcm);
		if (Placement.IsWornAway(Sampled))
		{
			return true;
		}
		if (Placement.Layer == EAcBiomeDressingLayer::Micro &&
			(Placement.Flags & AcBiomePlacementFlags::FineTownClearance) == 0)
		{
			Placement.FieldWear = Sampled;
		}
		return false;
	};
	Placements.RemoveAll(Worn);
	CompactPlacements.RemoveAll(Worn);
}

bool UAcBiomeDressingDomain::SelectBlockPlacements(const FBlockPlanInput& Input,
	const TSet<FString>& OmittedSpecies, const TArray<FAcBiomeDressingPlacement>& Placements,
	TArray<FAcBiomeDressingPlacement>& CompactPlacements,
	TSet<const FAcBiomeDressingPlacement*>& OutIncluded)
{
	const EAcBiomeDressingQuality BiomeDressingQuality = Input.Quality;
	const bool bRemasteredOnlyAdmitted = Input.bRemasteredOnlyAdmitted;
	const bool bMesoProfileEnabled = Input.bMesoProfileEnabled;
	TArray<const FAcBiomeDressingPlacement*> OptionalMicro;
	TArray<const FAcBiomeDressingPlacement*> OptionalTemperateCoverage;
	TArray<const FAcBiomeDressingPlacement*> OptionalMeso;
	TArray<const FAcBiomeDressingPlacement*> RequiredMeso;
	// The lawn (ADR 0049) shares the meadow tufts' species and their Required flag, but its
	// thousands of roots are optional dressing the quality tier thins, as the town carpet was.
	int32 LawnKit = INDEX_NONE;
	int32 HillsideOutcropKit = INDEX_NONE;
	if (const TArray<FAcBiomeFamilyDressingKit>* KitTable =
			Input.FamilyDressing ? Input.FamilyDressing->FindKits(Input.Landblock) : nullptr)
	{
		LawnKit = KitTable->IndexOfByPredicate([](const FAcBiomeFamilyDressingKit& Kit)
			{ return Kit.Key == TEXT("kit/temperate-lawn"); });
		HillsideOutcropKit = KitTable->IndexOfByPredicate([](const FAcBiomeFamilyDressingKit& Kit)
			{ return Kit.Key == TEXT("kit/temperate-hillside-outcrop"); });
	}
	for (const FAcBiomeDressingPlacement& Placement : Placements)
	{
		// Pre-#9829 Local ACBD artifacts may still carry retired FineTownClearance rows
		// (the hand-placed Holtburg outcrop and its seam grass) until Setup regenerates;
		// parse them cleanly on load and ignore them here.
		if ((Placement.Flags & AcBiomePlacementFlags::FineTownClearance) != 0 ||
			!AcBiomePlacementContract::IsAdmitted(
				Placement.Flags, bRemasteredOnlyAdmitted))
		{
			continue;
		}
		const bool bIsHillsideOutcrop =
			HillsideOutcropKit != INDEX_NONE && Placement.FamilyKitIndex == HillsideOutcropKit;
		const bool bRequired = bIsHillsideOutcrop ||
			((Placement.Flags & AcBiomePlacementFlags::Required) != 0 &&
			(LawnKit == INDEX_NONE || Placement.FamilyKitIndex != LawnKit));
		if (OmittedSpecies.Contains(Placement.SpeciesKey))
		{
			continue;
		}
		if (bRequired && Placement.Layer == EAcBiomeDressingLayer::Micro)
		{
			OutIncluded.Add(&Placement);
		}
		else if (bMesoProfileEnabled && bRequired &&
			Placement.Layer == EAcBiomeDressingLayer::Meso)
		{
			RequiredMeso.Add(&Placement);
		}
		else if (Placement.Layer == EAcBiomeDressingLayer::Micro)
		{
			// Keep scattered plant groups and the parts of each fallen palm
			// together on High. Low and Medium still use the normal Micro pool.
			if (BiomeDressingQuality == EAcBiomeDressingQuality::High &&
				(Placement.SpeciesKey.StartsWith(TEXT("species/desert-cushion-")) ||
				 Placement.SpeciesKey.StartsWith(TEXT("species/desert-succulent-")) ||
				 Placement.SpeciesKey.StartsWith(TEXT("species/desert-dry-frond-"))))
			{
				OutIncluded.Add(&Placement);
			}
			else if (Placement.SpeciesKey == TEXT("species/short-grass"))
			{
				OptionalTemperateCoverage.Add(&Placement);
			}
			else
			{
				OptionalMicro.Add(&Placement);
			}
		}
		else if (bMesoProfileEnabled && Placement.Layer == EAcBiomeDressingLayer::Meso)
		{
			OptionalMeso.Add(&Placement);
		}
	}
	const auto RankLess = [](const FAcBiomeDressingPlacement& Left,
		const FAcBiomeDressingPlacement& Right)
	{
		return Left.QualityRank == Right.QualityRank
			? Left.PlacementKey < Right.PlacementKey
			: Left.QualityRank < Right.QualityRank;
	};
	int32 MicroPercent = 0;
	int32 TemperateCoveragePercent = 0;
	int32 MesoPercent = 0;
	switch (BiomeDressingQuality)
	{
	case EAcBiomeDressingQuality::Low:
		MicroPercent = 25; TemperateCoveragePercent = 25; break;
	case EAcBiomeDressingQuality::Medium:
		MicroPercent = 50; TemperateCoveragePercent = 50; MesoPercent = 25; break;
	case EAcBiomeDressingQuality::High:
		MicroPercent = 75; TemperateCoveragePercent = 100; MesoPercent = 75; break;
	case EAcBiomeDressingQuality::Ultra:
		MicroPercent = 100; TemperateCoveragePercent = 100; MesoPercent = 100; break;
	case EAcBiomeDressingQuality::Off: return false;
	default: checkNoEntry(); break;
	}
	// Ranking is only needed when quality keeps a strict subset. In particular, High and
	// Ultra retain all compact short-grass coverage, so sorting every deterministic
	// 13k-14k-placement block here only creates a travel hitch.
	if (MicroPercent > 0 && MicroPercent < 100)
	{
		OptionalMicro.Sort(RankLess);
	}
	if (TemperateCoveragePercent > 0 && TemperateCoveragePercent < 100)
	{
		OptionalTemperateCoverage.Sort(RankLess);
	}
	if (MesoPercent > 0 && MesoPercent < 100)
	{
		OptionalMeso.Sort(RankLess);
	}
	if (MesoPercent > 0)
	{
		for (const FAcBiomeDressingPlacement* Placement : RequiredMeso)
		{
			OutIncluded.Add(Placement);
		}
	}
	const auto IncludeRanked = [&OutIncluded](
		const TArray<const FAcBiomeDressingPlacement*>& Candidates, int32 Percent)
	{
		const int32 Count = FMath::DivideAndRoundUp(Candidates.Num() * Percent, 100);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			OutIncluded.Add(Candidates[Index]);
		}
	};
	IncludeRanked(OptionalMicro, MicroPercent);
	IncludeRanked(OptionalTemperateCoverage, TemperateCoveragePercent);
	IncludeRanked(OptionalMeso, MesoPercent);
	if (TemperateCoveragePercent <= 0)
	{
		CompactPlacements.Reset();
	}
	else if (TemperateCoveragePercent < 100)
	{
		CompactPlacements.Sort(RankLess);
		CompactPlacements.SetNum(FMath::DivideAndRoundUp(
			CompactPlacements.Num() * TemperateCoveragePercent, 100), EAllowShrinking::No);
	}
	return true;
}

bool UAcBiomeDressingDomain::GroupSparsePlacements(const FBlockPlanInput& Input,
	const TArray<FAcBiomeDressingPlacement>& Placements,
	const TSet<const FAcBiomeDressingPlacement*>& Included,
	TArray<FGroupPlan>& OutGroups, FString& OutError)
{
	const auto& SpeciesBindings = Input.SpeciesBindings;
	for (const FAcBiomeDressingPlacement& Placement : Placements)
	{
		if (!Included.Contains(&Placement))
		{
			continue;
		}
		const FBlockPlanInput::FSpecies* Binding = SpeciesBindings.FindByPredicate(
			[&Placement](const FBlockPlanInput::FSpecies& Candidate)
			{
				return Candidate.SpeciesKey == Placement.SpeciesKey;
			});
		if (!Binding)
		{
			// World sets ship independently of game builds; skip only placements for an
			// unknown species and warn once so the rest of the landblock still renders.
			WarnUnresolvedSpeciesOnce(Placement.SpeciesKey);
			continue;
		}
		// The placement key is stable across block reloads and quality changes.
		const int32 ShapeIndex = Placement.PlacementKey.Bytes[0] % Binding->ShapeCount;
		FGroupPlan* Group = OutGroups.FindByPredicate(
			[Binding, &SpeciesBindings, &Placement, ShapeIndex](const FGroupPlan& Candidate)
			{
				return Candidate.BindingIndex == Binding - SpeciesBindings.GetData() && Candidate.Layer == Placement.Layer &&
					Candidate.ResponseClass == Placement.ResponseClass &&
					Candidate.ZoneId == Placement.ZoneId && Candidate.ClumpVariant == Placement.ClumpVariant &&
					Candidate.ShapeIndex == ShapeIndex;
			});
		if (!Group)
		{
			FGroupPlan& Added = OutGroups.AddDefaulted_GetRef();
			Added.ClumpVariant = Placement.ClumpVariant;
			Added.ShapeIndex = ShapeIndex;
			Added.BindingIndex = static_cast<int32>(Binding - SpeciesBindings.GetData());
			Added.ZoneId = Placement.ZoneId;
			Added.Layer = Placement.Layer;
			Added.ResponseClass = Placement.ResponseClass;
			Group = &Added;
		}
		Group->Placements.Add(Placement);
	}
	return true;
}

bool UAcBiomeDressingDomain::GroupCompactPlacements(const FBlockPlanInput& Input,
	TArray<FAcBiomeDressingPlacement>& CompactPlacements, TArray<FGroupPlan>& OutGroups,
	FString& OutError)
{
	if (CompactPlacements.IsEmpty())
	{
		return true;
	}
	const auto& SpeciesBindings = Input.SpeciesBindings;
	using namespace AcBiomeCoverageVariants;
	// Slot 0 draws the plain short grass; slot Variant + 1 draws that variant's stands.
	TStaticArray<int32, Variants + 1> Bindings(InPlace, INDEX_NONE);
	const int32 BaseIndex = SpeciesBindings.IndexOfByPredicate([](const FBlockPlanInput::FSpecies& Candidate)
		{
			return Candidate.SpeciesKey == TEXT("species/short-grass");
		});
	const bool bBaseOmitted = BaseIndex != INDEX_NONE && SpeciesBindings[BaseIndex].bOmitted;
	if (BaseIndex != INDEX_NONE && !bBaseOmitted)
	{
		Bindings[0] = BaseIndex;
	}
	// A variant draws only where the profile binds it and the fields declare its share; a block
	// without either keeps the plain grass (or drops it when plain grass is explicitly omitted).
	TStaticArray<int32, Variants> ShareChannels(InPlace, INDEX_NONE);
	bool bAnyVariant = false;
	for (int32 Variant = 0; Variant < Variants && Input.GroundFields; ++Variant)
	{
		const TCHAR* Key = SpeciesKey(Variant);
		const int32 Binding = SpeciesBindings.IndexOfByPredicate([Key](const FBlockPlanInput::FSpecies& Candidate)
			{
				return Candidate.SpeciesKey == Key && !Candidate.bOmitted;
			});
		const int32 Channel = Input.GroundFields->FindChannel(ShareChannel(Variant));
		if (Binding != INDEX_NONE && Channel != INDEX_NONE)
		{
			Bindings[Variant + 1] = Binding;
			ShareChannels[Variant] = Channel;
			bAnyVariant = true;
		}
	}
	if (Bindings[0] == INDEX_NONE && !bBaseOmitted)
	{
		OutError = TEXT("biome species 'species/short-grass' is unresolved");
		return false;
	}
	if (Bindings[0] == INDEX_NONE && !bAnyVariant)
	{
		CompactPlacements.Reset();
		return true;
	}
	const FAcBiomeDigest CompactZoneId = CompactPlacements[0].ZoneId;
	TStaticArray<int32, Variants + 1> Groups(InPlace, INDEX_NONE);
	const auto GroupFor = [&OutGroups, &Bindings, &Groups, &CompactZoneId](int32 Slot) -> FGroupPlan&
	{
		if (Groups[Slot] == INDEX_NONE)
		{
			Groups[Slot] = OutGroups.AddDefaulted();
			FGroupPlan& Group = OutGroups[Groups[Slot]];
			Group.BindingIndex = Bindings[Slot];
			Group.ZoneId = CompactZoneId;
			Group.Layer = EAcBiomeDressingLayer::Micro;
			Group.ResponseClass = EAcBiomeResponseClass::MicroAggregate;
		}
		return OutGroups[Groups[Slot]];
	};
	if (!bAnyVariant)
	{
		GroupFor(0).Placements = MoveTemp(CompactPlacements);
		return true;
	}
	const FAcBiomeGroundFields& Fields = *Input.GroundFields;
	const double OriginXcm = static_cast<double>(Input.Landblock >> 8) * FAcBiomeGroundFields::BlockCm;
	const double OriginYcm = static_cast<double>(Input.Landblock & 0xFF) * FAcBiomeGroundFields::BlockCm;
	for (FAcBiomeDressingPlacement& Placement : CompactPlacements)
	{
		const double Xcm = OriginXcm + Placement.LocalXcm;
		const double Ycm = OriginYcm + Placement.LocalYcm;
		TStaticArray<double, Variants> Shares(InPlace, 0.0);
		for (int32 Variant = 0; Variant < Variants; ++Variant)
		{
			if (ShareChannels[Variant] != INDEX_NONE)
			{
				Shares[Variant] = Fields.Sample(ShareChannels[Variant], Xcm, Ycm) / 256.0;
			}
		}
		const int32 Variant = Choose(Placement.PlacementKey, Xcm, Ycm, Shares);
		const int32 Slot = Variant == INDEX_NONE ? 0 : Variant + 1;
		if (Bindings[Slot] == INDEX_NONE)
		{
			continue;
		}
		GroupFor(Slot).Placements.Add(MoveTemp(Placement));
	}
	CompactPlacements.Reset();
	return true;
}

void UAcBiomeDressingDomain::SortGroupPlans(const FBlockPlanInput& Input,
	TArray<FGroupPlan>& OutGroups)
{
	const auto& SpeciesBindings = Input.SpeciesBindings;
	OutGroups.Sort(
		[&SpeciesBindings](const FGroupPlan& Left, const FGroupPlan& Right)
		{
			if (Left.Layer != Right.Layer)
			{
				return static_cast<uint8>(Left.Layer) < static_cast<uint8>(Right.Layer);
			}
			int32 Compare = SpeciesBindings[Left.BindingIndex].SpeciesKey.Compare(
				SpeciesBindings[Right.BindingIndex].SpeciesKey, ESearchCase::CaseSensitive);
			if (Compare != 0)
			{
				return Compare < 0;
			}
			Compare = SpeciesBindings[Left.BindingIndex].MeshCandidateIdentity.Compare(
				SpeciesBindings[Right.BindingIndex].MeshCandidateIdentity, ESearchCase::CaseSensitive);
			if (Compare != 0)
			{
				return Compare < 0;
			}
			Compare = SpeciesBindings[Left.BindingIndex].MaterialCandidateIdentity.Compare(
				SpeciesBindings[Right.BindingIndex].MaterialCandidateIdentity, ESearchCase::CaseSensitive);
			if (Compare != 0)
			{
				return Compare < 0;
			}
			if (Left.ResponseClass != Right.ResponseClass)
			{
				return static_cast<uint8>(Left.ResponseClass) <
					static_cast<uint8>(Right.ResponseClass);
			}
			if (Left.ShapeIndex != Right.ShapeIndex)
			{
				return Left.ShapeIndex < Right.ShapeIndex;
			}
			Compare = SpeciesBindings[Left.BindingIndex].LodPolicy.Compare(
				SpeciesBindings[Right.BindingIndex].LodPolicy, ESearchCase::CaseSensitive);
			return Compare != 0 ? Compare < 0 : Left.WindCell < Right.WindCell;
		});
	for (FGroupPlan& Group : OutGroups)
	{
		// Compact coverage expansion and sparse artifact parsing already have deterministic
		// order. Preserve it for the large short-grass group instead of sorting it again.
		if (Group.Placements.IsEmpty() || Group.Placements[0].SpeciesKey != TEXT("species/short-grass"))
		{
			Group.Placements.Sort(
				[](const FAcBiomeDressingPlacement& Left, const FAcBiomeDressingPlacement& Right)
				{
					return Left.PlacementKey < Right.PlacementKey;
				});
		}
	}
}

void UAcBiomeDressingDomain::ApplyHillsideOutcrops(
	const FBlockPlanInput& Input, int32 HillsideOutcropKit,
	TArray<FAcBiomeDressingPlacement>& Placements, TArray<FAcBiomeDressingPlacement>& CompactPlacements)
{
	// Exclude hillside outcrops wherever a regional BarrenMountains shader overrides
	// M_AcTerrainSplat (suppressing 3D triplanar rock and painting barren mountain soil).
	constexpr int32 MountainMaskSide = 64;
	constexpr uint8 MountainGroundThreshold = 32;
	if (Input.RegionalMountainGroundMask.Num() == MountainMaskSide * MountainMaskSide)
	{
		const auto OnBarrenMountainGround = [&Input, HillsideOutcropKit](const FAcBiomeDressingPlacement& Placement) -> bool
		{
			if (Placement.FamilyKitIndex != HillsideOutcropKit)
			{
				return false;
			}
			const int32 X = FMath::Clamp(Placement.LocalXcm / 300, 0, MountainMaskSide - 1);
			const int32 Y = FMath::Clamp(Placement.LocalYcm / 300, 0, MountainMaskSide - 1);
			return Input.RegionalMountainGroundMask[Y * MountainMaskSide + X] > MountainGroundThreshold;
		};
		Placements.RemoveAll(OnBarrenMountainGround);
		CompactPlacements.RemoveAll(OnBarrenMountainGround);
	}
	struct FOutcropInstance
	{
		const AcBiomeHillsideOutcropProfiles::FMemberProfile* Profile = nullptr;
		FVector Origin;
		FQuat Rotation;
		FQuat InvRotation;
		float InvScale = 1.0f;
		float Scale = 1.0f;
		float BoundRadius = 0.0f;
	};
	TArray<FOutcropInstance> Outcrops;
	for (const FAcBiomeDressingPlacement& Placement : Placements)
	{
		if (Placement.FamilyKitIndex != HillsideOutcropKit)
		{
			continue;
		}
		const FBlockPlanInput::FSpecies* Binding = Input.SpeciesBindings.FindByPredicate(
			[&Placement](const FBlockPlanInput::FSpecies& Candidate)
			{
				return Candidate.SpeciesKey == Placement.SpeciesKey;
			});
		if (!Binding || Binding->bOmitted)
		{
			continue;
		}
		const AcBiomeHillsideOutcropProfiles::FMemberProfile* Profile =
			AcBiomeHillsideOutcropProfiles::FindProfile(Placement.SpeciesKey);
		if (!Profile)
		{
			continue;
		}
		const float Scale = FMath::Max(static_cast<float>(Placement.ScaleQ16_16) / 65536.0f, 0.1f);
		const float PitchDeg = static_cast<float>(Placement.PitchTurnI16) * (360.0f / 32768.0f);
		const float RollDeg = static_cast<float>(Placement.RollTurnI16) * (360.0f / 32768.0f);
		const float YawDeg = -static_cast<float>(Placement.YawTurnI16) * (360.0f / 32768.0f);
		const FQuat SurfaceTilt(FRotator(PitchDeg, 0.0f, RollDeg));
		const FQuat LocalYaw(FVector::UpVector, FMath::DegreesToRadians(YawDeg));
		const FQuat Rot = SurfaceTilt * LocalYaw;
		FOutcropInstance Inst;
		Inst.Profile = Profile;
		Inst.Origin = FVector(
			static_cast<double>(Placement.LocalXcm),
			-static_cast<double>(Placement.LocalYcm),
			static_cast<double>(Placement.LocalZcm));
		Inst.Rotation = Rot;
		Inst.InvRotation = Rot.Inverse();
		Inst.Scale = Scale;
		Inst.InvScale = 1.0f / Scale;
		const float MaxExtent = FMath::Max(
			FMath::Max(FMath::Abs(Profile->MinX), FMath::Abs(Profile->MaxX)),
			FMath::Max(FMath::Abs(Profile->MinY), FMath::Abs(Profile->MaxY)));
		Inst.BoundRadius = MaxExtent * Scale + 180.0f;
		Outcrops.Add(Inst);
	}
	if (Outcrops.IsEmpty())
	{
		return;
	}
	const auto AdjustGrassForOutcrops = [&Outcrops, HillsideOutcropKit](FAcBiomeDressingPlacement& Tuft) -> bool
	{
		if (Tuft.FamilyKitIndex == HillsideOutcropKit)
		{
			return false;
		}
		const FVector Pos(
			static_cast<double>(Tuft.LocalXcm),
			-static_cast<double>(Tuft.LocalYcm),
			static_cast<double>(Tuft.LocalZcm));
		float BestLift = 0.0f;
		bool bOnStoneFace = false;
		bool bDownhillOfFace = false;
		for (const FOutcropInstance& Inst : Outcrops)
		{
			const FVector Delta = Pos - Inst.Origin;
			if (FMath::Abs(Delta.X) > Inst.BoundRadius || FMath::Abs(Delta.Y) > Inst.BoundRadius)
			{
				continue;
			}
			const FVector Local = Inst.InvRotation.RotateVector(Delta) * Inst.InvScale;
			float HeightCm = -16.0f;
			uint8 SlopeQ = 0;
			if (AcBiomeHillsideOutcropProfiles::Sample(
					*Inst.Profile, static_cast<float>(Local.X), static_cast<float>(Local.Y),
					HeightCm, SlopeQ))
			{
				const FVector SurfaceWorld = Inst.Origin + Inst.Rotation.RotateVector(
					FVector(Local.X, Local.Y, static_cast<double>(HeightCm)) * static_cast<double>(Inst.Scale));
				const float GapAboveGround = static_cast<float>(SurfaceWorld.Z - Pos.Z);
				if (GapAboveGround > 3.0f && SlopeQ >= AcBiomeHillsideOutcropProfiles::StoneFaceSlopeThresholdQ)
				{
					bOnStoneFace = true;
					break;
				}
				if (GapAboveGround > 1.5f)
				{
					BestLift = FMath::Max(BestLift, GapAboveGround);
				}
			}
			// Probe directly uphill (+Y in local frame) to see if this tuft stands
			// in the 1.6 m downhill apron right in front of an exposed stone face.
			if (!bDownhillOfFace)
			{
				const float ProbeOffsets[] = { 45.0f, 95.0f, 150.0f };
				for (float Dy : ProbeOffsets)
				{
					float ProbeH = -16.0f;
					uint8 ProbeS = 0;
					if (AcBiomeHillsideOutcropProfiles::Sample(
							*Inst.Profile, static_cast<float>(Local.X),
							static_cast<float>(Local.Y) + Dy * Inst.InvScale,
							ProbeH, ProbeS) &&
						ProbeH > 6.0f &&
						ProbeS >= AcBiomeHillsideOutcropProfiles::StoneFaceSlopeThresholdQ)
					{
						bDownhillOfFace = true;
						break;
					}
				}
			}
		}
		if (bOnStoneFace)
		{
			return true;
		}
		if (BestLift > 1.5f)
		{
			if (BestLift > 12.0f && (
					Tuft.SpeciesKey == TEXT("species/holtburg-hill-fern") ||
					Tuft.SpeciesKey == TEXT("species/holtburg-hillside-scrub")))
			{
				return true;
			}
			Tuft.LocalZcm += FMath::RoundToInt(BestLift);
			return false;
		}
		if (bDownhillOfFace)
		{
			// Keep low ground plants and seam grass; clear bushes/ferns and thin tall grass
			// directly downhill of the stone face so the rock reads clearly from afar.
			if (Tuft.SpeciesKey == TEXT("species/holtburg-hill-fern") ||
				Tuft.SpeciesKey == TEXT("species/holtburg-hillside-scrub") ||
				Tuft.SpeciesKey == TEXT("species/holtburg-hill-grass"))
			{
				return true;
			}
			if (Tuft.SpeciesKey == TEXT("species/holtburg-fine-grass") &&
				Tuft.PlacementKey.Bytes[6] < 205)
			{
				return true;
			}
		}
		return false;
	};
	CompactPlacements.RemoveAll(AdjustGrassForOutcrops);
	Placements.RemoveAll(AdjustGrassForOutcrops);
}

bool UAcBiomeDressingDomain::BuildBlockPlan(
	const FBlockPlanInput& Input, TArray<FGroupPlan>& OutGroups, FString& OutError)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AcBiome_BuildBlockPlan);
	const auto& SpeciesBindings = Input.SpeciesBindings;
	TSet<FString> OmittedSpecies;
	for (const FBlockPlanInput::FSpecies& Species : SpeciesBindings)
	{
		if (Species.bOmitted)
		{
			OmittedSpecies.Add(Species.SpeciesKey);
		}
	}
	TArray<FAcBiomeDressingPlacement> Placements;
	TArray<FAcBiomeDressingPlacement> CompactPlacements;
	if (!GatherBlockPlacements(Input, Placements, CompactPlacements, OutError))
	{
		return false;
	}
	if (!Input.Clearings.IsEmpty())
	{
		const auto IsCleared = [&Input](const FAcBiomeDressingPlacement& Placement)
		{
			return !AcCharacterSceneClearing::IsKept(Input.Clearings,
				FVector2D(Placement.LocalXcm, -Placement.LocalYcm), Placement.PlacementKey.Bytes[5]);
		};
		Placements.RemoveAll(IsCleared);
		CompactPlacements.RemoveAll(IsCleared);
	}
	constexpr int32 GrassMaskSide = 128;
	if (Input.RegionalGrassExclusion.Num() == GrassMaskSide * GrassMaskSide)
	{
		const auto ExcludesGrass = [&Input](const FAcBiomeDressingPlacement& Placement)
		{
			const int32 X = FMath::Clamp(Placement.LocalXcm / 150, 0, GrassMaskSide - 1);
			const int32 Y = FMath::Clamp(Placement.LocalYcm / 150, 0, GrassMaskSide - 1);
			const uint8 Amount = Input.RegionalGrassExclusion[Y * GrassMaskSide + X];
			return Amount == 255 || Placement.PlacementKey.Bytes[7] < Amount;
		};
		CompactPlacements.RemoveAll(ExcludesGrass);
		if (const TArray<FAcBiomeFamilyDressingKit>* Kits = Input.FamilyDressing
			? Input.FamilyDressing->FindKits(Input.Landblock) : nullptr)
		{
			TSet<int32> MeadowKits;
			for (int32 Index = 0; Index < Kits->Num(); ++Index)
			{
				const FString& Key = (*Kits)[Index].Key;
				if (Key == TEXT("kit/temperate-meadow") || Key == TEXT("kit/temperate-meadow-accent"))
				{
					MeadowKits.Add(Index);
				}
			}
			Placements.RemoveAll([&](const FAcBiomeDressingPlacement& Placement)
			{
				return MeadowKits.Contains(Placement.FamilyKitIndex) && ExcludesGrass(Placement);
			});
		}
	}
	ApplyGroundFieldShape(Input, Placements, CompactPlacements);
	ApplyGroundCutout(Input, Placements, CompactPlacements);
	ApplyTownWear(Input, Placements, CompactPlacements);
	if (const TArray<FAcBiomeFamilyDressingKit>* Kits = Input.FamilyDressing
			? Input.FamilyDressing->FindKits(Input.Landblock) : nullptr)
	{
		const int32 HillsideOutcropKit = Kits->IndexOfByPredicate(
			[](const FAcBiomeFamilyDressingKit& Kit) { return Kit.Key == TEXT("kit/temperate-hillside-outcrop"); });
		if (HillsideOutcropKit != INDEX_NONE)
		{
			ApplyHillsideOutcrops(Input, HillsideOutcropKit, Placements, CompactPlacements);
		}
	}
	TSet<const FAcBiomeDressingPlacement*> Included;
	if (!SelectBlockPlacements(Input, OmittedSpecies, Placements, CompactPlacements, Included))
	{
		return true;
	}
	// One uniform cap (ADR 0049): a dense region is bounded by its density fields against it.
	if (Included.Num() + CompactPlacements.Num() > MaximumInstancesPerLandblock)
	{
		OutError = TEXT("biome instance cap would be exceeded");
		return false;
	}
	if (!GroupSparsePlacements(Input, Placements, Included, OutGroups, OutError) ||
		!GroupCompactPlacements(Input, CompactPlacements, OutGroups, OutError))
	{
		return false;
	}
	// Reserve the flower groups before spending spare components on 4x4 wind cells:
	// a dense pasture otherwise runs out of groups partway through a colony.
	SplitFlowerSlots(Input, OutGroups, MaximumComponentsPerLandblock);
	SplitDenseGroupsIntoWindCells(OutGroups, MaximumComponentsPerLandblock);
	if (OutGroups.Num() > MaximumComponentsPerLandblock)
	{
		OutError = TEXT("biome component cap would be exceeded");
		return false;
	}
	SortGroupPlans(Input, OutGroups);
	return true;
}
