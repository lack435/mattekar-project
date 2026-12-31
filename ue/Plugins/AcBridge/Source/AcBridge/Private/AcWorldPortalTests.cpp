#include "AcWorldPortalComponent.h"
#include "AcAssetLibrary.h"
#include "AcSetupLightService.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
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
	UMaterial* HiddenMaster = NewObject<UMaterial>(Actor);
	UMaterialInstanceConstant* HiddenInstance = NewObject<UMaterialInstanceConstant>(Actor);
	HiddenInstance->Parent = HiddenMaster;
	Component->HiddenMaterial = HiddenInstance;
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
	Component->Surface->SetVisibility(true);
	// Weather can wrap HiddenMaterial in a MID; IsPresenting, re-entrant ApplyMaterial and Restore must
	// still recognise the wrapped hidden material without clobbering saved originals or stealing another
	// owner's material or a same-base sibling MID (#10588).
	UMaterialInstanceDynamic* WrappedHidden = UMaterialInstanceDynamic::Create(Component->HiddenMaterial, Actor);
	UMaterialInstanceDynamic* SiblingMID = UMaterialInstanceDynamic::Create(HiddenMaster, Actor);
	UMaterial* OtherOwner = NewObject<UMaterial>(Actor);
	Source->SetMaterial(0, WrappedHidden);
	TestTrue(TEXT("MID-wrapped hidden material still counts as presenting"), Component->IsPresenting());
	TestTrue(TEXT("Re-entrant ApplyMaterial preserves saved original when hidden slot is MID-wrapped"),
		Component->ApplyMaterial());
	Source->SetMaterial(0, WrappedHidden);
	Source->SetMaterial(3, SiblingMID);
	TestFalse(TEXT("Sibling MID sharing the same base material does not count as presenting"),
		Component->IsPresenting());
	Source->SetMaterial(2, OtherOwner);
	Component->Restore();
	TestTrue(TEXT("Restore replaces MID-wrapped hidden material with the saved original"),
		Source->GetMaterial(0) == Override);
	TestTrue(TEXT("Restore does not overwrite another owner's material"), Source->GetMaterial(2) == OtherOwner);
	TestTrue(TEXT("Restore does not overwrite a sibling MID sharing the same base material"),
		Source->GetMaterial(3) == SiblingMID);
	Source->SetMaterial(2, Native);
	Source->SetMaterial(3, Native);
	Component->ApplyMaterial();
	Component->Surface->SetVisibility(true);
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
#endif
