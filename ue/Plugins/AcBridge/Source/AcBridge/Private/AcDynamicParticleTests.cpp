#include "AcStaticParticles.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcAnimationParticles.h"
#include "AcEffectsDomain.h"
#include "AcNativeParticleState.h"
#include "AcNativeParticleEvents.h"
#include "AcPresentationFrame.h"
#include "AcNativePresentationAudit.h"
#include "AcParticleTestWorld.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#include <cstring>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDynamicParticleProgramTest,
	"Mattekar.Particles.Program.DynamicHooks", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDynamicParticleProgramTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UAcParticleComponent* Seed = Fixture.CreateEmitter(AcParticleComponentTestPrivate::MakeSingleParticleSpec());
	if (!TestNotNull(TEXT("registered particle world"), Seed))
	{
		return false;
	}
	AActor* Actor = Seed->GetOwner();
	Seed->DestroyComponent();
	constexpr uint32 Cell = 0x7D64000D;
	constexpr uint32 SetupId = 0x0200004E;
	constexpr uint32 InfoId = 0x32000109;
	constexpr uint32 ScriptId = 0x33000001;
	TStrongObjectPtr<UAcEffectsDomain> Effects(NewObject<UAcEffectsDomain>());
	TUniquePtr<AcParticleCellFrame> Cells = MakeUnique<AcParticleCellFrame>();
	Cells->epoch = 1;
	Cells->flags = AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_COMPLETE;
	Cells->count = 1;
	Cells->cells[0] = {Cell, AC_PARTICLE_CELL_ELIGIBLE};
	Effects->ParticleCells.Consume(*Cells, 1, 1, 1);
	TSharedPtr<FAcParticleProgramLibrary> Library = MakeShared<FAcParticleProgramLibrary>();
	FAcParticleSetupProgram Setup;
	Setup.PartCount = 1;
	Setup.bFramesPresent = true;
	Setup.PartFramesUe.Add(FTransform::Identity);
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.GfxId = 0x01000001;
	Spec.Lifespan = 1.0;
	Spec.bParentLocal = true;
	Library->EmitterInfos.Add(InfoId, Spec);
	FAcParticleOperation ScriptCreate;
	ScriptCreate.EmitterInfo = InfoId;
	ScriptCreate.EmitterId = 3;
	Library->Scripts.Add(ScriptId, {0.0, {ScriptCreate}});
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
	Program->NativeObjectId = 17;
	Program->NativeHistoryGeneration = Effects->NativeParticleHistory.GetGeneration();
	Program->RegisterComponent();
	TestTrue(TEXT("dynamic owner does not require or synthesize a default script"),
		Program->InitializeProgram(Library, SetupId, nullptr, Effects.Get(), Cell, false, false, true, false, &Setup));
	TestTrue(TEXT("no emitter before any executed operation"), Program->Emitters.IsEmpty());

	// A real animation payload, not a sampled animation cursor or a spell-id shortcut.
	AcCore::FDatAnimationHook Create;
	Create.Type = AcCore::EAnimationHookType::CreateParticle;
	Create.PayloadSize = 40;
	const uint32 Words[] = {InfoId, 0, 0, 0, 0x3F800000, 0x3F800000, 0, 0, 0, 2};
	std::memcpy(Create.Payload.data(), Words, sizeof(Words));
	AcCore::FAnimationHookEvent Executed;
	Executed.Hook = Create;
	std::vector<AcCore::FHookParticle> Hooks;
	AcCore::CollectHookParticles(17, 3, {Executed, AcCore::FMotionDone{}}, Hooks);
	TestEqual(TEXT("only executed particle hooks retained"), Hooks.size(), size_t{1});
	const TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> Audit = MakeShared<FAcNativePresentationAudit, ESPMode::ThreadSafe>();
	const double Now = FPlatformTime::Seconds();
	FAcNativeParticleEvent Event;
	Event.Hook = Hooks[0].Hook;
	Event.PresentationTicket = Audit->Expect(EAcNativePresentationKind::ParticleHook, 17, 13, Now);
	TestTrue(TEXT("animation create starts through canonical program"), Program->ApplySessionEvent(Event, Audit, Now));
	TestTrue(TEXT("actual wind-up emitter start acknowledges the request"), Audit->Snapshot(Now).IsClean());
	TestEqual(TEXT("one successful emitter"), Program->Emitters.Num(), 1);
	const uint32 FirstInstance = Program->Emitters.FindChecked(2).InstanceSerial;
	AcObject Object{};
	Object.object_id = 17;
	Object.setup_id = SetupId;
	Object.cell_id = Cell;
	Object.scale = 1.0f;
	FAcNativeParticleOwner Census;
	Program->SampleNativeOwner(Object, 9, Census);
	const FAcNativeParticleEmitter& Emitter = Census.Emitters.FindChecked(2);
	TestEqual(TEXT("executed hand emitter enters the shared census"), Emitter.Census.info_id, InfoId);
	TestTrue(TEXT("the actual pre-hook mount is available to the weapon replacement"),
		(Emitter.Census.pose.flags & AC_PARTICLE_POSE_PART_VALID) != 0);
	TestEqual(TEXT("the part frame excludes the hook's one-meter offset"), Emitter.Census.pose.part_origin.z, 0.0f);
	TestTrue(TEXT("occupied slots reach both view consumers"), !Emitter.States.IsEmpty());
	TestTrue(TEXT("drawn-pose coordinates round-trip across landblocks"),
		FAcNativeParticleState::ChildOrigin(Emitter.Range, Actor->GetWorld()->OriginLocation).Equals(FVector(0, 0, 100), 0.1));
	TestTrue(TEXT("animation hooks have no fabricated creating script"), Emitter.ScriptId == 0);
	// #10017: the drawn body's living glow stays on its hook as the part turns; Original View's keeps its birth heading.
	const FRotator Before = Actor->GetActorRotation();
	Actor->SetActorRotation(FRotator(90.0, 0.0, 0.0));
	for (const bool bTurns : {true, false})
	{
		FAcNativeParticleOwner Turned;
		Program->SetHooksTurnWithParts(bTurns);
		Program->SampleNativeOwner(Object, 9, Turned);
		const FAcNativeParticleEmitter& Glow = Turned.Emitters.FindChecked(2);
		const AcVec3& Drawn = Glow.States[0].origin;
		const AcVec3& Hook = Glow.Range.child_origin;
		TestEqual(TEXT("a living particle is on the turned hook only where the hook turns"),
			FVector(Drawn.x, Drawn.y, Drawn.z).Equals(FVector(Hook.x, Hook.y, Hook.z), 0.01), bTurns);
	}
	Actor->SetActorRotation(Before);
	TestTrue(TEXT("resolved server script starts in the same owner"), Program->PlayScript(ScriptId));
	TestEqual(TEXT("script-created emitter keeps script provenance"), Program->Emitters.FindChecked(3).ScriptId, ScriptId);
	Create.Type = AcCore::EAnimationHookType::CreateBlockingParticle;
	TestTrue(TEXT("blocking create accepted"), Program->ApplyAnimationHook(Create));
	TestEqual(TEXT("blocking create retains the instance"), Program->Emitters.FindChecked(2).InstanceSerial, FirstInstance);
	Create.Type = AcCore::EAnimationHookType::CreateParticle;
	TestTrue(TEXT("ordinary create replaces it"), Program->ApplyAnimationHook(Create));
	TestTrue(TEXT("replacement has a new census instance"), Program->Emitters.FindChecked(2).InstanceSerial != FirstInstance);
	AcCore::FDatAnimationHook Stop;
	Stop.Type = AcCore::EAnimationHookType::StopParticle;
	Stop.PayloadSize = 4;
	const uint32 Id = 2;
	std::memcpy(Stop.Payload.data(), &Id, sizeof(Id));
	TestTrue(TEXT("animation stop accepted"), Program->ApplyAnimationHook(Stop));
	Census = {};
	Program->SampleNativeOwner(Object, 9, Census);
	TestTrue(TEXT("stop is visible in census while tail remains"),
		(Census.Emitters.FindChecked(2).Census.flags & AC_PARTICLE_EMITTER_STOPPED) != 0);
	Stop.Type = AcCore::EAnimationHookType::DestroyParticle;
	TestTrue(TEXT("animation destroy accepted"), Program->ApplyAnimationHook(Stop));
	TestFalse(TEXT("destroy retires the instance"), Program->Emitters.Contains(2));
	Create.PayloadSize = 39;
	TestFalse(TEXT("truncated hook cannot create"), Program->ApplyAnimationHook(Create));
	Event.Hook = Create;
	Event.PresentationTicket = Audit->Expect(EAcNativePresentationKind::ParticleHook, 17, 13, Now);
	TestFalse(TEXT("malformed consumer request is not an acknowledgement"), Program->ApplySessionEvent(Event, Audit, Now));
	TestEqual(TEXT("rejected emitter is unmatched"),
		Audit->Snapshot(Now).Families[static_cast<uint8>(EAcNativePresentationKind::ParticleHook)].Unmatched, uint64{1});
	Audit->Reset();
	Event.Hook = Hooks[0].Hook;
	const uint32 MissingInfo = InfoId + 1;
	std::memcpy(Event.Hook.Payload.data(), &MissingInfo, sizeof(MissingInfo));
	Event.PresentationTicket = Audit->Expect(EAcNativePresentationKind::ParticleHook, 17, 13, Now);
	TestFalse(TEXT("accepted syntax without a real emitter cannot report success"), Program->ApplySessionEvent(Event, Audit, Now));
	TestFalse(TEXT("missing emitter info fails accounting"), Audit->Snapshot(Now).IsClean());
	const TArray<FAcNativeParticleHistoryEvent> Operations = Effects->NativeParticleHistory.ReadRecent(64);
	if (TestEqual(TEXT("only executed emitter operations reach the history"), Operations.Num(), 5))
	{
		TestEqual(TEXT("script-create retains the source script"), Operations[1].ScriptId, ScriptId);
		TestEqual(TEXT("script-create retains emitter info"), Operations[1].InfoId, InfoId);
		TestEqual(TEXT("stop retains the active emitter ID"), Operations[3].EmitterId, 2u);
		TestEqual(TEXT("stop is recorded separately"), Operations[3].Operation, AC_PARTICLE_STOP);
		TestEqual(TEXT("destroy is recorded separately"), Operations[4].Operation, AC_PARTICLE_DESTROY);
		TestEqual(TEXT("owner pose retains its cell"), Operations[4].Pose.cell_id, Cell);
		TestEqual(TEXT("captured part pose precedes the one-metre hook offset"), Operations[4].Pose.part_origin.z, 0.0f);
	}
	Audit->Reset();
	Event.ScriptId = ScriptId;
	Event.PresentationTicket = Audit->Expect(EAcNativePresentationKind::Script, 17, ScriptId, Now);
	TestTrue(TEXT("script start acknowledges its own request"), Program->ApplySessionEvent(Event, Audit, Now));
	TestTrue(TEXT("script presentation fixture is clean"), Audit->Snapshot(Now).IsClean());
	Library->Scripts.Add(ScriptId + 1, {1.0, {ScriptCreate}});
	Event.ScriptId = ScriptId + 1;
	Event.PresentationTicket = Audit->Expect(EAcNativePresentationKind::Script, 17, Event.ScriptId, Now);
	Program->ApplySessionEvent(Event, Audit, Now);
	Event.PresentationTicket = Audit->Expect(EAcNativePresentationKind::Script, 17, Event.ScriptId, Now);
	Program->ApplySessionEvent(Event, Audit, Now);
	TestEqual(TEXT("queued successor is not yet a script start"),
		Audit->Snapshot(Now).Families[static_cast<uint8>(EAcNativePresentationKind::Script)].Pending, 1u);
	Program->AdvanceProgram(1.0f);
	TestTrue(TEXT("successor acknowledges only at its scheduled start"), Audit->Snapshot(FPlatformTime::Seconds()).IsClean());
	Audit->Reset();
	constexpr uint32 WieldedScriptId = 0x33000003;
	Setup.DefaultScript = WieldedScriptId;
	ScriptCreate.EmitterId = 0;
	Library->Scripts.Add(WieldedScriptId, {0.0, {ScriptCreate}});
	UAcStaticParticleComponent* Wielded = NewObject<UAcStaticParticleComponent>(Actor);
	Wielded->SetSessionDriven();
	Wielded->RegisterComponent();
	if (TestTrue(TEXT("an admitted wield starts the child default"),
		Wielded->InitializeProgram(Library, SetupId, nullptr, Effects.Get(), Cell, false, false, true, true, &Setup)))
	{
		TestEqual(TEXT("wield started one anonymous emitter"), Wielded->Emitters.Num(), 1);
		TestFalse(TEXT("a registered session program has no engine tick"), Wielded->IsComponentTickEnabled());
		const double ClockBefore = Wielded->Clock;
		Wielded->AdvanceProgram(0.25f);
		TestEqual(TEXT("the domain's advance moves its clock"), Wielded->Clock, ClockBefore + 0.25);
		TestFalse(TEXT("a drawing session program does not tick itself between advances"), Wielded->IsDormant());
		TestFalse(TEXT("advancing leaves the engine tick off"), Wielded->IsComponentTickEnabled());
		Event.ScriptId = WieldedScriptId;
		Event.Hook.Type = AcCore::EAnimationHookType::DefaultScriptPart;
		Event.PresentationTicket = Audit->Expect(EAcNativePresentationKind::ParticleHook, 17,
			static_cast<uint32>(Event.Hook.Type), Now);
		TestTrue(TEXT("the matching attached part default is handled"), Wielded->ApplySessionEvent(Event, Audit, Now));
		TestTrue(TEXT("the duplicate start completes its presentation ticket"), Audit->Snapshot(Now).IsClean());
		TestEqual(TEXT("the matching part hook does not double the emitters"), Wielded->Emitters.Num(), 1);
		Event.Hook = {};
		Event.PresentationTicket = Audit->Expect(EAcNativePresentationKind::Script, 17, WieldedScriptId, Now);
		TestTrue(TEXT("an explicit request for that script still starts"), Wielded->ApplySessionEvent(Event, Audit, Now));
		TestEqual(TEXT("the explicit request creates the other emitter"), Wielded->Emitters.Num(), 2);
	}
	TestFalse(TEXT("an event leaves the engine tick off"), Wielded->IsComponentTickEnabled());
	Wielded->DestroyComponent();
	// The session takes over a placed program that was ticking itself.
	Program->PlayScript(ScriptId);
	TestTrue(TEXT("a placed program that draws ticks itself"), Program->IsComponentTickEnabled());
	Program->SetSessionDriven();
	Program->AdvanceProgram(0.0f);
	TestFalse(TEXT("a program taken over stops ticking itself"), Program->IsComponentTickEnabled());
	UAcEffectsDomain::FSessionParticleOwner Owner{};
	Owner.WielderId = 10;
	Owner.HoldingLocation = 5;
	Owner.WieldPlacement = 1;
	FAcObjectAttachmentV1 Attachment{};
	Attachment.ObjectId = Object.object_id;
	Attachment.ParentId = Owner.WielderId;
	Attachment.LocationId = Owner.HoldingLocation;
	TestTrue(TEXT("the same wield keeps the running program"), Owner.HasSameMount(&Attachment, 1));
	TestFalse(TEXT("unwield retires the program even if the item stays in the world"), Owner.HasSameMount(nullptr, 1));
	Attachment.ParentId = 20;
	TestFalse(TEXT("the same item ID on a different wielder starts a new lifetime"), Owner.HasSameMount(&Attachment, 1));
	Attachment.ParentId = 10;
	TestFalse(TEXT("a different held placement requires rebuilding its part mounts"), Owner.HasSameMount(&Attachment, 4));
	Program->DestroyComponent();
	const TArray<FAcNativeParticleHistoryEvent> Retired = Effects->NativeParticleHistory.ReadRecent(1);
	if (TestEqual(TEXT("retirement is readable after component removal"), Retired.Num(), 1))
	{
		TestEqual(TEXT("retirement operation"), Retired[0].Operation, AC_PARTICLE_OWNER_RETIRE);
		TestEqual(TEXT("retired owner retains its IID"), Retired[0].Pose.object_id, 17u);
		TestEqual(TEXT("retired owner retains its setup"), Retired[0].Pose.setup_id, SetupId);
		TestEqual(TEXT("reading the history does not consume it"),
			Effects->NativeParticleHistory.ReadRecent(1)[0].Sequence, Retired[0].Sequence);
		TestTrue(TEXT("console history encodes the retained event"),
			Effects->GetNativeParticleEventHistory(1).Contains(TEXT("\"operation\":\"owner_retire\"")));
	}
	for (int32 Index = 0; Index < FAcNativeParticleHistory::Capacity + 3; ++Index)
	{
		Effects->NativeParticleHistory.Append({});
	}
	const TArray<FAcNativeParticleHistoryEvent> Wrapped = Effects->NativeParticleHistory.ReadRecent(MAX_int32);
	if (TestEqual(TEXT("wrapped history is bounded"), Wrapped.Num(), FAcNativeParticleHistory::Capacity))
	{
		TestEqual(TEXT("wrapped rows are in sequence order"),
			Wrapped.Last().Sequence - Wrapped[0].Sequence, uint64{FAcNativeParticleHistory::Capacity - 1});
		TestEqual(TEXT("wrap reports the overwritten prefix"),
			Effects->NativeParticleHistory.GetOverwrittenCount(), Wrapped[0].Sequence - 1);
	}
	Effects->SessionParticleSource.BridgeEpoch = 1;
	Effects->SessionParticleSource.WorldEpoch = 1;
	Effects->ClearSessionParticlePrograms();
	TestTrue(TEXT("a world-entry change clears the old particle history"),
		Effects->NativeParticleHistory.ReadRecent(1).IsEmpty());
	return true;
}

#endif
