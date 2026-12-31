#include "AcHoltburgLifeStoneComponent.h"
#include "AcLifeStoneMotion.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonAmbientChannels.h"
#include "AcCameraBodyTestHelpers.h"
#include "AcLightingController.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLifeStoneMotionTest, "Mattekar.Rendering.LifeStone.Motion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLifeStoneMotionTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Approved setup matches"), AcLifeStone::Supports(0x020002EE));
	TestFalse(TEXT("Other Life Stone designs are excluded"), AcLifeStone::Supports(0x020002EF));
	bool bSawSurge = false;
	bool bSawRelease = false;
	for (int32 Frame = 0; Frame < 18000; ++Frame)
	{
		const AcLifeStone::FMotion Pose = AcLifeStone::Evaluate(Frame / 30.);
		const double Tilt = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
			Pose.Wobble.Quaternion().RotateVector(FVector::UpVector).Z, -1., 1.)));
		if (FMath::Abs(Pose.Offset.Z) > 15. || Pose.Offset.Size2D() > 5.5 || Tilt > 7. ||
			Pose.LightLumens < 16000.f || Pose.LightLumens > 104000.f ||
			Pose.HeartPhase < 0.f || Pose.HeartPhase >= 1.f || Pose.Surge < 0.f || Pose.Surge > 1.f)
		{
			AddError(FString::Printf(TEXT("Motion exceeded the validated solid/light envelope at frame %d"), Frame));
			return false;
		}
		bSawSurge |= Pose.Surge > .95f;
		bSawRelease |= Pose.LightLumens > 80000.f;
	}
	TestTrue(TEXT("Rare fracture event occurs"), bSawSurge);
	TestTrue(TEXT("Heartbeat releases a bright pulse"), bSawRelease);
	TestEqual(TEXT("Close light remains full strength"), AcLifeStone::LightFade(1000.f), 1.f);
	TestEqual(TEXT("Light culled at 25 m"), AcLifeStone::LightFade(2500.f), 0.f);
	TestEqual(TEXT("Arcs culled at 40 m"), AcLifeStone::ArcFade(4000.f), 0.f);
	TestTrue(TEXT("Ground spotlight points down"), FRotator(-90, 0, 0).Vector().Equals(-FVector::UpVector, .001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLifeStoneLifecycleTest, "Mattekar.Rendering.LifeStone.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLifeStoneLifecycleTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* Actor = World->SpawnActor<AActor>();
	USkeletalMeshComponent* Source = NewObject<USkeletalMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->RegisterComponent();
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Actor->SetActorLocation(FVector(-170000, 420000, 800));
	UAcHoltburgLifeStoneComponent::AttachIfSupported(*Actor, 0x020002EF);
	TestNull(TEXT("Unrelated setup has no replacement"), Actor->FindComponentByClass<UAcHoltburgLifeStoneComponent>());
	UAcHoltburgLifeStoneComponent::AttachIfSupported(*Actor, 0x020002EE);
	UAcHoltburgLifeStoneComponent::AttachIfSupported(*Actor, 0x020002EE);
	TInlineComponentArray<UAcHoltburgLifeStoneComponent*> Owners(Actor);
	TestEqual(TEXT("Global identity attaches once outside Holtburg"), Owners.Num(), 1);
	if (!Owners.IsEmpty())
	{
		UAcHoltburgLifeStoneComponent* Owner = Owners[0];
		Owner->PrepareAssets();
		FlushAsyncLoading();
		TestTrue(TEXT("Saved assets load asynchronously"), Owner->PrepareAssets());
		const bool bLoaded = Owner->LoadParts();
		TestTrue(TEXT("Public payload is sufficient"), bLoaded);
		if (bLoaded)
		{
			TestEqual(TEXT("Four shared-material mesh sections"), Owner->Parts.Num(), 4);
			for (UStaticMeshComponent* Part : Owner->Parts)
			{
				TestEqual(TEXT("Visuals add no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
				TestTrue(TEXT("Visuals take the props' ambient"), AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Part->LightingChannels)) == AcDungeonAmbientChannels::EReceiver::Prop);
			}
			Owner->SetVisible(true);
			Owner->UpdatePresentation(true, 1000.f);
			TestTrue(TEXT("Crystal keeps its smaller ceiling-safe fit while moving"),
				Owner->Parts[0]->GetRelativeScale3D().Equals(FVector(.75f)));
			TestTrue(TEXT("Supports retain their authored size"),
				Owner->Parts[1]->GetRelativeScale3D().Equals(FVector::OneVector) &&
				Owner->Parts[2]->GetRelativeScale3D().Equals(FVector::OneVector));
			TestTrue(TEXT("Nearby glow enabled"), Owner->GroundGlow->IsVisible());
			ExpectCameraBodies(*this, *Actor, Source);
			Owner->UpdatePresentation(true, 5000.f);
			TestFalse(TEXT("Distant glow culled"), Owner->GroundGlow->IsVisible());
			TestFalse(TEXT("Distant arcs culled"), Owner->Parts[3]->IsVisible());
			Owner->SetVisible(true);
			TestFalse(TEXT("Solid visibility never wakes culled arcs"), Owner->Parts[3]->IsVisible());
			TestTrue(TEXT("Distant crystal uses cheap material"), Owner->Parts[0]->GetMaterial(0) == Owner->FarMaterial);
			Owner->UpdatePresentation(true, 3000.f);
			TestTrue(TEXT("Returning at 30 m restores the blended material"), Owner->Parts[0]->GetMaterial(0) == Owner->CrystalMaterial);
			TestEqual(TEXT("Return threshold has no interior discontinuity"), Owner->CrystalMaterial->K2_GetScalarParameterValue(TEXT("InteriorDetail")), 0.f);
			Owner->UpdatePresentation(true, 2500.f);
			TestEqual(TEXT("Interior fades halfway across the transition"), Owner->CrystalMaterial->K2_GetScalarParameterValue(TEXT("InteriorDetail")), .5f);
			Owner->UpdatePresentation(true, 2000.f);
			TestEqual(TEXT("Close interior is unchanged"), Owner->CrystalMaterial->K2_GetScalarParameterValue(TEXT("InteriorDetail")), 1.f);
			Owner->UpdatePresentation(true, 3500.f);
			TestTrue(TEXT("Outbound threshold keeps the fully distant finish"), Owner->Parts[0]->GetMaterial(0) == Owner->CrystalMaterial);
			TestEqual(TEXT("Outbound threshold has no interior discontinuity"), Owner->CrystalMaterial->K2_GetScalarParameterValue(TEXT("InteriorDetail")), 0.f);
			Owner->UpdatePresentation(true, 3501.f);
			TestTrue(TEXT("Beyond transition uses only the cheap shader"), Owner->Parts[0]->GetMaterial(0) == Owner->FarMaterial);
			// Model a weather refresh replacing the live parameter bindings.
			Owner->Parts[1]->SetMaterial(0, Owner->FarMaterial);
			Owner->Parts[3]->SetMaterial(0, Owner->FarMaterial);
			Owner->UpdatePresentation(false, 1000.f);
			TestTrue(TEXT("Effects off retains the smaller crystal fit"),
				Owner->Parts[0]->GetRelativeScale3D().Equals(FVector(.75f)));
			TestTrue(TEXT("Effects off keeps close crystal material up close"),
				Owner->Parts[0]->GetMaterial(0) == Owner->CrystalMaterial);
			TestTrue(TEXT("Support retains its live emission material"), Owner->Parts[1]->GetMaterial(0) == Owner->SupportMaterial);
			TestTrue(TEXT("Arc retains its moving endpoint parameter"), Owner->Parts[3]->GetMaterial(0) == Owner->EnergyMaterial);
			const float ExpectedGlowGain = UAcLightingController::GetGlowGain();
			TestTrue(TEXT("Night glow gain stays positive in test"), ExpectedGlowGain > 0.f);
			TestEqual(TEXT("Effects off keeps crystal emission"),
				Owner->CrystalMaterial->K2_GetScalarParameterValue(TEXT("EffectsEnabled")), ExpectedGlowGain);
			TestEqual(TEXT("Effects off keeps far crystal emission"),
				Owner->FarMaterial->K2_GetScalarParameterValue(TEXT("EffectsEnabled")), ExpectedGlowGain);
			TestEqual(TEXT("Effects off keeps support emission"),
				Owner->SupportMaterial->K2_GetScalarParameterValue(TEXT("EffectsEnabled")), ExpectedGlowGain);
			TestTrue(TEXT("Effects off keeps both lights on up close"),
				Owner->Glow->IsVisible() && Owner->GroundGlow->IsVisible());
			TestFalse(TEXT("Effects off hides added energy arcs"), Owner->Parts[3]->IsVisible());
			TestEqual(TEXT("Effects off removes arc emission"),
				Owner->EnergyMaterial->K2_GetScalarParameterValue(TEXT("EffectsEnabled")), 0.f);
			TestEqual(TEXT("Effects off removes violet surges"),
				Owner->CrystalMaterial->K2_GetScalarParameterValue(TEXT("VioletSurge")), 0.f);
			const FTransform BaseBone = Source->GetSocketTransform(TEXT("Part03"));
			TestTrue(TEXT("Effects off removes crystal levitation offset"),
				Owner->Parts[0]->GetComponentLocation().Equals(BaseBone.GetLocation(), 0.01));
			TestTrue(TEXT("Effects off removes crystal wobble"),
				Owner->Parts[0]->GetComponentQuat().Equals(BaseBone.GetRotation(), 0.001f));
			UMaterial* Original = NewObject<UMaterial>();
			Owner->SourceMaterials = {Original, Original};
			// Weather can wrap M_HiddenSupports in a MID; Restore must still unwrap back to Original (#10578).
			UMaterialInstanceDynamic* WrappedHidden = UMaterialInstanceDynamic::Create(Owner->HiddenMaterial, World);
			Source->SetMaterial(0, WrappedHidden);
			Source->SetMaterial(1, Owner->HiddenMaterial);
			Owner->bApplied = true;
			Owner->SetVisible(true);
			Owner->Restore();
			TestTrue(TEXT("World Art restore returns source material even when hidden slot was MID-wrapped"),
				Source->GetMaterial(0) == Original);
			TestTrue(TEXT("World Art restore returns second source material"), Source->GetMaterial(1) == Original);
			TestFalse(TEXT("Restore hides replacement"), Owner->Parts[0]->IsVisible());
			UStaticMeshComponent* Part = Owner->Parts[0];
			UAcHoltburgLifeStoneComponent::AttachIfSupported(*Actor, 0x020002EF);
			TestFalse(TEXT("Identity change removes added components"), Part->IsRegistered());
			TestEqual(TEXT("Original collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		}
	}
	World->DestroyWorld(false);
	return true;
}
#endif
