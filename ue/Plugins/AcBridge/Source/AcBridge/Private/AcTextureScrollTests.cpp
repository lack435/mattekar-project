#include "AcTextureScroll.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcParticlePresentation.h"
#include "AcParticlePrograms.h"
#include "AcPrimitiveDataSlots.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTextureScrollTest,
	"Mattekar.Rendering.TextureScroll",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Retail's TextureVelocity hook (the Mag-Ma! lava floor's DefaultScript): a setup whose DefaultScript sets a rate
// scrolls its meshes at that rate, through custom primitive data the runtime content masters read; others stay still.
bool FAcTextureScrollTest::RunTest(const FString& Parameters)
{
	FAcParticleProgramLibrary Programs;
	FAcParticleSetupProgram Lava;
	Lava.DefaultScript = 0x33000D3C;
	Programs.Setups.Add(0x02000DA8, Lava);
	FAcParticleSetupProgram Fire;
	Fire.DefaultScript = 0x33000253;
	Programs.Setups.Add(0x02000485, Fire);
	TMap<uint32, FVector2f> Rates;
	Rates.Add(0x33000D3C, FVector2f(.03f, .03f));
	TestEqual(TEXT("The Mag-Ma! floor scrolls at its script's rate"),
		UAcAssetLibrary::SetupTextureVelocity(&Programs, Rates, 0x02000DA8), FVector2f(.03f, .03f));
	TestTrue(TEXT("A setup whose script sets no rate stays still"),
		UAcAssetLibrary::SetupTextureVelocity(&Programs, Rates, 0x02000485).IsZero());
	TestTrue(TEXT("So does one with no program"), UAcAssetLibrary::SetupTextureVelocity(&Programs, Rates, 0x02001234).IsZero());
	TestTrue(TEXT("Or with no program library"), UAcAssetLibrary::SetupTextureVelocity(nullptr, Rates, 0x02000DA8).IsZero());

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Sheet = World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Sheet);
	Sheet->SetRootComponent(Mesh);
	Mesh->RegisterComponent();
	UAcParticlePrimitive* Sprite = NewObject<UAcParticlePrimitive>(Sheet);
	Sheet->AddInstanceComponent(Sprite);
	Sprite->SetupAttachment(Mesh);
	Sprite->RegisterComponent();
	TestTrue(TEXT("An unset mesh stays still"), AcTextureScroll::Get(*Mesh).IsZero());
	AcTextureScroll::ApplyToActor(*Sheet, FVector2f(.03f, .05f));
	TestEqual(TEXT("The sheet's mesh scrolls at the rate"), AcTextureScroll::Get(*Mesh), FVector2f(.03f, .05f));
	TestEqual(TEXT("In the slots the masters read"), Mesh->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::TextureScrollV], .05f);
	TestTrue(TEXT("Its particles do not"), AcTextureScroll::Get(*Sprite).IsZero());
	AcTextureScroll::Apply(*Mesh, FVector2f::ZeroVector);
	TestTrue(TEXT("A zero rate stops it (a mirror reused for another object)"), AcTextureScroll::Get(*Mesh).IsZero());
	return true;
}
#endif
