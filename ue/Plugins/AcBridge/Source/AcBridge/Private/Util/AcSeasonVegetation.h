#pragma once

#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"
#include "Util/AcSeasonTerrainCover.h"

class UAcWorldStreamer;
class UStaticMeshComponent;

// ADR 0062 / #7915: winter vegetation. A plant's winter response is a material response, never a second
// placement set. Each eligible instance carries the site cover at its root, computed once when it streams.
// Conifers keep loads above one for heavier dusting. Materials multiply the capped fraction by
// MPC_AcWorld.SeasonWinter. Default writes 0 there, so every response reduces exactly to
// today's output and a season toggle needs no restream.
namespace AcSeasonVegetation
{
	/**
	 * Scenery HISM custom float 2 on the winter-responsive models below (the conifers' needle dusting, the
	 * broadleaf trees' bare crowns, the flowering bushes' bloom cull, the fern's dieback). Float 2 is otherwise only the
	 * sandstone placement seed (AcSandstoneVariation), a disjoint model set; floats 0/1 stay the snow history and
	 * mode. The snow-laden young firs add a winter dusting to their permanent snow.
	 */
	inline constexpr int32 SceneryWinterCoverCustomData = 2;
	/** Minimum root winter cover for a broadleaf batch to swap to its reduced bare mesh in settled Winter. */
	inline constexpr float BareTreeRootCoverThreshold = 0.16f;
	/** The Sho apple tree, the orchard placed in Shoushi and the oases. */
	inline constexpr uint32 ShoAppleTree = 0x02000322;
	/** Object placement of the twin-trunk broadleaf at 1.5x visual scale. */
	inline constexpr uint32 LargeTwinTrunk = 0x02000325;
	void FitLargeTwinTrunk(UStaticMeshComponent& Mesh, uint32 ModelId);

	// The garden fountain's two authored water planes are 64 and 143.5 cm
	// above its root. Only these sixteen hand-placed flowers share the bowls.
	void FitGardenLotus(UStaticMeshComponent& Mesh, uint32 LandblockWord, uint32 PlacementId, const FVector& LocalMeters);
	inline double GardenLotusLiftCm(uint32 LandblockWord, uint32 PlacementId, const FVector& LocalMeters)
	{
		if (LandblockWord != 0xB36F || PlacementId < 0x4000006A || PlacementId > 0x40000079)
		{
			return 0.0;
		}
		constexpr double FountainRootMeters = 20.005;
		constexpr double PadHeightCm = 8.0;
		const bool bUpper = FMath::IsNearlyEqual(LocalMeters.Z, 21.262, 0.002);
		if (!bUpper && !FMath::IsNearlyEqual(LocalMeters.Z, 20.56, 0.002) &&
			!FMath::IsNearlyEqual(LocalMeters.Z, 20.632, 0.002))
		{
			return 0.0;
		}
		return (bUpper ? 143.5 : 64.0) - (LocalMeters.Z - FountainRootMeters) * 100.0 - PadHeightCm;
	}
	/** Wetland pigment on the forked weeping tree, including its bare wood. */
	inline constexpr uint32 OliveWeepingTree = 0x020012FF;
	/** Pale gold variant of the tall swamp tree, sharing the 12FD meshes. */
	inline constexpr uint32 GoldenSwampTree = 0x0200009D;
	/**
	 * Whether a bare-crown broadleaf at landblock-local Root (metres) stands on an oasis and so keeps the oasis's
	 * seasons in a Winter-sheltered block (#8578). The outright climate-protected landblocks veto it, except for
	 * the Sho apple orchards.
	 */
	bool IsOasisDeciduous(const UAcWorldStreamer& Streamer, uint32 Word, uint32 Model, const FVector& Root);
	/** Cover, raised to the bare-crown threshold for an oasis broadleaf (IsOasisDeciduous). */
	float OasisWinterCover(const UAcWorldStreamer& Streamer, uint32 Word, uint32 Model,
		const FVector& Root, float Cover);
	/**
	 * Marks an outdoor deciduous crown (AutumnCrown slot) or water lily (WaterLilyAutumn slot) outside protected
	 * climates. bOasisRoot (IsOasisDeciduous for every placement the component draws) lets an oasis tree in a
	 * sheltered block turn too (#8578).
	 */
	void BindAutumnCrown(UStaticMeshComponent& Mesh, const UAcWorldStreamer& Streamer,
		uint32 LandblockWord, uint32 ModelId, bool bOasisRoot = false);
	// M_ForestTallFern also draws the world's standalone scenery batches.
	inline constexpr uint32 WorldFern = 0x02001064;
	/**
	 * The shrub-stones brush (#8578): fern fronds (M_temperate_world_fern) around a stone (M_ShrubStone). Its fronds
	 * frost and brown in Winter from the root cover in float 2; its stone reads no instance data.
	 */
	inline constexpr uint32 ShrubStonesBrush = 0x0200035F;
	inline constexpr int32 SceneryFernStandCustomData = 3;

