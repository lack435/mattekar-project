#include "AcRestoredPartRounding.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// A hexagonal prism, 5 cm across the corners and 30 cm long, with smooth sides and no caps -- the
// shape of a retail limb piece -- on one surface; plus a single hard-edged quad on another.
static FAcRuntimeStaticMeshData MakeLimb()
{
	FAcRuntimeStaticMeshData Mesh;
	for (int32 Ring = 0; Ring < 2; ++Ring)
	{
		for (int32 Side = 0; Side < 6; ++Side)
		{
			const float Angle = Side * UE_PI / 3.0f;
			const FVector3f Radial(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f);
			Mesh.Vertices.Add({Radial * 5.0f + FVector3f(0.0f, 0.0f, Ring * 30.0f), Radial, FVector2f(Side / 6.0f, Ring)});
		}
	}
	for (int32 Side = 0; Side < 6; ++Side)
	{
		const uint32 A = Side, B = (Side + 1) % 6, C = 6 + (Side + 1) % 6, D = 6 + Side;
		Mesh.Indices.Append({A, B, C, A, C, D});
	}
	Mesh.Sections.Add({0x08000001, 0, 36});
	// A flat plate: its two triangles share an edge but not normals with anything curved.
	const int32 Base = Mesh.Vertices.Num();
	for (const FVector3f& Corner : {FVector3f(10, 0, 0), FVector3f(20, 0, 0), FVector3f(20, 10, 0), FVector3f(10, 10, 0)})
	{
		Mesh.Vertices.Add({Corner, FVector3f(0, 0, 1), FVector2f(Corner.X, Corner.Y)});
	}
	Mesh.Indices.Append({uint32(Base), uint32(Base + 1), uint32(Base + 2), uint32(Base), uint32(Base + 2), uint32(Base + 3)});
	Mesh.Sections.Add({0x08000002, 36, 6});
	return Mesh;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcRestoredPartRoundingTest,
	"AcBridge.Characters.RestoredPartRounding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRestoredPartRoundingTest::RunTest(const FString&)
{
	TestEqual(TEXT("a light piece rounds at level 4"), AcRestoredPartRounding::LevelFor(14), 4);
	TestEqual(TEXT("a heavier piece rounds less"), AcRestoredPartRounding::LevelFor(240), 2);
	TestEqual(TEXT("a piece over a quarter of the budget is not rounded"), AcRestoredPartRounding::LevelFor(301), 1);

	const FAcRuntimeStaticMeshData Limb = MakeLimb();
	FAcRuntimeStaticMeshData Rounded;
	AcRestoredPartRounding::Round(Limb, 4, Rounded);
	TestEqual(TEXT("level 4 makes 16 triangles of each"), Rounded.Indices.Num(), Limb.Indices.Num() * 16);
	TestTrue(TEXT("grid corners are welded"), Rounded.Vertices.Num() < Rounded.Indices.Num() / 3);
	TestEqual(TEXT("surfaces are kept, in order"), Rounded.Sections.Num(), 2);
	TestEqual(TEXT("first surface"), Rounded.Sections[0].SurfaceId, 0x08000001u);
	TestEqual(TEXT("the limb's section covers its triangles"), Rounded.Sections[0].IndexCount, 36u * 16u);

	// The hexagon's flats bow out toward a circle (a flat's middle sits at 5 cos 30 = 4.33 cm on
	// the source) while the corners sink: the silhouette stays near the source radius instead of
	// ballooning.
	float MaxRadius = 0.0f;
	float FlatMiddleRadius = 0.0f;
	bool bPlateFlat = true;
	for (uint32 Index = 0; Index < Rounded.Sections[0].IndexCount; ++Index)
	{
		const FVector3f& P = Rounded.Vertices[Rounded.Indices[Index]].Position;
		const float Radius = FVector2f(P.X, P.Y).Size();
		MaxRadius = FMath::Max(MaxRadius, Radius);
		const float Azimuth = FMath::RadiansToDegrees(FMath::Atan2(P.Y, P.X));
		if (FMath::Abs(Azimuth - 30.0f) < 4.0f && P.Z > 10.0f && P.Z < 20.0f)
		{
			FlatMiddleRadius = FMath::Max(FlatMiddleRadius, Radius);
		}
	}
	for (uint32 Index = Rounded.Sections[1].FirstIndex; Index < Rounded.Sections[1].FirstIndex + Rounded.Sections[1].IndexCount; ++Index)
	{
		bPlateFlat &= FMath::IsNearlyZero(Rounded.Vertices[Rounded.Indices[Index]].Position.Z, 1.0e-4f);
	}
	TestTrue(TEXT("a flat bows outward"), FlatMiddleRadius > 5.0f * FMath::Cos(UE_PI / 6.0f) + 0.1f);
	TestTrue(TEXT("the limb keeps its size"), MaxRadius > 4.5f && MaxRadius < 5.5f);
	TestTrue(TEXT("a hard-edged plate stays flat"), bPlateFlat);

	FAcRuntimeStaticMeshData Again;
	AcRestoredPartRounding::Round(Limb, 4, Again);
	TestTrue(TEXT("rounding is deterministic"), Again.Indices == Rounded.Indices && Again.Vertices.Num() == Rounded.Vertices.Num());
	return true;
}

#endif
