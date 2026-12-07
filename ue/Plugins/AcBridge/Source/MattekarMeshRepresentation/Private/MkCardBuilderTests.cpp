#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarMeshRepresentation.h"

#include "MeshCardRepresentation.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMkCardsFromBothWindingsTest,
	"Mattekar.MeshRepresentation.Cards.BothWindings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A closed box, each face wound outward by the engine's (V1-V2)x(V0-V2) convention.
static void AddOutwardBox(const FVector3f& Min, const FVector3f& Max, TArray<FVector3f>& Positions, TArray<uint32>& Indices)
{
	const FVector3f Centre = (Min + Max) * 0.5f;
	auto AddTriangle = [&](const FVector3f& A, const FVector3f& B, const FVector3f& C)
	{
		const FVector3f Normal = FVector3f::CrossProduct(B - C, A - C);
		const bool bOutward = FVector3f::DotProduct(Normal, (A + B + C) / 3.0f - Centre) > 0.0f;
		const uint32 Base = Positions.Num();
		Positions.Append({A, B, C});
		Indices.Append(bOutward ? TArray<uint32>{Base, Base + 1, Base + 2} : TArray<uint32>{Base, Base + 2, Base + 1});
	};
	auto Corner = [&](int32 X, int32 Y, int32 Z)
	{
		return FVector3f(X ? Max.X : Min.X, Y ? Max.Y : Min.Y, Z ? Max.Z : Min.Z);
	};
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			FVector3f Quad[4];
			for (int32 Index = 0; Index < 4; ++Index)
			{
				int32 Bits[3];
				Bits[Axis] = Side;
				Bits[(Axis + 1) % 3] = Index == 1 || Index == 2;
				Bits[(Axis + 2) % 3] = Index >= 2;
				Quad[Index] = Corner(Bits[0], Bits[1], Bits[2]);
			}
			AddTriangle(Quad[0], Quad[1], Quad[2]);
			AddTriangle(Quad[0], Quad[2], Quad[3]);
		}
	}
}

// The same box, each face wound inward: a room's surfaces face into it. bCeiling false leaves
// the +Z face out (a cottage room whose ceiling is the roof above it).
static void AddRoomBox(const FVector3f& Min, const FVector3f& Max, bool bCeiling, TArray<FVector3f>& Positions, TArray<uint32>& Indices)
{
	TArray<FVector3f> BoxPositions;
	TArray<uint32> BoxIndices;
	AddOutwardBox(Min, Max, BoxPositions, BoxIndices);
	for (int32 Triangle = 0; Triangle + 2 < BoxIndices.Num(); Triangle += 3)
	{
		const FVector3f& A = BoxPositions[BoxIndices[Triangle]];
		const FVector3f& B = BoxPositions[BoxIndices[Triangle + 1]];
		const FVector3f& C = BoxPositions[BoxIndices[Triangle + 2]];
		if (!bCeiling && A.Z == Max.Z && B.Z == Max.Z && C.Z == Max.Z)
		{
			continue;
		}
		const uint32 Base = Positions.Num();
		Positions.Append({A, B, C});
		Indices.Append({Base, Base + 2, Base + 1});
	}
}

// The fraction of one box face captured by the cards from one side: of a grid inset from the
// face's edges, the samples inside some card that faces that side, whose capture starts on that
// side of the face (outside the box for the street face, inside it for the room face) and whose
// depth reaches the face. Lumen samples the surface cache only through such a card.
static float FaceCoverage(const FCardRepresentationData& Cards, const FVector3f& Min, const FVector3f& Max,
	int32 Axis, int32 Side, bool bFromInside)
{
	const float Plane = Side ? Max[Axis] : Min[Axis];
	// The outward normal of this face, and the side the capture must look from.
	const float Outward = Side ? 1.0f : -1.0f;
	const float Facing = bFromInside ? -Outward : Outward;
	const int32 Direction = Axis * 2 + (Facing > 0.0f ? 1 : 0);
	const float Margin = 1.0f;
	constexpr int32 Steps = 8;
	int32 Covered = 0;
	int32 Samples = 0;
	for (int32 U = 0; U <= Steps; ++U)
	{
		for (int32 V = 0; V <= Steps; ++V)
		{
			FVector3f Point;
			Point[Axis] = Plane;
			const int32 AxisU = (Axis + 1) % 3;
			const int32 AxisV = (Axis + 2) % 3;
			Point[AxisU] = FMath::Lerp(Min[AxisU], Max[AxisU], 0.1f + 0.8f * U / Steps);
			Point[AxisV] = FMath::Lerp(Min[AxisV], Max[AxisV], 0.1f + 0.8f * V / Steps);
			++Samples;
			for (const FLumenCardBuildData& Card : Cards.MeshCardsBuildData.CardBuildData)
			{
				if (Card.AxisAlignedDirectionIndex != Direction)
				{
					continue;
				}
				const FVector3f Local = Point - Card.OBB.Origin;
				const float X = FVector3f::DotProduct(Local, Card.OBB.AxisX);
				const float Y = FVector3f::DotProduct(Local, Card.OBB.AxisY);
				// AxisZ is the card normal: the capture starts at +Extent.Z and looks down -AxisZ.
				const float Z = FVector3f::DotProduct(Local, Card.OBB.AxisZ);
				const FVector3f NearPoint = Card.OBB.Origin + Card.OBB.AxisZ * Card.OBB.Extent.Z;
				const float NearCoordinate = NearPoint[Axis];
				// The capture's near plane must sit on the wanted side of the face: outside the box
				// for the street face, strictly inside it (past the opposite wall) for the room face.
				const bool bNearOnSide = bFromInside
					? NearCoordinate > Min[Axis] + Margin && NearCoordinate < Max[Axis] - Margin
					: (Side ? NearCoordinate >= Plane - Margin : NearCoordinate <= Plane + Margin);
				if (bNearOnSide && FMath::Abs(X) <= Card.OBB.Extent.X + Margin && FMath::Abs(Y) <= Card.OBB.Extent.Y + Margin &&
					FMath::Abs(Z) <= Card.OBB.Extent.Z + Margin)
				{
					++Covered;
					break;
				}
			}
		}
	}
	return static_cast<float>(Covered) / static_cast<float>(Samples);
}

