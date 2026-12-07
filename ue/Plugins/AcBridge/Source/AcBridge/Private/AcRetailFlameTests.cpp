#include "AcRetailFlame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcEffectsDomain.h"
#include "AcNativeParticleState.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Util/AcFrameMath.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeFlameRowsTest, "Mattekar.Effects.NativeParticles.FlameRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeFlameRowsTest::RunTest(const FString&)
{
	// One server object with one emitter, its rows starting at AC world origin of landblock 0x0000, 40 m reach.
	FAcNativeParticleOwner Owner;
	Owner.bPresent = true;
	FAcNativeParticleEmitter& Emitter = Owner.Emitters.Add(1);
	Emitter.Census.max_emit_distance_m = 40.f;
	Emitter.Range.flags = AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT;
	Emitter.Range.child_origin = {10.f, 20.f, 3.f};
	// A C struct: AddDefaulted would leave it uninitialized.
	AcParticleVisualState& Row = Emitter.States.Add_GetRef(AcParticleVisualState{});
	Row.cell_id = 0x00000101;
	Row.material_alpha = .8f;
	const FIntVector Origin = FIntVector::ZeroValue;
	const FVector Near = AcUtil::AcWorldToUe(FVector(10, 25, 3), Origin);
	const FVector Far = AcUtil::AcWorldToUe(FVector(10, 70, 3), Origin);

	TestTrue(TEXT("a drawn row within reach is a burning flame"), UAcEffectsDomain::DrawsRows(Owner, Near, Origin));
	TestFalse(TEXT("beyond its emit distance it draws nothing"), UAcEffectsDomain::DrawsRows(Owner, Far, Origin));
	Owner.bPresent = false;
	TestFalse(TEXT("an absent owner draws nothing"), UAcEffectsDomain::DrawsRows(Owner, Near, Origin));
	Owner.bPresent = true;
	Emitter.Census.flags = AC_PARTICLE_EMITTER_ELIGIBILITY_VALID;
	TestFalse(TEXT("nor an emitter the client counts ineligible"), UAcEffectsDomain::DrawsRows(Owner, Near, Origin));
	Emitter.Census.flags |= AC_PARTICLE_EMITTER_ELIGIBLE;
	TestTrue(TEXT("an eligible one does"), UAcEffectsDomain::DrawsRows(Owner, Near, Origin));
	Row.flags = AC_PARTICLE_VISUAL_NODRAW;
	TestFalse(TEXT("a row the client stopped drawing is no flame"), UAcEffectsDomain::DrawsRows(Owner, Near, Origin));
	Row.flags = 0;
	Row.material_alpha = 0.f;
	TestFalse(TEXT("nor a faded-out row"), UAcEffectsDomain::DrawsRows(Owner, Near, Origin));
	Row.material_alpha = .8f;
	Row.cell_id = 0;
	TestFalse(TEXT("nor a row in no cell"), UAcEffectsDomain::DrawsRows(Owner, Near, Origin));
	Row.cell_id = 0x00000101;
	Emitter.Range.flags = 0;
	TestFalse(TEXT("nor an emitter with no child cell"), UAcEffectsDomain::DrawsRows(Owner, Near, Origin));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailFlamePresentingTest, "Mattekar.Effects.NativeParticles.RetailFlamePresenting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailFlamePresentingTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	USceneComponent* First = NewObject<USceneComponent>(Actor);
	USceneComponent* Second = NewObject<USceneComponent>(Actor);
	Actor->SetRootComponent(First);
	for (USceneComponent* Presenter : {First, Second}) { Actor->AddInstanceComponent(Presenter); Presenter->RegisterComponent(); }
	TestFalse(TEXT("an actor nobody presents keeps its rows"), AcRetailFlame::IsPresented(*Actor));
	AcRetailFlame::SetPresenting(*First, true);
	AcRetailFlame::SetPresenting(*Second, true);
	AcRetailFlame::SetPresenting(*First, true);
	TestTrue(TEXT("a presenter hides them"), AcRetailFlame::IsPresented(*Actor));
	AcRetailFlame::SetPresenting(*First, false);
	TestTrue(TEXT("while any presenter still does"), AcRetailFlame::IsPresented(*Actor));
	Second->DestroyComponent();
	TestFalse(TEXT("a presenter that goes takes its claim with it"), AcRetailFlame::IsPresented(*Actor));
	World->DestroyWorld(false);
	return true;
}
#endif