	inline bool IsEarlyWildflower(uint32 ModelId)
	{
		return ModelId == 0x020027A2 || ModelId == 0x020027A3 || ModelId == 0x020027A4;
	}

	inline bool IsGroundFlower(uint32 ModelId)
	{
		return ModelId == 0x020007A5 || ModelId == 0x020007A6 || IsEarlyWildflower(ModelId);
	}

	/**
	 * Floating river lilies (#8267): flat on the water plane, WPO-cleared in Default and masked/retracted in Winter.
	 * Static ISM shadow caching reads un-displaced geometry and leaves a dark silhouette on frozen ponds and a
	 * self-shadow crescent in Default, so lily components disable shadow casting.
	 */
	inline bool IsWaterLily(uint32 ModelId)
	{
		return ModelId == 0x020003D1 || ModelId == 0x020003D2;
	}

	inline bool IsDustedConifer(uint32 ModelId)
	{
		switch (ModelId)
		{
		// Conifers (needle dusting), with the perky green fir's alias 0x02000F06 and the bent evergreens.
		case 0x02000256: case 0x02000257: case 0x02000258: case 0x020002D3: case 0x02000F06:
		case 0x020002D8: case 0x020002D9: case 0x020002DA: case 0x020002DB: case 0x020003A1:
		case 0x020003A2: case 0x020003A3:
		case 0x020003EA: case 0x020003EB: case 0x02000C65:
		case 0x02001C39: case 0x02001C3A: // Three-fir stands with a fern understory.
		// Red giants and the seven surviving boughs of the thinning snag.
		case 0x0200129A: case 0x0200129B: case 0x020012FE:
			return true;
		default:
			return false;
		}
	}

	inline bool IsWinterBroadleaf(uint32 ModelId)
	{
		switch (ModelId)
		{
		// Broadleaf trees (bare crowns): the wind broadleaf, the leaf-atlas small broadleaf family,
		// the Marae, twin-trunk, weeping and birch family (0x020002DC is the small twin's alias), and
		// the Sho apple tree (a static placement in Shoushi, which reads WinterCap affinity instead), and the
		// wetland trees sharing M_SwampYellowLeaves (#8584). Below the bare-crown cover a wetland tree never sheds:
		// its leaves stay a dormant, snow-dusted canopy over wood that was only built to sit under them.
		case 0x020003ED: case 0x020003EE: case 0x020003EF: case 0x02000A38: case 0x020012FC: case 0x020012FD:
		case GoldenSwampTree:
		case 0x02000246: case 0x02000240: case 0x020002F1: case 0x020002F2: case 0x020002F3:
		case 0x020002F4: case 0x020002F5: case 0x02000251: case 0x020002D7: case 0x020002DC:
		case LargeTwinTrunk:
		case 0x020004BE: case 0x0200062B: case 0x0200062C: case 0x02000322: case 0x02000A35:
		case OliveWeepingTree:
			return true;
		default:
			return false;
		}
	}

	inline bool IsFloweringMound(uint32 ModelId)
	{
		// Copperthorn shares the mounds' bloom response. Its woody core must stay visible.
		return ModelId == 0x02001293 || ModelId == 0x02001294 || ModelId == 0x02002246;
	}

	/** Walk-through leafy mound family sharing the DarkMoss motion, rustle, shed and snow-puff path (#9844, #10300). */
	enum class ELeafyMoundKind : uint8
	{
		None = 0,
		DarkMoss,
		VioletFlowering,
		GoldFlowering,
	};

