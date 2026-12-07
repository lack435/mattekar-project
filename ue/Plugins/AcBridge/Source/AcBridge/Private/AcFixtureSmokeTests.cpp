#include "AcFixtureSmokeComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcForgeCinderComponent.h"
#include "AcParticleTestWorld.h"
#include "AcStaticParticles.h"
#include "AcWorldPick.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "ac_bridge_protocol.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFixtureSmokeRoutingTest, "Mattekar.Rendering.FixtureSmoke.GlobalRouting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFixtureSmokeRoutingTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	if (!World) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Actor);
	Actor->SetRootComponent(Root);
	Root->RegisterComponent();

	// Two static placements on the same scenery actor keep independent outlets.
	const TSharedRef<FAcParticleProgramLibrary> Library = MakeShared<FAcParticleProgramLibrary>();
	Library->Scripts.Add(1, FAcParticleScript{});
	for (uint32 Setup : {0x0200043Bu, 0x0200124Bu, 0x0200124Au, 0x0200124Cu, 0x020005D9u})
	{
		Library->Setups.FindOrAdd(Setup).DefaultScript = 1;
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
		Program->SetupAttachment(Root);
		Program->RegisterComponent();
		if (!TestTrue(TEXT("Program initializes outside Holtburg"),
			Program->InitializeProgram(Library, Setup, nullptr, nullptr, 0x64D5001C, false, true))) { return false; }
		UAcFixtureSmokeComponent::AttachProgram(*Program);
		TestEqual(TEXT("Only approved fixture setups receive a volume"), Program->GetNumChildrenComponents(),
			Setup == 0x020005D9u ? 0 : 1);
	}

	TWeakObjectPtr<UAcFixtureSmokeComponent> Slot;
	AcObject Object{};
	Object.object_id = 123;
	Object.setup_id = 0x0200124B;
	Object.cell_id = 0x64D5001C;
	UAcFixtureSmokeComponent::ReconcileMirror(*Actor, Object, Slot);
	if (!TestTrue(TEXT("Mirrored oven gains a volume"), Slot.IsValid())) { return false; }
	// The volume is metres wide; as pick geometry it took clicks meant for the forge's neighbours.
	TestTrue(TEXT("The smoke volume is never pick geometry"), AcWorldPick::IsPickEffect(*Slot));
	UStaticMeshComponent* Rider = NewObject<UStaticMeshComponent>(Actor);
	Rider->SetupAttachment(Slot.Get());
	TestTrue(TEXT("Art riding the volume (the cinders) is not either"), AcWorldPick::IsPickEffect(*Rider));
	TestFalse(TEXT("The fixture's own art stays pickable"), AcWorldPick::IsPickEffect(*Root));
	Rider->DestroyComponent();
	const auto First = Slot;
	Object.cell_id = 0xA9B4001C;
	UAcFixtureSmokeComponent::ReconcileMirror(*Actor, Object, Slot);
	TestTrue(TEXT("Crossing a landblock keeps the same volume"), Slot == First);
	TestFalse(TEXT("The pending replacement keeps the retail emitter"), Slot->ReplacesEmitter(0x3200020D));
	Slot->SetPresenting(true);
	TestTrue(TEXT("Ready oven replaces its smoke"), Slot->ReplacesEmitter(0x3200020D));
	TestFalse(TEXT("Other effects on the same owner survive"), Slot->ReplacesEmitter(0x32000417));
	for (uint32 Crucible : {0x0200124Au, 0x0200124Cu})
	{
		Object.setup_id = Crucible;
		UAcFixtureSmokeComponent::ReconcileMirror(*Actor, Object, Slot);
		if (!TestTrue(TEXT("Crucible gains its own volume"), Slot.IsValid())) { return false; }
		TestFalse(TEXT("Retail survives pending load"), Slot->ReplacesEmitter(0x320001B0));
		Slot->SetPresenting(true);
		for (uint32 Info : {0x32000681u, 0x32000682u, 0x320001B0u})
		{
			TestTrue(TEXT("Ready crucible owns its continuous layers"), Slot->ReplacesEmitter(Info));
		}
		TestFalse(TEXT("The crucible use burst survives"), Slot->ReplacesEmitter(0x320001FF));
		TestFalse(TEXT("Unrelated exhaust survives"), Slot->ReplacesEmitter(0x3200020D));
		Slot->SetPresenting(false);
		TestFalse(TEXT("Turning off the effect releases the native layers"), Slot->ReplacesEmitter(0x32000681));
	}
	Object.setup_id = 0x020005D9;
	UAcFixtureSmokeComponent::ReconcileMirror(*Actor, Object, Slot);
	TestFalse(TEXT("Changing setup releases oven ownership"), Slot.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcForgeCinderTest, "Mattekar.Rendering.FixtureSmoke.CinderLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcForgeCinderTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	UStaticMesh* Shape = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/FixtureSmoke/M_ForgeCinder.M_ForgeCinder"));
	if (!World || !TestNotNull(TEXT("Cinder shape"), Shape) || !TestNotNull(TEXT("Saved cinder material"), Material))
	{
		return false;
	}
	AActor* Actor = World->SpawnActor<AActor>();
	for (const bool bAlchemy : {false, true})
	{
		UAcForgeCinderComponent* Cinders = NewObject<UAcForgeCinderComponent>(Actor);
		Actor->AddInstanceComponent(Cinders);
		Cinders->RegisterComponent();
		Cinders->Initialize(*Shape, *Material, bAlchemy);
		Cinders->SetBurning(true);
		Cinders->TickComponent(.05f, LEVELTICK_All, &Cinders->PrimaryComponentTick);
		int32 Visible = 0;
		for (USceneComponent* Child : Cinders->GetAttachChildren())
		{
			if (!Child->IsVisible()) { continue; }
			++Visible;
			UStaticMeshComponent* Mesh = CastChecked<UStaticMeshComponent>(Child);
			UMaterialInstanceDynamic* Instance = CastChecked<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
			const FLinearColor Color = Instance->K2_GetVectorParameterValue(TEXT("Incandescence"));
			TestTrue(TEXT("Cinder rises above the charge"), Child->GetRelativeLocation().Z > 0.);
			TestEqual(TEXT("Hot cinder follows the charge color"), Color.G > Color.R, bAlchemy);
		}
		TestTrue(TEXT("One to three cinders lift on ignition"), Visible >= 1 && Visible <= 3);
		Cinders->SetBurning(false);
		TestFalse(TEXT("An extinguished forge stops simulating"), Cinders->IsComponentTickEnabled());
		for (USceneComponent* Child : Cinders->GetAttachChildren())
		{
			TestFalse(TEXT("Extinguishing the forge clears the cinders"), Child->IsVisible());
		}
		Cinders->DestroyComponent();
	}
	return true;
}
#endif
