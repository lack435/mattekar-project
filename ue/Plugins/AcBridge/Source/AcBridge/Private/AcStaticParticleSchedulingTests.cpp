#include "AcParticleTestWorld.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcEffectsDomain.h"
#include "AcStaticParticles.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

namespace AcStaticParticleSchedulingTestPrivate
{
	FAcParticleOperation Op(EAcParticleOperation Kind, double Time, uint32 Id, uint32 Info)
	{
		FAcParticleOperation Result;
		Result.Kind = Kind;
		Result.StartTime = Time;
		Result.EmitterId = Id;
		Result.EmitterInfo = Info;
		Result.PartIndex = 0;
		return Result;
	}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStaticParticleSchedulingTest,
	"Mattekar.Particles.Programs.DormantScheduling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A program whose parent cell is rejected and whose emitters all suspend their ages while
// hidden stops ticking per frame. It resumes when the cell becomes eligible or its queue has
// work due, and the slept interval is applied as hidden time so ages are preserved exactly.
bool FAcStaticParticleSchedulingTest::RunTest(const FString&)
{
	using namespace AcParticleComponentTestPrivate;
	using namespace AcStaticParticleSchedulingTestPrivate;
	FScopedParticleWorld TestWorld;
	UAcParticleComponent* Seed = TestWorld.CreateEmitter(MakeSingleParticleSpec());
	if (!TestNotNull(TEXT("isolated static owner"), Seed)) { return false; }
	AActor* Owner = Seed->GetOwner();
	const FAcParticleVisual ReadyVisual = Seed->Visual;
	Seed->DestroyComponent();

	TSharedPtr<FAcParticleProgramLibrary> Library = MakeShared<FAcParticleProgramLibrary>();
	FAcEmitterSpec Persistent = MakeSingleParticleSpec();
	Persistent.GfxId = 0x01000001;
	Persistent.TotalParticles = 0;
	Persistent.Lifespan = 2.0;
	Library->EmitterInfos.Add(1, Persistent);
	FAcEmitterSpec Finite = Persistent;
	Finite.TotalParticles = 1;
	Finite.Lifespan = 0.5;
	Library->EmitterInfos.Add(2, Finite);
	FAcParticleSetupProgram Setup;
	Setup.DefaultScript = 1;
	Setup.PartCount = 1;
	Setup.bFramesPresent = true;
	Setup.PartFramesUe.Add(FTransform::Identity);
	Library->Setups.Add(1, Setup);
	Setup.DefaultScript = 2;
	Library->Setups.Add(2, Setup);
	// Setup 1: one persistent emitter; a trailing unsupported hook holds the queue to 1 s.
	Library->Scripts.Add(1, {1.0, {Op(EAcParticleOperation::Create, 0.0, 17, 1)}});
	// Setup 2: a finite emitter, then an immediate self call so the 3 s script repeats.
	FAcParticleOperation Repeat;
	Repeat.Kind = EAcParticleOperation::CallPES;
	Repeat.StartTime = 0.5;
	Repeat.ScriptId = 2;
	Library->Scripts.Add(2, {3.0, {Op(EAcParticleOperation::Create, 0.0, 18, 2), Repeat}});

	TStrongObjectPtr<UAcEffectsDomain> Effects(NewObject<UAcEffectsDomain>());
	TUniquePtr<AcParticleCellFrame> Cells = MakeUnique<AcParticleCellFrame>();
	Cells->epoch = 1;
	Cells->flags = AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_COMPLETE;
	Cells->count = 1;
	Cells->cells[0] = {0xA9B40001, 0};
	// The domain consumes the native cell frame and wakes sleepers exactly as its tick does.
	auto SetCellEligible = [&](UAcEffectsDomain& Domain, AcParticleCellFrame& Frame, bool bEligible)
	{
		Frame.cells[0].flags = bEligible ? AC_PARTICLE_CELL_ELIGIBLE : 0;
		Domain.ParticleCells.Consume(Frame, 1, 1, 1);
		Domain.WakeStaticParticleProgramsForCells();
	};
	SetCellEligible(*Effects, *Cells, false);

	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Owner);
	Program->RegisterComponent();
	Effects->StaticParticlePrograms.Add(Program);
	TestTrue(TEXT("Rejected-cell owner starts"), Program->InitializeProgram(Library, 1, nullptr, Effects.Get(), 0xA9B40001));
	UAcParticleComponent* Emitter = Program->Emitters.FindChecked(17).Component;
	Emitter->Visual = ReadyVisual;
	TestTrue(TEXT("Persistent hidden emitter suspends its age"), Emitter->SuspendsAgeWhileHidden());
	TestTrue(TEXT("Rejected cell with only age-suspending emitters sleeps"), Program->IsDormant());
	TestTrue(TEXT("A held queue keeps an interval tick"), Program->IsComponentTickEnabled());
	TestEqual(TEXT("Interval waits for the held script end"), Program->GetComponentTickInterval(), 1.0f);

