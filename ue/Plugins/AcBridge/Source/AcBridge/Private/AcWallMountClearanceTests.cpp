#include "AcWallMountClearanceComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonAmbientChannels.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcObjectMirror.h"
#include "AcPrimitiveDataSlots.h"
#include "AcRuntimeStaticMesh.h"
#include "AcWallReliefDepth.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Util/AcMeshCollision.h"

// #3962 in miniature: a room whose wall stands at X = 0 with the floor running off to -X, an authored rail
// laid on that wall, and a hanging the client placed flush against the wall, which the rail would cut.

/** Quads given as four corners each; every face looks toward -X or up, so a ray from the room hits it. */
static UStaticMesh* CreateClearanceTestMesh(const TArray<TArray<FVector3f>>& Quads, const FVector3f& Normal)
{
	FAcRuntimeStaticMeshData Data;
	FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
	Section.SurfaceId = 0x08000001u;
	for (const TArray<FVector3f>& Quad : Quads)
	{
		const uint32 First = Data.Vertices.Num();
		for (const FVector3f& Corner : Quad)
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = Corner;
			Vertex.Normal = Normal;
			Vertex.Uv = FVector2f(0.0f, 0.0f);
		}
		Data.Indices.Append({First, First + 2, First + 1, First, First + 3, First + 2});
	}
	Section.IndexCount = Data.Indices.Num();
	FString Error;
	return FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, UMaterial::GetDefaultMaterial(MD_Surface), Error);
}

/** A face in the YZ plane at X, spanning Y and Z; it looks toward -X. */
static TArray<FVector3f> AcClearanceFace(float X, float MinY, float MaxY, float MinZ, float MaxZ)
{
	return {FVector3f(X, MinY, MinZ), FVector3f(X, MaxY, MinZ), FVector3f(X, MaxY, MaxZ), FVector3f(X, MinY, MaxZ)};
}

