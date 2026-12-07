#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcShoSavedFloorTriangles.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoTowerFloorNormalsTest,
	"Mattekar.Rendering.ShoTower.SavedFloorNormals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoTowerFloorNormalsTest::RunTest(const FString& Parameters)
{
	for (uint32 Shape = 0x03630006; Shape <= 0x0363000A; ++Shape)
	{
		const FString Path = FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Tower/SM_room_%08X"), Shape);
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
		if (!TestNotNull(*Path, Mesh))
		{
			return false;
		}
		TestTrue(TEXT("The floor retains two to four saved LODs (#5005)"), Mesh->GetNumLODs() >= 2 && Mesh->GetNumLODs() <= 4);
		for (int32 Level = 0; Level < Mesh->GetNumLODs(); ++Level)
		{
			const TArray<AcShoSavedFloor::FFloorTriangle> Triangles = AcShoSavedFloor::LevelTriangles(*Mesh, Level);
			if (!TestTrue(TEXT("A saved level has an imported description or reduced render data"), Triangles.Num() > 0))
			{
				return false;
			}
			int32 WalkingCorners = 0;
			int32 RoundedCorners = 0;
			for (const AcShoSavedFloor::FFloorTriangle& Triangle : Triangles)
			{
				const FVector3f A = Triangle.Corners[0];
				const FVector3f B = Triangle.Corners[1];
				const FVector3f C = Triangle.Corners[2];
				// UE's left-handed face normal. Inspect the 500 cm walking surface,
				// excluding the underside and the intentionally inclined bevel faces.
				const FVector3f Face = FVector3f::CrossProduct(C - A, B - A).GetSafeNormal();
				if (Face.Z <= .999f || FMath::Abs(A.Z - 500.f) > 1.f ||
					FMath::Abs(B.Z - 500.f) > 1.f || FMath::Abs(C.Z - 500.f) > 1.f)
				{
					continue;
				}
				for (const FVector3f& Normal : Triangle.Normals)
				{
					++WalkingCorners;
					RoundedCorners += Normal.Z < .99f;
				}
			}
			const FString Context = FString::Printf(TEXT("%08X LOD%d"), Shape, Level);
			TestTrue(*(Context + TEXT(" contains walking faces")), WalkingCorners > 0);
			TestEqual(*(Context + TEXT(" keeps cap and underside normals out of walking faces")), RoundedCorners, 0);
		}
	}
	return !HasAnyErrors();
}
#endif