// Whether some card facing Direction holds Point.
static bool HasCardAt(const FCardRepresentationData& Cards, int32 Direction, const FVector3f& Point)
{
	for (const FLumenCardBuildData& Card : Cards.MeshCardsBuildData.CardBuildData)
	{
		const FVector3f Local = Point - Card.OBB.Origin;
		if (Card.AxisAlignedDirectionIndex == Direction &&
			FMath::Abs(FVector3f::DotProduct(Local, Card.OBB.AxisX)) <= Card.OBB.Extent.X + 1.0f &&
			FMath::Abs(FVector3f::DotProduct(Local, Card.OBB.AxisY)) <= Card.OBB.Extent.Y + 1.0f &&
			FMath::Abs(FVector3f::DotProduct(Local, Card.OBB.AxisZ)) <= Card.OBB.Extent.Z + 1.0f)
		{
			return true;
		}
	}
	return false;
}

static FString FaceName(int32 Axis, int32 Side)
{
	static const TCHAR* AxisNames[] = {TEXT("X"), TEXT("Y"), TEXT("Z")};
	return FString::Printf(TEXT("%s%s"), Side ? TEXT("+") : TEXT("-"), AxisNames[Axis]);
}

bool FMkCardsFromBothWindingsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace MattekarMeshRepresentation;
	if (!IsRuntimeLumenCardGenerationEnabled())
	{
		AddWarning(TEXT("ac.RuntimeLumenCards is off: the card checks are skipped"));
		return true;
	}

	// A cottage (#4095): a closed 12 x 10 x 6 m shell whose one room has walls 2 cm inside the
	// shell's and a floor on its base, but no ceiling: the roof above is the room's ceiling.
	const FVector3f Min(-600.0f, -500.0f, 0.0f);
	const FVector3f Max(600.0f, 500.0f, 600.0f);
	TArray<FVector3f> Positions;
	TArray<uint32> Indices;
	AddOutwardBox(Min, Max, Positions, Indices);
	TArray<FVector3f> RoomPositions;
	TArray<uint32> RoomIndices;
	AddRoomBox(FVector3f(Min.X + 2.0f, Min.Y + 2.0f, Min.Z + 2.0f), FVector3f(Max.X - 2.0f, Max.Y - 2.0f, Max.Z),
		/*bCeiling*/ false, RoomPositions, RoomIndices);

	FRuntimeMeshGeometry Cottage;
	Cottage.Positions = Positions;
	Cottage.Indices = Indices;
	Cottage.bCardsFromBothWindings = true;
	Cottage.RoomPositions = RoomPositions;
	Cottage.RoomIndices = RoomIndices;
	FCardRepresentationData Cards;
	if (!TestTrue(TEXT("The cottage's cards build"), GenerateStaticMeshCards(Cottage, Cards).bGenerated))
	{
		return false;
	}
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			TestTrue(FString::Printf(TEXT("The %s face has cards from the street"), *FaceName(Axis, Side)),
				FaceCoverage(Cards, Min, Max, Axis, Side, /*bFromInside*/ false) >= 0.99f);
		}
	}
	TestTrue(TEXT("The roof the room sees has cards from the room"),
		FaceCoverage(Cards, Min, Max, 2, 1, /*bFromInside*/ true) >= 0.99f);
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			TestTrue(FString::Printf(TEXT("The %s wall, behind the room's own wall, has no room cards"), *FaceName(Axis, Side)),
				FaceCoverage(Cards, Min, Max, Axis, Side, /*bFromInside*/ true) <= 0.1f);
		}
	}
	TestTrue(TEXT("The base, under the room's floor, has no room cards"),
		FaceCoverage(Cards, Min, Max, 2, 0, /*bFromInside*/ true) <= 0.1f);

	// No rooms: the shell's inside is sealed and seen by no one.
	FRuntimeMeshGeometry Sealed = Cottage;
	Sealed.RoomPositions = TConstArrayView<FVector3f>();
	Sealed.RoomIndices = TConstArrayView<uint32>();
	FCardRepresentationData SealedCards;
	if (TestTrue(TEXT("The sealed shell's cards build"), GenerateStaticMeshCards(Sealed, SealedCards).bGenerated))
	{
		TestTrue(TEXT("A sealed shell keeps its street cards"),
			FaceCoverage(SealedCards, Min, Max, 1, 1, /*bFromInside*/ false) >= 0.99f);
		TestTrue(TEXT("A sealed shell has no room cards"),
			FaceCoverage(SealedCards, Min, Max, 2, 1, /*bFromInside*/ true) <= 0.1f);
	}

	// Rooms that could not be read: the whole room side is carded rather than guessed away.
	FRuntimeMeshGeometry Unknown = Sealed;
	Unknown.bCardWholeRoomSide = true;
	FCardRepresentationData UnknownCards;
	if (TestTrue(TEXT("The unknown-rooms shell's cards build"), GenerateStaticMeshCards(Unknown, UnknownCards).bGenerated))
	{
		TestTrue(TEXT("Unknown rooms keep the room side of a wall"),
			FaceCoverage(UnknownCards, Min, Max, 1, 1, /*bFromInside*/ true) >= 0.99f);
	}
	TestNotEqual(TEXT("Carding the whole room side keys a different entry"),
		ComputeMeshRepresentationHash(Unknown, 1.0f), ComputeMeshRepresentationHash(Sealed, 1.0f));

	// A freestanding wall (a town wall, an arch): no rooms, and open air on both sides.
	const TArray<FVector3f> WallPositions = {
		FVector3f(0.0f, -500.0f, 0.0f), FVector3f(0.0f, 500.0f, 0.0f),
		FVector3f(0.0f, 500.0f, 400.0f), FVector3f(0.0f, -500.0f, 400.0f)};
	TArray<uint32> WallIndices = {0, 1, 2, 0, 2, 3};
	if (FVector3f::CrossProduct(WallPositions[1] - WallPositions[2], WallPositions[0] - WallPositions[2]).X < 0.0f)
	{
		WallIndices = {0, 2, 1, 0, 3, 2};
	}
	FRuntimeMeshGeometry Wall;
	Wall.Positions = WallPositions;
	Wall.Indices = WallIndices;
	Wall.bCardsFromBothWindings = true;
	FCardRepresentationData WallCards;
	if (TestTrue(TEXT("The wall's cards build"), GenerateStaticMeshCards(Wall, WallCards).bGenerated))
	{
		const FVector3f Centre(0.0f, 0.0f, 200.0f);
		TestTrue(TEXT("The wall has a card on its front"), HasCardAt(WallCards, 1, Centre));
		TestTrue(TEXT("Open air sees the wall's back, so it has a card too"), HasCardAt(WallCards, 0, Centre));
	}

	// One winding only: the street faces are carded, the room-seen roof is not.
	FRuntimeMeshGeometry OneSided = Cottage;
	OneSided.bCardsFromBothWindings = false;
	FCardRepresentationData OneSidedCards;
	if (TestTrue(TEXT("The one-sided cards build"), GenerateStaticMeshCards(OneSided, OneSidedCards).bGenerated))
	{
		TestTrue(TEXT("One winding cards the street face"),
			FaceCoverage(OneSidedCards, Min, Max, 1, 1, /*bFromInside*/ false) >= 0.99f);
		TestTrue(TEXT("One winding leaves the room face uncarded"),
			FaceCoverage(OneSidedCards, Min, Max, 2, 1, /*bFromInside*/ true) <= 0.1f);
	}

	// Both windings and the rooms are build inputs: each keys a different entry.
	TestNotEqual(TEXT("Both windings key a different entry"),
		ComputeMeshRepresentationHash(Cottage, 1.0f), ComputeMeshRepresentationHash(OneSided, 1.0f));
	TestNotEqual(TEXT("The rooms key a different entry"),
		ComputeMeshRepresentationHash(Cottage, 1.0f), ComputeMeshRepresentationHash(Sealed, 1.0f));
	return true;
}

#endif
