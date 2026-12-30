#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarMeshRepresentation.h"

#include "DistanceFieldAtlas.h"
#include "HAL/IConsoleManager.h"
#include "Math/Quat.h"
#include "Math/Rotator.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMkBrickTrianglesTest,
	"Mattekar.MeshRepresentation.DirectTrianglesMatchEmbree",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A closed slab as terrain builds it: a hilly 8 x 8 sheet with one cell cut out, walls down its rims and a flat bottom.
static void BuildHillySlab(TArray<FVector3f>& Positions, TArray<uint32>& Indices)
{
	constexpr int32 Cells = 8;
	constexpr float CellCm = 600.0f;
	constexpr float BottomCm = -900.0f;
	auto Top = [](int32 X, int32 Y)
	{
		return FVector3f(X * CellCm, Y * CellCm, 260.0f * FMath::Sin(X * 1.3f) * FMath::Cos(Y * 0.9f));
	};
	auto Bottom = [](int32 X, int32 Y) { return FVector3f(X * CellCm, Y * CellCm, BottomCm); };
	auto IsOpen = [](int32 X, int32 Y) { return X < 0 || Y < 0 || X >= Cells || Y >= Cells || (X == 3 && Y == 4); };
	// The corners run so that the front, (V1-V2)x(V0-V2), faces the way Front points.
	auto AddTriangle = [&](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& Front)
	{
		const bool bFront = FVector3f::DotProduct(FVector3f::CrossProduct(B - C, A - C), Front) > 0.0f;
		const uint32 Base = Positions.Num();
		Positions.Append({A, B, C});
		Indices.Append(bFront ? TArray<uint32>{Base, Base + 1, Base + 2} : TArray<uint32>{Base, Base + 2, Base + 1});
	};
	auto AddWall = [&](int32 X0, int32 Y0, int32 X1, int32 Y1, const FVector3f& Front)
	{
		AddTriangle(Top(X0, Y0), Top(X1, Y1), Bottom(X1, Y1), Front);
		AddTriangle(Top(X0, Y0), Bottom(X1, Y1), Bottom(X0, Y0), Front);
	};
	for (int32 X = 0; X < Cells; ++X)
	{
		for (int32 Y = 0; Y < Cells; ++Y)
		{
			if (IsOpen(X, Y))
			{
				continue;
			}
			AddTriangle(Top(X, Y), Top(X + 1, Y), Top(X + 1, Y + 1), FVector3f::UpVector);
			AddTriangle(Top(X, Y), Top(X + 1, Y + 1), Top(X, Y + 1), FVector3f::UpVector);
			if (IsOpen(X - 1, Y)) { AddWall(X, Y, X, Y + 1, FVector3f(-1.0f, 0.0f, 0.0f)); }
			if (IsOpen(X + 1, Y)) { AddWall(X + 1, Y, X + 1, Y + 1, FVector3f(1.0f, 0.0f, 0.0f)); }
			if (IsOpen(X, Y - 1)) { AddWall(X, Y, X + 1, Y, FVector3f(0.0f, -1.0f, 0.0f)); }
			if (IsOpen(X, Y + 1)) { AddWall(X, Y + 1, X + 1, Y + 1, FVector3f(0.0f, 1.0f, 0.0f)); }
		}
	}
	AddTriangle(Bottom(0, 0), Bottom(Cells, 0), Bottom(Cells, Cells), FVector3f::DownVector);
	AddTriangle(Bottom(0, 0), Bottom(Cells, Cells), Bottom(0, Cells), FVector3f::DownVector);
}

