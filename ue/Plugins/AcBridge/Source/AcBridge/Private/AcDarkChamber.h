#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Array.h"
#include "Math/Box.h"
#include "Math/Transform.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

struct FAcEnvCell;
struct FAcEnvCellPatch;
struct FProcMeshSection;
struct FProcMeshVertex;
namespace AcDungeonGeneration { struct FBlockSnapshot; class FKeyWriter; }

namespace AcDarkChamber
{
inline constexpr uint32 FloorSurface = 0x0800017Au;
inline constexpr uint32 OchreFloor = 0x08000246u;
inline constexpr uint32 OchreWall = 0x08000249u;
inline constexpr uint32 OchreUpperWall = 0x0800024Au;
inline constexpr uint32 OchreRoof = 0x08000251u;

// A wall or walkable ledge in the common frame of a multi-level hall.
struct FPanel
{
	FVector Base = FVector::ZeroVector;
	FVector Normal = FVector::ZeroVector;
	double Height = 0.;
	bool bDoor = false;
	double HalfWidth = 500. / 3.;
	double DoorHeight = 300.;
};

// A shared vertical turn. The signed slope distinguishes an exposed
// nose of rock from the inside of a bend.
struct FWallCorner
{
	FVector Foot = FVector::ZeroVector;
	FVector Bisector = FVector::ZeroVector;
	double Slope = 0.;
	double Top = 0.;
};

enum class EGallery : uint8 { None, Tiered, Low, Shaft, OchreMine, DarkMine, Deep, Ravine, WidePassage, WideJunction, ShaftHall, FlatRoom, OchreFlatRoom, BankedRoom, OchreBankedRoom, MineRock };

// A convex junction of a horizontal face and the wall across an open bay.
struct FLedge
{
	FVector Center = FVector::ZeroVector;
	FVector Outward = FVector::ZeroVector;
	double HalfWidth = 0.;
	bool bCeiling = false;
};

// Shared segment of two walking faces, in room centimetres.
struct FWalkFold
{
	FVector Start = FVector::ZeroVector;
	FVector End = FVector::ZeroVector;
	FVector Normal = FVector::ZeroVector;
	bool bBankFoot = false;
	bool bShoulder = false;
};

// A retail mounting face in the same room centimetres as the relief.
struct FWallFixture
{
	FVector Plate = FVector::ZeroVector;
	FVector Normal = FVector::ZeroVector;
	double Scale = 1.;
};

// A wall plane shared with, or within 50 cm of, an opposing cell wall.
// Stored in room centimetres; Normal points into this room.
struct FThinWall
{
	FVector Center = FVector::ZeroVector;
	FVector Normal = FVector::ZeroVector;
	FVector Tangent = FVector::ZeroVector;
	double HalfWidth = 0.;
	double HalfHeight = 0.;
	double Thickness = 0.;
};

// One quarter of a closed, four-cell mound. All faces sample the same
// height field in the room frame, including the shared ridge vertices.
struct FBankOutcrop
{
	int32 PatchIndex = INDEX_NONE;
	FVector Peak = FVector::ZeroVector;
	FVector2D Phase = FVector2D::ZeroVector;
};

struct FTile
{
	FTransform Frame = FTransform::Identity;
	FTransform PassageChart = FTransform::Identity;
	uint8 OpenSides = 0;
	bool bWideDoor = false;
	bool bTallOctagon = false;
	bool bDroppedCenter = false;
	bool bFlooded = false;
	// An irregular chamber keeps the exact edge of every retail opening.
	bool bPinnedPortals = false;
	bool bIronBank = false;
	bool bMineThroat = false;
	// Local portal bounds in retail metres where the mineral finish ends.
	TArray<FBox> CharcoalJoins;
	TArray<FBankOutcrop> Outcrops;
	// Pool centres in room centimetres whose reflected light reaches this lid.
	TArray<FVector> ReflectedPools;
	EGallery Gallery = EGallery::None;
	TArray<FPanel> Panels;
	TArray<FLedge> Ledges;
	TArray<FWalkFold> WalkFolds;
	TArray<FWallCorner> Corners;
	TArray<FWallFixture> WallFixtures;
	TArray<FThinWall> ThinWalls;
	TArray<FVector> Exits;
	// The room crown drives shared wall relief. Light mounts follow the local lid.
	double FlatCrown = 600.;
	double BayCrown = 600.;
	TArray<FVector> LowerLids;