	// Sleep through the real tick path: the world clock, not the frame delta, is the elapsed
	// time, so the held script releases exactly at its end after a single interval tick.
	TestWorld.GetWorld()->TimeSeconds += 1.0;
	Program->TickComponent(0.016f, LEVELTICK_All, &Program->PrimaryComponentTick);
	TestEqual(TEXT("Interval tick advances by the slept world time"), Program->Clock, 1.0);
	TestTrue(TEXT("Released queue is idle"), Program->Queue.IsIdle());
	TestTrue(TEXT("Idle rejected owner keeps sleeping"), Program->IsDormant());
	TestFalse(TEXT("Nothing due means no tick at all"), Program->IsComponentTickEnabled());
	TestEqual(TEXT("Slept interval was hidden time"), Emitter->Clock - Emitter->Particles[0].Birth, 0.0);

	// A spurious wake with the cell still rejected is harmless and stays hidden.
	Program->AdvanceProgram(5.0f);
	TestTrue(TEXT("Still rejected: still asleep"), Program->IsDormant());
	TestEqual(TEXT("Long hidden interval preserves the age"), Emitter->Clock - Emitter->Particles[0].Birth, 0.0);
	TestEqual(TEXT("Emitter clock still advanced"), Emitter->Clock, 6.0);
	TestFalse(TEXT("Hidden slot has no visible geometry"),
		Emitter->GetParticlePrimitive(0) && Emitter->GetParticlePrimitive(0)->IsVisible());

	SetCellEligible(*Effects, *Cells, true);
	TestTrue(TEXT("Eligible cell re-enables the tick"), Program->IsComponentTickEnabled());
	TestTrue(TEXT("Wake defers the catch-up to the next update"), Program->IsDormant());
	Program->AdvanceProgram(0.25f);
	TestFalse(TEXT("Eligible owner updates per frame"), Program->IsDormant());
	TestEqual(TEXT("Awake interval is zero"), Program->GetComponentTickInterval(), 0.0f);
	TestEqual(TEXT("Wake presents the same age as when rejected"), Emitter->Clock - Emitter->Particles[0].Birth, 0.0);
	TestEqual(TEXT("Wake does not replay the burst"), Emitter->TotalEmitted, 1);
	TestTrue(TEXT("Occupied slot returns to view"),
		Emitter->GetParticlePrimitive(0) && Emitter->GetParticlePrimitive(0)->IsVisible());
	Program->AdvanceProgram(0.5f);
	TestEqual(TEXT("Visible time ages normally"), Emitter->Clock - Emitter->Particles[0].Birth, 0.5);

	SetCellEligible(*Effects, *Cells, false);
	TestTrue(TEXT("Rejection alone does not disable the tick"), Program->IsComponentTickEnabled());
	Program->AdvanceProgram(0.1f);
	TestTrue(TEXT("Next update after rejection sleeps"), Program->IsDormant());
	TestFalse(TEXT("Idle sleeper stops ticking"), Program->IsComponentTickEnabled());
	SetCellEligible(*Effects, *Cells, false);
	TestFalse(TEXT("Unchanged membership does not wake"), Program->IsComponentTickEnabled());

