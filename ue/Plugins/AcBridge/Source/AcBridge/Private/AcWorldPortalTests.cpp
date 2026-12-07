#include "AcWorldPortalComponent.h"
#include "AcAssetLibrary.h"
#include "AcSetupLightService.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldPortalLifecycleTest, "Mattekar.Rendering.WorldPortal.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldPortalLifecycleTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* Actor = World->SpawnActor<AActor>();
	USkeletalMeshComponent* Source = NewObject<USkeletalMeshComponent>(Actor);
	USkeletalMesh* SourceMesh = NewObject<USkeletalMesh>(Actor);
	SourceMesh->GetMaterials().SetNum(4);
	Source->SetSkeletalMesh(SourceMesh);
	Actor->SetRootComponent(Source);
	Source->RegisterComponent();
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	UAcWorldPortalComponent* Component = NewObject<UAcWorldPortalComponent>(Actor);
	Component->Source = Source;
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	UMaterial* Master = NewObject<UMaterial>();
	UMaterialInstanceDynamic* Native = UMaterialInstanceDynamic::Create(Master, Actor);
	UTexture2D* Blue = UTexture2D::CreateTransient(4, 4);
	UTexture2D* Green = UTexture2D::CreateTransient(4, 4);
	Native->SetTextureParameterValue(TEXT("BaseColor"), Blue);
	Component->SetNativeAppearance(Native);
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		Source->SetMaterial(Slot, Native);
	}
	TestFalse(TEXT("Missing shader keeps native portal visible"), Component->ApplyMaterial());
	TestTrue(TEXT("Missing shader does not replace native material"), Source->GetMaterial(0) == Native);
	Component->PortalMaterial = UMaterialInstanceDynamic::Create(Master, Component);
	Component->HiddenMaterial = NewObject<UMaterial>();
	TestTrue(TEXT("Native hue is available"), Component->ApplyMaterial());
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		TestTrue(TEXT("All expanded portal slots are hidden"), Source->GetMaterial(Slot) == Component->HiddenMaterial);
	}
	TestTrue(TEXT("Native color texture feeds the procedural shader"),
		Component->PortalMaterial->K2_GetTextureParameterValue(TEXT("NativeColor")) == Blue);
	Native->SetTextureParameterValue(TEXT("BaseColor"), Green);
	Component->ApplyMaterial();
	TestTrue(TEXT("In-place palette update changes the bound hue"),
		Component->PortalMaterial->K2_GetTextureParameterValue(TEXT("NativeColor")) == Green);
	UMaterialInstanceDynamic* Override = UMaterialInstanceDynamic::Create(Master, Actor);
	Override->SetTextureParameterValue(TEXT("BaseColor"), Blue);
	Source->SetMaterial(0, Override);
	Component->SetNativeAppearance(Override);
	Component->ApplyMaterial();
	Component->Restore();
	TestTrue(TEXT("Rendition restore keeps the latest native override"), Source->GetMaterial(0) == Override);
	Component->ApplyMaterial();
	Component->SetNativeAppearance(nullptr);
	TestTrue(TEXT("Native emitter becoming ineligible restores the source"), Source->GetMaterial(0) == Override);
	Component->SetNativeAppearance(Override);
	Component->ApplyMaterial();
	Component->Surface = NewObject<UStaticMeshComponent>(Actor);
	Component->Surface->RegisterComponent();
	// The native light comes from the setup-light service, its only intensity writer.
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	FAcLight NativeDef{};
	NativeDef.Color = FLinearColor::Green;
	NativeDef.Intensity = 100.f;
	NativeDef.FalloffM = 10.f;
	Assets->SetupLightDefs.Add(0x020005D5, {NativeDef});
	UAcSetupLightService* Service = NewObject<UAcSetupLightService>();
	Service->Initialize(Assets);
	TArray<TWeakObjectPtr<ULightComponent>> SetupLights;
	Service->AttachSetupLights(Actor, 0x020005D5, true, &SetupLights, false, false);
	if (!TestEqual(TEXT("One native portal light"), SetupLights.Num(), 1)) { return false; }
	UPointLightComponent* NativeLight = CastChecked<UPointLightComponent>(SetupLights[0].Get());
	Service->UpdateSpawnedLights();
	const float NativeIntensity = NativeLight->Intensity;
	// The pulse checks below assume the default swell, whatever the editor's console holds.
	IConsoleVariable* Swell = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.PortalLightSwell"));
	const float OldSwell = Swell->GetFloat();
	const EConsoleVariableFlags OldSwellPriority = static_cast<EConsoleVariableFlags>(Swell->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT
	{
		if (OldSwellPriority == ECVF_SetByConsole) { Swell->Set(*FString::Printf(TEXT("%.9g"), OldSwell), ECVF_SetByConsole); }
		else { Swell->Unset(ECVF_SetByConsole); }
	};
	Swell->Set(1.f, ECVF_SetByConsole);
	Component->UpdateLighting(0.f, 500.f);
	TestEqual(TEXT("Glow update leaves native intensity to the service"), NativeLight->Intensity, NativeIntensity);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("Native light eases below its level between beats"), NativeLight->Intensity < NativeIntensity);
	Component->UpdateLighting(.62f, 2500.f);
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("Native light swells on release, past the glow fade"), NativeLight->Intensity > NativeIntensity * 1.5f);
	TestTrue(TEXT("Swell keeps the native hue"), NativeLight->GetLightColor().Equals(FLinearColor::Green));
	Swell->Set(0.f, ECVF_SetByConsole);
	Service->UpdateSpawnedLights();
	TestEqual(TEXT("A zero swell holds the native level"), NativeLight->Intensity, NativeIntensity);
	Swell->Set(1.f, ECVF_SetByConsole);
	Service->UpdateSpawnedLights();
	Component->Restore();
	Service->UpdateSpawnedLights();
	TestEqual(TEXT("Restore returns the native light to its exact level"), NativeLight->Intensity, NativeIntensity);
	Component->ApplyMaterial();
	Component->Surface->SetVisibility(true);
	Component->UpdateLighting(0.f, 500.f);
	TestNotNull(TEXT("Nearby portal creates soft glow"), Component->Glow.Get());
	TestNotNull(TEXT("Nearby portal creates ground wash"), Component->GroundGlow.Get());
	if (Component->Glow && Component->GroundGlow)
	{
		const float RestingIntensity = Component->GroundGlow->Intensity;
		TestTrue(TEXT("Ground wash remains lit between pulses"), RestingIntensity > 0.f);
		TestTrue(TEXT("Both authored lights follow native hue"),
			Component->Glow->GetLightColor().Equals(NativeLight->GetLightColor()) &&
			Component->GroundGlow->GetLightColor().Equals(NativeLight->GetLightColor()));
		Component->UpdateLighting(.62f, 500.f);
		TestTrue(TEXT("Release brightens the ground wash"), Component->GroundGlow->Intensity > RestingIntensity);
		NativeLight->SetLightColor(FLinearColor(0.f, .4f, .8f));
		Component->UpdateLighting(0.f, 500.f);
		const FLinearColor Spill = Component->GroundGlow->GetLightColor();
		TestTrue(TEXT("Blue spill deepens instead of washing toward cyan"), Spill.B > Spill.G * 3.f);
		NativeLight->SetLightColor(FLinearColor::White);
		Component->UpdateLighting(0.f, 500.f);
		TestTrue(TEXT("White portal spill stays neutral"),
			Component->GroundGlow->GetLightColor().Equals(FLinearColor::White));
		Component->UpdateLighting(0.f, 2250.f);
		TestTrue(TEXT("Distant light fades smoothly"),
			Component->GroundGlow->Intensity > 0.f && Component->GroundGlow->Intensity < RestingIntensity);
		Component->UpdateLighting(0.f, 2500.f);
		TestFalse(TEXT("Far ground wash is hidden"), Component->GroundGlow->IsVisible());
		TestFalse(TEXT("Far soft glow is hidden"), Component->Glow->IsVisible());
		Component->UpdateLighting(0.f, 500.f);
		NativeLight->SetVisibility(false);
		Component->UpdateLighting(0.f, 500.f);
		TestFalse(TEXT("Native eligibility hides authored lighting"), Component->GroundGlow->IsVisible());
		NativeLight->SetVisibility(true);
		Component->UpdateLighting(0.f, 500.f);
		Component->Restore();
		TestFalse(TEXT("Rendition restore hides soft glow"), Component->Glow->IsVisible());
		TestFalse(TEXT("Rendition restore hides ground wash"), Component->GroundGlow->IsVisible());
		Component->ApplyMaterial();
	}
	TWeakObjectPtr<UPointLightComponent> Glow = Component->Glow;
	TWeakObjectPtr<USpotLightComponent> GroundGlow = Component->GroundGlow;
	Component->DestroyComponent();
	TestFalse(TEXT("Destruction removes soft glow"), Glow.IsValid());
	TestFalse(TEXT("Destruction removes ground wash"), GroundGlow.IsValid());
	TestTrue(TEXT("Destruction restores the portal"), Source->GetMaterial(0) == Override);
	for (int32 Slot = 1; Slot < 4; ++Slot)
	{
		TestTrue(TEXT("Destruction restores every expanded slot"), Source->GetMaterial(Slot) == Native);
	}
	TestEqual(TEXT("Gameplay collision is unchanged"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldPortalNearTest, "Mattekar.Rendering.WorldPortal.Near",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A glow card on a portal's spot gives way to the portal's effect (MATTEKAR-7): it asks whether one
// stands there, in its own world, for as long as the portal does.
bool FAcWorldPortalNearTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UWorld* Other = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		Other->DestroyWorld(false);
	};
	AActor* Actor = World->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Actor);
	Actor->SetRootComponent(Root);
	Root->RegisterComponent();
	Actor->SetActorLocation(FVector(1000, 0, 0));
	const FVector OnSpot(1003, 4, 7);
	TestFalse(TEXT("No portal yet"), UAcWorldPortalComponent::IsNear(*World, OnSpot, 30.f));
	UAcWorldPortalComponent* Portal = NewObject<UAcWorldPortalComponent>(Actor);
	Actor->AddInstanceComponent(Portal);
	Portal->RegisterComponent();
	TestTrue(TEXT("A card on the portal's spot"), UAcWorldPortalComponent::IsNear(*World, OnSpot, 30.f));
	TestFalse(TEXT("A card a step off the spot"), UAcWorldPortalComponent::IsNear(*World, FVector(1060, 0, 0), 30.f));
	TestFalse(TEXT("The same spot in another world"), UAcWorldPortalComponent::IsNear(*Other, OnSpot, 30.f));
	Portal->DestroyComponent();
	TestFalse(TEXT("A portal that has gone"), UAcWorldPortalComponent::IsNear(*World, OnSpot, 30.f));
	return !HasAnyErrors();
}
#endif
