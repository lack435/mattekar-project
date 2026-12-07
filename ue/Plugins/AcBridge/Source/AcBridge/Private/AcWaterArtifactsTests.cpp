#include "AcWaterArtifacts.h"
#include "AcWorldStreamer.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"

#include <openssl/sha.h>

#include <type_traits>

namespace
{
// Issue #1164: the padded build reads the streamer's terrain records for the terrain-derived
// fallback; a streamer with no records is the pure ACWM behaviour these tests pin.
bool BuildPaddedPlanesWithoutTerrain(
	const FAcWaterTerrainOwnershipBindingV1& Binding, const FAcWaterArtifactGroup& Group,
	TArray<uint8>& OutCoverage, TArray<uint8>& OutRoute, TArray<uint8>& OutShore, FString& OutError)
{
	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	return Streamer->BuildPaddedWaterOwnershipPlanesForTesting(
		Binding, Group, OutCoverage, OutRoute, OutShore, OutError);
}

static_assert(!std::is_default_constructible_v<FAcWaterArtifactPair>,
	"validated ACWB/ACWT pairs must only be constructible through Parse");
static_assert(!std::is_default_constructible_v<FAcWaterRegistryArtifact>,
	"validated ACWR registries must only be constructible through Parse");
static_assert(!std::is_default_constructible_v<FAcWaterArtifactGroup>,
	"validated water artifact groups must only be constructible through Parse");

uint32 ReadWaterTestU32(const uint8* Data)
{
	return static_cast<uint32>(Data[0]) |
		(static_cast<uint32>(Data[1]) << 8) |
		(static_cast<uint32>(Data[2]) << 16) |
		(static_cast<uint32>(Data[3]) << 24);
}

uint64 ReadWaterTestU64(const uint8* Data)
{
	return static_cast<uint64>(ReadWaterTestU32(Data)) |
		(static_cast<uint64>(ReadWaterTestU32(Data + 4)) << 32);
}

void WriteWaterTestU32(uint8* Data, uint32 Value)
{
	for (int32 Byte = 0; Byte < 4; ++Byte)
	{
		Data[Byte] = static_cast<uint8>(Value >> (Byte * 8));
	}
}

void WriteWaterTestU16(uint8* Data, uint16 Value)
{
	Data[0] = static_cast<uint8>(Value);
	Data[1] = static_cast<uint8>(Value >> 8);
}

FAcWaterDigest HashWaterTestBytes(const TArray<uint8>& Bytes)
{
	FAcWaterDigest Result;
	SHA256(Bytes.GetData(), static_cast<size_t>(Bytes.Num()), Result.Bytes.GetData());
	return Result;
}

void RehashWaterSection(TArray<uint8>& Bytes, int32 SectionIndex)
{
	uint8* Entry = Bytes.GetData() + 208 + SectionIndex * 64;
	const uint64 Offset = ReadWaterTestU64(Entry + 8);
	const uint64 Count = ReadWaterTestU64(Entry + 16);
	SHA256(Bytes.GetData() + Offset, static_cast<size_t>(Count), Entry + 32);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterArtifactPairTest,
	"Mattekar.Water.P2PreProviderArtifacts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
void CheckPaddedOwnershipPlanes(
	FAutomationTestBase& Test,
	const TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe>& Group,
	const FAcWaterTerrainOwnershipBindingV1& Binding, const TArray<uint8>& CoverageValidityPlane,
	const TArray<uint8>& RouteBoundaryPlane, const TArray<uint8>& ShoreBandPlane)
{
	FString Error;
		TArray<uint8> PaddedCoverage;
		TArray<uint8> PaddedRoute;
		TArray<uint8> PaddedShore;
		Error.Reset();
		Test.TestTrue(TEXT("padded ownership planes build from the bound block and its neighbours"),
			BuildPaddedPlanesWithoutTerrain(
				Binding, *Group, PaddedCoverage, PaddedRoute, PaddedShore, Error));
		const int32 N = static_cast<int32>(Binding.GridSide);
		const int32 G = UAcWorldStreamer::WaterOwnershipGutter(Binding.GridSide);
		const int32 M = N + 2 * G;
		Test.TestEqual(TEXT("the gutter is one mesh cell plus one texel at the shipped grid"),
			UAcWorldStreamer::WaterOwnershipGutter(128u), 17);
		Test.TestEqual(TEXT("padded coverage/validity plane is (grid + 2G)^2 x 2"),
			PaddedCoverage.Num(), M * M * 2);
		Test.TestEqual(TEXT("padded route plane is (grid + 2G)^2"), PaddedRoute.Num(), M * M);
		Test.TestEqual(TEXT("padded shore plane is (grid + 2G)^2"), PaddedShore.Num(), M * M);
		bool bInteriorExact = PaddedCoverage.Num() == M * M * 2;
		for (int32 Row = 0; bInteriorExact && Row < N; ++Row)
		{
			for (int32 Col = 0; Col < N; ++Col)
			{
				const int32 Src = Row * N + Col;
				const int32 Dst = (Row + G) * M + (Col + G);
				if (PaddedCoverage[Dst * 2] != CoverageValidityPlane[Src * 2] ||
					PaddedCoverage[Dst * 2 + 1] != CoverageValidityPlane[Src * 2 + 1] ||
					PaddedRoute[Dst] != RouteBoundaryPlane[Src] ||
					PaddedShore[Dst] != ShoreBandPlane[Src])
				{
					bInteriorExact = false;
					break;
				}
			}
		}
		Test.TestTrue(TEXT("padded interior is the exact unpadded block plane"), bInteriorExact);
		// Issue #1118: every gutter texel is the facing strip of the corresponding neighbour
		// region, packed by the same rule as the centre (coverage exact, validity 0/255, route
		// exact, shore exact); a missing neighbour is land (0, 0, 0, 255).
		auto CheckGutter = [&](const FAcWaterTerrainOwnershipBindingV1& Checked,
			const TArray<uint8>& Cov, const TArray<uint8>& Route, const TArray<uint8>& Shore,
			int32& OutTexelsChecked, int32& OutNeighboursPresent) -> bool
		{
			const int32 CN = static_cast<int32>(Checked.GridSide);
			const int32 CG = UAcWorldStreamer::WaterOwnershipGutter(Checked.GridSide);
			const int32 CM = CN + 2 * CG;
			OutTexelsChecked = 0;
			OutNeighboursPresent = 0;
			if (Cov.Num() != CM * CM * 2 || Route.Num() != CM * CM || Shore.Num() != CM * CM)
			{
				return false;
			}
			const int32 LbX = static_cast<int32>((Checked.BoundLandblock >> 8) & 0xffu);
			const int32 LbY = static_cast<int32>(Checked.BoundLandblock & 0xffu);
			for (int32 Dy = -1; Dy <= 1; ++Dy)
			{
				for (int32 Dx = -1; Dx <= 1; ++Dx)
				{
					if (Dx == 0 && Dy == 0) { continue; }
					const int32 NbX = LbX + Dx;
					const int32 NbY = LbY + Dy;
					const FAcWaterMaskRegionV1* Neighbour =
						(NbX >= 0 && NbX <= 0xff && NbY >= 0 && NbY <= 0xff)
						? Group->GetMask().FindRegionByLandblock(
							(static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY))
						: nullptr;
					const bool bUsable = Neighbour && Neighbour->GridSide == Checked.GridSide &&
						Neighbour->Coverage.Num() == CN * CN && Neighbour->Validity.Num() == CN * CN &&
						Neighbour->RouteBoundary.Num() == CN * CN && Neighbour->ShoreBand.Num() == CN * CN;
					OutNeighboursPresent += bUsable ? 1 : 0;
					const int32 SrcX0 = (Dx < 0) ? CN - CG : 0;
					const int32 SrcY0 = (Dy < 0) ? CN - CG : 0;
					const int32 CountX = (Dx == 0) ? CN : CG;
					const int32 CountY = (Dy == 0) ? CN : CG;
					const int32 DstX0 = (Dx < 0) ? 0 : (Dx > 0 ? CG + CN : CG);
					const int32 DstY0 = (Dy < 0) ? 0 : (Dy > 0 ? CG + CN : CG);
					for (int32 Row = 0; Row < CountY; ++Row)
					{
						for (int32 Col = 0; Col < CountX; ++Col)
						{
							const int32 Src = (SrcY0 + Row) * CN + (SrcX0 + Col);
							const int32 Dst = (DstY0 + Row) * CM + (DstX0 + Col);
							const uint8 ExpCov = bUsable ? Neighbour->Coverage[Src] : 0;
							const uint8 ExpVal = (bUsable && Neighbour->Validity[Src] != 0) ? 255 : 0;
							const uint8 ExpRoute = bUsable ? Neighbour->RouteBoundary[Src] : 0;
							const uint8 ExpShore = bUsable ? Neighbour->ShoreBand[Src] : 255;
							if (Cov[Dst * 2] != ExpCov || Cov[Dst * 2 + 1] != ExpVal ||
								Route[Dst] != ExpRoute || Shore[Dst] != ExpShore)
							{
								return false;
							}
							++OutTexelsChecked;
						}
					}
				}
			}
			return OutTexelsChecked == CM * CM - CN * CN;
		};
		{
			int32 TexelsChecked = 0;
			int32 NeighboursPresent = 0;
			Test.TestTrue(TEXT("every gutter texel of the first region is its facing neighbour strip (or land)"),
				CheckGutter(Binding, PaddedCoverage, PaddedRoute, PaddedShore,
					TexelsChecked, NeighboursPresent));
		}
		// The first region may be isolated; find one with at least one neighbour region so the
		// real strip copy (not just the land fill) is exercised.
		{
			uint32 NeighbourBearing = 0;
			for (const FAcWaterOwnershipRegionV1& Ownership :
				Group->GetIndexAndTiles().GetOwnershipRegions())
			{
				const FAcWaterMaskRegionV1* Mask = Group->GetMask().FindRegion(Ownership.RegionId);
				if (!Mask) { continue; }
				const int32 LbX = static_cast<int32>((Mask->BoundLandblock >> 8) & 0xffu);
				const int32 LbY = static_cast<int32>(Mask->BoundLandblock & 0xffu);
				bool bHasNeighbour = false;
				for (int32 Dy = -1; Dy <= 1 && !bHasNeighbour; ++Dy)
				{
					for (int32 Dx = -1; Dx <= 1; ++Dx)
					{
						if (Dx == 0 && Dy == 0) { continue; }
						const int32 NbX = LbX + Dx;
						const int32 NbY = LbY + Dy;
						if (NbX >= 0 && NbX <= 0xff && NbY >= 0 && NbY <= 0xff &&
							Group->GetMask().FindRegionByLandblock(
								(static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY)))
						{
							bHasNeighbour = true;
							break;
						}
					}
				}
				if (bHasNeighbour)
				{
					NeighbourBearing = Mask->BoundLandblock;
					break;
				}
			}
			if (NeighbourBearing == 0)
			{
				Test.AddWarning(TEXT("fixture has no adjacent ownership regions; the neighbour strip copy "
					"is verified only against the land fill"));
			}
			else
			{
				FAcWaterTerrainOwnershipBindingV1 NbBinding;
				TArray<uint8> NbCov;
				TArray<uint8> NbRoute;
				TArray<uint8> NbShore;
				Error.Reset();
				Test.TestTrue(TEXT("a neighbour-bearing region prepares a binding"),
					UAcWorldStreamer::BuildWaterOwnershipBindingForTesting(
						*Group, NeighbourBearing, 7, 11, 13, NbBinding, Error));
				Test.TestTrue(TEXT("padded planes build for the neighbour-bearing region"),
					BuildPaddedPlanesWithoutTerrain(
						NbBinding, *Group, NbCov, NbRoute, NbShore, Error));
				int32 TexelsChecked = 0;
				int32 NeighboursPresent = 0;
				Test.TestTrue(TEXT("every gutter texel of the neighbour-bearing region is its facing strip"),
					CheckGutter(NbBinding, NbCov, NbRoute, NbShore, TexelsChecked, NeighboursPresent));
				Test.TestTrue(TEXT("the neighbour-bearing region exercises at least one real strip"),
					NeighboursPresent > 0);
			}
		}
		Test.TestTrue(TEXT("the shipped grid enables the trough scan"),
			UAcWorldStreamer::IsWaterTroughScanCompatible(128u));
		Test.TestFalse(TEXT("a smaller grid keeps the trough scan disabled"),
			UAcWorldStreamer::IsWaterTroughScanCompatible(64u));
		// Issue #1119: the shore texture's G channel is the runtime land-proximity plane. One land
		// vertex on the texel boundary at (8, 8): the texel under it reads ~255, the plane falls
		// linearly with distance, and nothing beyond the reach is touched (0). No land at all is
		// the all-zero plane (no foam anywhere on that tile).
		{
			const int32 Side = 40;
			TArray<FVector2f> Land;
			Land.Emplace(8.0f, 8.0f);
			TArray<uint8> Proximity;
			UAcWorldStreamer::BuildWaterLandProximityPlane(Side, Land, Proximity);
			Test.TestEqual(TEXT("land proximity plane is padded-side squared"), Proximity.Num(), Side * Side);
			const float Reach = static_cast<float>(UAcWorldStreamer::WaterLandProximityReachTexels);
			auto At = [&](int32 Col, int32 Row) { return Proximity[Row * Side + Col]; };
			// Texel (7, 7) has its centre 0.5 * sqrt(2) from the vertex.
			const uint8 Expected77 = static_cast<uint8>(FMath::RoundToInt(
				255.0f * (1.0f - 0.70710678f / Reach)));
			Test.TestEqual(TEXT("the texel under a land vertex reads near 255"), At(7, 7), Expected77);
			Test.TestEqual(TEXT("the proximity plane is symmetric about the vertex"), At(8, 8), At(7, 7));
			// Texel (20, 7): centre (20.5, 7.5) is 12.51 texels away -> ~ 1 - 12.51 / 24.
			const uint8 Expected20 = static_cast<uint8>(FMath::RoundToInt(
				255.0f * (1.0f - FMath::Sqrt(12.5f * 12.5f + 0.25f) / Reach)));
			Test.TestEqual(TEXT("proximity falls linearly with texel distance"), At(20, 7), Expected20);
			Test.TestEqual(TEXT("a texel beyond the reach reads 0"), At(36, 36), 0);
			Test.TestTrue(TEXT("proximity decreases monotonically away from land"),
				At(8, 8) > At(12, 8) && At(12, 8) > At(20, 8) && At(20, 8) > At(30, 8));
			TArray<uint8> NoLand;
			UAcWorldStreamer::BuildWaterLandProximityPlane(Side, TArray<FVector2f>(), NoLand);
			int32 NonZero = 0;
			for (uint8 Value : NoLand) { NonZero += (Value != 0) ? 1 : 0; }
			Test.TestEqual(TEXT("no land vertices give an all-zero plane"), NonZero, 0);
		}
		Test.TestTrue(TEXT("the authored water terrain types are 0x10..0x14 plus 0x16 FauxWaterRunning"),
			UAcWorldStreamer::IsWaterTerrainType(0x10) && UAcWorldStreamer::IsWaterTerrainType(0x14) && UAcWorldStreamer::IsWaterTerrainType(0x16) &&
			!UAcWorldStreamer::IsWaterTerrainType(0x0f) && !UAcWorldStreamer::IsWaterTerrainType(0x15) && !UAcWorldStreamer::IsWaterTerrainType(0x17));
		FLinearColor Scale;
		FLinearColor Offset;
		UAcWorldStreamer::ComputeWaterOwnershipUv(Binding, Scale, Offset);
		const float UMin = Scale.R * static_cast<float>(Binding.MinimumXcm) + Offset.R;
		const float UMax = Scale.R * static_cast<float>(Binding.MaximumXcm) + Offset.R;
		Test.TestTrue(TEXT("block minimum x maps to the first interior texel edge (G/M)"),
			FMath::IsNearlyEqual(UMin, static_cast<float>(G) / M, 1e-4f));
		Test.TestTrue(TEXT("block maximum x maps to the last interior texel edge (1 - G/M)"),
			FMath::IsNearlyEqual(UMax, 1.0f - static_cast<float>(G) / M, 1e-4f));
		const float VMin = Scale.G * -static_cast<float>(Binding.MinimumYcm) + Offset.G;
		Test.TestTrue(TEXT("block minimum y (UE y negated) maps to the first interior texel edge"),
			FMath::IsNearlyEqual(VMin, static_cast<float>(G) / M, 1e-4f));
}
}

bool FAcWaterArtifactPairTest::RunTest(const FString&)
{
	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("water"), TEXT("p0"),
		TEXT("contracts_v1")));
	TArray<uint8> Acwb;
	TArray<uint8> Acwt;
	TArray<uint8> Acwr;
	TArray<uint8> Acwm;
	TestTrue(TEXT("ACWR fixture loads"), FFileHelper::LoadFileToArray(
		Acwr, *FPaths::Combine(FixtureDirectory, TEXT("water_surface_registry.acwr"))));
	TestTrue(TEXT("ACWB fixture loads"), FFileHelper::LoadFileToArray(
		Acwb, *FPaths::Combine(FixtureDirectory, TEXT("water_index.acwb"))));
	TestTrue(TEXT("ACWT fixture loads"), FFileHelper::LoadFileToArray(
		Acwt, *FPaths::Combine(FixtureDirectory, TEXT("water_tiles.acwt"))));
	TestTrue(TEXT("ACWM fixture loads"), FFileHelper::LoadFileToArray(
		Acwm, *FPaths::Combine(FixtureDirectory, TEXT("water_masks.acwm"))));
	FString Error;
	TSharedPtr<const FAcWaterArtifactPair, ESPMode::ThreadSafe> Pair =
		FAcWaterArtifactPair::Parse(Acwb, Acwt, Error);
	TestTrue(TEXT("ACWB/ACWT fixture pair validates"), Pair.IsValid());
	TestEqual(TEXT("valid pair diagnostic"), Error, FString());
	if (!Pair)
	{
		return false;
	}
	TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe> Group =
		FAcWaterArtifactGroup::Parse(Acwr, Acwb, Acwt, Acwm, Error);
	TestTrue(TEXT("complete ACWR/ACWB/ACWT/ACWM fixture group validates"), Group.IsValid());
	TestEqual(TEXT("valid group diagnostic"), Error, FString());
	if (!Group)
	{
		return false;
	}
	TestTrue(TEXT("registry contains semantic keys"),
		Group->GetRegistry().GetSemanticKeyCount() > 0);
	TestEqual(TEXT("registry entries close one-to-one over semantic keys"),
		Group->GetRegistry().GetEntryCount(), Group->GetRegistry().GetSemanticKeyCount());
	TestTrue(TEXT("registry retains reviewed override evidence"),
		Group->GetRegistry().GetOverrideCount() > 0);
	TestTrue(TEXT("fixture exposes ownership regions"),
		!Group->GetIndexAndTiles().GetOwnershipRegions().IsEmpty());
	if (Group->GetIndexAndTiles().GetOwnershipRegions().IsEmpty())
	{
		return false;
	}
	const FAcWaterOwnershipRegionV1& FirstOwnership =
		Group->GetIndexAndTiles().GetOwnershipRegions()[0];
	const FAcWaterMaskRegionV1* FirstMask = Group->GetMask().FindRegion(FirstOwnership.RegionId);
	TestNotNull(TEXT("ACWM exposes the exact sample plane for an ACWB region"), FirstMask);
	if (!FirstMask)
	{
		return false;
	}
	TestEqual(TEXT("mask plane retains source provenance"),
		FirstMask->SourceLandblock, FirstOwnership.SourceLandblock);
	TestTrue(TEXT("mask plane retains one complete coverage grid"),
		FirstMask->GridSide > 0 &&
		FirstMask->Coverage.Num() == static_cast<int32>(FirstMask->GridSide * FirstMask->GridSide));
	TestEqual(TEXT("mask validity plane matches coverage dimensions"),
		FirstMask->Validity.Num(), FirstMask->Coverage.Num());
	TestEqual(TEXT("mask route-boundary plane matches coverage dimensions"),
		FirstMask->RouteBoundary.Num(), FirstMask->Coverage.Num());
	// ADR 0031 P4B: the reader retains a per-sample shore-distance band and the per-region bank band.
	TestEqual(TEXT("mask shore-band plane matches coverage dimensions"),
		FirstMask->ShoreBand.Num(), FirstMask->Coverage.Num());
	TestTrue(TEXT("shore-band is normalized to [0,255] with land/far = 255 (no foam)"),
		FirstMask->ShoreBand.ContainsByPredicate(
			[](uint8 V) { return V == 255; }));

	FAcWaterTerrainOwnershipBindingV1 Binding;
	TestTrue(TEXT("validated ACWM region prepares an exact TerrainClassic baseline"),
		UAcWorldStreamer::BuildWaterOwnershipBindingForTesting(
			*Group, FirstMask->BoundLandblock, 7, 11, 13, Binding, Error));
	TestTrue(TEXT("prepared baseline is complete and generation tagged"),
		Binding.IsPreparedTerrainClassic());
	TestEqual(TEXT("prepared baseline keys runtime ownership from ACWM bounds"),
		Binding.BoundLandblock, FirstMask->BoundLandblock);
	TestEqual(TEXT("prepared baseline preserves source-landblock provenance"),
		Binding.SourceLandblock, FirstOwnership.SourceLandblock);
	TestEqual(TEXT("prepared baseline retains exact coverage"),
		Binding.Coverage, FirstMask->Coverage);
	TestEqual(TEXT("prepared baseline retains exact validity"),
		Binding.Validity, FirstMask->Validity);
	TestEqual(TEXT("prepared baseline retains exact route boundaries"),
		Binding.RouteBoundary, FirstMask->RouteBoundary);
	TestEqual(TEXT("prepared baseline retains exact shore band"),
		Binding.ShoreBand, FirstMask->ShoreBand);
	TestEqual(TEXT("prepared inverse state leaves the region on TerrainClassic"),
		Binding.OwnerBit, static_cast<uint8>(0));
	for (uint8 NeighborOwnerBit : Binding.NeighborOwnerBits)
	{
		TestEqual(TEXT("prepared inverse state leaves each cardinal neighbor on TerrainClassic"),
			NeighborOwnerBit, static_cast<uint8>(0));
	}
	TArray<uint8> CoverageValidityPlane;
	TArray<uint8> RouteBoundaryPlane;
	TArray<uint8> ShoreBandPlane;
	TestTrue(TEXT("prepared binding builds bounded exact texture-source planes"),
		UAcWorldStreamer::BuildWaterOwnershipResourcePlanesForTesting(
			Binding, CoverageValidityPlane, RouteBoundaryPlane, ShoreBandPlane, Error));
	TestEqual(TEXT("coverage/validity plane has two bytes per sample"),
		CoverageValidityPlane.Num(), Binding.Coverage.Num() * 2);
	TestEqual(TEXT("route-boundary texture source remains byte exact"),
		RouteBoundaryPlane, Binding.RouteBoundary);
	// ADR 0031 P4B: the shore-band plane is one byte per sample, byte-exact from the binding.
	TestEqual(TEXT("shore-band texture source remains byte exact"),
		ShoreBandPlane, Binding.ShoreBand);
	for (int32 Index = 0; Index < Binding.Coverage.Num(); ++Index)
	{
		// The validity byte is saturated 0/1 -> 0/255 at the texture seam: the plane feeds a
		// UNORM PF_R8G8 texture whose G channel the water/terrain shaders read in [0,1].
		if (!TestEqual(TEXT("packed coverage byte is exact"),
				CoverageValidityPlane[Index * 2], Binding.Coverage[Index]) ||
			!TestEqual(TEXT("packed validity byte is saturated to UNORM"),
				CoverageValidityPlane[Index * 2 + 1],
				static_cast<uint8>(Binding.Validity[Index] != 0 ? 255 : 0)))
		{
			break;
		}
	}
	// Issue #1102 / #1118: the shipped textures are the exact planes plus a G-texel neighbour
	// gutter (one mesh cell + 1), and both consumers map the block box into the padded interior.
	CheckPaddedOwnershipPlanes(*this, Group, Binding, CoverageValidityPlane,
		RouteBoundaryPlane, ShoreBandPlane);
	FAcWaterTerrainOwnershipBindingV1 IncompleteBinding = Binding;
	IncompleteBinding.Validity.Pop();
	Error.Reset();
	TestFalse(TEXT("incomplete ownership planes fail before texture allocation"),
		UAcWorldStreamer::BuildWaterOwnershipResourcePlanesForTesting(
			IncompleteBinding, CoverageValidityPlane, RouteBoundaryPlane, ShoreBandPlane, Error));
	TestTrue(TEXT("failed resource preparation returns empty planes"),
		CoverageValidityPlane.IsEmpty() && RouteBoundaryPlane.IsEmpty() && ShoreBandPlane.IsEmpty());
	TestFalse(TEXT("incomplete resource planes report a diagnostic"), Error.IsEmpty());
	// ADR 0031 P4B (f2): a missing shore plane specifically fails the resource set.
	FAcWaterTerrainOwnershipBindingV1 MissingShoreBinding = Binding;
	MissingShoreBinding.ShoreBand.Pop();
	Error.Reset();
	TestFalse(TEXT("a missing shore plane fails the resource set"),
		UAcWorldStreamer::BuildWaterOwnershipResourcePlanesForTesting(
			MissingShoreBinding, CoverageValidityPlane, RouteBoundaryPlane, ShoreBandPlane, Error));
	Error.Reset();
	TestFalse(TEXT("zero candidate generation cannot prepare an ownership binding"),
		UAcWorldStreamer::BuildWaterOwnershipBindingForTesting(
			*Group, FirstMask->BoundLandblock, 0, 11, 13, Binding, Error));
	TestFalse(TEXT("invalid generation reports a diagnostic"), Error.IsEmpty());
	Error.Reset();
	TestFalse(TEXT("a landblock outside ACWM cannot prepare an ownership binding"),
		UAcWorldStreamer::BuildWaterOwnershipBindingForTesting(
			*Group, 0xffffffffu, 7, 11, 13, Binding, Error));
	TestFalse(TEXT("missing ACWM region reports a diagnostic"), Error.IsEmpty());
	TestEqual(TEXT("fixture tile count"), Pair->GetTileCount(), 6);
	TArray<FAcWaterDigest> TileIds;
	Pair->GetTileIds(TileIds);
	TestEqual(TEXT("tile id enumeration count"), TileIds.Num(), 6);
	FAcWaterTileStagePlan Plan;
	TestTrue(TEXT("canonical fixture tiles form a bounded stage plan"),
		FAcWaterTileStagePlanner::Build(*Group, TileIds, Plan, Error));
	TestEqual(TEXT("stage plan tile count"), Plan.Tiles.Num(), TileIds.Num());
	TestTrue(TEXT("stage plan binds the exact accepted ACWR bytes"),
		Plan.AcwrArtifactIdentity == Group->GetRegistry().GetArtifactIdentity());
	TestTrue(TEXT("stage plan binds the exact accepted ACWB bytes"),
		Plan.AcwbArtifactIdentity == Pair->GetAcwbArtifactIdentity());
	TestTrue(TEXT("stage plan binds the exact accepted ACWT bytes"),
		Plan.AcwtArtifactIdentity == Pair->GetAcwtArtifactIdentity());
	TestTrue(TEXT("stage plan binds the exact accepted ACWM bytes"),
		Plan.AcwmArtifactIdentity == Group->GetMask().GetArtifactIdentity());
	TestTrue(TEXT("fixture stage plan owns bounded payload bytes"),
		Plan.AsyncBytes > 0 && Plan.AsyncBytes <= FAcWaterTileStagePlanner::MaximumAsyncBytes);

	TArray<FAcWaterDigest> Duplicated{TileIds[0], TileIds[0]};
	Error.Reset();
	TestFalse(TEXT("duplicate stage requests fail closed"),
		FAcWaterTileStagePlanner::Build(*Group, Duplicated, Plan, Error));
	TestFalse(TEXT("duplicate request reports a diagnostic"), Error.IsEmpty());
	TestEqual(TEXT("failed duplicate plan exposes no partial tiles"), Plan.Tiles.Num(), 0);
	TestEqual(TEXT("failed duplicate plan exposes no partial bytes"), Plan.AsyncBytes, 0ull);
	FAcWaterDigest UnknownTile = TileIds[0];
	UnknownTile.Bytes[0] ^= 0x01;
	TArray<FAcWaterDigest> UnknownRequest{UnknownTile};
	Error.Reset();
	TestFalse(TEXT("unknown stage request fails closed"),
		FAcWaterTileStagePlanner::Build(*Group, UnknownRequest, Plan, Error));
	TestFalse(TEXT("unknown request reports a diagnostic"), Error.IsEmpty());
	TestEqual(TEXT("failed unknown plan remains empty"), Plan.Tiles.Num(), 0);
	TArray<FAcWaterDigest> TooMany;
	TooMany.Init(TileIds[0], FAcWaterTileStagePlanner::MaximumPendingTiles + 1);
	Error.Reset();
	TestFalse(TEXT("pending tile cap fails before request admission"),
		FAcWaterTileStagePlanner::Build(*Group, TooMany, Plan, Error));
	TestFalse(TEXT("pending tile cap reports a diagnostic"), Error.IsEmpty());

	TArray<uint8> UnboundRegistry = Acwr;
	const uint8* RegistryEntry = UnboundRegistry.GetData() + 208 + 64;
	const uint64 RegistryEntryOffset = ReadWaterTestU64(RegistryEntry + 8);
	UnboundRegistry[RegistryEntryOffset + 44] ^= 0x01;
	RehashWaterSection(UnboundRegistry, 1);
	FAcWaterArtifactIdentities UnboundRegistryIdentities = Pair->GetIdentities();
	UnboundRegistryIdentities.Registry = HashWaterTestBytes(UnboundRegistry);
	Error.Reset();
	TestTrue(TEXT("the differently identified ACWR remains structurally valid"),
		FAcWaterRegistryArtifact::Parse(
			UnboundRegistry, UnboundRegistryIdentities, Error).IsValid());
	Error.Reset();
	TestFalse(TEXT("a different valid ACWR byte identity fails exact dependency closure"),
		FAcWaterArtifactGroup::Parse(UnboundRegistry, Acwb, Acwt, Acwm, Error).IsValid());
	TestTrue(TEXT("unbound registry reports the exact dependency"), Error.Contains(TEXT("exact ACWR")));

	struct FHeaderMutation
	{
		int32 Offset;
		const TCHAR* Label;
	};
	static constexpr FHeaderMutation HeaderMutations[]{
		{40, TEXT("source")}, {72, TEXT("registry")}, {104, TEXT("classifier")},
		{136, TEXT("mesher")}, {168, TEXT("recipe")},
	};
	for (const FHeaderMutation& Mutation : HeaderMutations)
	{
		TArray<uint8> InvalidRegistryHeader = Acwr;
		InvalidRegistryHeader[Mutation.Offset] ^= 0x01;
		FAcWaterArtifactIdentities HeaderIdentities = Pair->GetIdentities();
		HeaderIdentities.Registry = HashWaterTestBytes(InvalidRegistryHeader);
		Error.Reset();
		TestFalse(FString::Printf(TEXT("ACWR %s identity header mutation fails closed"),
			Mutation.Label), FAcWaterRegistryArtifact::Parse(
				InvalidRegistryHeader, HeaderIdentities, Error).IsValid());
		TestFalse(FString::Printf(TEXT("ACWR %s identity mutation reports a diagnostic"),
			Mutation.Label), Error.IsEmpty());
	}

	TArray<uint8> InvalidRegistryEntry = Acwr;
	RegistryEntry = InvalidRegistryEntry.GetData() + 208 + 64;
	const uint64 InvalidRegistryEntryOffset = ReadWaterTestU64(RegistryEntry + 8);
	InvalidRegistryEntry[InvalidRegistryEntryOffset + 37] = 0xff;
	RehashWaterSection(InvalidRegistryEntry, 1);
	FAcWaterArtifactIdentities InvalidRegistryIdentities = Pair->GetIdentities();
	InvalidRegistryIdentities.Registry = HashWaterTestBytes(InvalidRegistryEntry);
	Error.Reset();
	TestFalse(TEXT("ACWR invalid disposition fails semantic validation"),
		FAcWaterRegistryArtifact::Parse(
			InvalidRegistryEntry, InvalidRegistryIdentities, Error).IsValid());
	TestFalse(TEXT("invalid registry disposition reports a diagnostic"), Error.IsEmpty());

	TArray<uint8> MismatchedTerrainSource = Acwr;
	RegistryEntry = MismatchedTerrainSource.GetData() + 208 + 64;
	const uint32 RegistryEntryCount = ReadWaterTestU32(RegistryEntry + 4);
	const uint64 TerrainEntryOffset = ReadWaterTestU64(RegistryEntry + 8);
	bool bMutatedTerrain = false;
	for (uint32 Index = 0; Index < RegistryEntryCount; ++Index)
	{
		uint8* Row = MismatchedTerrainSource.GetData() + TerrainEntryOffset +
			static_cast<uint64>(Index) * 140u;
		if (Row[36] == 1)
		{
			WriteWaterTestU32(Row + 40, (ReadWaterTestU32(Row + 40) + 1u) % 32u);
			bMutatedTerrain = true;
			break;
		}
	}
	TestTrue(TEXT("fixture contains an exterior-terrain registry row"), bMutatedTerrain);
	RehashWaterSection(MismatchedTerrainSource, 1);
	FAcWaterArtifactIdentities MismatchedTerrainIdentities = Pair->GetIdentities();
	MismatchedTerrainIdentities.Registry = HashWaterTestBytes(MismatchedTerrainSource);
	Error.Reset();
	TestFalse(TEXT("ACWR terrain key must close over its source id"),
		FAcWaterRegistryArtifact::Parse(
			MismatchedTerrainSource, MismatchedTerrainIdentities, Error).IsValid());
	TestFalse(TEXT("terrain source mismatch reports a diagnostic"), Error.IsEmpty());

	TArray<uint8> OversizedRegistryKey = Acwr;
	uint8* RegistryKeyEntry = OversizedRegistryKey.GetData() + 208;
	const uint64 RegistryKeyOffset = ReadWaterTestU64(RegistryKeyEntry + 8);
	WriteWaterTestU16(OversizedRegistryKey.GetData() + RegistryKeyOffset, 256);
	RehashWaterSection(OversizedRegistryKey, 0);
	FAcWaterArtifactIdentities OversizedRegistryIdentities = Pair->GetIdentities();
	OversizedRegistryIdentities.Registry = HashWaterTestBytes(OversizedRegistryKey);
	Error.Reset();
	TestFalse(TEXT("ACWR semantic key cap fails closed"),
		FAcWaterRegistryArtifact::Parse(
			OversizedRegistryKey, OversizedRegistryIdentities, Error).IsValid());
	TestFalse(TEXT("oversized registry key reports a diagnostic"), Error.IsEmpty());

	TArray<uint8> WrongMaskIdentity = Acwm;
	WrongMaskIdentity[72] ^= 0x01;
	Error.Reset();
	TestFalse(TEXT("ACWM identity mismatch fails four-artifact closure"),
		FAcWaterArtifactGroup::Parse(Acwr, Acwb, Acwt, WrongMaskIdentity, Error).IsValid());
	TestFalse(TEXT("ACWM identity mismatch reports a diagnostic"), Error.IsEmpty());

	TestFalse(TEXT("aggregate artifact bytes permit the exact group staging cap"),
		FAcWaterArtifactGroup::ExceedsStagingByteCap(
			FAcWaterArtifactGroup::MaximumGroupBytes, 0, 0, 0));
	TestTrue(TEXT("aggregate artifact bytes reject one byte beyond the group staging cap"),
		FAcWaterArtifactGroup::ExceedsStagingByteCap(
			FAcWaterArtifactGroup::MaximumGroupBytes, 1, 0, 0));

	TArray<uint8> WrongIdentity = Acwt;
	WrongIdentity[40] ^= 0x01;
	Error.Reset();
	TestFalse(TEXT("ACWB/ACWT identity mismatch fails closed"),
		FAcWaterArtifactPair::Parse(Acwb, WrongIdentity, Error).IsValid());
	TestFalse(TEXT("identity mismatch reports a diagnostic"), Error.IsEmpty());
	TArray<uint8> SemanticTriangleTamper = Acwt;
	const uint8* MetaEntry = SemanticTriangleTamper.GetData() + 208;
	const uint64 MetaOffset = ReadWaterTestU64(MetaEntry + 8);
	const uint8* TriangleEntry = SemanticTriangleTamper.GetData() + 208 + 2 * 64;
	const uint64 TriangleSectionOffset = ReadWaterTestU64(TriangleEntry + 8);
	const uint32 FirstTriangle = ReadWaterTestU32(SemanticTriangleTamper.GetData() + MetaOffset + 96);
	const uint32 TriangleCount = ReadWaterTestU32(SemanticTriangleTamper.GetData() + MetaOffset + 100);
	const uint64 TriangleOffset = TriangleSectionOffset + static_cast<uint64>(FirstTriangle) * 16u;
	TArray<uint8> FlaggedTriangle = Acwt;
	WriteWaterTestU16(FlaggedTriangle.GetData() + TriangleOffset + 14, 1);
	SHA256(FlaggedTriangle.GetData() + TriangleOffset,
		static_cast<size_t>(TriangleCount) * 16u,
		FlaggedTriangle.GetData() + MetaOffset + 152);
	RehashWaterSection(FlaggedTriangle, 0);
	RehashWaterSection(FlaggedTriangle, 2);
	Error.Reset();
	TestTrue(TEXT("contract-defined triangle flags remain available to a later provider"),
		FAcWaterArtifactPair::Parse(Acwb, FlaggedTriangle, Error).IsValid());
	WriteWaterTestU32(SemanticTriangleTamper.GetData() + TriangleOffset, 0xFFFFFFFFu);
	SHA256(SemanticTriangleTamper.GetData() + TriangleOffset,
		static_cast<size_t>(TriangleCount) * 16u,
		SemanticTriangleTamper.GetData() + MetaOffset + 152);
	RehashWaterSection(SemanticTriangleTamper, 0);
	RehashWaterSection(SemanticTriangleTamper, 2);
	Error.Reset();
	TestFalse(TEXT("rehashed out-of-tile triangle fails semantic validation"),
		FAcWaterArtifactPair::Parse(Acwb, SemanticTriangleTamper, Error).IsValid());
	TestFalse(TEXT("semantic triangle tamper reports a diagnostic"), Error.IsEmpty());
	return true;
}

#endif
