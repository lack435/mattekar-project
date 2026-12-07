#pragma once

#include "AcDungeonGeneration.h"
#include "AcWorldStreamerTypes.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"

/**
 * The native inputs of the wide Olthoi room generator (#4432): one landblock's cells in file
 * order, and the survey rows tools/world_art/survey_olthoi_room.py measures from them. A room
 * never leaves its own landblock, so a block snapshot is the whole input of one generation.
 */
namespace AcOlthoiWideRoomGenerator
{
	inline constexpr uint32 GroundFinish = 0x080004C6;
	inline constexpr uint32 WallFinish = 0x080004C7;
	inline constexpr uint32 RoofFinish = 0x080004C9;
	inline constexpr uint32 TimberBridgeModel = 0x02000222;
	inline constexpr uint32 CaveRampFinish = 0x08000112;
	inline constexpr uint32 CaveRampRoofFinish = 0x08000113;

	/** olthoi_patch_fit.FINISHES: the hive finishes and the role each one fits. */
	enum class ERole : uint8 { None, Floor, Wall, Crown };
	ERole FinishRole(uint32 Finish);

	/** A Python rotation tuple (w, x, y, z), exactly as the export stores it. */
	struct FPythonQuat
	{
		double W = 1.0;
		double X = 0.0;
		double Y = 0.0;
		double Z = 0.0;
	};

	/** One landblock's EnvCells with their portal sidecar, in the export's file order (the shared service's snapshot). */
	using FBlockSnapshot = AcDungeonGeneration::FBlockSnapshot;

	struct FPortalRow
	{
		uint16 Polygon = 0;
		uint32 Other = 0; // full cell id; the outside is (word << 16) | 0xFFFF
		bool bHasBounds = false;
		FVector Min{ForceInit};
		FVector Max{ForceInit};
	};

	/** envcell_profile.profile's faces: one finish's patches on one plane, areas summed. */
	struct FFace
	{
		uint32 Finish = 0;
		FVector Normal{ForceInit};
		double Distance = 0.0;
		double Area = 0.0;
	};

	/** One survey_olthoi_room.measured_rows row. */
	struct FRow
	{
		uint32 Cell = 0;
		bool bRoom = false;
		uint32 Shape = 0;
		FVector Position{ForceInit};
		FPythonQuat Rotation;
		bool bTimberBridge = false;
		TArray<uint32> Surfaces;
		FVector Low{ForceInit};
		FVector High{ForceInit};
		TArray<FFace> Faces;
		TArray<FPortalRow> Portals;
		TArray<FAcEnvCellPatch> Patches;
	};

	/** The full id of the cell a portal opens into; the outside is (word << 16) | 0xFFFF. */
	inline uint32 PortalCell(uint32 Word, const FAcEnvCellPortal& Portal)
	{
		return (Word << 16) | Portal.OtherCell;
	}

	/** envcell_profile.along: the patch frame's U axis. */
	FVector Along(const FVector& Normal);
	/** envcell_profile.profile without its openings: bounds (y negated) and faces. */
	bool Profile(const TArray<FAcEnvCellPatch>& Patches, TConstArrayView<uint32> Surfaces, FVector& OutLow, FVector& OutHigh,
		TArray<FFace>& OutFaces, FString& OutError);
	/** survey_olthoi_room's is_hive: drawn patches that all carry a hive finish. */
	bool IsHive(const FAcEnvCell& Cell);
	/** survey_olthoi_room.measured_rows: the rows of Near in cell order, flagging the Room cells. */
	bool MeasuredRows(const FBlockSnapshot& Block, const TSet<uint32>& Room, const TSet<uint32>& Near, TArray<FRow>& OutRows,
		FString& OutError);
	/** survey_olthoi_room.survey_data: the seed's wide room, its one-hop neighbours and ramp outlets. */
	bool SurveyRoom(const FBlockSnapshot& Block, uint32 Seed, TArray<FRow>& OutRows, FString& OutError);
}