// Builds the slab's field both ways and compares every voxel.
static void CompareWithEmbree(FAutomationTestBase& Test, IConsoleVariable& DirectTriangles, int32 DirectLimit,
	const TCHAR* Name, const FRotator3f& Rotation)
{
	using namespace MattekarMeshRepresentation;
	TArray<FVector3f> Positions;
	TArray<uint32> Indices;
	BuildHillySlab(Positions, Indices);
	const FQuat4f Turn = Rotation.Quaternion();
	for (FVector3f& Position : Positions)
	{
		Position = Turn.RotateVector(Position);
	}
	FRuntimeMeshGeometry Slab;
	Slab.Positions = Positions;
	Slab.Indices = Indices;
	constexpr float ResolutionScale = 0.1f;
	DirectTriangles.SetWithCurrentPriority(DirectLimit);
	FDistanceFieldVolumeData Direct;
	const bool bDirect = GenerateStaticMeshDistanceField(Slab, ResolutionScale, Direct).bGenerated;
	DirectTriangles.SetWithCurrentPriority(0);
	FDistanceFieldVolumeData Embree;
	const bool bEmbree = GenerateStaticMeshDistanceField(Slab, ResolutionScale, Embree).bGenerated;
	if (!Test.TestTrue(FString::Printf(TEXT("%s: both fields build"), Name), bDirect && bEmbree))
	{
		return;
	}

	int64 Inside = 0;
	auto Compare = [&](const TCHAR* Part, const void* DirectData, int64 DirectSize, const void* EmbreeData, int64 EmbreeSize)
	{
		if (!Test.TestEqual(FString::Printf(TEXT("%s, %s: the same bricks are stored"), Name, Part), DirectSize, EmbreeSize) ||
			!Test.TestTrue(FString::Printf(TEXT("%s, %s: there are bricks"), Name, Part), EmbreeSize > 0))
		{
			return;
		}
		const uint8* DirectBytes = static_cast<const uint8*>(DirectData);
		const uint8* EmbreeBytes = static_cast<const uint8*>(EmbreeData);
		int64 Different = 0;
		int64 SignsDifferent = 0;
		for (int64 Index = 0; Index < EmbreeSize; ++Index)
		{
			// Below 128 is inside. The brick table ahead of the voxels must be equal in any case.
			SignsDifferent += (DirectBytes[Index] < 128) != (EmbreeBytes[Index] < 128);
			// A step of rounding is no difference.
			Different += FMath::Abs(static_cast<int32>(DirectBytes[Index]) - static_cast<int32>(EmbreeBytes[Index])) > 1;
			Inside += EmbreeBytes[Index] < 120;
		}
		Test.TestEqual(FString::Printf(TEXT("%s, %s: no voxel changes sides"), Name, Part), SignsDifferent, static_cast<int64>(0));
		Test.TestEqual(FString::Printf(TEXT("%s, %s: no distance differs by more than rounding"), Name, Part), Different, static_cast<int64>(0));
	};
	const int64 StreamedSize = Embree.StreamableMips.GetBulkDataSize();
	Compare(TEXT("Streamed mips"), Direct.StreamableMips.LockReadOnly(), Direct.StreamableMips.GetBulkDataSize(),
		Embree.StreamableMips.LockReadOnly(), StreamedSize);
	Direct.StreamableMips.Unlock();
	Embree.StreamableMips.Unlock();
	Test.TestTrue(FString::Printf(TEXT("%s: the slab has an inside"), Name), Inside > StreamedSize / 100);
	Compare(TEXT("Always loaded mip"), Direct.AlwaysLoadedMip.GetData(), Direct.AlwaysLoadedMip.Num(),
		Embree.AlwaysLoadedMip.GetData(), Embree.AlwaysLoadedMip.Num());
}

bool FMkBrickTrianglesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace MattekarMeshRepresentation;
	if (!IsRuntimeDistanceFieldGenerationEnabled())
	{
		AddWarning(TEXT("ac.RuntimeDistanceFields is off: the field checks are skipped"));
		return true;
	}
	IConsoleVariable* DirectTriangles = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.MeshRepDirectTriangles"));
	if (!TestNotNull(TEXT("ac.MeshRepDirectTriangles"), DirectTriangles))
	{
		return false;
	}
	const int32 Before = DirectTriangles->GetInt();
	ON_SCOPE_EXIT { DirectTriangles->SetWithCurrentPriority(Before); };

	CompareWithEmbree(*this, *DirectTriangles, Before, TEXT("Turned slab"), FRotator3f(3.0f, 7.0f, 5.0f));
	// The field's volume puts a layer of voxels right on an upright slab's faces and edges.
	CompareWithEmbree(*this, *DirectTriangles, Before, TEXT("Upright slab"), FRotator3f::ZeroRotator);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
