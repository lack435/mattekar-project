#include "AcEarthCrossing.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonShellTestPatches.h"
#include "AcEarthTunnel.h"
#include "AcMossDungeon.h"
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

static UStaticMesh* CrossingFixture(int32 Part, UMaterialInterface& Material, bool bMissingFace = false, bool bExtraFace = false)
{
	TArray<FVector3f> Points;
	TArray<FIntVector> Triangles;
	if (Part == 0)
	{
		for (const FVector2f& Level : TArray<FVector2f>{{230, 0}, {266.667f, 210}, {230.286f, 310}, {145, 375}})
		{
			const float Side = 433.5f;
			const float Width = Level.X;
			for (const FVector2f& Point : TArray<FVector2f>{{Side, Width}, {Width, Side}, {-Width, Side}, {-Side, Width},
				{-Side, -Width}, {-Width, -Side}, {Width, -Side}, {Side, -Width}})
			{
				Points.Emplace(Point.X, Point.Y, Level.Y);
			}
		}
		for (int32 Level = 0; Level < 3; ++Level)
		{
			for (int32 Corner = 0; Corner < 8; Corner += 2)
			{
				const int32 First = Level * 8 + Corner;
				Triangles.Add(FIntVector(First, First + 1, First + 8));
				Triangles.Add(FIntVector(First + 1, First + 9, First + 8));
			}
		}
		for (const int32 Offset : {0, 24})
		{
			for (int32 Index = 1; Index < 7; ++Index) { Triangles.Add(FIntVector(Offset, Offset + Index, Offset + Index + 1)); }
		}
	}
	else
	{
		for (const float Y : {433.5f, 500.f})
		{
			for (const FVector2f& Point : TArray<FVector2f>{{-230, 0}, {-266.667f, 210}, {-230.286f, 310}, {-145, 375},
				{145, 375}, {230.286f, 310}, {266.667f, 210}, {230, 0}})
			{
				FVector3f Position(Point.X, Y, Point.Y);
				for (int32 Quarter = 0; Quarter < Part - 1; ++Quarter) { Position = FVector3f(-Position.Y, Position.X, Position.Z); }
				Points.Add(Position);
			}
		}
		for (int32 Index = 0; Index < 8; ++Index)
		{
			const int32 Next = (Index + 1) % 8;
			Triangles.Add(FIntVector(Index, Next, Index + 8));
			Triangles.Add(FIntVector(Next, Next + 8, Index + 8));
		}
	}
	if (bMissingFace) { Triangles.RemoveAt(0); }
	if (bExtraFace) { Triangles.Add(FIntVector(0, 1, 2)); }
	FMeshDescription Description;
	FStaticMeshAttributes Attributes(Description);
	Attributes.Register();
	TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
	TVertexInstanceAttributesRef<FVector2f> Coordinates = Attributes.GetVertexInstanceUVs();
	Coordinates.SetNumChannels(1);
	TArray<FVertexID> Vertices;
	for (const FVector3f& Point : Points)
	{
		const FVertexID Vertex = Description.CreateVertex();
		Positions[Vertex] = Point;
		Vertices.Add(Vertex);
	}
	UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackage());
	TArray<FPolygonGroupID> Groups;
	const int32 MaterialCount = 4;
	for (int32 Index = 0; Index < MaterialCount; ++Index)
	{
		const FName Name(*FString::Printf(TEXT("example_%d"), Index));
		const FPolygonGroupID Group = Description.CreatePolygonGroup();
		Attributes.GetPolygonGroupMaterialSlotNames()[Group] = Name;
		Groups.Add(Group);
		Mesh->GetStaticMaterials().Add(FStaticMaterial(&Material, Name));
	}
	for (int32 Index = 0; Index < Triangles.Num(); ++Index)
	{
		const FIntVector& Triangle = Triangles[Index];
		TArray<FVertexInstanceID> Corners;
		for (const int32 Vertex : {Triangle.X, Triangle.Y, Triangle.Z})
		{
			const FVertexInstanceID Corner = Description.CreateVertexInstance(Vertices[Vertex]);
			Coordinates.Set(Corner, 0, FVector2f::ZeroVector);
			Corners.Add(Corner);
		}
		Description.CreateTriangle(Groups[Index % Groups.Num()], Corners);
	}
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEarthCrossingTest, "Mattekar.WorldStream.EarthCrossing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEarthCrossingTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : AcEarthTunnel::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Cube || !Cube->GetMaterial(0)) { return false; }
	UMaterialInterface& Original = *Cube->GetMaterial(0);
	FAcEnvCell Chamber;
	Chamber.Surfaces = {0x08000245, 0x08000246, 0x08000247, 0x08000248};
	Chamber.AcPos = FVector(17, -23, 4);
	Chamber.AcRot = FQuat(FVector::UpVector, FMath::DegreesToRadians(45.0));
	TArray<FAcEnvCell> Mouths;
	TArray<FAcEnvCell> Rooms;
	Mouths.SetNum(4);
	Rooms.SetNum(4);
	for (int32 Quarter = 0; Quarter < 4; ++Quarter)
	{
		FAcEnvCell& Mouth = Mouths[Quarter];
		FAcEnvCell& Room = Rooms[Quarter];
		Mouth.Surfaces = Chamber.Surfaces;
		Mouth.AcPos = Chamber.AcPos;
		Mouth.AcRot = Chamber.AcRot;
		FVector Offset(0, -10, 0);
		for (int32 Turn = 0; Turn < Quarter; ++Turn) { Offset = FVector(Offset.Y, -Offset.X, Offset.Z); }
		Room.Surfaces = {0x08000373, 0x08000374};
		Room.AcPos = Chamber.AcPos + Chamber.AcRot.RotateVector(Offset);
		Room.AcRot = Chamber.AcRot * FQuat(FVector::UpVector, FMath::DegreesToRadians(Quarter * -90.0));
		const FVector Half = Quarter % 2 ? FVector(0, 2.66667, 1.875) : FVector(2.66667, 0, 1.875);
		FAcEnvCellPortal Portal;
		Portal.bEarthOpening = Portal.bHasBounds = true;
		Portal.OtherCell = Quarter + 1;
		const FVector Inner = Offset * .4335 + FVector(0, 0, 1.875);
		Portal.Min = Inner - Half;
		Portal.Max = Inner + Half;
		Chamber.Portals.Add(Portal);
		Portal.OtherCell = 0;
		Mouth.Portals.Add(Portal);
		const FVector Outer = Offset * .5 + FVector(0, 0, 1.875);
		Portal.Min = Outer - Half;
		Portal.Max = Outer + Half;
		Portal.OtherCell = Quarter + 5;
		Mouth.Portals.Add(Portal);
		Portal.Min = FVector(-2.66667, 5, 0);
		Portal.Max = FVector(2.66667, 5, 3.75);
		Portal.OtherCell = Quarter + 1;
		Portal.EarthOpeningIndex = 2;
		Room.Portals.Add(Portal);
	}
	const TMap<FName, int32> Slots = {{TEXT("example_0"), 0}, {TEXT("example_1"), 1},
		{TEXT("example_2"), 2}, {TEXT("example_3"), 3}};
	auto FindCell = [&Chamber, &Mouths, &Rooms](uint16 Index) -> const FAcEnvCell*
	{
		return Index == 0 ? &Chamber : Index <= 4 ? &Mouths[Index - 1] : Index <= 8 ? &Rooms[Index - 5] : nullptr;
	};
	auto SpawnShell = [&](UStaticMesh& Mesh)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell);
		Shell->SetStaticMesh(&Mesh);
		Shell->ComponentTags.Add(TEXT("MattekarDungeonShell"));
		Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shell->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Shell->RegisterComponent();
		return Shell;
	};
	for (int32 Part = 0; Part < 5; ++Part)
	{
		UStaticMesh* Native = CrossingFixture(Part, Original);
		if (!TestNotNull(TEXT("native crossing fixture"), Native)) { return false; }
		TestEqual(TEXT("geometry recognizes each independent cell"), AcEarthCrossing::Recognize(*Native), Part);
		TestEqual(TEXT("missing boundary stays native"), AcEarthCrossing::Recognize(*CrossingFixture(Part, Original, true)), INDEX_NONE);
		TestEqual(TEXT("extra internal/closing face stays native"), AcEarthCrossing::Recognize(*CrossingFixture(Part, Original, false, true)), INDEX_NONE);
		FAcEnvCell& Cell = Part == 0 ? Chamber : Mouths[Part - 1];
		FAcEnvCell& Room = Rooms[Part == 0 ? 0 : Part - 1];
		UStaticMeshComponent* Shell = SpawnShell(*Native);
		if (!TestTrue(TEXT("actual earth finish and reciprocal plaster mouth attach"), AcEarthTunnel::Attach(*Shell, Cell, Slots, FindCell))) { return false; }
		TestFalse(TEXT("repeat attachment adds nothing"), AcEarthTunnel::Attach(*Shell, Cell, Slots, FindCell));
		UAcHoltburgPresentationComponent* Owner = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("shared presentation owner"), Owner)) { return false; }
		// A plaster mouth: its body, its collar and the doorway's closed variant a door can claim (#4252).
		TestEqual(TEXT("only the mouth owns its boundary"), Owner->Additions.Num(), Part == 0 ? 1 : 3);
		Owner->Present(true);
		if (Part > 0 && Owner->Additions.Num() == 3)
		{
			TestTrue(TEXT("an unclaimed mouth draws its body and collar"), Owner->Additions[0]->IsVisible() &&
				Owner->Additions[1]->IsVisible() && UAcHoltburgPresentationComponent::IsDoorwayOpening(*Owner->Additions[1]));
			TestEqual(TEXT("the closed variant meets the retained wall cut"), Owner->Additions[2]->GetStaticMesh()->GetName(),
				FString(TEXT("SM_NativeMouth")));
			TestFalse(TEXT("the closed variant waits for a door"), Owner->Additions[2]->IsVisible());
			UAcHoltburgPresentationComponent::SetDoorwayClaimed(*Owner->Additions[1], true);
			TestTrue(TEXT("a claimed mouth swaps to the closed variant"), !Owner->Additions[0]->IsVisible() &&
				!Owner->Additions[1]->IsVisible() && Owner->Additions[2]->IsVisible());
			UAcHoltburgPresentationComponent::SetDoorwayClaimed(*Owner->Additions[1], false);
			TestTrue(TEXT("a released mouth draws its collar again"), Owner->Additions[1]->IsVisible() &&
				!Owner->Additions[2]->IsVisible());
		}
		TestFalse(TEXT("replaced native shell relinquishes Lumen"), Shell->bAffectDynamicIndirectLighting);
		TestEqual(TEXT("native camera query remains"), Shell->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
		TestEqual(TEXT("authored geometry ignores pawn simulation"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native drawing and GI"), Shell->GetMaterial(0) == &Original && Shell->bAffectDynamicIndirectLighting);
		auto Rejected = [&](const TCHAR* Label, const TMap<FName, int32>& Mapping)
		{
			UStaticMeshComponent* Fallback = SpawnShell(*Native);
			TestFalse(Label, AcEarthTunnel::Attach(*Fallback, Cell, Mapping, FindCell));
			TestTrue(TEXT("fallback retains native material and GI"), Fallback->GetMaterial(0) == &Original && Fallback->bAffectDynamicIndirectLighting);
		};
		Room.Surfaces = {0x080000DC, 0x080000DA};
		Rejected(TEXT("unsupported far mouth keeps the entire crossing native"), Slots);
		FAcEnvCellPatch Floor;
		Floor.Slot = 0;
		Floor.Outline = {{-5, -5}, {5, -5}, {5, 5}};
		FAcEnvCellPatch Wall;
		Wall.Slot = 1;
		Wall.Normal = -FVector::YAxisVector;
		Wall.Distance = -5;
		Wall.Outline = {{-5, 0}, {5, 0}, {5, 6}};
		Room.Patches = {Floor, Wall};
		UStaticMeshComponent* Stone = SpawnShell(*Native);
		TestTrue(TEXT("actual stone wall and floor retain a fitted native-cut boundary"), AcEarthTunnel::Attach(*Stone, Cell, Slots, FindCell));
		UAcHoltburgPresentationComponent* StoneOwner = Stone->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("retained stone uses the shared owner"), StoneOwner)) { return false; }
		TestEqual(TEXT("retained room has no added collar or floor overlay"), StoneOwner->Additions.Num(), 1);
		TestEqual(TEXT("native-cut body is selected only on its mouth"), StoneOwner->Additions[0]->GetStaticMesh()->GetName(),
			FString(Part == 0 ? TEXT("SM_Chamber") : TEXT("SM_NativeMouth")));
		Room.Patches[1].Slot = 0;
		Rejected(TEXT("unused wall finish cannot select retained-stone variant"), Slots);
		Room.Patches.Empty();
		Room.Surfaces = {0x08000373, 0x08000374};
		if (Part == 0) { continue; }
		Rejected(TEXT("missing slot mapping stays native"), {});
		Native->bAllowCPUAccess = false;
		Rejected(TEXT("unavailable source geometry stays native"), Slots);
		Native->bAllowCPUAccess = true;
		Cell.Surfaces.Add(0x08000245);
		Cell.Surfaces[0] = 0x08000110;
		Rejected(TEXT("same geometry with another actual finish stays native"), Slots);
		Cell.Surfaces[0] = 0x08000245;
		Room.Portals[0].Max.X += .4;
		Rejected(TEXT("mismatched reciprocal opening stays native"), Slots);
		Room.Portals[0].Max.X -= .4;
		const uint16 InnerCell = Cell.Portals[0].OtherCell;
		Cell.Portals[0].OtherCell = 999;
		Rejected(TEXT("missing reciprocal chamber keeps its mouth native"), Slots);
		Cell.Portals[0].OtherCell = InnerCell;
		Room.Surfaces = {0x080002AC, 0x08000526};
		UStaticMeshComponent* Moss = SpawnShell(*Native);
		TestTrue(TEXT("moss mouth attaches its feathered boundary"), AcEarthTunnel::Attach(*Moss, Cell, Slots, FindCell));
		uint16 Boundaries = 0;
		TestTrue(TEXT("moss side resolves the crossing boundary"), AcMossDungeon::FindEarthBoundaries(Room, FindCell, Boundaries));
		TestEqual(TEXT("moss relief reserves this mouth's opening bit"), Boundaries, static_cast<uint16>(1u << 2));
		Rooms[(Part + 1) % 4].Surfaces = {0x080000DC, 0x080000DA};
		TestTrue(TEXT("unsupported crossing still resolves native moss"), AcMossDungeon::FindEarthBoundaries(Room, FindCell, Boundaries));
		TestEqual(TEXT("native crossing reserves no transition apron"), Boundaries, static_cast<uint16>(0));
		Rooms[(Part + 1) % 4].Surfaces = {0x08000373, 0x08000374};
		Room.Surfaces = {0x08000245, 0x08000246, 0x08000247, 0x08000248};
		Room.Tunnel.Part = 3;
		Room.Tunnel.MaskSlots = {0, 1, 2, 3};
		// The accepted outlet's external mouth is always local AC -Y.
		Room.AcRot = Room.AcRot * FQuat(FVector::UpVector, PI);
		Room.Portals[0].Min.Y = Room.Portals[0].Max.Y = -5;
		UStaticMeshComponent* Earth = SpawnShell(*Native);
		TestTrue(TEXT("earth outlet continues without masonry"), AcEarthTunnel::Attach(*Earth, Cell, Slots, FindCell));
		Room.Tunnel.Part = 2;
		Rejected(TEXT("unsupported earth end stays native"), Slots);
		Room.Tunnel.Part = 0;
		UStaticMesh* AlcoveNative = MakeEarthAlcoveTestFixture(&Original);
		Room.Patches = MakeDungeonTestPatches(*AlcoveNative);
		UStaticMeshComponent* ClosedMouth = SpawnShell(*Native);
		TestTrue(TEXT("complete closed-alcove metadata supports the crossing"), AcEarthTunnel::Attach(*ClosedMouth, Cell, Slots, FindCell));
		const TMap<FName, int32> AlcoveSlots = {{TEXT("example_111"), 0}, {TEXT("example_110"), 1},
			{TEXT("example_112"), 2}, {TEXT("example_113"), 3}};
		UStaticMeshComponent* AlcoveShell = SpawnShell(*AlcoveNative);
		TestTrue(TEXT("closed alcove admits its earth body only with the complete crossing"), AcEarthTunnel::Attach(*AlcoveShell, Room, AlcoveSlots, FindCell));
		UAcHoltburgPresentationComponent* AlcoveOwner = AlcoveShell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("earth alcove shares architecture owner"), AlcoveOwner)) { return false; }
		TestEqual(TEXT("earth alcove has one body and no masonry"), AlcoveOwner->Additions.Num(), 1);
		TestEqual(TEXT("earth alcove selects the saved fitted variant"), AlcoveOwner->Additions[0]->GetStaticMesh()->GetName(), FString(TEXT("SM_AlcoveEarth")));
		AlcoveOwner->Present(true);
		TestFalse(TEXT("earth alcove hands over native GI"), AlcoveShell->bAffectDynamicIndirectLighting);
		TestEqual(TEXT("earth alcove camera follows authored relief"), AlcoveOwner->Additions[0]->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestEqual(TEXT("earth alcove never adds gameplay collision"), AlcoveOwner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		AlcoveOwner->Present(false);
		TestTrue(TEXT("earth alcove Classic restores original material and GI"), AlcoveShell->GetMaterial(0) == &Original && AlcoveShell->bAffectDynamicIndirectLighting);
		const FAcEnvCellPatch Removed = Room.Patches.Pop();
		Rejected(TEXT("incomplete alcove metadata keeps its crossing mouth native"), Slots);
		TestFalse(TEXT("incomplete alcove keeps the entire chamber native"), AcEarthCrossing::IsSupportedLayout(Chamber, FindCell));
		Room.Patches.Add(Removed);
		const uint16 Backlink = Room.Portals[0].OtherCell;
		Room.Portals[0].OtherCell = 999;
		Rejected(TEXT("a closed end must link back to its crossing mouth"), Slots);
		Room.Portals[0].OtherCell = Backlink;
		Room.Surfaces.Add(0x08000245);
		Room.Surfaces[0] = 0x08000539;
		Rejected(TEXT("actual alcove finish rejects the whole layout despite unused earth"), Slots);
		Room.Surfaces[0] = 0x08000245;
		Room.Surfaces.Pop();
		Room.Patches.Empty();
		Room.Surfaces = {0x08000373, 0x08000374};
		Cell.Surfaces.Pop();
	}
	return true;
}
#endif
