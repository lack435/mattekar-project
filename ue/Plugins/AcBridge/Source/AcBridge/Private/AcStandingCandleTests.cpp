#include "AcStandingCandleComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/AllOf.h"
#include "AcAssetLibrary.h"
#include "AcDungeonAmbientChannels.h"
#include "AcCameraBodyTestHelpers.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcParticleTestWorld.h"
#include "AcStaticParticles.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStandingCandleTest,
	"Mattekar.Rendering.StandingCandle.LifetimeAndSettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcStandingCandleTest::RunTest(const FString& Parameters)
{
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
	const FVector Original(200, -200, 200);
	Light->SetRelativeLocation(Original);
	Light->SetIntensity(137);
	UAcStandingCandleComponent::Attach(*Program, 0x020005D8);
	TestNull(TEXT("Other fixture is untouched"), Actor->FindComponentByClass<UAcStandingCandleComponent>());
	UAcStandingCandleComponent::Attach(*Program, 0x020005D9);
	UAcStandingCandleComponent* Candle = Actor->FindComponentByClass<UAcStandingCandleComponent>();
	if (!TestNotNull(TEXT("Standing candle attaches globally"), Candle)) { return false; }
	UAcStandingCandleComponent::Attach(*Program, 0x020005D9);
	TInlineComponentArray<UAcStandingCandleComponent*> Owners(Actor);
	TestEqual(TEXT("Repeated attach has one owner"), Owners.Num(), 1);
	// LoadPresentation resolves loaded assets only; the tick's async request loads them in play.
	for (const TCHAR* Path : {TEXT("StandingCandle/SM_iron"), TEXT("StandingCandle/SM_brass"), TEXT("StandingCandle/SM_wax"),
		TEXT("StandingCandle/SM_wick"), TEXT("StandingCandle/M_flame")})
	{
		TestNotNull(Path, LoadObject<UObject>(nullptr, *(FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/")) + Path)));
	}
	TestNotNull(TEXT("Shared torch flame"),
		LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_flame")));
	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths())
	{
		TestNotNull(*Path.ToString(), Path.TryLoad());
	}
	if (!TestTrue(TEXT("Standing candle kit loads"), Candle->LoadPresentation())) { return false; }
	TestEqual(TEXT("Five saved parts"), Candle->Parts.Num(), 5);
	TestTrue(TEXT("Its parts take the props' dungeon ambient"), Algo::AllOf(Candle->Parts, [](const UStaticMeshComponent* Part)
	{
		return AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Part->LightingChannels)) ==
			AcDungeonAmbientChannels::EReceiver::Prop;
	}));
	// The kit's fire stands on the wick in place of the flame part, at the candle's size.
	TInlineComponentArray<UAcFireComponent*> Fires(Actor);
	if (TestEqual(TEXT("One kit fire on the candle"), Fires.Num(), 1))
	{
		UAcFireComponent* Fire = Fires[0];
		TestTrue(TEXT("It stands on the flame part"), Fire->GetAttachParent() == Candle->Parts[4]);
		TestTrue(TEXT("Its base wraps the wick, 0.8 cm below the tip"), Fire->GetComponentLocation().Equals(
			Mesh->GetComponentTransform().TransformPosition(FVector(0.12 * 25.93 / 14, -2.29 - 0.04 * 20.21 / 14, 164 - .8)), 0.01));
		float Width = 0.f;
		for (USceneComponent* Child : Fire->GetAttachChildren())
		{
			const UPrimitiveComponent* Piece = Cast<UPrimitiveComponent>(Child);
			const UMaterialInstanceDynamic* Material = Piece ? Cast<UMaterialInstanceDynamic>(Piece->GetMaterial(0)) : nullptr;
			if (Material && Material->GetScalarParameterValue(FName(TEXT("Width")), Width)) { break; }
		}
		TestTrue(TEXT("Its flame is the profile's, at the candle's own 1.25 scale"),
			FMath::IsNearlyEqual(Width, AcFire::StandingCandle().Footprint.X * 1.25f, .01f));
	}
	Candle->UpdatePresentation(true, true);
	TestTrue(TEXT("Original hidden with collision retained"), Mesh->bHiddenInGame &&
		Mesh->GetCollisionEnabled() == ECollisionEnabled::QueryAndPhysics);
	const FVector Wick(0.12 * 25.93 / 14, -2.29 - 0.04 * 20.21 / 14, 164);
	TestTrue(TEXT("Light follows rotated/scaled wick"), Light->GetComponentLocation().Equals(
		Mesh->GetComponentTransform().TransformPosition(Wick + FVector(0, 0, 4)), 0.001));
	TestEqual(TEXT("Native intensity preserved"), Light->Intensity, 137.f);
	TInlineComponentArray<UPointLightComponent*> Lights(Actor);
	TestEqual(TEXT("No duplicate light"), Lights.Num(), 1);
	TestTrue(TEXT("Body visible in eligible cell"), Candle->Parts[0]->IsVisible());
	TestFalse(TEXT("Flame requires an emitting source"), Candle->Parts[4]->IsVisible());
	ExpectCameraBodies(*this, *Actor);
	Program->bExamination = false;
	Candle->UpdatePresentation(true, true);
	TestFalse(TEXT("Cell rejection hides body"), Candle->Parts[0]->IsVisible());
	Program->bExamination = true;
	Candle->UpdatePresentation(true, false);
	TestTrue(TEXT("Classic Effects retains remastered body"), Candle->Parts[0]->IsVisible());
	TestFalse(TEXT("Classic Effects hides authored flame"), Candle->Parts[4]->IsVisible());
	Candle->UpdatePresentation(false, true);
	TestFalse(TEXT("Classic World Art restores source"), Mesh->bHiddenInGame);
	TestTrue(TEXT("Classic World Art restores light"), Light->GetRelativeLocation().Equals(Original));
	Mesh->SetHiddenInGame(true);
	Candle->UpdatePresentation(true, true);
	TestFalse(TEXT("Initially hidden source stays hidden"), Candle->Parts[0]->IsVisible());
	Candle->DestroyComponent();
	for (const UAcFireComponent* Fire : Fires)
	{
		TestFalse(TEXT("Destruction retires the fire"), IsValid(Fire) && Fire->IsRegistered());
	}
	TestTrue(TEXT("Destruction restores previous hidden state"), Mesh->bHiddenInGame);
	TestTrue(TEXT("Destruction restores light"), Light->GetRelativeLocation().Equals(Original));

	// The same candle with no setup light of its own (0x02001AAF, #3727) brings its lit twin's at the
	// wick; placed lit elsewhere (0x0200190D) it is the same candle too.
	UAcAssetLibrary* Library = NewObject<UAcAssetLibrary>();
	FAcLight TwinLight;
	TwinLight.Color = FLinearColor(1.f, .59f, .31f);
	TwinLight.FalloffM = 4.f;
	Library->SetupLightDefs.Add(0x020005D9, {TwinLight});
	AActor* Dark = World->SpawnActor<AActor>();
	UStaticMeshComponent* DarkMesh = NewObject<UStaticMeshComponent>(Dark);
	Dark->SetRootComponent(DarkMesh);
	Dark->AddInstanceComponent(DarkMesh);
	DarkMesh->SetMobility(EComponentMobility::Movable);
	DarkMesh->RegisterComponent();
	DarkMesh->SetWorldTransform(FTransform(FRotator(0, 20, 0), FVector(-300, 200, 0)));
	UAcStaticParticleComponent* DarkProgram = NewObject<UAcStaticParticleComponent>(Dark);
	Dark->AddInstanceComponent(DarkProgram);
	DarkProgram->SetupAttachment(DarkMesh);
	DarkProgram->RegisterComponent();
	DarkProgram->bExamination = true;
	DarkProgram->SetupId = 0x02001AAF;
	DarkProgram->Assets = Library;
	UAcStandingCandleComponent::Attach(*DarkProgram, 0x0200190D);
	UAcStandingCandleComponent* LitTwin = Dark->FindComponentByClass<UAcStandingCandleComponent>();
	if (TestNotNull(TEXT("The lit twin takes the candle"), LitTwin)) { LitTwin->DestroyComponent(); }
	UAcStandingCandleComponent::Attach(*DarkProgram, 0x02001AAF);
	UAcStandingCandleComponent* DarkCandle = Dark->FindComponentByClass<UAcStandingCandleComponent>();
	if (!TestNotNull(TEXT("The lightless candle takes the candle"), DarkCandle)) { return false; }
	if (!TestTrue(TEXT("Its kit loads"), DarkCandle->LoadPresentation())) { return false; }
	DarkCandle->UpdatePresentation(true, true);
	if (TestTrue(TEXT("Lit while the candle draws"), DarkCandle->OwnLight.IsLit()))
	{
		TestTrue(TEXT("In its lit twin's colour"), DarkCandle->OwnLight.Get()->GetLightColor().Equals(TwinLight.Color, .02f));
		// The wick stands about 1.64 m over the candle's foot.
		const FVector OverFoot = DarkCandle->OwnLight.Get()->GetComponentLocation() - DarkMesh->GetComponentLocation();
		TestTrue(TEXT("Up at the wick"), OverFoot.Z > 160. && OverFoot.Size2D() < 10.);
	}
	DarkCandle->UpdatePresentation(false, true);
	TestFalse(TEXT("Classic World Art: its light goes out"), DarkCandle->OwnLight.IsLit());
	DarkCandle->DestroyComponent();

	// The taller pole (0x02001AAE, its flame at 2.15 m) is the same candle on a longer stem: the wick and
	// its light half a metre higher, lit as its lit twin 0x020005D8 is.
	FAcLight TallTwinLight = TwinLight;
	TallTwinLight.Color = FLinearColor(1.f, .31f, .1f);
	Library->SetupLightDefs.Add(0x020005D8, {TallTwinLight});
	DarkProgram->SetupId = 0x02001AAE;
	UAcStandingCandleComponent::Attach(*DarkProgram, 0x02001AAE);
	UAcStandingCandleComponent* Tall = Dark->FindComponentByClass<UAcStandingCandleComponent>();
	if (!TestNotNull(TEXT("The tall unlit pole takes the candle"), Tall)) { return false; }
	// The component asks for its parts asynchronously; load the tall stem as the kit's were above.
	TestNotNull(TEXT("SM_iron_tall"), LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/StandingCandle/SM_iron_tall")));
	if (!TestTrue(TEXT("Its kit loads"), Tall->LoadPresentation())) { return false; }
	TestTrue(TEXT("On the tall stem"), Tall->Parts[0]->GetStaticMesh()->GetName() == TEXT("SM_iron_tall"));
	TestTrue(TEXT("The stem is not scaled"), Tall->Parts[0]->GetRelativeScale3D().Equals(FVector::OneVector));
	TestNearlyEqual(TEXT("The stem's top half a metre over the kit's"), Tall->Parts[0]->GetStaticMesh()->GetBoundingBox().Max.Z,
		LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/StandingCandle/SM_iron"))->GetBoundingBox().Max.Z + 50., .5);
	TestNearlyEqual(TEXT("The candle rides half a metre up"), Tall->Parts[2]->GetRelativeLocation().Z, 50., .01);
	Tall->UpdatePresentation(true, true);
	if (TestTrue(TEXT("Lit while it draws"), Tall->OwnLight.IsLit()))
	{
		TestTrue(TEXT("In its lit twin's colour"), Tall->OwnLight.Get()->GetLightColor().Equals(TallTwinLight.Color, .02f));
		const FVector TallOverFoot = Tall->OwnLight.Get()->GetComponentLocation() - DarkMesh->GetComponentLocation();
		TestTrue(TEXT("Up at the taller wick"), TallOverFoot.Z > 210.);
	}
	Tall->DestroyComponent();

	// The lit tall stand (0x020005D8) is the candlestick indoors and the street lamp outdoors.
	DarkProgram->SetupId = 0x020005D8;
	DarkProgram->ParentCellId = 0x00DC010E;
	UAcStandingCandleComponent::Attach(*DarkProgram, 0x020005D8);
	UAcStandingCandleComponent* Indoors = Dark->FindComponentByClass<UAcStandingCandleComponent>();
	if (TestNotNull(TEXT("Indoors the lit tall stand is a candlestick"), Indoors))
	{
		TestEqual(TEXT("On the tall stem"), Indoors->RaiseCm, 50.f);
		Indoors->DestroyComponent();
	}
	DarkProgram->ParentCellId = 0xA9B4003C;
	UAcStandingCandleComponent::Attach(*DarkProgram, 0x020005D8);
	TestNull(TEXT("Outdoors it is the street lamp"), Dark->FindComponentByClass<UAcStandingCandleComponent>());

	// Retail's desk candle (0x02001951, no light): the kit's dish and wax on the desk, no stand,
	// the wax stretched to retail's 39 cm pillar from its foot at the setup's origin.
	DarkProgram->SetupId = 0x02001951;
	DarkProgram->ParentCellId = 0x57560122;
	UAcStandingCandleComponent::Attach(*DarkProgram, 0x02001951);
	UAcStandingCandleComponent* Desk = Dark->FindComponentByClass<UAcStandingCandleComponent>();
	if (!TestNotNull(TEXT("The desk candle takes the candle"), Desk)) { return false; }
	if (!TestTrue(TEXT("Its kit loads"), Desk->LoadPresentation())) { return false; }
	Desk->UpdatePresentation(true, true);
	const double Foot = DarkMesh->GetComponentLocation().Z;
	auto Span = [Foot](const UStaticMeshComponent& Part)
	{
		const FBox Box = Part.Bounds.GetBox();
		return FVector2D(Box.Min.Z - Foot, Box.Max.Z - Foot);
	};
	TestFalse(TEXT("No stand on a desk"), Desk->Parts[0]->IsVisible());
	TestNearlyEqual(TEXT("The dish on the desk"), Span(*Desk->Parts[1]).X, 0., 1.);
	TestNearlyEqual(TEXT("The wax up to retail's 39 cm"), Span(*Desk->Parts[2]).Y, 39., 1.);
	// Centred on the setup's own axis, and as wide as retail's pillar.
	const FVector2D Axis(DarkMesh->GetComponentLocation());
	for (int32 Index = 1; Index <= 3; ++Index)
	{
		const FVector2D Centre(Desk->Parts[Index]->Bounds.Origin);
		TestTrue(FString::Printf(TEXT("Part %d on the setup's axis"), Index), FVector2D::Distance(Centre, Axis) < 1.);
	}
	// Measured in the setup's own frame (the test stand is yawed).
	const FBoxSphereBounds WaxLocal = Desk->Parts[2]->CalcBounds(Desk->Parts[2]->GetRelativeTransform());
	TestNearlyEqual(TEXT("The wax retail's 17 cm across"), WaxLocal.BoxExtent.X * 2., 17., 1.);
	TestTrue(TEXT("Its wick on the wax"), FMath::Abs(Span(*Desk->Parts[3]).X - (Span(*Desk->Parts[2]).Y - 2.)) < 3.);
	if (TestTrue(TEXT("Lit at the wick"), Desk->OwnLight.IsLit()))
	{
		const double LightUp = Desk->OwnLight.Get()->GetComponentLocation().Z - Foot;
		TestTrue(TEXT("Its light just over the wick"), LightUp > 39. && LightUp < 50.);
	}
	return true;
}
#endif
