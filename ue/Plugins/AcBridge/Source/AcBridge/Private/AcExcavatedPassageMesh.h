#pragma once

#include "Containers/Array.h"
#include "Math/Transform.h"
#include "Templates/Function.h"

struct FAcEnvCell;
struct FAcEnvCellPortal;
struct FProcMeshSection;
struct FProcMeshVertex;

namespace AcExcavatedPassageMesh
{
enum class ELowerFit : uint8 { None, Ramp, Landing, Crossing, Elbow, ElbowToConnector, Straight, Reducer };

/** Sample the raised roof along the centre line of a quarter turn. */
FVector ElbowCrown(double TurnDegrees);
/** The straight part of an elbow arm before its socket. */
FVector ElbowApproachCrown(bool bWest);

/** Sample the central roof of a tee or crossing, clear of the broken lintels. */
FVector JunctionCrown(FVector2D Station, bool bFourWay);

/** A fitted mouth and its short connector share a sculpt in BayFrame (identity for the mouth). */
TArray<FProcMeshSection> Build(const FAcEnvCell& Cell, bool bBend, const FTransform* BayFrame = nullptr, bool bDescent = false,
	ELowerFit LowerFit = ELowerFit::None, uint32 RockfallVariant = 0, uint32 CrownVariant = 0);
/** Carry the generated stone over the rim of a fitted earth neighbour. */
void JoinFittedEnd(FProcMeshSection& Section, const FVector& End);
/** Turn the rim outward behind a fitted earth neighbour that is a little wider. Nothing in view moves. */
void CloseFittedEnd(FProcMeshSection& Section, const FVector& End);
/** Bend a rectangular rim over the front edge of the saved door reducer (DoorReducer/SM_Part1, 2 and 4). */
void MeetDoorway(FProcMeshSection& Section, const FVector& End);
/** Turn only the shading of a diagonal bank into its adjoining straight rim. */
void BlendBendNormals(FProcMeshSection& Section, uint8 MixedEnds);
/** A reciprocal join in this tile's frame. Lower means the foot of the grade on either side. */
struct FGradeEnd
{
	FVector Rim = FVector::ZeroVector;
	bool bLower = false;
	bool bContinuous = false;
};
void BlendGradeEnds(FProcMeshSection& Section, TConstArrayView<FGradeEnd> Ends, bool bGrade, int32 FlightIndex);
TArray<FProcMeshSection> BuildApproach(const FAcEnvCell& Cell, const FTransform& EntranceFrame);
/** Quarter turns from the reference tile. Empty retains the original two-door route. */
struct FChamberDoors
{
	uint8 Corners = 0; // 2 x 2, corner entrances
	uint8 Sides = 0;   // 3 x 3, entrances midway along each bank
};
TArray<FProcMeshSection> BuildChamber(const FAcEnvCell& Cell, const FTransform& EntranceFrame, FChamberDoors Doors = {});
bool FindSideChamberLight(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	FTransform& OutMount, bool& bOutCeiling, TArray<uint16>& OutMembers);
/** Tessellate a convex panel with a fixed boundary at every detail level. */
void AddChamberPanel(TArray<FProcMeshSection>& Levels, const TArray<FVector>& Points, double Spacing,
	double EdgeSpacing, TFunctionRef<FProcMeshVertex(const FVector&)> MakeVertex,
	TConstArrayView<FVector> BoundarySamples = {});
/** Embed a loose fragment in the visual floor, keeping its shape across detail levels. */
void AddStone(FProcMeshSection& Section, const FVector& Center, double Radius, uint32 Seed, bool bShale);

/** Measure the shared opening, including a half-height link to a full passage. */
bool FindMouthFrames(uint32 ChamberId, const FAcEnvCell& Chamber, const FAcEnvCellPortal& Portal,
	const FAcEnvCell& Passage, FTransform& OutChamber, FTransform& OutPassage);

/** Fit the two banks and the cap, each counting lights in the entire small chamber. */
bool FindSmallChamberLight(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	FTransform& OutMount, bool& bOutCeiling, bool& bOutRecessed, TArray<uint16>& OutMembers);

struct FRoofTile
{
	const FAcEnvCell* Cell = nullptr;
	FTransform Frame{FTransform::Identity};
};

double ChamberRoofHeight(const FVector& Native);
TArray<FProcMeshSection> BuildChamberRoots(TConstArrayView<FRoofTile> Tiles, const FTransform& Frame);

/** Encode the same metric rock and tread field on both sides of an admitted portal. */
void ApplyMouthCharts(TArray<FProcMeshSection>& Levels, TConstArrayView<FTransform> Charts,
	TConstArrayView<FTransform> Rounded = {});
} // namespace AcExcavatedPassageMesh
