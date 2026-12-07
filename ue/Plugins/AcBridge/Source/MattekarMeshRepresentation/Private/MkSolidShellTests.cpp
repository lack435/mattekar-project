#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarMeshRepresentation.h"

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMkSolidShellArraysTest,
	"Mattekar.MeshRepresentation.SolidShell.Arrays",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMkSolidShellArraysTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace MattekarMeshRepresentation;
	// One sheet triangle in the XY plane becomes one closed slab: six vertices, eight faces,
	// every face wound outward by the engine's (V1-V2)x(V0-V2) convention, the sheet kept in
	// place and the thickness behind it (this winding's front normal is -Z).
	const TArray<FVector3f> Positions = {
		FVector3f(0.0f, 0.0f, 0.0f), FVector3f(100.0f, 0.0f, 0.0f), FVector3f(0.0f, 100.0f, 0.0f) };
	const TArray<uint32> Indices = { 0, 1, 2 };
	TArray<FVector3f> ShellPositions;
	TArray<uint32> ShellIndices;
	BuildSolidShellArrays(Positions, Indices, 30.0f, /*bCentred*/ false, ShellPositions, ShellIndices);
	TestEqual(TEXT("Six slab vertices"), ShellPositions.Num(), 6);
	TestEqual(TEXT("Eight slab faces"), ShellIndices.Num(), 24);
	if (ShellPositions.Num() != 6 || ShellIndices.Num() != 24)
	{
		return false;
	}
	float MinZ = ShellPositions[0].Z, MaxZ = ShellPositions[0].Z;
	FVector3f SlabCentroid = FVector3f::ZeroVector;
	for (const FVector3f& P : ShellPositions)
	{
		MinZ = FMath::Min(MinZ, P.Z);
		MaxZ = FMath::Max(MaxZ, P.Z);
		SlabCentroid += P / 6.0f;
	}
	TestTrue(TEXT("The thickness lies behind the face"), FMath::IsNearlyEqual(MaxZ, 30.0f, 0.01f));
	TestTrue(TEXT("The sheet itself stays in place"), FMath::IsNearlyEqual(MinZ, 0.0f, 0.01f));
	for (int32 Face = 0; Face < 8; ++Face)
	{
		const FVector3f& V0 = ShellPositions[ShellIndices[Face * 3 + 0]];
		const FVector3f& V1 = ShellPositions[ShellIndices[Face * 3 + 1]];
		const FVector3f& V2 = ShellPositions[ShellIndices[Face * 3 + 2]];
		const FVector3f Normal = FVector3f::CrossProduct(V1 - V2, V0 - V2);
		const FVector3f Center = (V0 + V1 + V2) / 3.0f;
		TestTrue(FString::Printf(TEXT("Face %d is wound outward"), Face),
			FVector3f::DotProduct(Normal, Center - SlabCentroid) > 0.0f);
		TestTrue(FString::Printf(TEXT("Face %d is not degenerate"), Face),
			Normal.SizeSquared() > SMALL_NUMBER);
	}
	// Corrected ACSM floor winding faces +Z into the room; its slab must stay below the floor.
	const TArray<uint32> FloorIndices = { 0, 2, 1 };
	BuildSolidShellArrays(Positions, FloorIndices, 30.0f, false, ShellPositions, ShellIndices);
	for (const FVector3f& P : ShellPositions)
	{
		TestTrue(TEXT("Room-facing floor never extrudes into occupied space"), P.Z <= 0.0f);
		TestTrue(TEXT("Floor slab stays within its thickness"), P.Z >= -30.0f);
	}
	// A centred slab splits the thickness across the face.
	BuildSolidShellArrays(Positions, Indices, 30.0f, /*bCentred*/ true, ShellPositions, ShellIndices);
	MinZ = ShellPositions[0].Z; MaxZ = ShellPositions[0].Z;
	for (const FVector3f& P : ShellPositions)
	{
		MinZ = FMath::Min(MinZ, P.Z);
		MaxZ = FMath::Max(MaxZ, P.Z);
	}
	TestTrue(TEXT("Centred: half the thickness in front"), FMath::IsNearlyEqual(MinZ, -15.0f, 0.01f));
	TestTrue(TEXT("Centred: half the thickness behind"), FMath::IsNearlyEqual(MaxZ, 15.0f, 0.01f));
	// A degenerate sheet triangle emits no slab; a mixed sheet keeps only its real triangles.
	const TArray<uint32> Degenerate = { 0, 0, 1 };
	BuildSolidShellArrays(Positions, Degenerate, 30.0f, false, ShellPositions, ShellIndices);
	TestEqual(TEXT("Degenerate triangle emits nothing"), ShellIndices.Num(), 0);
	const TArray<uint32> Mixed = { 0, 0, 1, 0, 1, 2 };
	BuildSolidShellArrays(Positions, Mixed, 30.0f, false, ShellPositions, ShellIndices);
	TestEqual(TEXT("Mixed sheet keeps one slab"), ShellIndices.Num(), 24);
	// The solid shell is a build input: it keys a different cache entry only when set.
	FRuntimeMeshGeometry Thin;
	Thin.Positions = Positions;
	Thin.Indices = Indices;
	Thin.bGenerateAsIfTwoSided = true;
	FRuntimeMeshGeometry Explicit = Thin;
	Explicit.SolidShellCm = 0.0f;
	FRuntimeMeshGeometry Solid = Thin;
	Solid.SolidShellCm = 30.0f;
	TestEqual(TEXT("An explicit zero shell hashes like the default"),
		ComputeMeshRepresentationHash(Explicit, 1.0f), ComputeMeshRepresentationHash(Thin, 1.0f));
	TestNotEqual(TEXT("A solid shell keys a different entry"),
		ComputeMeshRepresentationHash(Solid, 1.0f), ComputeMeshRepresentationHash(Thin, 1.0f));
	FRuntimeMeshGeometry Centred = Solid;
	Centred.bSolidShellCentred = true;
	TestNotEqual(TEXT("A centred shell keys a different entry from the one-sided shell"),
		ComputeMeshRepresentationHash(Centred, 1.0f), ComputeMeshRepresentationHash(Solid, 1.0f));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
