#include "AcNativeParticleState.h"
#include "Util/AcParticlePresentationPolicy.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
	TUniquePtr<AcBridgeFrame> NativeFrame()
	{
		auto F = MakeUnique<AcBridgeFrame>();
		F->header.frame_index = 1;
		F->header.object_count = 1;
		F->objects[0].object_id = 10;
		F->particles.epoch = 7;
		F->particles.flags = AC_PARTICLE_FRAME_READY;
		F->particles.event_sequence = 30;
		F->particles.emitter_count = 1;
		F->particles.owners[0] = {10, 20, 0, 1, AC_PARTICLE_OWNER_CENSUS_COMPLETE};
		AcParticleEmitterState& E = F->particles.emitters[0];
		E.owner_serial = 20;
		E.instance_serial = 40;
		E.emitter_id = 3;
		E.flags = AC_PARTICLE_EMITTER_VALID;
		E.max_particles = 10;
		E.occupied_count = 1;
		AcParticleVisualFrame& V = F->particle_visuals;
		V.epoch = 7;
		V.flags = AC_PARTICLE_VISUAL_FRAME_READY;
		V.event_sequence = 30;
		V.emitter_count = 1;
		V.state_count = 1;
		V.ranges[0] = {0, 1, AC_PARTICLE_VISUAL_RANGE_COMPLETE | AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT,
			0x00af0118u, {4, 5, 6}};
		AcParticleVisualState& S = V.states[0];
		S.slot_index = 4;
		S.cell_id = 0x12340101;
		S.base_gfx_id = 0x010010f9;
		S.origin = {1, 2, 3};
		S.rotation.w = 1;
		S.scale = {2, 3, 4};
		S.material_alpha = 0.75f;
		S.root_sort_center = {0.1f, 0.2f, 0.3f};
		return F;
	}
	const FAcNativeParticleEmitter& Emitter(const FAcNativeParticleState& S)
	{
		return S.GetOwners().FindChecked(10).Emitters.FindChecked(3);
	}
	void Fault(AcBridgeFrame& F)
	{
		++F.header.frame_index;
		F.particle_visuals.state_count = 0;
		F.particle_visuals.ranges[0].count = 0;
		F.particle_visuals.ranges[0].flags = AC_PARTICLE_VISUAL_RANGE_FAULT;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleCurrentStateTest,
	"Mattekar.Particles.Native.CurrentStateNotReplay", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcNativeParticleCurrentStateTest::RunTest(const FString&)
{
	auto F = NativeFrame();
	FAcNativeParticleState S;
	TestTrue(TEXT("late join adopts current occupancy without events or an actor"), S.Consume(*F, 1));
	TestTrue(TEXT("native owner suppresses legacy"), S.Owns(10));
	TestEqual(TEXT("exact slot"), Emitter(S).States[0].slot_index, 4u);
	TestEqual(TEXT("exact material alpha, no local clock"), Emitter(S).States[0].material_alpha, 0.75f);
	++F->header.frame_index;
	F->particles.emitters[0].flags |= AC_PARTICLE_EMITTER_STOPPED;
	F->particles.emitters[0].admitted_count = 1000;
	F->particles.emitters[0].total_emitted = 2000;
	F->particle_visuals.states[0].origin.x = 77;
	F->particle_visuals.states[0].material_alpha = 0.25f;
	TestTrue(TEXT("stopped emitter retains native occupied tail"), S.Consume(*F, 1));
	TestEqual(TEXT("no generated particles from admitted counters"), Emitter(S).States.Num(), 1);
	TestEqual(TEXT("slot reuse snaps, never interpolates"), Emitter(S).States[0].origin.x, 77.0f);
	++F->header.frame_index;
	F->particle_visuals.state_count = F->particle_visuals.ranges[0].count = 0;
	F->particles.emitters[0].occupied_count = 0;
	TestTrue(TEXT("complete empty is authoritative"), S.Consume(*F, 1));
	TestEqual(TEXT("empty removes all geometry"), Emitter(S).States.Num(), 0);
	TestTrue(TEXT("empty still owns admission"), S.Owns(10));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleScriptTest,
	"Mattekar.Particles.Native.CreatingScript", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcNativeParticleScriptTest::RunTest(const FString&)
{
	auto F = NativeFrame();
	FAcParticleEventBatch B;
	B.bReady = true;
	B.Epoch = 7;
	B.NextSequence = 30;
	AcParticleEvent Create{};
	Create.operation = AC_PARTICLE_CREATE;
	Create.owner_serial = 20;
	Create.instance_serial = 40;
	Create.result = 3;
	Create.script_id = 0x3300011Bu;
	B.Events.Add(Create);
	// Another instance's create, with no script: an animation hook's.
	Create.instance_serial = 41;
	Create.script_id = 0;
	B.Events.Add(Create);
	FAcNativeParticleState S;
	TestTrue(TEXT("the census with its create events"), S.Consume(*F, 1, &B));
	TestEqual(TEXT("the instance takes the script that created it"), Emitter(S).ScriptId, 0x3300011Bu);
	TestEqual(TEXT("the taken entry is released"), S.GetPendingScriptCount(), 0);
	++F->header.frame_index;
	TestTrue(TEXT("a later census without events"), S.Consume(*F, 1));
	TestEqual(TEXT("keeps it"), Emitter(S).ScriptId, 0x3300011Bu);
	++F->header.frame_index;
	F->particles.emitters[0].instance_serial = 42;
	TestTrue(TEXT("a replacement instance under the same emitter id"), S.Consume(*F, 1));
	TestEqual(TEXT("does not inherit the old instance's script"), Emitter(S).ScriptId, 0u);
	F = NativeFrame();
	FAcNativeParticleState Late;
	TestTrue(TEXT("a reader that joined after the create"), Late.Consume(*F, 1));
	TestEqual(TEXT("does not know the script"), Emitter(Late).ScriptId, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettlementMarkerGlowTest,
	"Mattekar.Particles.Native.SettlementMarkerGlow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcSettlementMarkerGlowTest::RunTest(const FString&)
{
	TestTrue(TEXT("the marker's oversized halo is suppressed"), AcUtil::IsSettlementMarkerGlow(0x02000BA5u, 0x32000659u));
	TestFalse(TEXT("other effects on the marker remain"), AcUtil::IsSettlementMarkerGlow(0x02000BA5u, 0x32000658u));
	TestFalse(TEXT("the same emitter on another owner remains"), AcUtil::IsSettlementMarkerGlow(0x02000BA4u, 0x32000659u));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleFaultTest,
	"Mattekar.Particles.Native.FaultAndReplacement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcNativeParticleFaultTest::RunTest(const FString&)
{
	auto F = NativeFrame();
	FAcNativeParticleState S;
	S.Consume(*F, 1);
	Fault(*F);
	FAcParticleEventBatch Lost;
	Lost.bReady = Lost.bReset = true;
	Lost.Epoch = 7;
	Lost.NextSequence = 30;
	TestTrue(TEXT("fault with event history loss is not complete empty"), S.Consume(*F, 1, &Lost));
	TestEqual(TEXT("last good geometry retained"), Emitter(S).States.Num(), 1);
	TestTrue(TEXT("fault cannot enable legacy"), S.Owns(10));
	++F->header.frame_index;
	F->particles.owners[0].flags = AC_PARTICLE_OWNER_CENSUS_FAULT;
	F->particles.owners[0].emitter_count = 0;
	F->particles.emitter_count = F->particle_visuals.emitter_count = 0;
	TestTrue(TEXT("incomplete owner cannot retire emitters"), S.Consume(*F, 1));
	TestEqual(TEXT("incomplete census holds previous rows"), Emitter(S).States.Num(), 1);
	F = NativeFrame();
	F->header.frame_index = 10;
	F->particles.emitters[0].instance_serial = 41;
	Fault(*F);
	TestTrue(TEXT("new instance identity applies even with a fault"), S.Consume(*F, 1));
	TestEqual(TEXT("replacement never inherits old instance geometry"), Emitter(S).States.Num(), 0);
	TestEqual(TEXT("replacement identity retained"), Emitter(S).Census.instance_serial, 41u);
	++F->header.frame_index;
	F->particles.owners[0].owner_serial = 21;
	F->particles.emitters[0].owner_serial = 21;
	S.Consume(*F, 1);
	TestEqual(TEXT("object ID reuse replaces owner"), S.GetOwners().FindChecked(10).Serial, 21u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleLifetimeTest,
	"Mattekar.Particles.Native.AbsenceRetireEpoch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcNativeParticleLifetimeTest::RunTest(const FString&)
{
	auto F = NativeFrame();
	FAcNativeParticleState S;
	S.Consume(*F, 1);
	++F->header.frame_index;
	F->header.object_count = 0;
	F->particles.emitter_count = F->particle_visuals.emitter_count = F->particle_visuals.state_count = 0;
	S.Consume(*F, 1);
	TestTrue(TEXT("absence hides rather than proves retirement"), S.Owns(10));
	TestFalse(TEXT("absent owner is not presented"), S.GetOwners().FindChecked(10).bPresent);
	TestEqual(TEXT("retains geometry for faulted re-entry"), Emitter(S).States.Num(), 1);
	FAcParticleEventBatch B;
	B.bReady = true;
	B.Epoch = 7;
	B.NextSequence = 30;
	AcParticleEvent E{};
	E.operation = AC_PARTICLE_OWNER_RETIRE;
	E.owner_serial = 19;
	B.Events.Add(E);
	++F->header.frame_index;
	S.Consume(*F, 1, &B);
	TestTrue(TEXT("old incarnation cannot retire this one"), S.Owns(10));
	B.Events[0].owner_serial = 20;
	++F->header.frame_index;
	S.Consume(*F, 1, &B);
	TestFalse(TEXT("executed retire releases owner"), S.Owns(10));
	F = NativeFrame();
	S.Consume(*F, 2);
	TestTrue(TEXT("bridge epoch accepts restarted frame counter"), S.Owns(10));
	F->particles.epoch = F->particle_visuals.epoch = 8;
	F->particles.flags = 0;
	TestFalse(TEXT("unavailable new epoch"), S.Consume(*F, 2));
	TestFalse(TEXT("epoch reset revokes even before actors or a valid census"), S.Owns(10));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleValidationTest,
	"Mattekar.Particles.Native.AtomicValidation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcNativeParticleValidationTest::RunTest(const FString&)
{
	auto F = NativeFrame();
	FAcNativeParticleState S;
	S.Consume(*F, 1);
	++F->header.frame_index;
	++F->particle_visuals.event_sequence;
	TestFalse(TEXT("reject mismatched census cutoff"), S.Consume(*F, 1));
	--F->particle_visuals.event_sequence;
	F->particle_visuals.states[0].rotation = {};
	TestFalse(TEXT("zero quaternion cannot reach renderer"), S.Consume(*F, 1));
	F->particle_visuals.states[0].rotation.w = 1;
	F->particle_visuals.states[1] = F->particle_visuals.states[0];
	F->particle_visuals.state_count = F->particle_visuals.ranges[0].count = F->particles.emitters[0].occupied_count = 2;
	TestFalse(TEXT("reject duplicate occupied slots"), S.Consume(*F, 1));
	TestEqual(TEXT("validation is atomic"), Emitter(S).States.Num(), 1);
	F->particle_visuals.states[1].slot_index = 5;
	TestTrue(TEXT("valid complete range follows rejection"), S.Consume(*F, 1));
	TestEqual(TEXT("both accepted rows"), Emitter(S).States.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleRetainedFrameTest,
	"Mattekar.Particles.Native.RetainedFrameIsCurrent", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcNativeParticleRetainedFrameTest::RunTest(const FString&)
{
	auto F = NativeFrame();
	FAcNativeParticleState S;
	TestFalse(TEXT("nothing retained before the first frame"), S.IsRetainedFrame(*F, 1));
	TestTrue(TEXT("first frame accepted"), S.Consume(*F, 1));
	TestTrue(TEXT("the accepted frame index is retained"), S.IsRetainedFrame(*F, 1));
	TestFalse(TEXT("another bridge epoch is a different frame"), S.IsRetainedFrame(*F, 2));
	F->particles.epoch = 8;
	TestFalse(TEXT("another particle epoch is a different frame"), S.IsRetainedFrame(*F, 1));
	F->particles.epoch = 7;
	// The same published frame is the same bytes, so a retained index is not re-validated and
	// changes nothing: the retained geometry stands and no rejection is counted.
	F->particle_visuals.states[0].rotation = {};
	const uint64 RejectedBefore = S.RejectedFrames;
	TestTrue(TEXT("retained frame index is current without revalidation"), S.Consume(*F, 1));
	TestEqual(TEXT("no rejection counted for a retained frame"), S.RejectedFrames, RejectedBefore);
	TestEqual(TEXT("retained geometry unchanged"), Emitter(S).States[0].material_alpha, 0.75f);
	++F->header.frame_index;
	TestFalse(TEXT("a newer frame index is not retained"), S.IsRetainedFrame(*F, 1));
	TestFalse(TEXT("the newer frame is validated and rejected"), S.Consume(*F, 1));
	TestEqual(TEXT("rejection counted"), S.RejectedFrames, RejectedBefore + 1);
	TestFalse(TEXT("a rejected index is not retained, so it is retried"), S.IsRetainedFrame(*F, 1));
	F->particle_visuals.states[0].rotation.w = 1;
	TestTrue(TEXT("the repaired newer frame is accepted"), S.Consume(*F, 1));
	TestTrue(TEXT("and is now the retained one"), S.IsRetainedFrame(*F, 1));
	--F->header.frame_index;
	TestTrue(TEXT("an older index is retained too, never re-applied"), S.IsRetainedFrame(*F, 1));
	S.Reset();
	TestFalse(TEXT("reset forgets the retained frame"), S.IsRetainedFrame(*F, 1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleTransformTest,
	"Mattekar.Particles.Native.OwnCellAndRebase", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcNativeParticleTransformTest::RunTest(const FString&)
{
	auto F = NativeFrame();
	const AcParticleVisualState& S = F->particle_visuals.states[0];
	const FTransform A = FAcNativeParticleState::WorldTransform(S, FIntVector::ZeroValue);
	TestTrue(TEXT("own cell, not owner or emitter child cell"),
		A.GetLocation().Equals(FVector((18 * 192 + 1) * 100, -(52 * 192 + 2) * 100, 300)));
	TestTrue(TEXT("native anisotropic scale preserved"), A.GetScale3D().Equals(FVector(2, 3, 4)));
	TestTrue(TEXT("native unfaced orientation preserved"), A.GetRotation().Equals(FQuat::Identity));
	const FIntVector Origin(300000, -900000, 100);
	const FTransform B = FAcNativeParticleState::WorldTransform(S, Origin);
	TestTrue(TEXT("rebase applies once without mutating native row"),
		B.GetLocation().Equals(A.GetLocation() - FVector(Origin)));
	TestEqual(TEXT("native origin unchanged"), S.origin.x, 1.0f);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleRootTransformTest,
	"Mattekar.Particles.Native.RowsRideTheDrawnOwner", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcNativeParticleRootTransformTest::RunTest(const FString&)
{
	// The client root turned a quarter about AC +Z; a row one metre out along the root's own +X
	// lands on AC world +Y, in the root's cell.
	const float Half = FMath::Sqrt(0.5f);
	AcParticlePose Pose{};
	Pose.flags = AC_PARTICLE_POSE_ROOT_VALID;
	Pose.cell_id = 0x12340101;
	Pose.origin = {10, 20, 3};
	Pose.rotation.w = Half;
	Pose.rotation.z = Half;
	Pose.scale = 1;
	AcParticleVisualState Row{};
	Row.cell_id = Pose.cell_id;
	Row.origin = {10, 21, 3};
	Row.rotation = Pose.rotation;
	Row.scale = {1, 1, 1};
	FTransform Root;
	TestTrue(TEXT("a current root pose places"), FAcNativeParticleState::TryGetRootTransform(Pose, FIntVector::ZeroValue, Root));
	const FTransform RowInRoot = FAcNativeParticleState::WorldTransform(Row, FIntVector::ZeroValue) * Root.Inverse();
	TestTrue(TEXT("the row keeps its offset in the root's own frame"), RowInRoot.GetLocation().Equals(FVector(100, 0, 0), 0.01));
	TestTrue(TEXT("and its orientation relative to the root"), RowInRoot.GetRotation().Equals(FQuat::Identity, 1e-4));
	// The drawn weapon sits elsewhere, turned another way: the row stays on it.
	const FTransform Drawn(FQuat(FVector::UpVector, FMath::DegreesToRadians(30.0)), FVector(500, -40, 120));
	const FTransform Follow = RowInRoot * Drawn;
	TestTrue(TEXT("the row rides the drawn placement"), Follow.GetLocation().Equals(Drawn.TransformPosition(FVector(100, 0, 0)), 0.01));
	TestTrue(TEXT("turning with it"), Follow.GetRotation().Equals(Drawn.GetRotation(), 1e-4));
	Pose.flags |= AC_PARTICLE_POSE_LAST_KNOWN;
	TestFalse(TEXT("a stale last-known root does not place"), FAcNativeParticleState::TryGetRootTransform(Pose, FIntVector::ZeroValue, Root));
	Pose.flags = AC_PARTICLE_POSE_ROOT_VALID;
	Pose.scale = 0;
	TestFalse(TEXT("a degenerate scale does not place"), FAcNativeParticleState::TryGetRootTransform(Pose, FIntVector::ZeroValue, Root));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleOwnerCapacityTest,
	"Mattekar.Particles.Native.OwnerCapacity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcNativeParticleOwnerCapacityTest::RunTest(const FString&)
{
	auto F = NativeFrame();
	F->particles.emitter_count = F->particle_visuals.emitter_count = F->particle_visuals.state_count = 0;
	F->header.object_count = AC_BRIDGE_MAX_OBJECTS;
	for (uint32 I = 0; I < AC_BRIDGE_MAX_OBJECTS; ++I)
	{
		F->objects[I].object_id = I + 1;
		F->particles.owners[I] = {I + 1, I + 1, 0, 0, AC_PARTICLE_OWNER_CENSUS_COMPLETE};
	}
	FAcNativeParticleState S;
	TestTrue(TEXT("full bounded owner census"), S.Consume(*F, 1));
	TestEqual(TEXT("cache reaches but never exceeds cap"), S.GetOwners().Num(), static_cast<int32>(AC_BRIDGE_MAX_OBJECTS));
	++F->header.frame_index;
	F->objects[0].object_id = AC_BRIDGE_MAX_OBJECTS + 1;
	F->particles.owners[0].object_id = F->particles.owners[0].owner_serial = AC_BRIDGE_MAX_OBJECTS + 1;
	TestTrue(TEXT("new owner after an absent owner without retire history"), S.Consume(*F, 1));
	TestTrue(TEXT("new owner adopted"), S.Owns(AC_BRIDGE_MAX_OBJECTS + 1));
	TestFalse(TEXT("only absent owner forgotten"), S.Owns(1));
	TestEqual(TEXT("cache remains capped"), S.GetOwners().Num(), static_cast<int32>(AC_BRIDGE_MAX_OBJECTS));
	TestEqual(TEXT("one absence recovery"), S.ForgottenAbsentOwners, uint64(1));
	++F->header.frame_index;
	++F->header.object_count;
	TestFalse(TEXT("oversized frame rejected before indexing"), S.Consume(*F, 1));
	return true;
}
#endif