static UStaticMeshComponent* SpawnClearanceTestMesh(UWorld& World, UStaticMesh& Mesh, const FVector& Location)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Component);
	Component->SetMobility(EComponentMobility::Static);
	Component->SetWorldLocation(Location);
	Component->SetStaticMesh(&Mesh);
	AcUtil::EnableCameraCollision(Component);
	Component->RegisterComponent();
	return Component;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWallMountClearanceTest,
	"Mattekar.Rendering.Presentation.WallMountClearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWallMountClearanceTest::RunTest(const FString& Parameters)
{
	// The room: its wall, and a floor that puts the shell's centre in the room (-X), not on the wall.
	UStaticMesh* RoomMesh = CreateClearanceTestMesh({AcClearanceFace(0, -200, 200, 0, 300),
		{FVector3f(-400, -200, 0), FVector3f(0, -200, 0), FVector3f(0, 200, 0), FVector3f(-400, 200, 0)}}, FVector3f(-1, 0, 0));
	// The rail's face stands 6 cm into the room at 95..105 cm up; a deeper one stands 20 cm out.
	UStaticMesh* RailMesh = CreateClearanceTestMesh({AcClearanceFace(-6, -200, 200, 95, 105)}, FVector3f(-1, 0, 0));
	UStaticMesh* DeepRailMesh = CreateClearanceTestMesh({AcClearanceFace(-20, -200, 200, 95, 105)}, FVector3f(-1, 0, 0));
	// A scroll 7.5 cm deep, 75 wide and 196 tall, back at X = 0; a 50 cm crate is no hanging.
	UStaticMesh* ScrollMesh = CreateClearanceTestMesh({AcClearanceFace(-7.5f, -37.5f, 37.5f, -98, 98),
		AcClearanceFace(0, -37.5f, 37.5f, -98, 98)}, FVector3f(-1, 0, 0));
	UStaticMesh* CrateMesh = CreateClearanceTestMesh({AcClearanceFace(-25, -25, 25, -25, 25),
		AcClearanceFace(25, -25, 25, -25, 25)}, FVector3f(-1, 0, 0));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Test meshes build"), RoomMesh) || !RailMesh || !DeepRailMesh || !ScrollMesh || !CrateMesh ||
		!TestNotNull(TEXT("Preview world"), World))
	{
		return false;
	}
	UStaticMeshComponent* Room = SpawnClearanceTestMesh(*World, *RoomMesh, FVector::ZeroVector);
	UStaticMeshComponent* Rail = UAcHoltburgPresentationComponent::AddMesh(*Room, *Room, RailMesh, EAcPresentationLighting::RetainSource);
	UStaticMeshComponent* Scroll = SpawnClearanceTestMesh(*World, *ScrollMesh, FVector(0, 0, 100));
	UStaticMeshComponent* Crate = SpawnClearanceTestMesh(*World, *CrateMesh, FVector(-100, 100, 25));
	if (!TestNotNull(TEXT("The rail attaches as authored relief"), Rail))
	{
		World->DestroyWorld(false);
		return false;
	}

	const TArray<TWeakObjectPtr<AActor>> CellActors{Scroll->GetOwner(), Crate->GetOwner(), Room->GetOwner()};
	UAcWallMountClearanceComponent::AttachCell(*Room->GetOwner(), CellActors);
	UAcWallMountClearanceComponent* Clearance = Scroll->GetOwner()->FindComponentByClass<UAcWallMountClearanceComponent>();
	if (!TestNotNull(TEXT("The scroll is watched as a hanging"), Clearance))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestNull(TEXT("The crate is not a hanging"), Crate->GetOwner()->FindComponentByClass<UAcWallMountClearanceComponent>());
	TestNull(TEXT("The room is not its own hanging"), Room->GetOwner()->FindComponentByClass<UAcWallMountClearanceComponent>());
	TestTrue(TEXT("The scroll faces into the room"),
		Scroll->GetComponentTransform().TransformVectorNoScale(Clearance->OutwardLocal).Equals(-FVector::XAxisVector, 1e-3));

	// Classic: the rail is not drawn, so it has no query body and the scroll stays where the client put it.
	TestNearlyEqual(TEXT("An undrawn rail is no relief"), Clearance->MeasureReliefCm(), 0.0, 0.01);
	// Remastered draws the rail: it stands 6 cm in front of the scroll's back. Relief that starts drawing
	// after a hanging settled (a late addition) has it measure again; relief far away does not.
	Clearance->SettleUntilSeconds = -1.0;
	UStaticMeshComponent* FarRail = UAcHoltburgPresentationComponent::AddMesh(*Room, *Room, RailMesh, EAcPresentationLighting::RetainSource,
		NAME_None, FTransform(FVector(0, 0, 2000)));
	if (TestNotNull(TEXT("A far rail attaches"), FarRail))
	{
		UAcWallMountClearanceComponent::NotifyReliefChanged(*FarRail);
		TestTrue(TEXT("Relief out of reach leaves a settled hanging alone"), Clearance->SettleUntilSeconds < 0.0);
	}
	// A sparse hanging (a bow: two limbs in a wide box) is measured where it is, not by its box: a post
	// standing out between its limbs touches nothing.
	UStaticMesh* BowMesh = CreateClearanceTestMesh({AcClearanceFace(-4, -37.5f, -27.5f, -98, 98),
		AcClearanceFace(0, -37.5f, -27.5f, -98, 98), AcClearanceFace(-4, 27.5f, 37.5f, -98, 98),
		AcClearanceFace(0, 27.5f, 37.5f, -98, 98)}, FVector3f(-1, 0, 0));
	UStaticMesh* PostMesh = CreateClearanceTestMesh({AcClearanceFace(-6, 145, 155, 0, 300)}, FVector3f(-1, 0, 0));
	UStaticMeshComponent* Post = PostMesh ? UAcHoltburgPresentationComponent::AddMesh(*Room, *Room, PostMesh,
		EAcPresentationLighting::RetainSource) : nullptr;
	if (TestNotNull(TEXT("The bow and post build"), BowMesh) && TestNotNull(TEXT("The post attaches"), Post))
	{
		UStaticMeshComponent* Bow = SpawnClearanceTestMesh(*World, *BowMesh, FVector(0, 150, 100));
		UAcWallMountClearanceComponent* BowClearance =
			UAcWallMountClearanceComponent::AttachIfHanging(*Room->GetOwner(), *Bow->GetOwner());
		AcUtil::SetDrawnWithCameraBody(*Post, true);
		if (TestNotNull(TEXT("The bow is watched"), BowClearance))
		{
			TestNearlyEqual(TEXT("A post between a bow's limbs does not push it"), BowClearance->MeasureReliefCm(), 0.0, 0.05);
		}
		AcUtil::SetDrawnWithCameraBody(*Post, false);
	}

	AcUtil::SetDrawnWithCameraBody(*Rail, true);
	UAcWallMountClearanceComponent::NotifyReliefChanged(*Rail);
	TestTrue(TEXT("Relief drawn after the hanging settled has it measure again"),
		Clearance->SettleUntilSeconds > World->GetTimeSeconds());
	TestNearlyEqual(TEXT("The drawn rail stands 6 cm in front of the scroll's back"), Clearance->MeasureReliefCm(), 6.0, 0.05);
	Clearance->Apply(6.5);
	TestTrue(TEXT("The scroll hangs in front of the rail"), Scroll->GetComponentLocation().Equals(FVector(-6.5, 0, 100), 0.01));
	TestNearlyEqual(TEXT("Measuring from its native place, a moved scroll still needs the same push"),
		Clearance->MeasureReliefCm(), 6.0, 0.05);
	Clearance->Apply(0.0);
	TestTrue(TEXT("Classic puts the scroll back where the client placed it"),
		Scroll->GetComponentLocation().Equals(FVector(0, 0, 100), 0.01));

	// Relief far deeper than the hanging measures past the cap; the tick then leaves it in place.
	UStaticMeshComponent* DeepRail = UAcHoltburgPresentationComponent::AddMesh(*Room, *Room, DeepRailMesh, EAcPresentationLighting::RetainSource);
	if (TestNotNull(TEXT("The deep rail attaches"), DeepRail))
	{
		AcUtil::SetDrawnWithCameraBody(*DeepRail, true);
		TestNearlyEqual(TEXT("The deepest drawn relief decides"), Clearance->MeasureReliefCm(), 20.0, 0.05);
	}
	// #3973: a sword on a wall hook hangs long and low, its guard as deep as it is tall. As a room static it
	// is not a hanging; on a wall hook, where it is known to hang, it is.
	UStaticMesh* SwordMesh = CreateClearanceTestMesh({AcClearanceFace(-6, -37.5f, 37.5f, -3, 3),
		AcClearanceFace(0, -37.5f, 37.5f, -3, 3)}, FVector3f(-1, 0, 0));
	if (TestNotNull(TEXT("The sword mesh builds"), SwordMesh))
	{
		UStaticMeshComponent* Sword = SpawnClearanceTestMesh(*World, *SwordMesh, FVector(0, 100, 150));
		TestNull(TEXT("A long, low sword is not a room hanging"),
			UAcWallMountClearanceComponent::AttachIfHanging(*Room->GetOwner(), *Sword->GetOwner()));
		TestNotNull(TEXT("but hangs on a wall hook"),
			UAcWallMountClearanceComponent::AttachIfHanging(*Room->GetOwner(), *Sword->GetOwner(), /*bOnWallHook=*/true));
	}

	// #3973: a hooked item is a mirrored object the mirror settles back to the client transform every tick,
	// so its push goes to the mirror as a presentation override rather than moving the actor.
	UAcObjectMirror* Mirror = NewObject<UAcObjectMirror>(GetTransientPackage(), NAME_None, RF_Transient);
	Clearance->Mirror = Mirror;
	Clearance->MirroredObjectId = 0x7D65A01Eu;
	Clearance->Apply(6.5);
	TestTrue(TEXT("A hooked item's push is the mirror's override"), Mirror->HasPresentationTransformOverride(0x7D65A01Eu));
	TestTrue(TEXT("and the actor is left to the mirror"), Scroll->GetComponentLocation().Equals(FVector(0, 0, 100), 0.01));
	Clearance->Apply(0.0);
	TestFalse(TEXT("Restoring a hooked item clears its override"), Mirror->HasPresentationTransformOverride(0x7D65A01Eu));
	Clearance->Apply(6.5);
	Clearance->DestroyComponent();
	TestFalse(TEXT("A hooked item's watcher lets go of its override when it goes"),
		Mirror->HasPresentationTransformOverride(0x7D65A01Eu));
	Clearance = nullptr;

	World->DestroyWorld(false);
	return !HasAnyErrors();
}

