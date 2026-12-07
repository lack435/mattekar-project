#include "AcWallTorchComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcBridgeReaderTypes.h"
#include "AcCameraBodyTestHelpers.h"
#include "AcFireComponent.h"
#include "AcParticleTestWorld.h"
#include "AcRetailFlame.h"
#include "AcStaticParticles.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWallTorchTest,
	"Mattekar.Rendering.WallTorch.IdentityAndLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The kit's assets, loaded here as TickComponent's request would: each test runs alone in a fresh editor (#4780).
static bool LoadWallTorchKit(FAutomationTestBase& Test, const TArray<FSoftObjectPath>& Paths)
{
	for (const FSoftObjectPath& Path : Paths)
	{
		if (!Test.TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	return true;
}

static int32 KitFiresOn(const USceneComponent& Flame)
{
	int32 Fires = 0;
	for (const USceneComponent* Child : Flame.GetAttachChildren())
	{
		Fires += Cast<UAcFireComponent>(Child) ? 1 : 0;
	}
	return Fires;
}

bool FAcWallTorchTest::RunTest(const FString& Parameters)
{
	if (!LoadWallTorchKit(*this, UAcWallTorchComponent::PresentationAssetPaths())) { return false; }
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	if (!TestNotNull(TEXT("Isolated world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Mesh);
	Actor->AddInstanceComponent(Mesh);
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Mesh->RegisterComponent();
	Mesh->SetWorldTransform(FTransform(FRotator(0, 73, 0), FVector(700, -500, 40), FVector(1.25)));
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
	Actor->AddInstanceComponent(Program);
	Program->SetupAttachment(Mesh);
	Program->RegisterComponent();
	Program->bExamination = true; // Cell eligibility without a live effects domain.
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
	Actor->AddInstanceComponent(Light);
	Light->SetupAttachment(Mesh);
	Light->RegisterComponent();
	const FVector Original(0.5, 11, 57.5);
	Light->SetRelativeLocation(Original);
	Light->SetIntensity(137);
	UAcWallTorchComponent::Attach(*Program, 0x020005D9);
	TestNull(TEXT("Standing candle is untouched"), Actor->FindComponentByClass<UAcWallTorchComponent>());
	UAcWallTorchComponent::Attach(*Program, 0x020001E5);
	TestNull(TEXT("The fort torch keeps its authored prop"), Actor->FindComponentByClass<UAcWallTorchComponent>());
	// The same torch placed lit with other reaches takes the kit too.
	for (const uint32 Sibling : {0x020001E8u, 0x020001EAu, 0x0200026Du, 0x0200026Eu})
	{
		UAcWallTorchComponent::Attach(*Program, Sibling);
		UAcWallTorchComponent* SiblingTorch = Actor->FindComponentByClass<UAcWallTorchComponent>();
		if (TestNotNull(*FString::Printf(TEXT("Torch 0x%08X takes the kit"), Sibling), SiblingTorch))
		{
			SiblingTorch->DestroyComponent();
		}
	}
	UAcWallTorchComponent::Attach(*Program, 0x020001EB);
	UAcWallTorchComponent* Torch = Actor->FindComponentByClass<UAcWallTorchComponent>();
	if (!TestNotNull(TEXT("Wall torch attaches without a location filter"), Torch)) { return false; }
	UAcWallTorchComponent::Attach(*Program, 0x020001EB);
	TInlineComponentArray<UAcWallTorchComponent*> Owners(Actor);
	TestEqual(TEXT("Repeated attach has one owner"), Owners.Num(), 1);
	Torch->UpdatePresentation(false, true);
	TestFalse(TEXT("Unready presentation leaves source visible"), Mesh->bHiddenInGame);
	for (const TCHAR* Role : {TEXT("wood"), TEXT("iron"), TEXT("twine"), TEXT("flame")})
	{
		const FString Path = FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_")) + Role;
		UStaticMesh* Shape = LoadObject<UStaticMesh>(nullptr, *Path);
		if (!TestNotNull(TEXT("Saved shared torch part"), Shape)) { return false; }
		TestTrue(TEXT("Saved torch retains authored LODs"), Shape->GetNumLODs() >= 3);
	}
	if (!TestTrue(TEXT("Shared torch kit loads"), Torch->LoadPresentation())) { return false; }
	TestEqual(TEXT("Four saved parts"), Torch->Parts.Num(), 4);
	TestEqual(TEXT("The kit's fire replaces the flame part"), KitFiresOn(*Torch->Parts[3]), 1);
	for (UStaticMeshComponent* Part : Torch->Parts)
	{
		TestEqual(TEXT("Authored parts add no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	}
	UStaticMeshComponent* Iron = Torch->Parts[1];
	const FBox IronBounds = Iron->GetStaticMesh()->GetBoundingBox();
	const FVector PlateBack = Iron->GetComponentTransform().TransformPosition(
		FVector(IronBounds.GetCenter().X, IronBounds.Min.Y, IronBounds.GetCenter().Z));
	const FVector WallFace = Mesh->GetComponentTransform().TransformPosition(FVector(0, -17, 21));
	const FVector WallNormal = Mesh->GetComponentTransform().TransformVectorNoScale(FVector(0, 1, 0));
	const double PlateGap = FVector::DotProduct(PlateBack - WallFace, WallNormal);
	TestTrue(TEXT("Rotated/scaled backplate seats into the wall instead of floating at the setup pivot"),
		PlateGap <= 0 && PlateGap > -2);
	Torch->UpdatePresentation(true, true);
	TestTrue(TEXT("Original hidden with collision retained"), Mesh->bHiddenInGame &&
		Mesh->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics);
	TestTrue(TEXT("Light follows rotated/scaled mount"), Light->GetComponentLocation().Equals(
		Mesh->GetComponentTransform().TransformPosition(FVector(0, 10.75, 58)), 0.001));
	TestEqual(TEXT("Native intensity preserved"), Light->Intensity, 137.f);
	TInlineComponentArray<UPointLightComponent*> Lights(Actor);
	TestEqual(TEXT("No duplicate light"), Lights.Num(), 1);
	TestTrue(TEXT("Body visible in eligible cell"), Torch->Parts[0]->IsVisible());
	TestFalse(TEXT("Flame requires an emitting source"), Torch->Parts[3]->IsVisible());
	ExpectCameraBodies(*this, *Actor);
	Program->bExamination = false;
	Torch->UpdatePresentation(true, true);
	TestFalse(TEXT("Cell rejection hides body"), Torch->Parts[0]->IsVisible());
	Program->bExamination = true;
	Torch->UpdatePresentation(true, false);
	TestTrue(TEXT("Classic Effects retains remastered body"), Torch->Parts[0]->IsVisible());
	TestFalse(TEXT("Classic Effects hides authored flame"), Torch->Parts[3]->IsVisible());
	Torch->UpdatePresentation(false, true);
	TestFalse(TEXT("Classic World Art restores source"), Mesh->bHiddenInGame);
	TestTrue(TEXT("Classic World Art restores light"), Light->GetRelativeLocation().Equals(Original));
	Mesh->SetHiddenInGame(true);
	Torch->UpdatePresentation(true, true);
	TestFalse(TEXT("Initially hidden source stays hidden"), Torch->Parts[0]->IsVisible());
	const TArray<TObjectPtr<UStaticMeshComponent>> Parts = Torch->Parts;
	Torch->DestroyComponent();
	TestTrue(TEXT("Destruction restores previous hidden state"), Mesh->bHiddenInGame);
	TestTrue(TEXT("Destruction restores light"), Light->GetRelativeLocation().Equals(Original));
	for (UStaticMeshComponent* Part : Parts)
	{
		TestFalse(TEXT("Destruction retires authored components"), Part->IsRegistered());
	}

	// The same torch with no setup light (0x0200111F, #3727) brings its lit twin's, at its flame,
	// and leaves any other light on the owner (the glow card stand-in's) alone.
	UAcAssetLibrary* Library = NewObject<UAcAssetLibrary>();
	FAcLight TwinLight;
	TwinLight.Color = FLinearColor(.98f, .84f, .61f);
	TwinLight.FalloffM = 4.f;
	Library->SetupLightDefs.Add(0x020001EB, {TwinLight});
	AActor* Dark = World->SpawnActor<AActor>();
	UStaticMeshComponent* DarkMesh = NewObject<UStaticMeshComponent>(Dark);
	Dark->SetRootComponent(DarkMesh);
	Dark->AddInstanceComponent(DarkMesh);
	DarkMesh->SetMobility(EComponentMobility::Movable);
	DarkMesh->RegisterComponent();
	DarkMesh->SetWorldTransform(FTransform(FRotator(0, -40, 0), FVector(-300, 200, 90)));
	UAcStaticParticleComponent* DarkProgram = NewObject<UAcStaticParticleComponent>(Dark);
	Dark->AddInstanceComponent(DarkProgram);
	DarkProgram->SetupAttachment(DarkMesh);
	DarkProgram->RegisterComponent();
	DarkProgram->bExamination = true;
	DarkProgram->SetupId = 0x0200111F;
	DarkProgram->Assets = Library;
	UPointLightComponent* StandIn = NewObject<UPointLightComponent>(Dark);
	Dark->AddInstanceComponent(StandIn);
	StandIn->SetupAttachment(DarkMesh);
	StandIn->RegisterComponent();
	StandIn->SetRelativeLocation(FVector(0, 0, 150));
	UAcWallTorchComponent::Attach(*DarkProgram, 0x0200111F);
	UAcWallTorchComponent* DarkTorch = Dark->FindComponentByClass<UAcWallTorchComponent>();
	if (!TestNotNull(TEXT("The lightless torch takes the kit too"), DarkTorch)) { return false; }
	if (!TestTrue(TEXT("Its kit loads"), DarkTorch->LoadPresentation())) { return false; }
	TestFalse(TEXT("Not lighting before it shows"), FAcFixtureOwnLight::IsLighting(*Dark));
	DarkTorch->UpdatePresentation(true, true);
	TestTrue(TEXT("Lighting while it shows"), FAcFixtureOwnLight::IsLighting(*Dark));
	if (TestNotNull(TEXT("A light of its own"), DarkTorch->OwnLight.Get()))
	{
		TestTrue(TEXT("Lit while the torch draws"), DarkTorch->OwnLight.IsLit());
		TestTrue(TEXT("In its lit twin's colour"), DarkTorch->OwnLight.Get()->GetLightColor().Equals(TwinLight.Color, .02f));
		TestTrue(TEXT("At the kit's flame"), DarkTorch->OwnLight.Get()->GetComponentLocation().Equals(
			DarkMesh->GetComponentTransform().TransformPosition(FVector(0, 10.75, 58)), 0.001));
	}
	TestTrue(TEXT("The stand-in's light stays put"), StandIn->GetRelativeLocation().Equals(FVector(0, 0, 150)));
	DarkTorch->UpdatePresentation(false, true);
	TestFalse(TEXT("Classic World Art: not lighting"), FAcFixtureOwnLight::IsLighting(*Dark));
	TestFalse(TEXT("Classic World Art: its light goes out"), DarkTorch->OwnLight.IsLit());
	UPointLightComponent* OwnLight = DarkTorch->OwnLight.Get();
	DarkTorch->DestroyComponent();
	TestFalse(TEXT("Destruction retires its light"), OwnLight->IsRegistered());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerWallTorchTest,
	"Mattekar.Rendering.WallTorch.ServerTorch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerWallTorchTest::RunTest(const FString& Parameters)
{
	// The server's Torch (#4615): the same kit on its mirror, never on another weenie or a creature on a torch's setup.
	AcObject Object{};
	Object.object_id = 0x7A000123;
	Object.weenie_class_id = 3644;
	Object.setup_id = 0x0200026D;
	Object.cell_id = 0x00EF0105;
	TestTrue(TEXT("the server Torch takes the kit"), UAcWallTorchComponent::IsServerTorch(Object));
	Object.flags = AC_OBJ_IS_CREATURE;
	TestFalse(TEXT("a creature on its setup does not"), UAcWallTorchComponent::IsServerTorch(Object));
	Object.flags = 0;
	Object.weenie_class_id = 7323;
	TestFalse(TEXT("nor another weenie on a torch's setup"), UAcWallTorchComponent::IsServerTorch(Object));
	Object.weenie_class_id = 3644;
	Object.setup_id = 0x020001EB;
	TestFalse(TEXT("nor the Torch on a setup it is not fitted to"), UAcWallTorchComponent::IsServerTorch(Object));
	Object.setup_id = 0x0200026D;

	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	if (!TestNotNull(TEXT("Isolated world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Mesh);
	Actor->AddInstanceComponent(Mesh);
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->RegisterComponent();
	UAcWallTorchComponent::ReconcileMirror(*Mesh, Object, false, nullptr);
	TestNull(TEXT("a held or pending torch keeps its retail model"), Actor->FindComponentByClass<UAcWallTorchComponent>());
	UAcWallTorchComponent::ReconcileMirror(*Mesh, Object, true, nullptr);
	UAcWallTorchComponent* Torch = Actor->FindComponentByClass<UAcWallTorchComponent>();
	if (!TestNotNull(TEXT("a resting server Torch takes the kit"), Torch)) { return false; }
	UAcWallTorchComponent::ReconcileMirror(*Mesh, Object, true, nullptr);
	TInlineComponentArray<UAcWallTorchComponent*> Owners(Actor);
	TestEqual(TEXT("repeated reconciles keep one owner"), Owners.Num(), 1);
	TestEqual(TEXT("it follows the object's cell"), Torch->CellId, 0x00EF0105u);
	if (!LoadWallTorchKit(*this, UAcWallTorchComponent::PresentationAssetPaths()) || !TestTrue(TEXT("its kit loads"), Torch->LoadPresentation())) { return false; }
	TestEqual(TEXT("its fire replaces the flame part"), KitFiresOn(*Torch->Parts[3]), 1);

	// No light on the server copy, and none lit: retail burns its flame anyway, so the kit's does while retail's would.
	Torch->Present(true, true, true, true);
	TestTrue(TEXT("the retail torch hides"), Mesh->bHiddenInGame);
	TestTrue(TEXT("the kit draws in an eligible cell"), Torch->Parts[0]->IsVisible());
	TestTrue(TEXT("its flame burns while retail's would, its light dark"), Torch->Parts[3]->IsVisible());
	TestTrue(TEXT("and its native rows give way to it"), AcRetailFlame::IsPresented(*Actor));
	Torch->Present(true, true, true, false);
	TestFalse(TEXT("and goes out with retail's (out of reach or stopped)"), Torch->Parts[3]->IsVisible());
	Torch->Present(true, false, true, true);
	TestFalse(TEXT("Classic Effects hides the kit's flame"), Torch->Parts[3]->IsVisible());
	TestFalse(TEXT("and hands retail's rows back"), AcRetailFlame::IsPresented(*Actor));
	Torch->Present(true, true, false, true);
	TestFalse(TEXT("a cell the client does not draw hides the kit"), Torch->Parts[0]->IsVisible());
	TestFalse(TEXT("and leaves its rows to the client"), AcRetailFlame::IsPresented(*Actor));
	Torch->Present(true, true, true, true);
	Mesh->SetVisibility(false);
	Torch->Present(true, true, true, true);
	TestFalse(TEXT("a torch the client stopped drawing (NODRAW) claims nothing"), AcRetailFlame::IsPresented(*Actor));
	Mesh->SetVisibility(true);
	Torch->Present(true, true, true, true);
	Torch->UpdatePresentation(false, true);
	TestFalse(TEXT("Classic World Art hands the rows back"), AcRetailFlame::IsPresented(*Actor));
	Torch->Present(true, true, true, true);
	Object.flags = AC_OBJ_IS_CREATURE;
	UAcWallTorchComponent::ReconcileMirror(*Mesh, Object, true, nullptr);
	TestNull(TEXT("an object that turns out a creature loses the kit"), Actor->FindComponentByClass<UAcWallTorchComponent>());
	TestFalse(TEXT("and hands its rows back"), AcRetailFlame::IsPresented(*Actor));
	TestFalse(TEXT("and its retail model"), Mesh->bHiddenInGame);
	return true;
}
#endif
