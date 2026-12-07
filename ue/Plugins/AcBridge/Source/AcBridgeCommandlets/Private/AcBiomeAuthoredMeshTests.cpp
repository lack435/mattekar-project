#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeAuthoredRockFacesTest,
	"Mattekar.Biome.AuthoredRockOutwardFaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeAuthoredRockFacesTest::RunTest(const FString& Parameters)
{
	// Exercise the generated asset, not just the source payload: the importer used
	// to reverse outward Blender faces a second time after reflecting coordinates.
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMossRock.SM_ForestMossRock"));
	if (!TestNotNull(TEXT("Imported rock exists"), Mesh)) { return false; }
	FMeshDescription* Description = Mesh->GetMeshDescription(0);
	if (!TestNotNull(TEXT("Imported rock retains its source mesh"), Description)) { return false; }
	FStaticMeshAttributes Attributes(*Description);
	const auto Positions = Attributes.GetVertexPositions();
	const auto Normals = Attributes.GetVertexInstanceNormals();
	if (!TestTrue(TEXT("Rock has vertices and faces"),
		Description->Vertices().Num() > 0 && Description->Triangles().Num() > 0)) { return false; }
	FVector3f Center = FVector3f::ZeroVector;
	for (const FVertexID Vertex : Description->Vertices().GetElementIDs())
	{
		Center += Positions[Vertex];
	}
	Center /= static_cast<float>(Description->Vertices().Num());
	int32 InwardFaces = 0;
	int32 InwardNormals = 0;
	for (const FTriangleID Triangle : Description->Triangles().GetElementIDs())
	{
		const auto Instances = Description->GetTriangleVertexInstances(Triangle);
		const FVector3f A = Positions[Description->GetVertexInstanceVertex(Instances[0])];
		const FVector3f B = Positions[Description->GetVertexInstanceVertex(Instances[1])];
		const FVector3f C = Positions[Description->GetVertexInstanceVertex(Instances[2])];
		const FVector3f Outward = (A + B + C) / 3.0f - Center;
		// StaticMeshOperations uses this reversed cross in UE's left-handed frame.
		const FVector3f FaceNormal = FVector3f::CrossProduct(C - A, B - A);
		InwardFaces += FVector3f::DotProduct(FaceNormal, Outward) <= 0.0f;
		for (const FVertexInstanceID Instance : Instances)
		{
			InwardNormals += FVector3f::DotProduct(Normals[Instance], Outward) <= 0.0f;
		}
	}
	TestEqual(TEXT("Every face of the convex fieldstone points outward"), InwardFaces, 0);
	TestEqual(TEXT("Imported shading normals point outward"), InwardNormals, 0);
	UMaterialInterface* Material = Mesh->GetMaterial(0);
	if (TestNotNull(TEXT("Rock has a material"), Material))
	{
		TestFalse(TEXT("Two-sided rendering does not conceal reversed faces"), Material->IsTwoSided());
	}
	return true;
}

#endif
