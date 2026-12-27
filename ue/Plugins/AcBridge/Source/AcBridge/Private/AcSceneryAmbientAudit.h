#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

class UMaterialInterface;

/**
 * ac.SceneryAmbientAudit: which ambient receiver each scenery and static primitive near the player takes
 * (AcDungeonAmbientChannels), and whether that fits its art. The classification is pure so it can be tested on
 * strings; the console command in AcSceneryAmbientAudit.cpp gathers the live components and writes the report.
 */
namespace AcSceneryAmbientAudit
{
	/** How a primitive came into the world, which decides the receivers its art may take. */
	enum class EKind : uint8
	{
		/** A generated scenery batch (one instanced component per model per landblock). */
		Scenery,
		/** A landblock or cell static placed whole (the source-tagged component itself). */
		Static,
		/** A piece a presentation owner added beside or in place of a placed static. */
		Piece,
		/** Biome ground cover (AcBiomeDressingDomain). */
		GroundCover,
		/** A region file's authored scenery (AcRegionalScenery). */
		Regional,
	};

	const TCHAR* KindName(EKind Kind);
	/** The receiver's name as the lighting controller scales it: native, architecture, prop or occupant. */
	const TCHAR* ReceiverName(uint32 ChannelMask);

	struct FSlot
	{
		FString Material;
		/** The asset the slot's material was made from: the first parent of a runtime (dynamic) instance. */
		FString SourceMaterial;
		/** An unlit or translucent material (fire, smoke, particles) is an effect, not set dressing: its receiver
		 *  is not checked. */
		bool bUnlit = false;
	};

	/** What a season would put on the component in place of its current mesh (a Winter bare tree). */
	struct FSeasonAlternate
	{
		FString Season;
		/** Empty when the alternate could not be loaded. */
		FString Mesh;
		TArray<FSlot> Slots;
	};

	enum class EDungeonPlacement : uint8 { None, Static, Architecture };

	struct FEntry
	{
		EKind Kind = EKind::Static;
		EDungeonPlacement DungeonPlacement = EDungeonPlacement::None;
		uint32 SourceModel = 0;
		FString Mesh;
		uint32 ChannelMask = 0;
		bool bVisible = true;
		/** Relit on purpose for the season in effect: a Winter snow roof and its generated caps take the native
		 *  share to match the native snow cover (UAcWinterRoofSnow::FPlacement::SetRoofLighting, #7986). */
		bool bSeasonRelit = false;
		/** A crest banner hung in the open: on the native receiver on purpose, its material keeping
		 *  ac.OutdoorBannerAmbientScale of it (AcWallArtAmbient). */
		bool bOutdoorBanner = false;
		TArray<FSlot> Slots;
		TArray<FSeasonAlternate> Alternates;
	};

	/** Whether a mesh or material path is Mattekar-authored (the AcDungeonAmbientChannels::IsAuthoredArt rule). */
	bool IsRemasteredPath(const FString& Path);

	/** Whether a slot's source material draws retail art: outside /Game/Mattekar, or one of the runtime masters
	 *  that carry the DAT's own textures (MI_AcSurfaceRuntime*, M_AcSurfaceRuntime*, M_RuntimeContent*). */
	bool IsRetailMaterial(const FSlot& Slot);

	/** Whether the art drawn is Mattekar's: an authored mesh, or a runtime-built one (an engine plane, a mesh made
	 *  from an authored payload) whose every lit slot wears an authored material. */
	bool IsRemasteredArt(const FString& Mesh, const TArray<FSlot>& Slots);

	/**
	 * The mismatches an entry shows, as stable flag names (empty when it fits):
	 * - remastered_not_prop: Mattekar art that does not take the prop receiver. Scenery, regional scenery and
	 *   biome ground cover must take it; a placed static or piece may take the architecture receiver instead
	 *   (a structure). Dungeon pieces follow their placement's wall-art policy unless explicitly structural.
	 *   Volcanic walls and terrain outcrops wear the terrain's material and are not audited.
	 * - retail_on_prop: retail-derived art on the prop receiver, sized for authored materials.
	 * - retail_material: a slot of Mattekar art whose material comes from outside the remastered set.
	 * - season_<season>_channel: a season swaps in a mesh whose art wants another receiver than the component has
	 *   (a swap keeps the component, and so its channels).
	 * - season_<season>_retail_material: a slot of the season's mesh outside the remastered set.
	 * - season_<season>_missing: the season's mesh does not load.
	 * A hidden entry is never flagged: it draws nothing. Nor is the receiver of an entry whose every slot is
	 * unlit, or of one relit on purpose for the season (bSeasonRelit). A crest banner in the open (bOutdoorBanner) may
	 * take the native receiver.
	 */
	TArray<FString> Classify(const FEntry& Entry);

	/** The slot record for a live material (none -> empty strings). */
	FSlot DescribeSlot(const UMaterialInterface* Material);
}