	inline ELeafyMoundKind ClassifyLeafyMoundMeshName(FName MeshName)
	{
		if (MeshName == TEXT("darkmoss-cushion") || MeshName == TEXT("darkmoss-crescent") ||
			MeshName == TEXT("darkmoss-lobe"))
		{
			return ELeafyMoundKind::DarkMoss;
		}
		if (MeshName == TEXT("temperate-violet-mound"))
		{
			return ELeafyMoundKind::VioletFlowering;
		}
		if (MeshName == TEXT("temperate-gold-mound"))
		{
			return ELeafyMoundKind::GoldFlowering;
		}
		return ELeafyMoundKind::None;
	}

	inline bool IsLeafyMoundMeshName(FName MeshName)
	{
		return ClassifyLeafyMoundMeshName(MeshName) != ELeafyMoundKind::None;
	}

	/** DarkMoss sheds sparse frosted leaves in winter; flowering mounds shed a snow puff only (#10300). */
	inline bool ShouldEmitLooseMoundBits(ELeafyMoundKind Kind, float WinterCover)
	{
		if (Kind == ELeafyMoundKind::None)
		{
			return false;
		}
		return Kind == ELeafyMoundKind::DarkMoss || WinterCover < 0.20f;
	}

	inline bool IsBankPlant(uint32 ModelId)
	{
		return ModelId == 0x02000A59 || ModelId == 0x01000A6F;
	}

	inline bool IsGiantFlower(uint32 ModelId)
	{
		return ModelId == 0x02000583 || ModelId == 0x020004C1 || ModelId == 0x020004C2;
	}

	/** Whether ModelId's Remastered material reads the winter cover in SceneryWinterCoverCustomData. */
	inline bool IsWinterResponsiveScenery(uint32 ModelId)
	{
		switch (ModelId)
		{
		// Flowering bushes (bloom cull).
		case 0x020007A2: case 0x020007A3: case 0x020007A4:
		// Folded Moss blooms keep their silhouette and fade to ochre at covered roots.
		case 0x02000A37: case 0x02000B2D: case 0x02000B2E: case 0x02000B2F:
		case 0x020013D2:
		// Broad palm, sunflower, floating lotus, dry grain and bare tree.
		case 0x02000214: case 0x02000C85: case 0x02001964: case 0x02000F76: case 0x010012B1:
		// Spotted fans keep their crowns and frost only where the root admits snow.
		case 0x020014A5: case 0x020014A7: case 0x020014A8:
		case 0x020014AF: case 0x020014B0: case 0x020014B1:
		case 0x020014A9: case 0x020014AA: case 0x020014AB: case 0x020014AE:
		case 0x020017E8: case 0x020017EC: case 0x020017ED:
		case 0x01003C05: case 0x01003C0A: case 0x01003C0B: case 0x01003C0C: case 0x01003C0D:
		// Marsh reeds and the small cycad stay standing through local frost.
		case 0x020010CC: case 0x020010C6: case 0x020010D0: case 0x020010C4: case 0x020010CB:
		case 0x0100104E:
		// Open marsh parasols and their furled forms take the same local frost.
		case 0x020010C8: case 0x020010CF: case 0x020010C9: case 0x020010CE:
		// Frost on standing dead wood and its hanging growth.
		case 0x020010C5: case 0x020010C7: case 0x020010CD:
		// Ice flower and both placement forms of the yellow wall vine.
		case 0x02000E8F: case 0x020003F9: case 0x0100113C:
		// The world fern (dieback, M_ForestTallFern). The fern beside the boulder (0x02001065) stays out: its
		// stone section is M_BiomeStone, which reads float 2 as the dressing's variation seed.
		case WorldFern:
		// The shrub-stones brush's fronds frost and brown (#8578).
		case ShrubStonesBrush:
		// Creeping leaf cushions and the stand with ten ferns.
		case 0x01004DDB: case 0x01004DDC: case 0x01004DDD: case 0x01004DA5: case 0x02001C37:
		case 0x01004E10: // Flared evergreen shrub.
		// Evergreen umbrella sprays outside Aphus Lassel and the Vesayen Isles.
		case 0x020007D4:
			return true;
		default:
			return IsFloweringMound(ModelId) || IsWinterBroadleaf(ModelId) || IsDustedConifer(ModelId) ||
				IsGroundFlower(ModelId) || IsGiantFlower(ModelId) || IsBankPlant(ModelId);
		}
	}