	FVector LocalSeat(const FVector& Point) const;
	double BankFootDistance(const FVector& Point) const;
	double BankMouthDistance(const FVector& Point) const;
	void RollBankLedge(const FVector& Point, const FVector& Host, FVector& OutOffset, FVector& OutNormal,
		double& OutEdge, double& OutCourse) const;
	double BlendWalkFolds(const FVector& Point, FVector& OutNormal, double& OutEdge, bool bIncludeWalk) const;
	bool IsGallery() const { return Gallery != EGallery::None; }
	bool UsesPoolLight() const { return bFlooded || !ReflectedPools.IsEmpty(); }
	bool IsMine() const { return Gallery == EGallery::OchreMine || Gallery == EGallery::DarkMine; }
	bool IsRavine() const { return Gallery == EGallery::Ravine; }
	bool IsWidePassage() const { return Gallery == EGallery::WidePassage || Gallery == EGallery::WideJunction; }
	bool IsShaftHall() const { return Gallery == EGallery::ShaftHall; }
	bool IsBankedRoom() const
	{
		return Gallery == EGallery::BankedRoom || Gallery == EGallery::OchreBankedRoom || Gallery == EGallery::MineRock;
	}
	bool IsFlatRoom() const { return Gallery == EGallery::FlatRoom || Gallery == EGallery::OchreFlatRoom; }
	bool UsesPassageChart() const { return IsWidePassage() || IsShaftHall() || bWideDoor; }
	bool IsOchre() const
	{
		if (IsBankedRoom()) { return Gallery == EGallery::OchreBankedRoom; }
		if (IsFlatRoom()) { return Gallery == EGallery::OchreFlatRoom; }
		return bDroppedCenter || (IsGallery() && Gallery != EGallery::DarkMine && !IsRavine() && !IsWidePassage() && !IsShaftHall());
	}
	double RoofHeight() const
	{
		if (IsFlatRoom()) { return FlatCrown; }
		if (Gallery == EGallery::Shaft) { return 1800.; }
		if (Gallery == EGallery::Deep) { return 2200.; }
		if (IsRavine()) { return 2400.; }
		if (IsWidePassage()) { return 500.; }
		if (Gallery == EGallery::Tiered) { return 1600.; }
		return bTallOctagon || bDroppedCenter ? 1000. : 600.;
	}
};

TArray<FVector> BankOutline(const FAcEnvCellPatch& Patch);
FTransform BankFrame(const FAcEnvCell& Cell, const FAcEnvCell& Root);
TArray<FLedge> FindBankLedges(TConstArrayView<uint16> Members,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FAcEnvCell& Root);
void FindBankOutcrops(TConstArrayView<uint16> Members, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TMap<uint16, FTile>& Tiles);
void ShapeBankOutcrop(const FBankOutcrop& Rock, const FTransform& Frame, const FVector& Local, FProcMeshVertex& Vertex);

struct FMineRun;

/** One immutable landblock's light survey. Measure connected rooms once. */
class FChamberSurvey
{
public:
	bool MeasureBankedRoom(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FTile& OutTile);
	bool MeasureConnectedRoom(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FTile& OutTile);
	bool MeasureFlatRoom(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FTile& OutTile);
	const FMineRun* FindRun(uint16 Floor, TFunctionRef<const FAcEnvCell*(uint32)> FindCell);
	const FTile* FindGalleryLight(uint16 Anchor, uint16 Seed, TFunctionRef<const FAcEnvCell*(uint32)> FindCell);
	bool FindRavineLight(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
		FTransform& OutMount, bool& bOutCeiling, TArray<uint16>& OutMembers);

private:
	TMap<uint16, TSharedPtr<const FMineRun>> RunsByFloor;
	TMap<uint16, FTile> BankedTiles;
	TMap<uint16, FTile> ConnectedTiles;
	TSet<uint16> CheckedConnections;
	TMap<uint16, FTile> FlatTiles;
	TMap<uint32, FTile> GalleryTiles;
	TMap<uint32, FTile> RavineTiles;
	TSet<uint32> DeepRimLights;
};

void FindWallCorners(FTile& Tile, TConstArrayView<FPanel> Panels);
bool IsGallerySeed(const FAcEnvCell& Cell);
bool IsLowEntrance(const FAcEnvCell& Cell);
bool IsMineSeed(const FAcEnvCell& Cell);
bool IsBridgeDeck(const FAcEnvCell& Cell);
void AddBridgePanel(TArray<FProcMeshSection>& Levels, const TArray<FVector>& Points, const FVector& Host,
	const FTransform& Frame, TFunctionRef<FProcMeshVertex(const FVector&)> MakeVertex);
void MeasureRavine(uint32 Seed, TFunctionRef<const FAcEnvCell*(uint32)> FindCell, TMap<uint32, FTile>& OutTiles);
void MeasureMine(uint32 Seed, TFunctionRef<const FAcEnvCell*(uint32)> FindCell, TMap<uint32, FTile>& OutTiles);
bool FindMineSeat(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	FTile& OutTile, FVector& OutPoint, FVector& OutStrike, bool& bOutCeiling, TArray<uint16>& OutMembers,
	FChamberSurvey* Survey);
void MeasureGallery(uint32 Seed, TFunctionRef<const FAcEnvCell*(uint32)> FindCell, TMap<uint32, FTile>& OutTiles);
bool IsCenter(const FAcEnvCell& Cell);
bool IsWidePassageCandidate(const FAcEnvCell& Cell);
bool IsShaftHallCenter(const FAcEnvCell& Cell);
double BankGrain(const FVector& Point, double Height);
bool IsBankedRoomCandidate(const FAcEnvCell& Cell);
bool HasFittedChamber(TConstArrayView<uint16> Members, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
bool FitBankedPocket(const FAcEnvCell& Cell, const FTile& Tile, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	FTransform& OutMount, bool& bOutCeiling, TArray<uint16>& OutMembers);
TArray<FProcMeshSection> BuildBankedRoom(const FAcEnvCell& Cell, const FTile& Tile, TConstArrayView<FTransform> Openings);
bool IsFlatRoomCandidate(const FAcEnvCell& Cell);
bool FitFlatPocket(const FAcEnvCell& Cell, const FTile& Tile, FTransform& OutMount,
	bool& bOutCeiling, TArray<uint16>& OutMembers);
bool MeasureShaftHall(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FTile& OutTile);
void CenterWidePassageCharts(TMap<uint32, FTile>& Tiles);
void FitWallFixtures(const AcDungeonGeneration::FBlockSnapshot& Block, TMap<uint32, FTile>& Tiles);
void FitThinWalls(const AcDungeonGeneration::FBlockSnapshot& Block, TMap<uint32, FTile>& Tiles);
void WriteThinWallsKey(AcDungeonGeneration::FKeyWriter& Writer, const FTile& Tile);
double ThinWallReach(const FVector& Point, const FTile& Tile, double& OutMaxFloor);
FVector ApplyThinWalls(const FVector& Point, const FTile& Tile, const FVector& Offset, double Pin);
bool MeasureWidePassage(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, FTile& OutTile);
void Measure(const AcDungeonGeneration::FBlockSnapshot& Block, uint32 CenterId, TMap<uint32, FTile>& OutTiles);
/** Fit a wall or ceiling seam and return the cells sharing its lighting. */
bool FindPocket(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	FTransform& OutMount, bool& bOutCeiling, TArray<uint16>& OutMembers, FChamberSurvey* Survey = nullptr,
	bool* bOutVisibleLightsOnly = nullptr);
TArray<FProcMeshSection> Build(const FAcEnvCell& Cell, const FTile& Tile, TConstArrayView<FTransform> Openings = {});
}