	// Finite emitters age and retire per update while hidden, so their owner must not sleep.
	UAcStaticParticleComponent* Cyclic = NewObject<UAcStaticParticleComponent>(Owner);
	Cyclic->RegisterComponent();
	Effects->StaticParticlePrograms.Add(Cyclic);
	TestTrue(TEXT("Cyclic owner starts"), Cyclic->InitializeProgram(Library, 2, nullptr, Effects.Get(), 0xA9B40001));
	TestFalse(TEXT("Hidden finite emitter keeps per-frame updates"), Cyclic->IsDormant());
	TestTrue(TEXT("Finite owner ticks"), Cyclic->IsComponentTickEnabled());
	TestEqual(TEXT("Finite owner has no interval"), Cyclic->GetComponentTickInterval(), 0.0f);
	Cyclic->AdvanceProgram(0.5f);
	TestFalse(TEXT("Expired finite tail retires while hidden"), Cyclic->Emitters.Contains(18));
	TestTrue(TEXT("Emitterless owner with queued repeat sleeps"), Cyclic->IsDormant());
	TestTrue(TEXT("Queued repeat keeps an interval tick"), Cyclic->IsComponentTickEnabled());
	TestEqual(TEXT("Interval waits for the repeat"), Cyclic->GetComponentTickInterval(), 2.5f);
	Cyclic->AdvanceProgram(2.5f);
	TestTrue(TEXT("Due repeat recreates its emitter unseen"), Cyclic->Emitters.Contains(18));
	TestFalse(TEXT("New finite emitter resumes per-frame updates"), Cyclic->IsDormant());
	TestEqual(TEXT("Per-frame updates clear the interval"), Cyclic->GetComponentTickInterval(), 0.0f);

	// Examination owners use retail's exception and never sleep.
	UAcStaticParticleComponent* Preview = NewObject<UAcStaticParticleComponent>(Owner);
	Preview->RegisterComponent();
	TestTrue(TEXT("Examination owner starts"), Preview->InitializeProgram(Library, 1, nullptr, Effects.Get(), 0xA9B40001, true));
	TestFalse(TEXT("Examination never sleeps"), Preview->IsDormant());
	TestTrue(TEXT("Examination ticks per frame"), Preview->IsComponentTickEnabled());

