#include "AcGharundimLanternComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonAmbientChannels.h"
#include "AcGharundimTerraceInterior.h"
#include "AcGharundimF38.h"
#include "AcBridgeReaderTypes.h"
#include "AcParticleTestWorld.h"
#include "AcRetailFlame.h"
#include "AcStaticParticles.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimLanternTest,
	"Mattekar.Rendering.GharundimTerrace.LanternLifetimeAndLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimLanternTest::RunTest(const FString& Parameters)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	if (!TestNotNull(TEXT("Isolated world"), World)) { return false; }
	for (const TCHAR* Name : {TEXT("SM_WallLantern"), TEXT("SM_BlueFlame")})
	{
		if (!TestNotNull(TEXT("Saved fixture asset"), LoadObject<UStaticMesh>(nullptr,
			*(FString(AcGharundimTerraceInterior::AssetRoot) + Name)))) { return false; }
	}
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Mesh);
	Actor->AddInstanceComponent(Mesh);
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Mesh->RegisterComponent();
	const FTransform Pose(FRotator(0, 73, 0), FVector(700, -500, 40));
	Mesh->SetWorldTransform(Pose);
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
	Actor->AddInstanceComponent(Light);
	Light->SetupAttachment(Mesh);
	Light->RegisterComponent();
	const FVector OriginalLocation(0, 0, 13.33);
	Light->SetRelativeLocation(OriginalLocation);
	Light->SetLightColor(FLinearColor(.19462f, .39157f, .78354f));
	Light->SetIntensity(120);
	Light->SetAttenuationRadius(750);
	const FLinearColor OriginalColor = Light->GetLightColor();
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
	Actor->AddInstanceComponent(Program);
	Program->SetupAttachment(Mesh);
	Program->RegisterComponent();
	Program->bExamination = true;
	Program->SetupId = 0x020001EB;
	UAcGharundimLanternComponent::Attach(*Program);
	TestNull(TEXT("Unrelated fixture untouched"), Actor->FindComponentByClass<UAcGharundimLanternComponent>());
	Program->SetupId = 0x02000372;
	AcGharundimF38::AttachFixture(*Program, *Mesh);
	TestNull(TEXT("Same lantern in an unrelated prefab stays native"), Actor->FindComponentByClass<UAcGharundimLanternComponent>());
	Mesh->ComponentTags.Add(TEXT("GharundimF38Bound"));
	AcGharundimF38::AttachFixture(*Program, *Mesh);
	TestNotNull(TEXT("F38 slot receives its authored housing"), Actor->FindComponentByClass<UAcGharundimLanternComponent>());
	UAcGharundimLanternComponent::Attach(*Program);
	TInlineComponentArray<UAcGharundimLanternComponent*> Components(Actor);
	if (!TestEqual(TEXT("One fixture owner"), Components.Num(), 1)) { return false; }
	UAcGharundimLanternComponent* Lantern = Components[0];
	if (!TestTrue(TEXT("Saved fixture prepares"), Lantern->Prepare())) { return false; }
	Lantern->Present(true, true);
	TestTrue(TEXT("Native geometry hidden"), Mesh->bHiddenInGame);
	TestTrue(TEXT("Native transform retained"), Mesh->GetComponentTransform().Equals(Pose));
	TestEqual(TEXT("Native physics retained"), Mesh->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	TestTrue(TEXT("Housing seats at the rotated wall"), Lantern->Housing->GetComponentLocation().Equals(
		Pose.TransformPosition(FVector(0, -25, 0))));
	TestTrue(TEXT("Light is above the shifted bowl"), Light->GetComponentLocation().Equals(
		Pose.TransformPosition(OriginalLocation + FVector(0, 3.1918, 0)), .001));
	TestEqual(TEXT("Long throw unchanged"), Light->AttenuationRadius, 750.f);
	TestEqual(TEXT("Long intensity unchanged"), Light->Intensity, 120.f);
	TestEqual(TEXT("Short throw"), Lantern->NearLight->AttenuationRadius, 90.f);
	TestEqual(TEXT("Short intensity follows native"), Lantern->NearLight->Intensity, 90.f);
	TestEqual(TEXT("No short indirect contribution"), Lantern->NearLight->IndirectLightingIntensity, 0.f);
	TestFalse(TEXT("Flame needs active native emitter"), Lantern->Flame->IsVisible());
	Light->SetIntensity(40);
	Lantern->Present(true, true);
	TestEqual(TEXT("Exposure/intensity follows live light"), Lantern->NearLight->Intensity, 30.f);
	Light->SetVisibility(false);
	Lantern->Present(true, true);
	TestFalse(TEXT("Light-off hides short spill"), Lantern->NearLight->IsVisible());
	Light->SetVisibility(true);
	Program->bExamination = false;
	Lantern->Present(true, true);
	TestFalse(TEXT("Ineligible cell hides housing"), Lantern->Housing->IsVisible());
	Program->bExamination = true;
	Lantern->Present(true, false);
	TestTrue(TEXT("Classic Effects retains housing"), Lantern->Housing->IsVisible());
	TestFalse(TEXT("Classic Effects hides authored flame"), Lantern->Flame->IsVisible());
	Lantern->Present(false, true);
	TestFalse(TEXT("Classic restores native visibility"), Mesh->bHiddenInGame);
	TestTrue(TEXT("Classic restores light transform"), Light->GetRelativeLocation().Equals(OriginalLocation));
	TestTrue(TEXT("Classic restores light color"), Light->GetLightColor().Equals(OriginalColor, .01f));
	TestFalse(TEXT("Classic hides short spill"), Lantern->NearLight->IsVisible());
	Lantern->Present(true, true);
	UPointLightComponent* NearLight = Lantern->NearLight;
	UStaticMeshComponent* Housing = Lantern->Housing;
	TestTrue(TEXT("The housing takes the props' ambient"), AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Housing->LightingChannels)) == AcDungeonAmbientChannels::EReceiver::Prop);
	Lantern->DestroyComponent();
	TestFalse(TEXT("Cleanup removes short light"), NearLight->IsRegistered());
	TestFalse(TEXT("Cleanup removes housing"), Housing->IsRegistered());
	TestTrue(TEXT("Cleanup restores native light"), Light->GetRelativeLocation().Equals(OriginalLocation));
	TestFalse(TEXT("Cleanup restores native visibility"), Mesh->bHiddenInGame);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerGharundimLampTest,
	"Mattekar.Rendering.GharundimTerrace.ServerLamp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerGharundimLampTest::RunTest(const FString& Parameters)
{
	// The server's Gharu'ndim Lamp (#4660): the terrace housing on its mirror, never on a creature.
	AcObject Object{};
	Object.object_id = 0x7A000456;
	Object.weenie_class_id = 25764;
	Object.setup_id = 0x02000372;
	Object.cell_id = 0x00EF0105;
	TestTrue(TEXT("the housing lamp takes the housing"), UAcGharundimLanternComponent::IsServerLamp(Object));
	Object.flags = AC_OBJ_IS_CREATURE;
	TestFalse(TEXT("a creature does not"), UAcGharundimLanternComponent::IsServerLamp(Object));
	Object.flags = 0;
	Object.weenie_class_id = 3644;
	TestFalse(TEXT("nor another weenie"), UAcGharundimLanternComponent::IsServerLamp(Object));
	Object.weenie_class_id = 25764;

	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	if (!TestNotNull(TEXT("Isolated world"), World)) { return false; }
	for (const TCHAR* Name : {TEXT("SM_WallLantern"), TEXT("SM_BlueFlame")})
	{
		if (!TestNotNull(TEXT("Saved fixture asset"), LoadObject<UStaticMesh>(nullptr,
			*(FString(AcGharundimTerraceInterior::AssetRoot) + Name)))) { return false; }
	}
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Mesh);
	Actor->AddInstanceComponent(Mesh);
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->RegisterComponent();
	UAcGharundimLanternComponent::ReconcileMirror(*Mesh, Object, false, nullptr);
	TestNull(TEXT("a held or pending lamp keeps its retail model"), Actor->FindComponentByClass<UAcGharundimLanternComponent>());
	UAcGharundimLanternComponent::ReconcileMirror(*Mesh, Object, true, nullptr);
	UAcGharundimLanternComponent::ReconcileMirror(*Mesh, Object, true, nullptr);
	TInlineComponentArray<UAcGharundimLanternComponent*> Owners(Actor);
	if (!TestEqual(TEXT("a resting lamp takes one owner"), Owners.Num(), 1)) { return false; }
	UAcGharundimLanternComponent* Lamp = Owners[0];
	TestEqual(TEXT("it follows the object's cell"), Lamp->CellId, 0x00EF0105u);

	// The server's light: set off, as a lamp the server never lit.
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
	Actor->AddInstanceComponent(Light);
	Light->SetupAttachment(Mesh);
	Light->RegisterComponent();
	Light->SetIntensity(0);
	Lamp->NativeLight = Light;
	if (!TestTrue(TEXT("its housing prepares"), Lamp->Prepare())) { return false; }
	Lamp->Present(true, true);
	Lamp->Show(true, true, true, true);
	TestTrue(TEXT("the retail lamp hides"), Mesh->bHiddenInGame);
	TestTrue(TEXT("the housing draws in an eligible cell"), Lamp->Housing->IsVisible());
	TestTrue(TEXT("its flame burns while retail's would, light or not"), Lamp->Flame->IsVisible());
	TestTrue(TEXT("and retail's rows give way to it"), AcRetailFlame::IsPresented(*Actor));
	Lamp->Show(true, true, true, false);
	TestFalse(TEXT("and goes out with retail's"), Lamp->Flame->IsVisible());
	Lamp->Show(true, true, false, true);
	TestFalse(TEXT("a cell the client does not draw hides the housing"), Lamp->Housing->IsVisible());
	TestFalse(TEXT("and leaves its rows to the client"), AcRetailFlame::IsPresented(*Actor));
	Lamp->Show(true, false, true, true);
	TestFalse(TEXT("Classic Effects hands retail's rows back"), AcRetailFlame::IsPresented(*Actor));
	Lamp->Show(true, true, true, true);
	Object.flags = AC_OBJ_IS_CREATURE;
	UAcGharundimLanternComponent::ReconcileMirror(*Mesh, Object, true, nullptr);
	TestNull(TEXT("an object that turns out a creature loses the housing"),
		Actor->FindComponentByClass<UAcGharundimLanternComponent>());
	TestFalse(TEXT("and hands its rows back"), AcRetailFlame::IsPresented(*Actor));
	TestFalse(TEXT("and its retail model"), Mesh->bHiddenInGame);
	return !HasAnyErrors();
}
#endif
