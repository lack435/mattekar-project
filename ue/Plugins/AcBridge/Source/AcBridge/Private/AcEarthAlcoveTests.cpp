#include "AcEarthTunnel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonShellTestPatches.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "UObject/Package.h"

UStaticMesh* MakeEarthAlcoveTestFixture(UMaterialInterface* Material, bool bOpenBack, bool bInternalFace)
{
	FMeshDescription Description;
	FStaticMeshAttributes Attributes(Description);
	Attributes.Register();
	TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
	TVertexInstanceAttributesRef<FVector2f> TextureCoordinates = Attributes.GetVertexInstanceUVs();
	TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
	TextureCoordinates.SetNumChannels(1);
	TArray<FVertexID> Vertices;
	const FVector2f Profile[] = {{-230, 0}, {-266.667f, 210}, {-230.29f, 310}, {-145, 375},
		{145, 375}, {230.29f, 310}, {266.667f, 210}, {230, 0}};
	for (const float Depth : {261.99f, 500.f})
	{
		for (const FVector2f Point : Profile)
		{
			const FVertexID Vertex = Description.CreateVertex();
			Positions[Vertex] = FVector3f(Point.X, Depth, Point.Y);
			Vertices.Add(Vertex);
		}
	}
	const FVertexID Center = Description.CreateVertex();
	Positions[Center] = FVector3f(0, 100, 200);
	Vertices.Add(Center);
	TArray<FPolygonGroupID> Groups;
	const FName Names[] = {TEXT("example_111"), TEXT("example_110"), TEXT("example_112"), TEXT("example_113")};
	UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackage());
	for (const FName Name : Names)
	{
		const FPolygonGroupID Group = Description.CreatePolygonGroup();
		Attributes.GetPolygonGroupMaterialSlotNames()[Group] = Name;
		Groups.Add(Group);
		Mesh->GetStaticMaterials().Add(FStaticMaterial(Material, Name));
	}
	auto Triangle = [&](int32 First, int32 Second, int32 Third, const FVector3f& Toward, int32 Group)
	{
		if (FVector3f::DotProduct(FVector3f::CrossProduct(Positions[Vertices[Third]] - Positions[Vertices[First]],
			Positions[Vertices[Second]] - Positions[Vertices[First]]), Toward) < 0)
		{
			Swap(Second, Third);
		}
		TArray<FVertexInstanceID> Corners;
		for (const int32 Index : {First, Second, Third})
		{
			const FVertexInstanceID Corner = Description.CreateVertexInstance(Vertices[Index]);
			TextureCoordinates.Set(Corner, 0, FVector2f::ZeroVector);
			Colors[Corner] = FVector4f(1, 1, 1, 1);
			Corners.Add(Corner);
		}
		Description.CreateTriangle(Groups[Group], Corners);
	};
	for (int32 Index = 0; Index < (bOpenBack ? 7 : 8); ++Index)
	{
		Triangle(16, Index, (Index + 1) % 8, FVector3f(0, 1, 0), 0);
	}
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const int32 Next = (Index + 1) % 8;
		const FVector2f Middle = (Profile[Index] + Profile[Next]) * .5f;
		const FVector3f Toward(-Middle.X, 0, 170 - Middle.Y);
		Triangle(Index, Index + 8, Next, Toward, Index % 4);
		Triangle(Next, Index + 8, Next + 8, Toward, Index % 4);
	}
	if (bInternalFace) { Triangle(8, 11, 6, FVector3f(0, 1, 0), 0); }
	FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Description);
	FStaticMeshOperations::ComputeTangentsAndNormals(Description,
		EComputeNTBsFlags::Normals | EComputeNTBsFlags::Tangents | EComputeNTBsFlags::UseMikkTSpace);
	Mesh->bAllowCPUAccess = true;
	UStaticMesh::FBuildMeshDescriptionsParams Parameters;
	Parameters.bFastBuild = true;
	Parameters.bBuildSimpleCollision = false;
	Parameters.bAllowCpuAccess = true;
	Parameters.bMarkPackageDirty = false;
	const TArray<const FMeshDescription*> Descriptions = {&Description};
	return Mesh->BuildFromMeshDescriptions(Descriptions, Parameters) ? Mesh : nullptr;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEarthAlcoveTest, "Mattekar.WorldStream.EarthAlcove",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEarthAlcoveTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : AcEarthTunnel::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("fixture material source"), Cube)) { return false; }
	UMaterialInterface* Original = Cube->GetMaterial(0);
	UStaticMesh* Native = MakeEarthAlcoveTestFixture(Original);
	if (!TestNotNull(TEXT("closed native fixture"), Native)) { return false; }
	const TMap<FName, int32> Slots = {{TEXT("example_111"), 0}, {TEXT("example_110"), 1},
		{TEXT("example_112"), 2}, {TEXT("example_113"), 3}};
	FAcEnvCell Cell;
	Cell.Surfaces = {0x08000247, 0x08000248, 0x08000246, 0x08000245, 0x08000034};
	Cell.AcPos = FVector(17, -23, 4);
	Cell.AcRot = FQuat(FVector::UpVector, FMath::DegreesToRadians(45.0));
	FAcEnvCellPortal Portal;
	Portal.bEarthOpening = Portal.bHasBounds = true;
	Portal.OtherCell = 1;
	Portal.Min = FVector(-2.66667, -5, 0);
	Portal.Max = FVector(2.66667, -5, 3.75);
	Cell.Portals.Add(Portal);
	FAcEnvCell Room;
	Room.Surfaces = {0x08000373, 0x08000374};
	Room.AcPos = Cell.AcPos + Cell.AcRot.RotateVector(FVector(0, -10, 0));
	Room.AcRot = Cell.AcRot;
	Portal.Min.Y = Portal.Max.Y = 5;
	Portal.OtherCell = 0;
	Room.Portals.Add(Portal);
	Cell.Patches = MakeDungeonTestPatches(*Native);
	auto FindAlcove = [&Cell, &Room](uint16 Index) -> const FAcEnvCell* { return Index == 0 ? &Cell : &Room; };
	TestTrue(TEXT("install patches recognize the complete closed earth boundary"), AcEarthTunnel::HasEarthAlcoveBoundary(Room, Room.Portals[0], FindAlcove));
	Cell.Patches = MakeDungeonTestPatches(*MakeEarthAlcoveTestFixture(Original, true));
	TestFalse(TEXT("install patches reject an incomplete cap"), AcEarthTunnel::HasEarthAlcoveBoundary(Room, Room.Portals[0], FindAlcove));
	Cell.Patches = MakeDungeonTestPatches(*Native);
	auto FindCell = [&Room](uint16 Index) -> const FAcEnvCell* { return Index == 1 ? &Room : nullptr; };
	auto SpawnShell = [&](UStaticMesh* Mesh)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell);
		Shell->SetStaticMesh(Mesh);
		Shell->ComponentTags.Add(TEXT("MattekarDungeonShell"));
		Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shell->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Shell->RegisterComponent();
		return Shell;
	};
	UStaticMeshComponent* Shell = SpawnShell(Native);
	TestTrue(TEXT("existing opening and actual finishes prefetch the set"), AcEarthTunnel::IsStyled(Cell));
	if (!TestTrue(TEXT("rotated closed geometry attaches without a new sidecar part"), AcEarthTunnel::Attach(*Shell, Cell, Slots, FindCell)))
	{
		return false;
	}
	UAcHoltburgPresentationComponent* Owner = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("shared architecture owner"), Owner)) { return false; }
	TestEqual(TEXT("one closed body and one shared collar"), Owner->Additions.Num(), 2);
	Owner->Present(true);
	TestTrue(TEXT("closed body selected"), Owner->Additions[0]->ComponentHasTag(TEXT("MattekarEarthAlcove")));
	TestEqual(TEXT("only the existing open mouth receives stone"), Owner->Additions[1]->GetRelativeLocation().Y, 500.0);
	TestFalse(TEXT("native GI hands over"), Shell->bAffectDynamicIndirectLighting);
	for (const UStaticMeshComponent* Addition : Owner->Additions)
	{
		TestEqual(TEXT("native collision stays authoritative"), Addition->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestTrue(TEXT("shared ambient and back-face shadows"), Addition->LightingChannels.bChannel1 && Addition->bCastShadowAsTwoSided);
	}
	Owner->Present(false);
	TestTrue(TEXT("Classic restores original drawing"), Shell->GetMaterial(0) == Original && Shell->GetMaterial(3) == Original);
	TestTrue(TEXT("Classic restores original GI"), Shell->bAffectDynamicIndirectLighting);
	TestEqual(TEXT("camera blocking is retained"), Shell->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	auto Rejected = [&](const TCHAR* Label, UStaticMesh* Mesh)
	{
		UStaticMeshComponent* Candidate = SpawnShell(Mesh);
		TestFalse(Label, AcEarthTunnel::Attach(*Candidate, Cell, Slots, FindCell));
		TestTrue(TEXT("rejection retains native drawing"), Candidate->GetMaterial(0) == Original);
		TestNull(TEXT("rejection creates no partial owner"), Candidate->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	};
	Rejected(TEXT("same bounds with an incomplete cap stay native"), MakeEarthAlcoveTestFixture(Original, true));
	Rejected(TEXT("internal triangles using only boundary vertices stay native"), MakeEarthAlcoveTestFixture(Original, false, true));
	Native->bAllowCPUAccess = false;
	Rejected(TEXT("no unsafe read of unavailable source geometry"), Native);
	Native->bAllowCPUAccess = true;
	Cell.Surfaces[0] = 0x08000111;
	Rejected(TEXT("native slot-name example is not a finish selector"), Native);
	Cell.Surfaces[0] = 0x08000247;
	Room.Surfaces.Add(0x08000539);
	Rejected(TEXT("a corridor is not the plaster/slate family"), Native);
	Room.Surfaces.Pop();
	Room.Portals[0].Max.X += .3;
	Rejected(TEXT("reciprocal opening must match"), Native);
	return true;
}
#endif
