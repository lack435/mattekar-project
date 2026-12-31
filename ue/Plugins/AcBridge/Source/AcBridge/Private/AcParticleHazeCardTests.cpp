#include "AcParticleHazeCard.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHazeCardComponent.h"
#include "AcStaticParticles.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleHazeCardTest,
	"Mattekar.Particles.HazeCard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleHazeCardTest::RunTest(const FString& Parameters)
{
	// The olthoi tunnels' magenta haze (0x32000406): 25 flat quads scattered up to 5 m, each growing
	// from a speck to six metres over five seconds while it fades out, drifting at 0.2 m/s.
	FAcEmitterSpec Haze;
	Haze.GfxId = 1;
	Haze.ParticleType = static_cast<int32>(EAcParticleType::LocalVelocity);
	Haze.MaxParticles = 25;
	Haze.Lifespan = 5.;
	Haze.MaxOffset = 5.f;
	Haze.A = FVector(.2, 0, 0);
	Haze.MinA = -1.f;
	Haze.B = FVector(.2, 0, 0);
	Haze.MinC = .5f;
	Haze.MaxC = 2.f;
	Haze.StartScale = .1f;
	Haze.FinalScale = 6.f;
	Haze.FinalTrans = 1.f;
	const auto Fixed = EAcParticleFacingMode::Fixed;
	TestTrue(TEXT("A field of growing, fading flat quads"), AcHazeCard::IsHazeEmitter(Haze, Fixed));
	TestFalse(TEXT("Camera-facing sprites are smoke or glow"), AcHazeCard::IsHazeEmitter(Haze, EAcParticleFacingMode::Full));
	FAcEmitterSpec Gathered = Haze;
	Gathered.MaxOffset = 0.f;
	TestFalse(TEXT("Quads born on one spot are an effect"), AcHazeCard::IsHazeEmitter(Gathered, Fixed));
	FAcEmitterSpec Fast = Haze;
	Fast.A = FVector(0, 0, 3);
	TestFalse(TEXT("Quads that fly are an effect"), AcHazeCard::IsHazeEmitter(Fast, Fixed));
	FAcEmitterSpec Falling = Haze;
	Falling.ParticleType = static_cast<int32>(EAcParticleType::ParabolicLVGA);
	TestFalse(TEXT("Quads that accelerate are an effect"), AcHazeCard::IsHazeEmitter(Falling, Fixed));
	FAcEmitterSpec Lasting = Haze;
	Lasting.FinalTrans = 0.f;
	TestFalse(TEXT("Quads that never fade are scenery"), AcHazeCard::IsHazeEmitter(Lasting, Fixed));
	FAcEmitterSpec Small = Haze;
	Small.FinalScale = 1.f;
	TestFalse(TEXT("Small quads are sparks"), AcHazeCard::IsHazeEmitter(Small, Fixed));
	TestTrue(TEXT("The layer is a layer"), AcHazeCard::HazeKind(Haze, Fixed) == EAcHazeKind::Layer);

	// The well's blue column (0x320003E9): 30 camera-facing Swarm sprites born across a 1.5 m ring,
	// rising 0.05-0.2 m/s with a bounded wobble, swelling from specks to nearly six metres and fading.
	FAcEmitterSpec Column;
	Column.GfxId = 2;
	Column.ParticleType = static_cast<int32>(EAcParticleType::Swarm);
	Column.MaxParticles = 30;
	Column.Lifespan = 10.;
	Column.MaxOffset = 1.5f;
	Column.A = FVector(0, 0, .1);
	Column.MinA = .5f;
	Column.MaxA = 2.f;
	Column.C = FVector(.5, 1, 1);
	Column.MinC = .5f;
	Column.MaxC = 2.f;
	Column.StartScale = .1f;
	Column.FinalScale = 5.7f;
	Column.FinalTrans = 1.f;
	const auto Full = EAcParticleFacingMode::Full;
	TestTrue(TEXT("A rising ring of swelling sprites is a column"), AcHazeCard::HazeKind(Column, Full) == EAcHazeKind::Column);
	FAcEmitterSpec Plume = Column;
	Plume.MaxOffset = 0.f;
	TestFalse(TEXT("Smoke rising from one spot is no haze"), AcHazeCard::IsHazeEmitter(Plume, Full));
	FAcEmitterSpec Sinking = Column;
	Sinking.MinA = -.5f;
	Sinking.MaxA = -.2f;
	TestFalse(TEXT("Sprites that sink are no column"), AcHazeCard::IsHazeEmitter(Sinking, Full));
	FAcEmitterSpec Large = Column;
	Large.StartScale = 5.8f;
	Large.FinalScale = 8.f;
	TestFalse(TEXT("Sprites born large are no column"), AcHazeCard::IsHazeEmitter(Large, Full));
	FAcEmitterSpec Flung = Column;
	Flung.C = FVector(3, 3, 3);
	TestFalse(TEXT("Sprites flung far round are an effect"), AcHazeCard::IsHazeEmitter(Flung, Full));

	// The crypt mist (0x32000138, #4762): 12 Swarm sprites born within 0.75 m of their marker already
	// 5.8 m wide and 80% clear, rising 0.3 m/s while they swell to 7.1 m and fade.
	FAcEmitterSpec Bank = Column;
	Bank.MaxParticles = 12;
	Bank.Lifespan = 8.;
	Bank.MaxOffset = .75f;
	Bank.A = FVector(0, 0, .3);
	Bank.MinA = 1.f;
	Bank.MaxA = 1.f;
	Bank.StartScale = 5.8f;
	Bank.FinalScale = 7.1f;
	Bank.StartTrans = .8f;
	TestTrue(TEXT("Faint sprites born large round one spot are a bank"), AcHazeCard::HazeKind(Bank, Full) == EAcHazeKind::Bank);
	FAcEmitterSpec WideBank = Bank;
	WideBank.MaxOffset = 1.f;
	TestTrue(TEXT("Born across a ring, still a bank"), AcHazeCard::HazeKind(WideBank, Full) == EAcHazeKind::Bank);
	FAcEmitterSpec Puff = Bank;
	Puff.StartTrans = 0.f;
	TestFalse(TEXT("Sprites born large and solid are a puff"), AcHazeCard::IsHazeEmitter(Puff, Full));
	FAcEmitterSpec SinkingBank = Bank;
	SinkingBank.A = FVector(0, 0, -.3);
	TestFalse(TEXT("A bank that sinks is no haze"), AcHazeCard::IsHazeEmitter(SinkingBank, Full));
	TestFalse(TEXT("A bank is camera-facing"), AcHazeCard::IsHazeEmitter(Bank, Fixed));
	// A torch's sparks (0x32000273) draw the crypt mist's sprite but are no haze.
	FAcEmitterSpec Sparks;
	Sparks.ParticleType = static_cast<int32>(EAcParticleType::ParabolicLVGA);
	Sparks.MaxParticles = 5;
	Sparks.Lifespan = .75;
	Sparks.MaxOffset = .05f;
	Sparks.MinA = .6f;
	Sparks.MaxA = 1.6f;
	Sparks.StartScale = .1f;
	Sparks.FinalScale = .15f;
	Sparks.StartTrans = .65f;
	Sparks.FinalTrans = 1.f;
	TestFalse(TEXT("Torch sparks are no haze"), AcHazeCard::IsHazeEmitter(Sparks, Full));

	// The churning cloud of 0x00F1's rooms (0x32000564, #5039): 22 Swarm sprites born at their marker
	// half clear and 4 m wide, circling it 4-9 m out while they rise 0.6-0.9 m/s, swelling to 10 m.
	FAcEmitterSpec Whirl;
	Whirl.GfxId = 3;
	Whirl.ParticleType = static_cast<int32>(EAcParticleType::Swarm);
	Whirl.MaxParticles = 22;
	Whirl.Lifespan = 11.;
	Whirl.A = FVector(0, 0, .8);
	Whirl.MinA = .75f;
	Whirl.MaxA = 1.1f;
	Whirl.B = FVector(3, 3, .5);
	Whirl.MinB = .5f;
	Whirl.MaxB = 1.f;
	Whirl.C = FVector(2, 2, 0);
	Whirl.MinC = 2.f;
	Whirl.MaxC = 4.5f;
	Whirl.StartScale = 4.f;
	Whirl.FinalScale = 10.f;
	Whirl.StartTrans = .5f;
	Whirl.FinalTrans = 1.f;
	TestTrue(TEXT("Sprites circling one spot wide as they rise are a whirl"), AcHazeCard::HazeKind(Whirl, Full) == EAcHazeKind::Whirl);
	TestEqual(TEXT("It circles 9 m out"), AcHazeCard::WhirlRadiusMetres(Whirl), 9.f);
	float AtMinB = 0.f;
	float AtMaxB = 0.f;
	AcHazeCard::WhirlSpin(Whirl, AtMinB, AtMaxB);
	TestEqual(TEXT("Retail's +x-to-+y turn runs as a negative angle in Unreal's mirrored frame, at retail's pace"), AtMinB, -1.5f);
	TestEqual(TEXT("Up to the top of its range"), AtMaxB, -3.f);
	FAcEmitterSpec Reversed = Whirl;
	Reversed.B.Y = -3.;
	AcHazeCard::WhirlSpin(Reversed, AtMinB, AtMaxB);
	TestTrue(TEXT("A sprite whose sine runs backwards turns the other way"), AtMinB > 0.f && AtMaxB > 0.f);
	FAcEmitterSpec Mirrored = Whirl;
	Mirrored.C.X = -2.;
	AcHazeCard::WhirlSpin(Mirrored, AtMinB, AtMaxB);
	TestTrue(TEXT("One axis mirrored turns the other way too"), AtMinB > 0.f && AtMaxB > 0.f);
	FAcEmitterSpec Flipped = Whirl;
	Flipped.MinC = 0.f;
	Flipped.MaxC = -2.f;
	AcHazeCard::WhirlSpin(Flipped, AtMinB, AtMaxB);
	TestEqual(TEXT("A negative C scale only shifts the phase"), AtMaxB, -3.f);
	FAcEmitterSpec BothWays = Whirl;
	BothWays.MinB = -1.f;
	BothWays.MaxB = 1.f;
	AcHazeCard::WhirlSpin(BothWays, AtMinB, AtMaxB);
	TestTrue(TEXT("A B range crossing zero holds both turns"), AtMinB > 0.f && AtMaxB < 0.f);
	FAcEmitterSpec Speck = Whirl;
	Speck.StartScale = .1f;
	TestTrue(TEXT("Born as specks, still a whirl"), AcHazeCard::HazeKind(Speck, Full) == EAcHazeKind::Whirl);
	FAcEmitterSpec Solid = Whirl;
	Solid.StartTrans = 0.f;
	TestFalse(TEXT("Born solid, a whirl is a blast"), AcHazeCard::IsHazeEmitter(Solid, Full));
	FAcEmitterSpec Sphere = Whirl;
	Sphere.C = FVector(2, 2, 2);
	TestFalse(TEXT("Flung round a sphere is an effect"), AcHazeCard::IsHazeEmitter(Sphere, Full));
	FAcEmitterSpec Rocket = Whirl;
	Rocket.A = FVector(0, 0, 2);
	TestFalse(TEXT("Sprites that shoot up are an effect"), AcHazeCard::IsHazeEmitter(Rocket, Full));
	FAcEmitterSpec SinkingWhirl = Whirl;
	SinkingWhirl.MinA = 0.f;
	SinkingWhirl.MaxA = -1.1f;
	TestFalse(TEXT("A whirl that sinks is no haze"), AcHazeCard::IsHazeEmitter(SinkingWhirl, Full));
	TestFalse(TEXT("A whirl is camera-facing"), AcHazeCard::IsHazeEmitter(Whirl, Fixed));
	FAcEmitterSpec FastColumn = Column;
	FastColumn.A = FVector(0, 0, .5);
	TestFalse(TEXT("Only a whirl may rise past a slow walk"), AcHazeCard::IsHazeEmitter(FastColumn, Full));
	// Its drain beside it (0x3200052D): sprites born clear and 4 m wide that shrink to specks as they
	// thicken, circling half a metre out while they rise 0.4-0.55 m/s.
	FAcEmitterSpec Gather = Whirl;
	Gather.MaxParticles = 12;
	Gather.Lifespan = 4.;
	Gather.A = FVector(0, 0, .5);
	Gather.C = FVector(.7, .7, 0);
	Gather.MinC = .75f;
	Gather.MaxC = 1.f;
	Gather.StartScale = 4.f;
	Gather.FinalScale = .1f;
	Gather.StartTrans = 1.f;
	Gather.FinalTrans = .25f;
	TestTrue(TEXT("A cloud gathering out of clear air is a whirl"), AcHazeCard::HazeKind(Gather, Full) == EAcHazeKind::Whirl);
	TestTrue(TEXT("Which runs backwards"), AcHazeCard::IsGatheringWhirl(Gather) && !AcHazeCard::IsGatheringWhirl(Whirl));
	FAcEmitterSpec SlowGather = Gather;
	SlowGather.A = FVector(0, 0, .3);
	TestFalse(TEXT("Gathering slowly in a tight circle is an effect"), AcHazeCard::IsHazeEmitter(SlowGather, Full));
	FAcEmitterSpec SolidGather = Gather;
	SolidGather.StartTrans = .5f;
	TestFalse(TEXT("Born visible, a shrinking sprite is an effect"), AcHazeCard::IsHazeEmitter(SolidGather, Full));
	FAcEmitterSpec ShrinkingColumn = Column;
	ShrinkingColumn.StartScale = 5.7f;
	ShrinkingColumn.FinalScale = .1f;
	ShrinkingColumn.StartTrans = 1.f;
	TestFalse(TEXT("Only a whirl may gather"), AcHazeCard::IsHazeEmitter(ShrinkingColumn, Full));
	TestTrue(TEXT("A whirl stands in indoors"), AcHazeCard::StandsInAt(EAcHazeKind::Whirl, 0x00F10237));
	TestFalse(TEXT("Outdoors it keeps retail's smoke"), AcHazeCard::StandsInAt(EAcHazeKind::Whirl, 0x28940023));
	TestTrue(TEXT("Other haze stands in outdoors"), AcHazeCard::StandsInAt(EAcHazeKind::Layer, 0xA9B30020));
	TestFalse(TEXT("No haze, no stand-in"), AcHazeCard::StandsInAt(EAcHazeKind::None, 0x00F10237));
	// A program's sprites give way only to a stand-in drawing their own kind of haze, in a measured tint.
	FAcEmitterSpec GreyWhirl = Whirl;
	GreyWhirl.GfxId = 0x01000FBF;
	FAcEmitterSpec MagentaLayer = Haze;
	MagentaLayer.GfxId = 0x0100192E;
	TestTrue(TEXT("A whirl gives way to a whirl's stand-in"), AcHazeCard::GivesWayTo(GreyWhirl, Full, EAcHazeKind::Whirl));
	TestFalse(TEXT("But not to a layer's"), AcHazeCard::GivesWayTo(GreyWhirl, Full, EAcHazeKind::Layer));
	TestFalse(TEXT("A layer keeps its quads beside a whirl's stand-in"), AcHazeCard::GivesWayTo(MagentaLayer, Fixed, EAcHazeKind::Whirl));
	TestFalse(TEXT("Without a stand-in nothing gives way"), AcHazeCard::GivesWayTo(GreyWhirl, Full, EAcHazeKind::None));
	TestFalse(TEXT("An unmeasured whirl keeps its sprites"), AcHazeCard::GivesWayTo(Whirl, Full, EAcHazeKind::Whirl));

	// Found past another emitter and through the scripts a program calls.
	FAcParticleProgramLibrary Programs;
	Programs.EmitterInfos.Add(10, Haze);
	Programs.EmitterInfos.Add(11, Fast);
	auto Create = [](uint32 Info)
	{
		FAcParticleOperation Operation;
		Operation.Kind = EAcParticleOperation::Create;
		Operation.EmitterInfo = Info;
		return Operation;
	};
	auto Call = [](uint32 Script)
	{
		FAcParticleOperation Operation;
		Operation.Kind = EAcParticleOperation::CallPES;
		Operation.ScriptId = Script;
		return Operation;
	};
	Programs.Scripts.Add(100).Operations = {Create(11), Create(10)};
	Programs.Scripts.Add(101).Operations = {Create(11), Call(100)};
	Programs.Scripts.Add(102).Operations = {Create(11), Call(102)};
	auto FacingOf = [](uint32) { return EAcParticleFacingMode::Fixed; };
	const FAcParticleOperation* Found = AcHazeCard::FindHaze(Programs, 100, FacingOf);
	TestTrue(TEXT("The haze beside another emitter"), Found && Found->EmitterInfo == 10);
	Found = AcHazeCard::FindHaze(Programs, 101, FacingOf);
	TestTrue(TEXT("The haze a called script draws"), Found && Found->EmitterInfo == 10);
	TestNull(TEXT("No haze, none found"), AcHazeCard::FindHaze(Programs, 102, FacingOf));

	// A whirl fixture pairs a narrow emitter with a wide one; its haze fills the wider.
	FAcEmitterSpec Narrow = Whirl;
	Narrow.MinC = .75f;
	Narrow.MaxC = 2.f;
	Programs.EmitterInfos.Add(20, Narrow);
	Programs.EmitterInfos.Add(21, Whirl);
	Programs.Scripts.Add(103).Operations = {Create(20), Create(10), Call(104)};
	Programs.Scripts.Add(104).Operations = {Create(21)};
	auto FacingFull = [](uint32) { return EAcParticleFacingMode::Full; };
	const FAcEmitterSpec* Widest = AcHazeCard::FindWidestWhirl(Programs, 103, FacingFull);
	TestTrue(TEXT("The widest whirl, through a called script"), Widest && Widest->MaxC == Whirl.MaxC);
	TestNull(TEXT("No whirl, none found"), AcHazeCard::FindWidestWhirl(Programs, 100, FacingOf));

	// Classic and Restored keep them; Remastered only on ac.HazeCards 1, and the toggle Shift+F1 runs flips it.
	IConsoleVariable* Toggle = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HazeCards"));
	if (!TestNotNull(TEXT("The debug toggle"), Toggle)) { return false; }
	const int32 Was = Toggle->GetInt();
	ON_SCOPE_EXIT { Toggle->Set(Was, ECVF_SetByConsole); };
	Toggle->Set(0, ECVF_SetByConsole);
	TestTrue(TEXT("Classic shows them"), AcHazeCard::AreShown(0));
	TestTrue(TEXT("Restored shows them"), AcHazeCard::AreShown(1));
	TestFalse(TEXT("Remastered stands in for them"), AcHazeCard::AreShown(2));
	GEngine->Exec(nullptr, TEXT("ac.HazeCards.Toggle"));
	TestTrue(TEXT("The toggle shows them in Remastered"), AcHazeCard::AreShown(2));
	GEngine->Exec(nullptr, TEXT("ac.HazeCards.Toggle"));
	TestFalse(TEXT("And hides them again"), AcHazeCard::AreShown(2));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHazeCardStandInTest,
	"Mattekar.Particles.HazeCardStandIn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHazeCardStandInTest::RunTest(const FString& Parameters)
{
	// A tinted haze quad draws as soft haze in its retail colour; the darkness variant and any quad
	// not measured keep retail's look.
	UObject* Outer = GetTransientPackage();
	UMaterialInstanceDynamic* Magenta = AcHazeCard::CreateStandInMaterial(*Outer, 0x0100192E);
	if (TestNotNull(TEXT("The olthoi tunnels' magenta haze gets soft haze"), Magenta))
	{
		FLinearColor Tint{FLinearColor::Black};
		TestTrue(TEXT("Tinted"), Magenta->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("HazeTint")), Tint));
		TestTrue(TEXT("In magenta"), Tint.R > .9f && Tint.G < .2f && Tint.B > .6f);
		float Strength = 0.f;
		TestTrue(TEXT("And glowing"), Magenta->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("HazeStrength")), Strength) &&
			Strength > 0.f);
	}
	TestNull(TEXT("The darkness variant keeps retail's quads"), AcHazeCard::CreateStandInMaterial(*Outer, 0x01003DF5));
	TestFalse(TEXT("So it has no stand-in"), AcHazeCard::HasStandIn(0x01003DF5));
	TestTrue(TEXT("The well's blue column has one"), AcHazeCard::HasStandIn(0x01001749));
	TestTrue(TEXT("The crypt mist has one"), AcHazeCard::HasStandIn(0x01000FC3));
	TestTrue(TEXT("The grey whirl has one"), AcHazeCard::HasStandIn(0x01000FBF));
	TestTrue(TEXT("The magenta whirl has one"), AcHazeCard::HasStandIn(0x01002166));
	TestTrue(TEXT("A whirl's magenta glows brighter than its grey, as retail's do"),
		AcHazeCard::WhirlBrightness(0x01002166) > AcHazeCard::WhirlBrightness(0x01000FBF));
	TestEqual(TEXT("Any other quad at its tint's full value"), AcHazeCard::WhirlBrightness(0x0100192E), 1.f);
	TestNull(TEXT("An unmeasured quad keeps retail's quads"), AcHazeCard::CreateStandInMaterial(*Outer, 0x01000001));

	// One lasting haze per haze card program, following the actor's program when it is replaced.
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Placed = World->SpawnActor<AActor>();
	auto Make = [Placed](bool bHaze)
	{
		UAcStaticParticleComponent* Made = NewObject<UAcStaticParticleComponent>(Placed);
		Made->bHazeCard = bHaze;
		return Made;
	};
	auto Live = [Placed]()
	{
		TInlineComponentArray<UAcHazeCardComponent*> StandIns(Placed);
		return StandIns.FilterByPredicate([](const UAcHazeCardComponent* StandIn) { return IsValid(StandIn); });
	};
	UAcStaticParticleComponent* First = Make(true);
	UAcHazeCardComponent::Attach(*First);
	UAcHazeCardComponent::Attach(*First);
	TArray<UAcHazeCardComponent*> StandIns = Live();
	if (TestEqual(TEXT("One stand-in for a haze card"), StandIns.Num(), 1))
	{
		TestTrue(TEXT("For that card"), StandIns[0]->Source == First);
	}
	UAcStaticParticleComponent* Second = Make(true);
	UAcHazeCardComponent::Attach(*Second);
	StandIns = Live();
	if (TestEqual(TEXT("A replaced program keeps one stand-in"), StandIns.Num(), 1))
	{
		TestTrue(TEXT("Following the new program"), StandIns[0]->Source == Second);
	}
	UAcHazeCardComponent::Attach(*Make(false));
	TestEqual(TEXT("A program with no haze card leaves none"), Live().Num(), 0);

	// Two placements of one setup on one spot (the crypt 0x01E903D5 holds two crypt mists) are one
	// haze: their stand-ins would lie exactly on each other, so the second gives way to the first.
	auto StandInAt = [World](uint32 Setup, const FVector& Where)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
		Program->bHazeCard = true;
		Program->SetupId = Setup;
		Program->SetWorldLocation(Where);
		UAcHazeCardComponent::Attach(*Program);
		UAcHazeCardComponent* StandIn = Actor->FindComponentByClass<UAcHazeCardComponent>();
		if (StandIn) { StandIn->bRead = true; }
		return StandIn;
	};
	UAcHazeCardComponent* Standing = StandInAt(0x020003FF, FVector(100., 0., 0.));
	UAcHazeCardComponent* Again = StandInAt(0x020003FF, FVector(110., 0., 0.));
	UAcHazeCardComponent* Apart = StandInAt(0x020003FF, FVector(400., 0., 0.));
	UAcHazeCardComponent* Sibling = StandInAt(0x020003FD, FVector(100., 0., 0.));
	if (!TestTrue(TEXT("Stand-ins made"), Standing && Again && Apart && Sibling)) { return false; }
	TestTrue(TEXT("A second placement on the spot gives way to the first"), Again->FindTwin() == Standing);
	Again->Twin = Standing;
	TestNull(TEXT("The first stands"), Standing->FindTwin());
	TestNull(TEXT("A placement metres off is its own haze"), Apart->FindTwin());
	TestNull(TEXT("Another setup on the spot is its own haze"), Sibling->FindTwin());
	Standing->GetOwner()->Destroy();
	Standing->DestroyComponent();
	TestTrue(TEXT("The first gone, its twin learns it"), Again->Twin.IsStale());
	TestNull(TEXT("And stands in its place"), Again->FindTwin());

	// A dungeon's red, magenta and orange layers (#8609) lie flat as level sheets where their marker hangs high
	// over the floor, and stand tall where it is set on it; the other layers do neither.
	UBoxComponent* Floor = NewObject<UBoxComponent>(World->SpawnActor<AActor>());
	Floor->SetBoxExtent(FVector(500., 500., 10.));
	Floor->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Floor->SetWorldLocation(FVector(5000., 0., -10.));
	Floor->RegisterComponentWithWorld(World);
	TestNull(TEXT("Outdoors magenta keeps the usual look"), AcHazeCard::FindDungeonLook(0x02000695, 0x8C040001));
	TestNull(TEXT("The grey whirl keeps it in a dungeon"), AcHazeCard::FindDungeonLook(0x0200147E, 0x00F10235));
	const FAcHazeLook* Column = AcHazeCard::FindDungeonLook(0x02000690, 0x8C040108);
	TestTrue(TEXT("A dungeon's column glows brighter and never lies flat"), Column && Column->Glow > 1.f && !Column->bLiesFlatHigh);
	const FAcHazeLook* Lava = AcHazeCard::FindDungeonLook(0x02000D7F, 0x58450136);
	TestTrue(TEXT("The whirl over lava is orange, not its first sprites' grey"), Lava && Lava->Tint.R > Lava->Tint.G * 2.f && Lava->Tint.G > Lava->Tint.B);
	auto Presented = [&StandInAt, Magenta](double HeightCm, uint32 Setup)
	{
		UAcHazeCardComponent* StandIn = StandInAt(Setup, FVector(5000., 0., HeightCm));
		StandIn->Kind = EAcHazeKind::Layer;
		StandIn->Material = Magenta;
		StandIn->bTinted = true;
		StandIn->Look = AcHazeCard::FindDungeonLook(Setup, 0x8C040108);
		StandIn->RadiusCm = 200.f;
		StandIn->SpreadCm = 200.f;
		StandIn->Present(true);
		StandIn->Animate(0., 1.f);
		return StandIn;
	};
	auto Flatness = [](const UAcHazeCardComponent& StandIn)
	{
		const FVector Scale = StandIn.Lenses.IsEmpty() ? FVector::OneVector : StandIn.Lenses[0]->GetComponentScale();
		return Scale.Z / Scale.X;
	};
	const double Usual = Flatness(*Presented(0., 0x02000692));
	TestTrue(TEXT("Set on the floor it stands taller than the usual layer"), Flatness(*Presented(0., 0x02000696)) > Usual * 1.5);
	TestTrue(TEXT("Hung high it lies flatter"), Flatness(*Presented(400., 0x02000695)) < Usual * .6);
	TestTrue(TEXT("So does orange"), Flatness(*Presented(400., 0x02000694)) < Usual * .6);
	TestEqual(TEXT("Hung high, another layer stays as it is"), Flatness(*Presented(400., 0x02000692)), Usual, .001);
	return !HasAnyErrors();
}
#endif
