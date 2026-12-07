#include "AcAuthoredPropComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropPolicy.h"
#include "AcDungeonAmbientChannels.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcOlthoiWholeRoom.h"
#include "AcOlthoiTunnel.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiHiveDripstoneTest, "Mattekar.Rendering.OlthoiHiveDripstone.RoomScopedBundle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #4275: the hive dripstone replaces the green crystals only where a whole-room Olthoi remaster is shown.
// The same crystals stand in rooms that are still retail (a delve, a mossy cavern), which keep them; Classic
// and a room shown retail hand the crystal back; while drawn, the complete saved bundle claims the light.
bool FAcOlthoiHiveDripstoneTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("cube"), Cube)) { return false; }
	const auto MakeMesh = [&](const FVector& Location) -> UStaticMeshComponent*
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Mesh);
		Mesh->SetStaticMesh(Cube);
		Mesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Mesh->RegisterComponent();
		Actor->SetActorLocation(Location);
		return Mesh;
	};
	// A streamed Olthoi cell as its kit leaves it: a presented shell marked whole.
	UStaticMeshComponent* Shell = MakeMesh(FVector(0, 0, -400));
	UAcHoltburgPresentationComponent::AddMesh(*Shell, *Shell, Cube, EAcPresentationLighting::RetainSource);
	AcOlthoiWholeRoom::Mark(*Shell);
	UAcHoltburgPresentationComponent* Room = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("room presentation"), Room)) { return false; }
	Room->Present(true);
	if (!TestTrue(TEXT("the room is shown whole"), AcOlthoiWholeRoom::OwnsLighting(*Shell))) { return false; }

	constexpr uint32 Hanging = 0x0200098A;
	constexpr uint32 Standing = 0x02000988;
	TestTrue(TEXT("both crystals are room-scoped hive fixtures"),
		AcAuthoredProp::IsOlthoiRoomFixture(AcAuthoredProp::Role(Hanging)) &&
		AcAuthoredProp::IsOlthoiRoomFixture(AcAuthoredProp::Role(Standing)));

	UStaticMeshComponent* Source = MakeMesh(FVector(300, 0, 0));
	UStaticMesh* NativeMesh = Source->GetStaticMesh();
	UAcAuthoredPropComponent::Attach(*Source, Hanging, true, false, 0, Shell);
	UAcAuthoredPropComponent* Overlay = Source->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("dripstone owner"), Overlay)) { return false; }
	Overlay->PrepareAssets(); FlushAsyncLoading();
	Overlay->Present(.1f, true, true);
	if (!TestEqual(TEXT("complete saved bundle"), Overlay->Parts.Num(), 3)) { return false; }
	for (const UStaticMeshComponent* Part : Overlay->Parts)
	{
		TestEqual(TEXT("four authored tiers"), Part->GetStaticMesh()->GetNumLODs(), 4);
		TestEqual(TEXT("native collision stays authoritative"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	}
	TestFalse(TEXT("the glow casts no shadow over its own light"), Overlay->Parts[2]->CastShadow);
	TestFalse(TEXT("the crystal is replaced"), Source->IsVisible());
	TestTrue(TEXT("the drawn replacement claims the light"),
		UAcAuthoredPropComponent::HasVisibleReplacement(*Source->GetOwner(), Hanging, Source->GetComponentLocation()));

	Room->Present(false);
	Overlay->Present(.1f, true, true);
	TestTrue(TEXT("a room shown retail hands the crystal back"), Source->IsVisible());
	TestFalse(TEXT("and releases the light"),
		UAcAuthoredPropComponent::HasVisibleReplacement(*Source->GetOwner(), Hanging, Source->GetComponentLocation()));
	Room->Present(true);
	Overlay->Present(.1f, true, true);
	TestFalse(TEXT("shown whole again, the dripstone returns"), Source->IsVisible());
	Overlay->Present(.1f, false, true);
	TestTrue(TEXT("World Art Classic restores the crystal"), Source->IsVisible());
	TestTrue(TEXT("with its own mesh"), Source->GetStaticMesh() == NativeMesh);

	// The same crystal in a room no Olthoi kit dresses (the delve, the cavern) keeps its retail model and
	// loads nothing.
	UStaticMeshComponent* Elsewhere = MakeMesh(FVector(-300, 0, 0));
	UAcAuthoredPropComponent::Attach(*Elsewhere, Standing);
	UAcAuthoredPropComponent* Retail = Elsewhere->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("retail-room owner"), Retail)) { return false; }
	Retail->Present(.1f, true, true);
	TestTrue(TEXT("outside an Olthoi room the crystal stays"), Elsewhere->IsVisible());
	TestTrue(TEXT("and no replacement is built"), Retail->Parts.IsEmpty());

	// This setup also identifies a creature and a portable egg. Only a cell placement
	// carries its owning room. The complete five-part clutch uses that room's lighting.
	constexpr uint32 EggSetup = 0x02000AE1;
	UStaticMeshComponent* Egg = MakeMesh(FVector(0, 140, 0));
	UAcAuthoredPropComponent::Attach(*Egg, EggSetup);
	TestNull(TEXT("an unplaced egg gets no fixture owner"),
		Egg->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>());
	UAcAuthoredPropComponent::Attach(*Egg, EggSetup, true, false, 0, Shell);
	UAcAuthoredPropComponent* EggOwner = Egg->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("the placed egg has an owner"), EggOwner)) { return false; }
	EggOwner->Present(.1f, true, true);
	FlushAsyncLoading();
	EggOwner->Present(.1f, true, true);
	if (!TestEqual(TEXT("the egg binds its five saved parts"), EggOwner->Parts.Num(), 5)) { return false; }
	for (const UStaticMeshComponent* Part : EggOwner->Parts)
	{
		TestEqual(TEXT("each egg part receives the authored-prop dungeon ambient"),
			uint32(GetLightingChannelMaskForStruct(Part->LightingChannels)), AcDungeonAmbientChannels::PropExact);
	}
	TestFalse(TEXT("the placed native egg is covered"), Egg->IsVisible());
	TestEqual(TEXT("native egg keeps collision"), Egg->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	EggOwner->Present(.1f, true, false);
	TestFalse(TEXT("Effects Classic hides the exterior drip"), EggOwner->Parts.Last()->IsVisible());
	TestTrue(TEXT("Effects Classic retains the egg membrane"), EggOwner->Parts[3]->IsVisible());
	EggOwner->Present(.1f, false, true);
	TestTrue(TEXT("World Art Classic restores the native egg"), Egg->IsVisible());
	TestEqual(TEXT("the restored egg receives native dungeon ambient"),
		uint32(GetLightingChannelMaskForStruct(Egg->LightingChannels)), AcDungeonAmbientChannels::Native);

	// The ground claws follow their placed pivot and return the source to a retail room.
	UStaticMeshComponent* Claws = MakeMesh(FVector(60, 120, 0));
	UAcAuthoredPropComponent::Attach(*Claws, 0x02000F36, true, false, 0, Shell);
	UAcAuthoredPropComponent* ClawOwner = Claws->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("placed claw owner"), ClawOwner)) { return false; }
	ClawOwner->Present(.1f, true, true);
	FlushAsyncLoading();
	ClawOwner->Present(.1f, true, true);
	if (!TestEqual(TEXT("the authored claw cluster draws"), ClawOwner->Parts.Num(), 1)) { return false; }
	TestFalse(TEXT("saved claw cluster covers its native fixture"), Claws->IsVisible());
	TestEqual(TEXT("the cuticle receives the prop ambient"),
		uint32(GetLightingChannelMaskForStruct(ClawOwner->Parts[0]->LightingChannels)), AcDungeonAmbientChannels::PropExact);
	Room->Present(false);
	ClawOwner->Present(.1f, true, true);
	TestTrue(TEXT("returning the room to retail restores the claws"), Claws->IsVisible() && !ClawOwner->Parts[0]->IsVisible());
	Room->Present(true);

	// The brown pair is one bare graphics object. Its two collars fit the bend's
	// floor and ceiling, so even a presented Olthoi room of another shape keeps it native.
	UStaticMeshComponent* Flowstone = MakeMesh(FVector(0, 200, 0));
	UAcAuthoredPropComponent::Attach(*Flowstone, 0x010009C4, true, false, 0, Shell);
	UAcAuthoredPropComponent* Pair = Flowstone->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("flowstone presentation"), Pair)) { return false; }
	Pair->Present(.1f, true, true);
	TestTrue(TEXT("another Olthoi room keeps its native pair"), Flowstone->IsVisible() && Pair->Parts.IsEmpty());
	Shell->ComponentTags.Add(AcOlthoiTunnel::BendTag);
	Pair->Present(.1f, true, true);
	FlushAsyncLoading();
	Pair->Present(.1f, true, true);
	TestEqual(TEXT("the bend draws both stones, both collars and the bead"), Pair->Parts.Num(), 5);
	for (const UStaticMeshComponent* Part : Pair->Parts)
	{
		TestEqual(TEXT("flowstone parts take the authored prop ambient"),
			uint32(GetLightingChannelMaskForStruct(Part->LightingChannels)), AcDungeonAmbientChannels::PropExact);
	}
	TestFalse(TEXT("the saved bundle replaces the native pair"), Flowstone->IsVisible());
	Pair->Present(.1f, false, true);
	TestTrue(TEXT("Classic restores the native pair"), Flowstone->IsVisible());
	// The shallow fan uses a separate ceiling fit in the junction and the short arm.
	UStaticMeshComponent* Fan = MakeMesh(FVector(0, -200, 0));
	UAcAuthoredPropComponent::Attach(*Fan, 0x02000206, true, false, 0, Shell);
	UAcAuthoredPropComponent* FanOwner = Fan->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("ceiling fan owner"), FanOwner)) { return false; }
	FanOwner->Present(.1f, true, true);
	TestTrue(TEXT("an unfitted bend keeps its fan native"), Fan->IsVisible() && FanOwner->Parts.IsEmpty());
	for (const bool bArm : {false, true})
	{
		UStaticMeshComponent* Ceiling = MakeMesh(FVector(400, 0, 0));
		UAcHoltburgPresentationComponent::AddMesh(*Ceiling, *Ceiling, Cube, EAcPresentationLighting::RetainSource);
		AcOlthoiWholeRoom::Mark(*Ceiling);
		Ceiling->ComponentTags.Add(bArm ? AcOlthoiTunnel::SingleArmYTag : AcOlthoiTunnel::JunctionTag);
		Ceiling->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>()->Present(true);
		UAcAuthoredPropComponent::Attach(*Fan, 0x02000206, true, false, 0, Ceiling);
		FanOwner->Present(.1f, true, true);
		FlushAsyncLoading();
		FanOwner->Present(.1f, true, true);
		if (!TestEqual(TEXT("draw the calcite and resin together"), FanOwner->Parts.Num(), 2)) { return false; }
		for (const UStaticMeshComponent* Part : FanOwner->Parts)
		{
			TestEqual(TEXT("ceiling fan parts take the authored prop ambient"),
				uint32(GetLightingChannelMaskForStruct(Part->LightingChannels)), AcDungeonAmbientChannels::PropExact);
		}
		TestEqual(TEXT("the stone fits its ceiling"), FanOwner->Parts[0]->GetStaticMesh()->GetFName(),
			bArm ? FName(TEXT("SM_fan_arm_calcite")) : FName(TEXT("SM_fan_junction_calcite")));
		TestFalse(TEXT("complete fan covers native"), Fan->IsVisible());
		FanOwner->Present(.1f, false, true);
		TestTrue(TEXT("Classic restores native fan"), Fan->IsVisible());
	}
	return true;
}
#endif