	// Teardown of a sleeper leaves a dead weak entry the wake pass must skip.
	Program->DestroyComponent();
	SetCellEligible(*Effects, *Cells, true);
	TestTrue(TEXT("Wake pass survives a destroyed sleeper"), Cyclic->IsComponentTickEnabled());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStaticParticleDistanceTest,
	"Mattekar.Particles.Programs.DistanceDormancy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A program in an eligible cell whose retained emitters all lie beyond the presentation distance
// cap sleeps like a rejected-cell owner. It remembers the camera it slept against and the margin
// of its nearest emitter; the effects domain wakes it only once the camera has moved that far.
bool FAcStaticParticleDistanceTest::RunTest(const FString&)
{
	using namespace AcParticleComponentTestPrivate;
	using namespace AcStaticParticleSchedulingTestPrivate;
	FScopedParticleWorld TestWorld;
	UAcParticleComponent* Seed = TestWorld.CreateEmitter(MakeSingleParticleSpec());
	if (!TestNotNull(TEXT("isolated static owner"), Seed)) { return false; }
	AActor* Owner = Seed->GetOwner();
	const FAcParticleVisual ReadyVisual = Seed->Visual;
	Seed->DestroyComponent();

	TSharedPtr<FAcParticleProgramLibrary> Library = MakeShared<FAcParticleProgramLibrary>();
	FAcEmitterSpec Persistent = MakeSingleParticleSpec();
	Persistent.GfxId = 0x01000001;
	Persistent.TotalParticles = 0;
	Persistent.Lifespan = 2.0;
	Library->EmitterInfos.Add(1, Persistent);
	FAcEmitterSpec Finite = Persistent;
	Finite.TotalParticles = 1;
	Finite.Lifespan = 0.5;
	Library->EmitterInfos.Add(2, Finite);
	FAcParticleSetupProgram Setup;
	Setup.DefaultScript = 1;
	Setup.PartCount = 1;
	Setup.bFramesPresent = true;
	Setup.PartFramesUe.Add(FTransform::Identity);
	Library->Setups.Add(1, Setup);
	Setup.DefaultScript = 2;
	Library->Setups.Add(2, Setup);
	// Setup 1: two persistent emitters, one at the origin and one 50 m along +X; held to 1 s.
	FAcParticleOperation Shifted = Op(EAcParticleOperation::Create, 0.0, 19, 1);
	Shifted.Offset = FVector(50, 0, 0);
	Library->Scripts.Add(1, {1.0, {Op(EAcParticleOperation::Create, 0.0, 17, 1), Shifted}});
	// Setup 2: one finite emitter.
	Library->Scripts.Add(2, {1.0, {Op(EAcParticleOperation::Create, 0.0, 18, 2)}});
	// Setup 3: a persistent emitter the script itself destroys at 0.5 s.
	Setup.DefaultScript = 3;
	Library->Setups.Add(3, Setup);
	Library->Scripts.Add(3, {0.5, {Op(EAcParticleOperation::Create, 0.0, 21, 1),
		Op(EAcParticleOperation::Destroy, 0.5, 21, 1)}});

	TStrongObjectPtr<UAcEffectsDomain> Effects(NewObject<UAcEffectsDomain>());
	TUniquePtr<AcParticleCellFrame> Cells = MakeUnique<AcParticleCellFrame>();
	Cells->epoch = 1;
	Cells->flags = AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_COMPLETE;
	Cells->count = 1;
	Cells->cells[0] = {0xA9B40001, AC_PARTICLE_CELL_ELIGIBLE};
	Effects->ParticleCells.Consume(*Cells, 1, 1, 1);
	// The domain's per-frame camera sample and wake pass, exactly as its tick runs them.
	auto MoveCamera = [&](const FVector& Position, bool bValid = true)
	{
		Effects->ParticleViewCameraPos = Position;
		Effects->ParticleViewCameraFrame = GFrameCounter;
		Effects->bParticleViewCameraValid = bValid;
		Effects->WakeStaticParticleProgramsForView();
	};
	// The default draw policy hides beyond 100 m and the fixture disables the extra cull cap.
	MoveCamera(FVector(30000, 0, 0));

	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Owner);
	Program->RegisterComponent();
	Effects->StaticParticlePrograms.Add(Program);
	TestTrue(TEXT("Eligible far owner starts"), Program->InitializeProgram(Library, 1, nullptr, Effects.Get(), 0xA9B40001));
	UAcParticleComponent* AtOrigin = Program->Emitters.FindChecked(17).Component;
	UAcParticleComponent* Nearer = Program->Emitters.FindChecked(19).Component;
	for (UAcParticleComponent* Emitter : {AtOrigin, Nearer})
	{
		Emitter->Visual = ReadyVisual;
		Emitter->Effects = Effects.Get(); // Isolated worlds have no bridge subsystem to resolve it.
	}
	TestTrue(TEXT("Eligible cell with every emitter beyond the cap sleeps"), Program->IsDormant());
	TestTrue(TEXT("Sleep is attributed to distance"), Program->IsDistanceDormant());
	TestTrue(TEXT("Distance sleeper registers for camera wakes"),
		Effects->DistanceSleepingPrograms.Contains(TWeakObjectPtr<UAcStaticParticleComponent>(Program)));
	TestEqual(TEXT("Slack is the margin of the emitter nearest the camera"), Program->DistanceSleepSlackCm, 15000.0f, 1.0f);
	TestTrue(TEXT("Held queue keeps an interval tick"), Program->IsComponentTickEnabled());
	TestEqual(TEXT("Interval waits for the held script end"), Program->GetComponentTickInterval(), 1.0f);

	// Camera movement short of the margin changes nothing.
	MoveCamera(FVector(20000, 0, 0));
	TestTrue(TEXT("Movement within the margin does not wake"), Program->IsDistanceDormant());
	TestEqual(TEXT("Interval tick is untouched"), Program->GetComponentTickInterval(), 1.0f);

	// The held script releases through the real tick path; the slept second was hidden time and
	// the owner re-sleeps against the camera's current position.
	TestWorld.GetWorld()->TimeSeconds += 1.0;
	Program->TickComponent(0.016f, LEVELTICK_All, &Program->PrimaryComponentTick);
	TestEqual(TEXT("Slept interval was hidden time"), AtOrigin->Clock - AtOrigin->Particles[0].Birth, 0.0);
	TestTrue(TEXT("Still beyond the cap: sleeps on distance again"), Program->IsDistanceDormant());
	TestEqual(TEXT("Re-sleep measures the margin from the current camera"), Program->DistanceSleepSlackCm, 5000.0f, 1.0f);
	TestFalse(TEXT("Idle far sleeper stops ticking"), Program->IsComponentTickEnabled());
	TestEqual(TEXT("Re-registering does not duplicate the sleeper"), Effects->DistanceSleepingPrograms.Num(), 1);

