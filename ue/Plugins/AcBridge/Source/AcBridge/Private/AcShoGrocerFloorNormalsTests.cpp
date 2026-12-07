#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcShoSavedFloorTriangles.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoGrocerFloorNormalsTest,
	"Mattekar.Rendering.ShoGrocer.SavedFloorNormals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoGrocerFloorNormalsTest::RunTest(const FString& Parameters)
{
	const FString Names[] = {TEXT("room_03840000"), TEXT("stair_0200030C")};
	constexpr float TreadHeights[] = {40, 80, 120, 159, 160, 200, 240, 280, 320, 360, 400, 439};
	for (const FString& Name : Names)
	{
		const FString Path = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Grocer/SM_") + Name;
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
		if (!TestNotNull(*Path, Mesh))
		{
			return false;
		}
		TestTrue(TEXT("Three or four saved LODs, a room two or more (#5005)"), Mesh->GetNumLODs() >= (Name.StartsWith(TEXT("room_")) ? 2 : 3) && Mesh->GetNumLODs() <= 4);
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
				const FVector3f Face = FVector3f::CrossProduct(C - A, B - A).GetSafeNormal();
				if (Face.Z <= .999f)
				{
					continue;
				}
				bool bWalking = false;
				const auto IsAtHeight = [&](float Height)
				{
					return FMath::Abs(A.Z - Height) < 1.f && FMath::Abs(B.Z - Height) < 1.f && FMath::Abs(C.Z - Height) < 1.f;
				};
				if (Name == TEXT("room_03840000"))
				{
					bWalking = IsAtHeight(440);
				}
				else
				{
					for (float Height : TreadHeights)
					{
						bWalking |= IsAtHeight(Height);
					}
				}
				if (!bWalking)
				{
					continue;
				}
				for (const FVector3f& Normal : Triangle.Normals)
				{
					++WalkingCorners;
					RoundedCorners += Normal.Z < .99f;
				}
			}
			const FString Context = FString::Printf(TEXT("%s LOD%d"), *Name, Level);
			TestTrue(*(Context + TEXT(" contains walking faces")), WalkingCorners > 0);
			TestEqual(*(Context + TEXT(" keeps cap normals out of walking faces")), RoundedCorners, 0);
		}
	}
	return !HasAnyErrors();
}
#endif