// #9097: a cloth on a rod whose bracket runs 10 cm into the wall at X = 0 and whose face hangs 8 cm out.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcClothClearanceTest,
	"Mattekar.Rendering.Presentation.WallMountClearanceCloth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcClothClearanceTest::RunTest(const FString& Parameters)
{
	const FVector3f Facing(-1, 0, 0);
	UStaticMesh* RoomMesh = CreateClearanceTestMesh({AcClearanceFace(0, -200, 200, 0, 300),
		{FVector3f(-400, -200, 0), FVector3f(0, -200, 0), FVector3f(0, 200, 0), FVector3f(-400, 200, 0)}}, Facing);
	UStaticMesh* ClothMesh = CreateClearanceTestMesh({AcClearanceFace(-8, -40, 40, -100, 100),
		AcClearanceFace(10, -40, -30, 90, 100)}, Facing);
	// Stone courses across the wall: one behind the cloth's face, one 5 cm in front of it, one just past the cap.
	UStaticMesh* ShallowMesh = CreateClearanceTestMesh({AcClearanceFace(-6, -200, 200, 80, 120)}, Facing);
	UStaticMesh* ProudMesh = CreateClearanceTestMesh({AcClearanceFace(-13, -200, 200, 80, 120)}, Facing);
	UStaticMesh* DeepMesh = CreateClearanceTestMesh({AcClearanceFace(-23.5f, -200, 200, 80, 120)}, Facing);
	UStaticMesh* BeamMesh = CreateClearanceTestMesh({AcClearanceFace(-23.5f, -200, 200, 198, 220)}, Facing);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Test meshes build"), RoomMesh) || !ClothMesh || !ShallowMesh || !ProudMesh || !DeepMesh || !BeamMesh ||
		!TestNotNull(TEXT("Preview world"), World))
	{
		return false;
	}
	UStaticMeshComponent* Room = SpawnClearanceTestMesh(*World, *RoomMesh, FVector::ZeroVector);
	Room->ComponentTags.Add(AcDungeonAmbientChannels::DungeonShellTag);
	UStaticMeshComponent* Cloth = SpawnClearanceTestMesh(*World, *ClothMesh, FVector(0, 0, 100));
	UAcWallMountClearanceComponent* Clearance =
		UAcWallMountClearanceComponent::AttachIfHanging(*Room->GetOwner(), *Cloth->GetOwner());
	if (TestNotNull(TEXT("The cloth is watched"), Clearance))
	{
		Clearance->bCloth = true;
		TestNearlyEqual(TEXT("A clear cloth stays put, its bracket in the bare wall"), Clearance->MeasureReliefCm(), 0.0, 0.01);
		const auto AddStone = [Room](UStaticMesh* Mesh)
		{
			UStaticMeshComponent* Stone = UAcHoltburgPresentationComponent::AddMesh(*Room, *Room, Mesh, EAcPresentationLighting::SourceProxy);
			AcUtil::OptOutOfCameraCollision(*Stone);
			AcUtil::SetDrawnWithCameraBody(*Stone, true);
			return Stone;
		};
		AddStone(ShallowMesh);
		TestNearlyEqual(TEXT("Stone behind the face hides nothing"), Clearance->MeasureReliefCm(), 0.0, 0.01);
		// Two copies of that course as instances: one 4 cm farther out, which hides the face by 2 cm, one far above.
		UInstancedStaticMeshComponent* Copies = NewObject<UInstancedStaticMeshComponent>(Room->GetOwner());
		Copies->SetStaticMesh(ShallowMesh);
		Copies->AddInstance(FTransform(FVector(0, 0, 1000)));
		Copies->AddInstance(FTransform(FVector(-4, 0, 0)));
		TestNearlyEqual(TEXT("Each instance is measured where it stands"), Clearance->MeasureReliefCm({Copies}), 2.0, 0.05);
		UStaticMeshComponent* Proud = AddStone(ProudMesh);
		TestNearlyEqual(TEXT("Stone no query sees hides the face by 5 cm"), Clearance->MeasureReliefCm(), 5.0, 0.05);
		TestEqual(TEXT("and measuring it gives it no body"), Proud->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		// #9177: a frame's budget stops a reading part way; the next frames go on with it, wherever the world has gone.
		Clearance->BeginHidden(Clearance->FindWalls());
		int32 Frames = 1;
		while (!Clearance->ReadHidden(0.0) && Frames < 1000)
		{
			++Frames;
			Proud->SetWorldLocation(FVector(0, 0, 500));
		}
		// The cloth and the stone are a few triangles, so this many stops means it also stops inside one.
		TestTrue(TEXT("A reading out of time stops part way"), Frames > 10 && Frames < 1000);
		TestNearlyEqual(TEXT("and comes to the same"), Clearance->GetHiddenCm(), 5.0, 0.05);
		Proud->SetWorldLocation(FVector::ZeroVector);
		Clearance->Apply(5.5);
		TestNearlyEqual(TEXT("A moved cloth still needs the same push"), Clearance->MeasureReliefCm(), 5.0, 0.05);
		Clearance->Apply(0.0);
		// A saved mesh in a packaged game has no CPU triangles: it is read through its cooked geometry.
		ProudMesh->bAllowCPUAccess = false;
		TestNearlyEqual(TEXT("Cooked geometry measures the same"), Clearance->MeasureReliefCm(), 5.0, 0.05);
		ProudMesh->bAllowCPUAccess = true;
		// A cloth cut from a painted sheet is measured like any other; a wall's own masked cards are not stone.
		UMaterial* Masked = NewObject<UMaterial>();
		Masked->BlendMode = BLEND_Masked;
		Cloth->SetMaterial(0, Masked);
		Clearance->Face.Reset();
		Cloth->SetStaticMesh(CreateClearanceTestMesh({AcClearanceFace(-8, -40, 40, -100, 100)}, Facing));
		TestNearlyEqual(TEXT("A cut-out cloth is hidden just as far"), Clearance->MeasureReliefCm(), 5.0, 0.05);
		Proud->SetMaterial(0, Masked);
		TestNearlyEqual(TEXT("Leaf cards on the wall hide nothing"), Clearance->MeasureReliefCm(), 0.0, 0.05);
		Proud->SetMaterial(0, nullptr);
		Cloth->SetMaterial(0, nullptr);
		Cloth->SetStaticMesh(ClothMesh);
		Clearance->Face.Reset();
		UStaticMeshComponent* Beam = AddStone(BeamMesh);
		TestNearlyEqual(TEXT("A beam across its top edge does not stop it"), Clearance->MeasureReliefCm(), 5.0, 0.05);
		Beam->SetVisibility(false);
		AddStone(DeepMesh);
		TestTrue(TEXT("Stone past the cap is measured past it"), Clearance->MeasureReliefCm() > 15.0);
		// The bare wall itself, for a cloth the client hung 12 cm deeper.
		Proud->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>()->DestroyComponent();
		Clearance->NativeLocation += FVector(12, 0, 0);
		Cloth->SetWorldLocation(Clearance->NativeLocation);
		TestNearlyEqual(TEXT("A bare native wall hides the face by 4 cm"), Clearance->MeasureReliefCm(), 4.0, 0.05);
	}
	World->DestroyWorld(false);

	// A bare room watches the shipped cloth, bracket depth and all, but not a freestanding banner post.
	const auto IsWatched = [this](const TCHAR* Name)
	{
		UWorld* Bare = UWorld::CreateWorld(EWorldType::EditorPreview, false);
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(
			TEXT("/Game/Mattekar/Rendition/WorldArt/TornHangings/%s/StaticMeshes/%s.%s"), Name, Name, Name));
		UStaticMesh* Shell = CreateClearanceTestMesh({AcClearanceFace(0, -200, 200, 0, 300)}, FVector3f(-1, 0, 0));
		bool bWatched = false;
		if (TestNotNull(Name, Mesh) && Shell)
		{
			const AActor* Room = SpawnClearanceTestMesh(*Bare, *Shell, FVector::ZeroVector)->GetOwner();
			AActor* Hung = SpawnClearanceTestMesh(*Bare, *Mesh, FVector(-50, 0, 100))->GetOwner();
			UAcWallMountClearanceComponent::AttachCell(*Room, {Hung});
			bWatched = Hung->FindComponentByClass<UAcWallMountClearanceComponent>() != nullptr;
			if (bWatched)
			{
				// Its flat axis runs along the wall here, so either end will do; without a side the wind could push it in.
				const TArray<float>& Data = Cast<UStaticMeshComponent>(Hung->GetRootComponent())->GetCustomPrimitiveData().Data;
				TestTrue(TEXT("Its material knows which way the room is"),
					Data.IsValidIndex(AcPrimitiveDataSlots::WallSide) && FMath::Abs(Data[AcPrimitiveDataSlots::WallSide]) == 1.f);
			}
		}
		Bare->DestroyWorld(false);
		return bWatched;
	};
	TestTrue(TEXT("The wolf banner is watched in a bare room"), IsWatched(TEXT("wolf-standard")));
	TestFalse(TEXT("A banner post stands on its own"), IsWatched(TEXT("hand-post")));
	return !HasAnyErrors();
}

