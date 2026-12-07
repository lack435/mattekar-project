#include "AcStaticWeaponElementComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcParticleTestWorld.h"
#include "AcParticles.h"
#include "AcStaticParticles.h"
#include "AcWeaponElementRegistry.h"
#include "Components/StaticMeshComponent.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStaticWeaponElementTest,
	"Mattekar.Rendering.WeaponElements.StaticPlacements",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcStaticWeaponElementTest::RunTest(const FString& Parameters)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	if (!TestNotNull(TEXT("Isolated world"), World)) { return false; }
	UAcAssetLibrary* Library = NewObject<UAcAssetLibrary>();
	auto Spec = [](uint32 InfoId, const FVector& AcOffset)
	{
		FAcEmitterSpec Result;
		Result.EmitterInfoId = InfoId;
		Result.AcOffset = AcOffset;
		return Result;
	};
	// The fire arrow (0x020003CE, a Setup the table claims as fire ammo) and an unclaimed setup running only a
	// companion flame, which stays retail away from its element's core (a lantern's).
	Library->SetupParticleSpecs.Add(0x020003CE, {Spec(0x32000026, FVector(0., 1., 0.)), Spec(0x32000024, FVector(0., 1., 0.))});
	Library->SetupParticleSpecs.Add(0x02000485, {Spec(0x32000024, FVector::ZeroVector)});
	auto MakeStatic = [World, Library](uint32 SetupId, TArray<UAcParticleComponent*>& OutRetail, TArray<uint32> InfoIds)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Mesh);
		Actor->AddInstanceComponent(Mesh);
		Mesh->RegisterComponent();
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
		Actor->AddInstanceComponent(Program);
		Program->SetupAttachment(Mesh);
		Program->RegisterComponent();
		Program->bExamination = true;
		Program->SetupId = SetupId;
		Program->Assets = Library;
		uint32 Id = 1;
		for (const uint32 InfoId : InfoIds)
		{
			UAcParticleComponent* Retail = NewObject<UAcParticleComponent>(Actor);
			Actor->AddInstanceComponent(Retail);
			Retail->SetupAttachment(Program);
			Retail->RegisterComponent();
			FAcStaticParticleEmitter& Entry = Program->Emitters.Add(Id++);
			Entry.Component = Retail;
			Entry.InfoId = InfoId;
			OutRetail.Add(Retail);
		}
		return Program;
	};

	TArray<UAcParticleComponent*> Lantern;
	UAcStaticParticleComponent* Unclaimed = MakeStatic(0x02000485, Lantern, {0x32000024});
	UAcStaticWeaponElementComponent::Attach(*Unclaimed, 0x02000485);
	TestNull(TEXT("A static the table does not claim keeps its retail effect"),
		Unclaimed->GetOwner()->FindComponentByClass<UAcStaticWeaponElementComponent>());

	TArray<UAcParticleComponent*> Retail;
	UAcStaticParticleComponent* Arrow = MakeStatic(0x020003CE, Retail, {0x32000026, 0x32000024, 0x32000099});
	UAcStaticWeaponElementComponent::Attach(*Arrow, 0x020003CE);
	UAcStaticWeaponElementComponent::Attach(*Arrow, 0x020003CE);
	TInlineComponentArray<UAcStaticWeaponElementComponent*> Owners(Arrow->GetOwner());
	if (!TestEqual(TEXT("A claimed static takes one element owner, attached twice"), Owners.Num(), 1)) { return false; }
	UAcStaticWeaponElementComponent* Element = Owners[0];
	TestEqual(TEXT("The fire arrow draws fire ammo"), Element->Element, FAcWeaponElementRegistry::Shipped().Find(TEXT("fireammo")));
	// AC (0, 1, 0) m is UE (0, -100, 0) cm, as the object mirror converts.
	TestTrue(TEXT("Its hooks are the Setup's, in its frame"),
		Element->HooksCm.Num() == 2 && Element->HooksCm[0].Equals(FVector(0., -100., 0.)));

	Element->SetPresenting(true);
	TestTrue(TEXT("Presenting, the claimed retail emitters give way"),
		Retail[0]->bPresentationReplaced && Retail[1]->bPresentationReplaced);
	TestFalse(TEXT("An emitter the element does not claim stays drawn"), Retail[2]->bPresentationReplaced);
	Element->SetPresenting(false);
	TestFalse(TEXT("Classic hands the retail emitters back"), Retail[0]->bPresentationReplaced || Retail[1]->bPresentationReplaced);
	Element->SetPresenting(true);
	Element->DestroyComponent();
	TestFalse(TEXT("Retiring the owner hands them back"), Retail[0]->bPresentationReplaced);
	return true;
}

#endif