	// 40 m closer leaves the nearer emitter at 110 m: still hidden, no wake. 20 m more crosses it.
	MoveCamera(FVector(16000, 0, 0));
	TestFalse(TEXT("Movement inside the margin leaves the sleeper alone"), Program->IsComponentTickEnabled());
	MoveCamera(FVector(14000, 0, 0));
	TestTrue(TEXT("Movement past the margin re-enables the tick"), Program->IsComponentTickEnabled());
	TestEqual(TEXT("Wake tick is immediate"), Program->GetComponentTickInterval(), 0.0f);
	TestTrue(TEXT("Wake defers the catch-up to the next update"), Program->IsDormant());
	TestFalse(TEXT("Woken sleeper leaves the wake list"),
		Effects->DistanceSleepingPrograms.Contains(TWeakObjectPtr<UAcStaticParticleComponent>(Program)));
	Program->AdvanceProgram(0.25f);
	TestFalse(TEXT("In-range owner updates per frame"), Program->IsDormant());
	TestEqual(TEXT("Wake presents the age from when it slept"), Nearer->Clock - Nearer->Particles[0].Birth, 0.0);
	TestEqual(TEXT("Wake does not replay the burst"), Nearer->TotalEmitted, 1);
	TestTrue(TEXT("In-range emitter returns to view"),
		Nearer->GetParticlePrimitive(0) && Nearer->GetParticlePrimitive(0)->IsVisible());
	// Step in so both emitters draw, then back out so the origin sibling is hidden with geometry.
	MoveCamera(FVector(2500, 0, 0));
	Program->AdvanceProgram(0.0f);
	TestTrue(TEXT("Both emitters draw from between them"),
		AtOrigin->GetParticlePrimitive(0) && AtOrigin->GetParticlePrimitive(0)->IsVisible());
	MoveCamera(FVector(14000, 0, 0));
	Program->AdvanceProgram(0.5f);
	TestNotNull(TEXT("Out-of-range sibling keeps its geometry"), AtOrigin->GetParticlePrimitive(0));
	TestFalse(TEXT("Out-of-range sibling hides it"),
		AtOrigin->GetParticlePrimitive(0) && AtOrigin->GetParticlePrimitive(0)->IsVisible());
	TestEqual(TEXT("Visible time ages normally"), Nearer->Clock - Nearer->Particles[0].Birth, 0.5);
	TestEqual(TEXT("Hidden sibling keeps suspending"), AtOrigin->Clock - AtOrigin->Particles[0].Birth, 0.0);

	// Moving away hides everything again; the owner sleeps on distance with the ages it had.
	MoveCamera(FVector(30000, 0, 0));
	Program->AdvanceProgram(0.1f);
	TestTrue(TEXT("Every emitter beyond the cap: sleeps on distance again"), Program->IsDistanceDormant());
	TestFalse(TEXT("Idle sleeper stops ticking"), Program->IsComponentTickEnabled());
	TestEqual(TEXT("Hidden age is suspended at the value it had"), Nearer->Clock - Nearer->Particles[0].Birth, 0.5);

	// A world-origin rebase shifts the remembered camera with the emitters: no spurious wake.
	Program->ApplyWorldOffset(FVector(0, 0, 100000), false);
	MoveCamera(FVector(30000, 0, 100000));
	TestFalse(TEXT("Rebased camera does not wake the sleeper"), Program->IsComponentTickEnabled());

	// Cell rejection while asleep is not a wake; a lost camera is, once.
	Cells->cells[0].flags = 0;
	Effects->ParticleCells.Consume(*Cells, 1, 1, 1);
	Effects->WakeStaticParticleProgramsForCells();
	TestFalse(TEXT("Cell revision leaves a distance sleeper alone"), Program->IsComponentTickEnabled());
	MoveCamera(FVector::ZeroVector, false);
	TestTrue(TEXT("Lost camera wakes the sleeper to re-evaluate"), Program->IsComponentTickEnabled());
	Program->AdvanceProgram(0.1f);
	TestTrue(TEXT("Rejected cell sleeps without a camera"), Program->IsDormant());
	TestFalse(TEXT("Cell sleep needs no camera wake"), Program->IsDistanceDormant());
	TestTrue(TEXT("Wake list is empty"), Effects->DistanceSleepingPrograms.IsEmpty());