/** #9177: a room of cloths before stone that stands 5 cm in front of their faces, and stone that stands 2 cm out. */
struct FAcClothRoom
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* ClothMesh = CreateClearanceTestMesh({AcClearanceFace(-8, -40, 40, -100, 100)}, FVector3f(-1, 0, 0));
	UStaticMeshComponent* Room = nullptr;
	UStaticMeshComponent* Proud = nullptr;
	UStaticMeshComponent* Slight = nullptr;

	FAcClothRoom()
	{
		const FVector3f Facing(-1, 0, 0);
		Room = SpawnClearanceTestMesh(*World, *CreateClearanceTestMesh({AcClearanceFace(0, -200, 200, 0, 300),
			{FVector3f(-400, -200, 0), FVector3f(0, -200, 0), FVector3f(0, 200, 0), FVector3f(-400, 200, 0)}}, Facing), FVector::ZeroVector);
		Proud = SpawnClearanceTestMesh(*World, *CreateClearanceTestMesh({AcClearanceFace(-13, -200, 200, 80, 120)}, Facing), FVector::ZeroVector);
		Slight = SpawnClearanceTestMesh(*World, *CreateClearanceTestMesh({AcClearanceFace(-10, -200, 200, 80, 120)}, Facing), FVector::ZeroVector);
	}
	AActor* Hang(double Y) const
	{
		return SpawnClearanceTestMesh(*World, *ClothMesh, FVector(0, Y, 100))->GetOwner();
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcClothClearanceUnloadTest,
	"Mattekar.Rendering.Presentation.WallMountClearanceUnload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcClothClearanceUnloadTest::RunTest(const FString& Parameters)
{
	const auto Watch = [](const FAcClothRoom& In, double Y)
	{
		UAcWallMountClearanceComponent* Clearance =
			UAcWallMountClearanceComponent::AttachIfHanging(*In.Room->GetOwner(), *In.Hang(Y));
		if (Clearance)
		{
			Clearance->bCloth = true;
		}
		return Clearance;
	};
	TSharedPtr<FAcWallReliefDepth> Orphan;
	TWeakObjectPtr<UStaticMesh> OrphanMesh;
	{
		const FAcClothRoom In;
		UAcWallMountClearanceComponent* Gone = Watch(In, 0);
		UAcWallMountClearanceComponent* Left = Watch(In, 100);
		UAcWallMountClearanceComponent* Late = Watch(In, -100);
		UAcWallMountClearanceComponent* Unloaded = Watch(In, 50);
		if (!TestTrue(TEXT("The cloths are watched"), Gone && Left && Late && Unloaded))
		{
			In.World->DestroyWorld(false);
			return false;
		}
		// Two cloths that share a face, both part way, when the one that began it is unloaded.
		Gone->BeginHidden({In.Proud});
		Left->BeginHidden({In.Proud});
		TestFalse(TEXT("The first cloth stops part way"), Gone->ReadHidden(0.0));
		TestFalse(TEXT("and so does the second"), Left->ReadHidden(0.0));
		const float* Freed = &Gone->Front->Depths[0];
		Gone->GetOwner()->Destroy();
		TestFalse(TEXT("An unloaded cloth lets its reading go"), Gone->Front.IsValid() || Gone->Face.IsValid());
		// The next takes over that memory while the second is still reading.
		Late->BeginHidden({In.Slight});
		TestTrue(TEXT("A later reading reuses the memory"), &Late->Front->Depths[0] == Freed);
		int32 Frames = 0;
		bool bLeftRead = false;
		bool bLateRead = false;
		while (!(bLeftRead && bLateRead) && ++Frames < 1000)
		{
			bLeftRead = Left->ReadHidden(0.0);
			bLateRead = Late->ReadHidden(0.0);
		}
		TestNearlyEqual(TEXT("The cloth left behind reads its own wall"), Left->GetHiddenCm(), 5.0, 0.05);
		TestNearlyEqual(TEXT("and the later one its own, over the old numbers"), Late->GetHiddenCm(), 2.0, 0.05);
		// The whole world goes part way through one.
		Unloaded->BeginHidden({In.Proud, In.Slight});
		Orphan = Unloaded->Front;
		OrphanMesh = In.Proud->GetStaticMesh();
		TestFalse(TEXT("A reading is under way when the world goes"), Orphan->Read(0.0));
		In.World->DestroyWorld(false);
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("The world takes its meshes with it"), OrphanMesh.IsValid());
	TestTrue(TEXT("A reading whose meshes are gone just ends"), Orphan->Read());
	Orphan.Reset();
	const FAcClothRoom Next;
	if (UAcWallMountClearanceComponent* Clearance = Watch(Next, 0); TestNotNull(TEXT("The next world's cloth is watched"), Clearance))
	{
		TestNearlyEqual(TEXT("and measured afresh"), Clearance->MeasureReliefCm({Next.Proud}), 5.0, 0.05);
	}
	Next.World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