	/**
	 * #8123: how much of the winter frost sheet over a freshwater bank is snow at a point, 0..1. In Winter the water
	 * surface lays that sheet over the bank (AcShoreIce.ush: AcShoreIceBand's W channel, drawn by
	 * AcShoreIceSurface) on top of the terrain and its broken settled snow, so a plant there must be buried by the
	 * sheet, not by the terrain's cover. The sheet starts a few percent out from dry land and turns to wet silt just
	 * short of the ice lip at 0.455; this is that band without its noise. WaterShare is the water coverage the
	 * surface reads (for terrain-derived water, the bilinear water share of the cell's vertices) and TypeWeight the
	 * water's type weight: only fresh water (0.30) freezes this way.
	 */
	inline float BankFrostSnow(float WaterShare, float TypeWeight)
	{
		if (TypeWeight <= 0.26f || TypeWeight >= 0.32f)
		{
			return 0.0f;
		}
		return AcSeasonSmoothStep(0.002f, 0.047f, WaterShare) * AcSeasonSmoothStep(0.012f, 0.039f, 0.455f - WaterShare);
	}

	// A 24 m root sample can blend in open water even on the dry bank. Give sprawling
	// leaves a small margin over marsh affinity (0.5) before regional scaling. The
	// material still applies the local wind, thaw and SeasonWinter at each leaf.
	// BankFrost (BankFrostSnow at the root) raises the load past any wind breakup, so the
	// frost sheet over a freshwater bank buries what lies under it while the wet silt
	// line and the scoured mud beyond keep their leaves.
	inline float WetlandLitterLoad(float Load, const FVector& AbsoluteRootCm, float BankFrost = 0.0f)
	{
		const float NorthM = static_cast<float>(-AbsoluteRootCm.Y * 0.01);
		const float HeightM = static_cast<float>(AbsoluteRootCm.Z * 0.01);
		// AcSeasonCoverFromBreakup is full at any breakup once the potential (load over site scale) passes 1.2.
		const float Sheet = AcSeasonClamp01(BankFrost) * 1.25f * AcSeasonSiteScale(NorthM, HeightM);
		if (Load <= 0.0f)
		{
			return Sheet;
		}
		return FMath::Max(FMath::Max(Load, AcSeasonSiteCover(0.62f, NorthM, HeightM)), Sheet);
	}

	/**
	 * The root value at an AC landblock-local point (metres): the bilinear blend of the terrain response
	 * over the four terrain vertices of its cell, so a plant on a cover edge takes a fractional weight. TerrainWords
	 * is the landblock's Dimension x Dimension vertex grid, indexed [X * Dimension + Y] as the streamer stores it.
	 * Fails dry (0) on a malformed grid.
	 */
	template <typename TerrainResponse>
	inline float RootValue(TConstArrayView<uint16> TerrainWords, int32 Dimension, float CellSizeM,
		double LocalXM, double LocalYM, TerrainResponse Response)
	{
		if (Dimension < 2 || CellSizeM <= 0.0f || TerrainWords.Num() != Dimension * Dimension)
		{
			return 0.0f;
		}
		const double MaxCoordinate = static_cast<double>(Dimension - 1);
		const double GridX = FMath::Clamp(LocalXM / CellSizeM, 0.0, MaxCoordinate);
		const double GridY = FMath::Clamp(LocalYM / CellSizeM, 0.0, MaxCoordinate);
		const int32 X0 = FMath::Min(FMath::FloorToInt32(GridX), Dimension - 2);
		const int32 Y0 = FMath::Min(FMath::FloorToInt32(GridY), Dimension - 2);
		const float TX = static_cast<float>(GridX - X0);
		const float TY = static_cast<float>(GridY - Y0);
		const auto Cover = [&TerrainWords, Dimension, Response](int32 X, int32 Y)
		{
			return Response(static_cast<uint8>((TerrainWords[X * Dimension + Y] >> 2) & 0x1f));
		};
		const float Low = FMath::Lerp(Cover(X0, Y0), Cover(X0, Y0 + 1), TY);
		const float High = FMath::Lerp(Cover(X0 + 1, Y0), Cover(X0 + 1, Y0 + 1), TY);
		return FMath::Clamp(FMath::Lerp(Low, High, TX), 0.0f, 1.0f);
	}

	inline float RootCover(TConstArrayView<uint16> TerrainWords, int32 Dimension, float CellSizeM,
		double LocalXM, double LocalYM)
	{
		return RootValue(TerrainWords, Dimension, CellSizeM, LocalXM, LocalYM, AcSeasonTerrainCover::Winter);
	}
}
