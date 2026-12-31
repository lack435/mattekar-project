#include "AcEarthDoorReducer.h"
#include "AcDungeonLightRules.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcEarthTunnel.h"
#include "AcEnvCellPatch.h"
#include "AcExcavatedPassageMesh.h"
#include "ProceduralMeshComponent.h"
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

static UStaticMesh* ReducerFixture(int32 Part, UMaterialInterface& Material, bool bMissingFace = false, bool bExtraFace = false)
{
	const float Join = 1000.f / 6.f;
	const float Door = 500.f / 3.f;
	TArray<FVector3f> Points;
	TArray<FIntVector> Triangles;
	if (Part == 0 || Part == 3)
	{
		const TArray<FVector2f> Profile = Part == 0
			? TArray<FVector2f>{{-230.29f, 0}, {-266.667f, 210}, {-230.29f, 310}, {-145, 375},
				{145, 375}, {230.29f, 310}, {266.667f, 210}, {230.29f, 0}}
			: TArray<FVector2f>{{-Door, 0}, {-Door, 300}, {Door, 300}, {Door, 0}};
		for (const float Y : {Part == 0 ? -500.f : Join, Part == 0 ? -Join : 500.f})
		{
			for (const FVector2f& Point : Profile) { Points.Emplace(Point.X, Y, Point.Y); }
		}
		for (int32 Index = 0; Index < Profile.Num(); ++Index)
		{
			const int32 Next = (Index + 1) % Profile.Num();
			Triangles.Add(FIntVector(Index, Next, Index + Profile.Num()));
			Triangles.Add(FIntVector(Next, Next + Profile.Num(), Index + Profile.Num()));
		}
	}
	else if (Part == 1 || Part == 4)
	{
		const float Side = Part == 1 ? 1.f : -1.f;
		Points = {{Side * 230.29f, -Join, 0}, {Side * 266.667f, -Join, 210},
			{Side * 230.29f, -Join, 310}, {Side * Door, Join, 150}};
		Triangles = {{0, 1, 3}, {1, 2, 3}};
	}
	else
	{
		Points = {{-230.29f, -Join, 0}, {230.29f, -Join, 0}, {230.29f, -Join, 310},
			{145, -Join, 375}, {-145, -Join, 375}, {-230.29f, -Join, 310},
			{-Door, Join, 0}, {Door, Join, 0}, {Door, Join, 300}, {-Door, Join, 300},
			{-Door, Join, 150}, {Door, Join, 150}};
		Triangles = {{0, 1, 7}, {0, 7, 6}, {3, 4, 9}, {3, 9, 8}, {1, 7, 11},
			{2, 11, 8}, {2, 3, 8}, {0, 10, 6}, {5, 9, 10}, {4, 5, 9}};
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
	const int32 MaterialCount = Part == 1 || Part == 4 ? 2 : 4;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEarthDoorReducerTest, "Mattekar.WorldStream.EarthDoorReducer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEarthDoorReducerTest::RunTest(const FString&)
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
	FAcEnvCell Cell;
	Cell.Surfaces = {0x08000245, 0x08000246, 0x08000247, 0x08000248};
	Cell.AcPos = FVector(17, -23, 4);
	Cell.AcRot = FQuat(FVector::UpVector, FMath::DegreesToRadians(45.0));
	FAcEnvCellPortal Portal;
	Portal.bEarthOpening = Portal.bHasBounds = true;
	Portal.OtherCell = 1;
	Portal.Min = FVector(-2.66667, 5, 0);
	Portal.Max = FVector(2.66667, 5, 3.75);
	Cell.Portals.Add(Portal);
	FAcEnvCell Room;
	Room.Surfaces = {0x08000373, 0x08000374};
	Room.AcPos = Cell.AcPos + Cell.AcRot.RotateVector(FVector(0, 10, 0));
	Room.AcRot = Cell.AcRot;
	Portal.Min.Y = Portal.Max.Y = -5;
	Room.Portals.Add(Portal);
	const TMap<FName, int32> Slots = {{TEXT("example_0"), 0}, {TEXT("example_1"), 1},
		{TEXT("example_2"), 2}, {TEXT("example_3"), 3}};
	auto FindCell = [&Room](uint16 Index) -> const FAcEnvCell* { return Index == 1 ? &Room : nullptr; };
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
		UStaticMesh* Native = ReducerFixture(Part, Original);
		if (!TestNotNull(TEXT("native profile fixture"), Native)) { return false; }
		TestEqual(*FString::Printf(TEXT("profile %d is recognized by geometry"), Part), AcEarthDoorReducer::Recognize(*Native), Part);
		TestEqual(TEXT("same bounds with a missing face stay native"), AcEarthDoorReducer::Recognize(*ReducerFixture(Part, Original, true)), INDEX_NONE);
		TestEqual(TEXT("an extra closing/internal face stays native"), AcEarthDoorReducer::Recognize(*ReducerFixture(Part, Original, false, true)), INDEX_NONE);
		UStaticMeshComponent* Shell = SpawnShell(*Native);
		if (!TestTrue(TEXT("actual finishes and profile attach"), AcEarthTunnel::Attach(*Shell, Cell, Slots, FindCell))) { return false; }
		TestFalse(TEXT("repeat attachment adds nothing"), AcEarthTunnel::Attach(*Shell, Cell, Slots, FindCell));
		UAcHoltburgPresentationComponent* Owner = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("shared presentation owner"), Owner)) { return false; }
		TestEqual(TEXT("only broad entrance receives the collar"), Owner->Additions.Num(), Part == 0 ? 2 : 1);
		Owner->Present(true);
		TestFalse(TEXT("fully replaced native shell relinquishes Lumen"), Shell->bAffectDynamicIndirectLighting);
		TestEqual(TEXT("Remastered retains the native camera blocker"), Shell->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
		TestTrue(TEXT("authored camera follows visible geometry"), Owner->Additions[0]->GetCollisionEnabled() == ECollisionEnabled::QueryOnly);
		TestEqual(TEXT("authored geometry never blocks a UE pawn"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native material"), Shell->GetMaterial(0) == &Original);
		TestTrue(TEXT("Classic restores native Lumen"), Shell->bAffectDynamicIndirectLighting);
		TestEqual(TEXT("Classic retains the native camera blocker"), Shell->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
		TestEqual(TEXT("native collision retains its owner"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	UStaticMesh* Native = ReducerFixture(0, Original);
	auto Rejected = [&](const TCHAR* Label, const TMap<FName, int32>& Mapping)
	{
		UStaticMeshComponent* Shell = SpawnShell(*Native);
		TestFalse(Label, AcEarthTunnel::Attach(*Shell, Cell, Mapping, FindCell));
		TestTrue(TEXT("fallback preserves native drawing and GI"), Shell->GetMaterial(0) == &Original && Shell->bAffectDynamicIndirectLighting);
	};
	Rejected(TEXT("missing material mapping stays native"), {});
	Room.Surfaces.Add(0x08000539);
	Rejected(TEXT("different adjacent finish cannot receive the shared collar"), Slots);
	Room.Surfaces.Pop();
	Room.Portals[0].Max.X += .4;
	Rejected(TEXT("nonmatching reciprocal opening stays native"), Slots);
	Room.Portals[0].Max.X -= .4;
	Cell.Surfaces.Add(0x08000245u);
	Cell.Surfaces[0] = 0x08000135;
	Rejected(TEXT("representative slot name is not the actual finish"), Slots);
	Cell.Surfaces[0] = 0x08000245;
	Native->bAllowCPUAccess = false;
	Rejected(TEXT("unavailable source geometry stays native"), Slots);
	Native->bAllowCPUAccess = true;
	Room.Surfaces = {0x08000248, 0x08000247, 0x08000246, 0x08000245};
	Room.Tunnel.Part = 3;
	Room.Tunnel.MaskSlots = {0, 1, 2, 3};
	UStaticMeshComponent* EarthShell = SpawnShell(*Native);
	TestTrue(TEXT("reciprocal earth outlet attaches the continuous mouth"), AcEarthTunnel::Attach(*EarthShell, Cell, Slots, FindCell));
	UAcHoltburgPresentationComponent* EarthOwner = EarthShell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("earth mouth shares the presentation owner"), EarthOwner)) { return false; }
	TestEqual(TEXT("earth join needs only its body, without masonry"), EarthOwner->Additions.Num(), 1);
	TestEqual(TEXT("earth join selects the untrimmed mouth"), EarthOwner->Additions[0]->GetStaticMesh()->GetName(), FString(TEXT("SM_Part0Earth")));
	EarthOwner->Present(true);
	TestFalse(TEXT("continuous mouth takes over native Lumen"), EarthShell->bAffectDynamicIndirectLighting);
	EarthOwner->Present(false);
	TestTrue(TEXT("continuous mouth restores native material and Lumen"), EarthShell->GetMaterial(0) == &Original && EarthShell->bAffectDynamicIndirectLighting);
	Room.Surfaces[0] = 0x08000539;
	Rejected(TEXT("wrong actual outlet finish stays native"), Slots);
	Room.Surfaces[0] = 0x08000248;
	Room.Tunnel.Part = 2;
	Rejected(TEXT("a different earth mouth needs its own fitted variant"), Slots);
	Room.Tunnel.Part = 3;
	Room.Portals[0].Max.X += .4;
	Rejected(TEXT("earth outlet also requires matching reciprocal bounds"), Slots);
	Room.Portals[0].Max.X -= .4;
	Room.Portals[0].Min.Y = Room.Portals[0].Max.Y = -3.0199;
	Room.AcPos -= Room.AcRot.RotateVector(FVector(0, 1.9801, 0));
	Rejected(TEXT("outlet's internal end is not its symmetric exterior mouth"), Slots);
	// A rectangular door is not an earth arch. Its adjacent room can carry
	// unused trim bindings; resolve the patches on the actual wall and floor.
	Cell.Portals[0].bEarthOpening = false;
	Cell.Portals[0].Min = FVector(-5.0 / 3.0, -5, 0);
	Cell.Portals[0].Max = FVector(5.0 / 3.0, -5, 3);
	Room.AcRot = Cell.AcRot * FQuat(FVector::UpVector, FMath::DegreesToRadians(90.0));
	Room.AcPos = Cell.AcPos + Cell.AcRot.RotateVector(FVector(0, -10, 0));
	Room.Surfaces = {0x08000539, 0x08000374, 0x08000373};
	Room.Portals[0].bEarthOpening = false;
	Room.Portals[0].Min = FVector(5, -5.0 / 3.0, 0);
	Room.Portals[0].Max = FVector(5, 5.0 / 3.0, 3);
	FAcEnvCellPatch Wall;
	Wall.Slot = 1;
	Wall.Normal = -FVector::XAxisVector;
	Wall.Distance = -5;
	Room.Patches = {Wall};
	FAcEnvCellPatch Floor;
	Floor.Slot = 2;
	Room.Patches.Add(Floor);
	Native = ReducerFixture(3, Original);
	auto CheckDoor = [&](const TCHAR* Label, bool bExpectedFrame)
	{
		UStaticMeshComponent* Shell = SpawnShell(*Native);
		if (!TestTrue(Label, AcEarthTunnel::Attach(*Shell, Cell, Slots, FindCell))) { return; }
		UAcHoltburgPresentationComponent* Owner = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("door reuses shared owner"), Owner)) { return; }
		TestEqual(TEXT("complete frame bundle or existing untrimmed body"), Owner->Additions.Num(), bExpectedFrame ? 2 : 1);
		TestEqual(TEXT("earth body fits the selected boundary"), Owner->Additions[0]->GetStaticMesh()->GetName(),
			FString(bExpectedFrame ? TEXT("SM_Body") : TEXT("SM_Part3")));
		if (bExpectedFrame && Owner->Additions.Num() == 2)
		{
			TestEqual(TEXT("saved frame has semantic stone and bedding slots"), Owner->Additions[1]->GetStaticMesh()->GetStaticMaterials().Num(), 2);
			TestTrue(TEXT("frame is placed at the cell doorway"), Owner->Additions[1]->GetRelativeLocation().Equals(FVector(0, 500, 0), .01));
		}
		Owner->Present(true);
		TestFalse(TEXT("permanent doorway takes over native GI"), Shell->bAffectDynamicIndirectLighting);
		Owner->Present(false);
		TestTrue(TEXT("door Classic restores material and GI"), Shell->GetMaterial(0) == &Original && Shell->bAffectDynamicIndirectLighting);
		for (UStaticMeshComponent* Addition : Owner->Additions)
		{
			TestFalse(TEXT("Classic hides doorway pieces"), Addition->IsVisible());
			TestEqual(TEXT("Classic disables authored camera proxy"), Addition->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		}
	};
	CheckDoor(TEXT("rotated reciprocal rectangular plaster doorway attaches"), true);
	Room.Surfaces[1] = 0x08000539;
	CheckDoor(TEXT("wrong actual wall finish keeps existing earth body"), false);
	Room.Surfaces[1] = 0x08000374;
	Room.Patches[0].Slot = 0;
	CheckDoor(TEXT("unused plaster in the surface list cannot select frame"), false);
	Room.Patches[0].Slot = 1;
	Room.Portals[0].Max.Y += .4;
	CheckDoor(TEXT("mismatched reciprocal rectangle keeps existing earth body"), false);
	Room.Portals[0].Max.Y -= .4;
	Room.Patches.RemoveAt(0);
	CheckDoor(TEXT("missing wall metadata keeps existing earth body"), false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEarthTaperTest, "Mattekar.WorldStream.EarthDoorReducer.Generated",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEarthTaperTest::RunTest(const FString& Parameters)
{
	FAcEnvCell Parts[5];
	for (uint16 Index = 0; Index < 5; ++Index)
	{
		FAcEnvCell& Part = Parts[Index];
		Part.ShapeKey = 0x017F0000u + Index;
		Part.Surfaces = {0x0800017C, 0x0800017A, 0x080003B8, 0x080003B9, 0x08000374};
		for (int32 Slot = Index == 3 ? 4 : (Index == 1 || Index == 2 ? 2 : 0); Slot <= (Index == 3 ? 4 : 3); ++Slot)
		{
			Part.Patches.AddDefaulted_GetRef().Slot = Slot;
		}
		if (!Index) { continue; }
		FAcEnvCellPortal Link;
		Link.bHasBounds = true;
		Link.Min = FVector(-5. / 3., -5. / 3., 0.);
		Link.Max = FVector(5. / 3., -5. / 3., 3.);
		Link.OtherCell = 0x100 + Index;
		Parts[0].Portals.Add(Link);
		Link.OtherCell = 0x100;
		Part.Portals.Add(Link);
	}
	AcEarthDoorReducer::FPassage Passage;
	const auto Measure = [&]()
	{
		return AcEarthDoorReducer::Measure(0x100, [&](uint16 Id) -> const FAcEnvCell*
		{
			return Id >= 0x100 && Id <= 0x104 ? &Parts[Id - 0x100] : nullptr;
		}, Passage);
	};
	TestTrue(TEXT("the rectangular throat may belong to another kit"), Measure());
	TestTrue(TEXT("the taper identifies both banks and both exits"),
		!Passage.bOchre && Passage.Banks.Num() == 2 && Passage.Mouth == 0x104 && Passage.Throat == 0x103);
	AcDungeonLightRules::FRuleSet Rules;
	Rules.Name = TEXT("EarthTunnel");
	Rules.bRetailLightsFirst = true;
	AcDungeonLightRules::FRule& Rule = Rules.Rules.AddDefaulted_GetRef();
	Rule.Selector = AcDungeonLightRules::ESelector::NarrowPassage;
	Rule.Id = TEXT("narrow");
	Rule.Minimum = 1;
	Rule.Slots.AddDefaulted_GetRef().bRequired = false;
	TArray<AcDungeonLightRules::FRuleRoom> Rooms;
	const auto LightTaper = [&]()
	{
		Rooms.Reset();
		AcDungeonLightRules::Generate(Rules, Parts[0], [&](uint16 Id) -> const FAcEnvCell*
		{
			return Id >= 0x100 && Id <= 0x104 ? &Parts[Id - 0x100] : nullptr;
		}, [](const FAcEnvCell&) { return false; }, Rooms);
	};
	LightTaper();
	TestTrue(TEXT("A foreign throat leaves one pocket on the taper, respecting lamps in all its returns"),
		Rooms.Num() == 1 && Rooms[0].Room.bRetailLightsFirst && Rooms[0].LightReach.Num() == 4 &&
		Rooms[0].LightReach.Contains(0x103) && Rooms[0].Room.Slots.Num() == 4 &&
		Rooms[0].Room.Slots[0].Mount.GetUnitAxis(EAxis::Y).X < -.97 &&
		Rooms[0].Room.Slots[1].Mount.GetUnitAxis(EAxis::Y).X > .97);
	// A double gate can block both taper seats; the broad mouth's banks are
	// tried only after them.
	TestTrue(TEXT("The broad mouth's banks follow both taper seats"),
		Rooms.Num() == 1 && Rooms[0].Room.Slots.Num() == 4 &&
		Rooms[0].Room.Slots[1].Priority < Rooms[0].Room.Slots[2].Priority &&
		Rooms[0].Room.Slots[2].Priority < Rooms[0].Room.Slots[3].Priority &&
		Rooms[0].Room.Slots[2].Mount.GetLocation().X > 0. && Rooms[0].Room.Slots[2].Mount.GetUnitAxis(EAxis::Y).X < -.97 &&
		Rooms[0].Room.Slots[3].Mount.GetLocation().X < 0. && Rooms[0].Room.Slots[3].Mount.GetUnitAxis(EAxis::Y).X > .97);
	Parts[1].Patches[0].Slot = 4;
	TestFalse(TEXT("a foreign finish on a bank leaves the group alone"), Measure());
	LightTaper();
	TestTrue(TEXT("No pocket on an unrecognised taper"), Rooms.IsEmpty());
	Parts[1].Patches[0].Slot = 2;
	Parts[4].Portals[0].Max.Z += .5;
	TestFalse(TEXT("a mismatched return opening leaves the group alone"), Measure());

	FAcEnvCell Roof;
	FAcEnvCellPatch& Patch = Roof.Patches.AddDefaulted_GetRef();
	Patch.Normal = FVector(0., .225, -1.).GetSafeNormal();
	Patch.Distance = Patch.Normal.Z * 3.375;
	const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
	const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
	const FVector Corners[] = {{-1.45, 5. / 3., 3.75}, {1.45, 5. / 3., 3.75},
		{5. / 3., -5. / 3., 3.}, {-5. / 3., -5. / 3., 3.}};
	for (const FVector& Corner : Corners)
	{
		Patch.Outline.Emplace(FVector::DotProduct(Corner, Along), FVector::DotProduct(Corner, Up));
	}
	using namespace AcExcavatedPassageMesh;
	const TArray<FProcMeshSection> Levels = Build(Roof, false, nullptr, false, ELowerFit::Reducer);
	TestEqual(TEXT("all detail levels generated"), Levels.Num(), 3);
	for (const FProcMeshSection& Level : Levels)
	{
		FBox Lintel(ForceInit);
		for (const FProcMeshVertex& Vertex : Level.ProcVertexBuffer)
		{
			if (Vertex.Position.Y > 166.64) { Lintel += Vertex.Position; }
		}
		TestTrue(TEXT("full retail lintel stays flush with the rectangular throat"),
			Lintel.IsValid && Lintel.Min.Equals(FVector(-166.667, 166.67, 300.), .02) &&
			Lintel.Max.Equals(FVector(166.667, 166.67, 300.), .02));
	}
	return true;
}
#endif
