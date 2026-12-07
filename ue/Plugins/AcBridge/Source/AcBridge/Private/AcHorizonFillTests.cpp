#include "AcHorizonFill.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHorizonFillRingTest,
	"Mattekar.Weather.HorizonFill.RingFacesView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHorizonFillRingTest::RunTest(const FString&)
{
	// #4730: the ring stands around the view at its radius, every triangle facing it. UE's front face is where
	// (B - A) x (C - A) points away from the viewer (the far terrain's ground test holds the same rule), so for a
	// viewer at the centre it points outward; then the ring draws under a one-sided material too.
	TArray<FVector> Verts;
	TArray<int32> Tris;
	TArray<FVector> Normals;
	constexpr double RadiusCm = 470000.0;
	UAcHorizonFill::BuildRing(RadiusCm, Verts, Tris, Normals);
	if (!TestTrue(TEXT("the ring has triangles"), Tris.Num() >= 3 && Tris.Num() % 3 == 0))
	{
		return false;
	}
	int32 FacingAway = 0;
	for (int32 Index = 0; Index < Tris.Num(); Index += 3)
	{
		const FVector& A = Verts[Tris[Index]];
		const FVector& B = Verts[Tris[Index + 1]];
		const FVector& C = Verts[Tris[Index + 2]];
		const FVector Centroid = (A + B + C) / 3.0;
		const FVector Outward(Centroid.X, Centroid.Y, 0.0);
		if (FVector::DotProduct(FVector::CrossProduct(B - A, C - A), Outward) <= 0.0)
		{
			++FacingAway;
		}
	}
	TestEqual(TEXT("every triangle faces the view at the centre"), FacingAway, 0);
	TestTrue(TEXT("the normals point at the view"), FVector::DotProduct(Normals[0], Verts[0]) < 0.0);
	// The radius is in the vertices: a unit ring scaled up by the component never drew.
	TestEqual(TEXT("the ring stands at its radius"), FVector2D(Verts[0]).Size(), RadiusCm, 1.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