	// Finite emitters age and retire while hidden, so distance never puts their owner to sleep.
	Cells->cells[0].flags = AC_PARTICLE_CELL_ELIGIBLE;
	Effects->ParticleCells.Consume(*Cells, 1, 1, 1);
	MoveCamera(FVector(30000, 0, 0));
	UAcStaticParticleComponent* Cyclic = NewObject<UAcStaticParticleComponent>(Owner);
	Cyclic->RegisterComponent();
	TestTrue(TEXT("Finite owner starts"), Cyclic->InitializeProgram(Library, 2, nullptr, Effects.Get(), 0xA9B40001));
	TestFalse(TEXT("Far finite emitter keeps per-frame updates"), Cyclic->IsDormant());
	TestTrue(TEXT("Finite owner ticks"), Cyclic->IsComponentTickEnabled());

	// A cap change with a stationary camera is a wake too: sleep 80 m from the nearer emitter
	// under a 50 m cap, then lift the cap so that emitter is inside the authored 100 m again.
	IConsoleVariable* CullDistance = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.ParticleCullDistanceM"));
	if (!TestNotNull(TEXT("cull distance cvar"), CullDistance)) { return false; }
	CullDistance->Set(50.0f, ECVF_SetByConsole);
	MoveCamera(FVector(13000, 0, 0));
	Effects->WakeStaticParticleProgramsForCells();
	Program->AdvanceProgram(0.1f);
	TestTrue(TEXT("Beyond the tightened cap: sleeps on distance"), Program->IsDistanceDormant());
	TestEqual(TEXT("Margin uses the tightened cap"), Program->DistanceSleepSlackCm, 3000.0f, 1.0f);
	CullDistance->Set(0.0f, ECVF_SetByConsole);
	MoveCamera(FVector(13000, 0, 0));
	TestTrue(TEXT("Lifting the cap wakes a stationary-camera sleeper"), Program->IsComponentTickEnabled());
	Program->AdvanceProgram(0.1f);
	TestFalse(TEXT("Emitter inside the restored cap updates per frame"), Program->IsDormant());
	TestTrue(TEXT("Emitter inside the restored cap returns to view"),
		Nearer->GetParticlePrimitive(0) && Nearer->GetParticlePrimitive(0)->IsVisible());

	// A sleeper destroyed while listed leaves the wake list at once, not at the next camera move.
	MoveCamera(FVector(30000, 0, 0));
	Program->AdvanceProgram(0.1f);
	TestTrue(TEXT("Sleeper is listed before teardown"),
		Effects->DistanceSleepingPrograms.Contains(TWeakObjectPtr<UAcStaticParticleComponent>(Program)));
	Program->DestroyComponent();
	TestTrue(TEXT("Teardown unregisters the sleeper"), Effects->DistanceSleepingPrograms.IsEmpty());

	// A due queue operation that retires a distance sleeper (camera and cap unchanged) leaves the
	// wake list through the owner's own update, not through a later camera move.
	UAcStaticParticleComponent* Retiring = NewObject<UAcStaticParticleComponent>(Owner);
	Retiring->RegisterComponent();
	TestTrue(TEXT("Retiring owner starts"), Retiring->InitializeProgram(Library, 3, nullptr, Effects.Get(), 0xA9B40001));
	TestTrue(TEXT("Far retiring owner sleeps on distance"), Retiring->IsDistanceDormant());
	TestEqual(TEXT("Interval waits for the due destroy"), Retiring->GetComponentTickInterval(), 0.5f);
	TestWorld.GetWorld()->TimeSeconds += 0.5;
	Retiring->TickComponent(0.016f, LEVELTICK_All, &Retiring->PrimaryComponentTick);
	TestTrue(TEXT("Due destroy retires the owner"), Retiring->Emitters.IsEmpty() && Retiring->Queue.IsIdle());
	TestFalse(TEXT("Retired owner stops ticking"), Retiring->IsComponentTickEnabled());
	TestTrue(TEXT("Retirement leaves the wake list without a camera move"), Effects->DistanceSleepingPrograms.IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
