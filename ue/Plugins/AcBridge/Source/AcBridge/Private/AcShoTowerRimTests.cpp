#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoTowerRimTest,
	"Mattekar.Rendering.ShoTower.SavedRimProfiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoTowerRimTest::RunTest(const FString& Parameters)
{
	for (uint32 Shape = 0x03630000; Shape <= 0x03630001; ++Shape)
	{
		const FString Path = FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Tower/SM_room_%08X"), Shape);
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
		if (!TestNotNull(*Path, Mesh))
		{
			return false;
		}
		TestTrue(TEXT("The small rim keeps two to four saved LODs (#5005)"), Mesh->GetNumLODs() >= 2 && Mesh->GetNumLODs() <= 4);
		int32 NearTriangles = 0;
		for (int32 Level = 0; Level < Mesh->GetNumLODs(); ++Level)
		{
			FMeshDescription* Description = Mesh->GetMeshDescription(Level);
			if (!TestNotNull(TEXT("Saved rim has its imported mesh description"), Description))
			{
				return false;
			}
			const FString Context = FString::Printf(TEXT("%08X LOD%d"), Shape, Level);
			if (Level == 0)
			{
				NearTriangles = Description->Triangles().Num();
			}
			TestEqual(*(Context + TEXT(" retains the complete small near profile")), Description->Triangles().Num(), NearTriangles);
			FStaticMeshAttributes Attributes(*Description);
			const TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
			const TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
			int32 SideCorners = 0;
			int32 RoundedCorners = 0;
			for (const FTriangleID Triangle : Description->Triangles().GetElementIDs())
			{
				const TArrayView<const FVertexInstanceID> Instances = Description->GetTriangleVertexInstances(Triangle);
				const FVector3f A = Positions[Description->GetVertexInstanceVertex(Instances[0])];
				const FVector3f B = Positions[Description->GetVertexInstanceVertex(Instances[1])];
				const FVector3f C = Positions[Description->GetVertexInstanceVertex(Instances[2])];
				const FVector3f Cross = FVector3f::CrossProduct(C - A, B - A);
				const FVector3f Face = Cross.GetSafeNormal();
				if (FMath::Abs(Face.Z) >= .15f || Cross.SizeSquared() <= 400.f)
				{
					continue;
				}
				for (const FVertexInstanceID Instance : Instances)
				{
					++SideCorners;
					RoundedCorners += FVector3f::DotProduct(Normals[Instance], Face) < .99f;
				}
			}
			TestTrue(*(Context + TEXT(" contains broad side faces")), SideCorners > 0);
			TestEqual(*(Context + TEXT(" keeps cap and underside normals off the side faces")), RoundedCorners, 0);
		}
	}
	return !HasAnyErrors();
}
#endif
