#include "AcParticlePrograms.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AcParticleProgramLoader.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace AcParticleProgramTests
{
	FAcParticleOperation Create(double Time, uint32 Id)
	{
		FAcParticleOperation Op;
		Op.StartTime = Time;
		Op.EmitterId = Id;
		return Op;
	}

	FAcParticleOperation Call(double Time, uint32 Script, float Pause = 0.0f)
	{
		FAcParticleOperation Op;
		Op.Kind = EAcParticleOperation::CallPES;
		Op.StartTime = Time;
		Op.ScriptId = Script;
		Op.Pause = Pause;
		return Op;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleScriptQueueTest,
	"Mattekar.Particles.Programs.QueueAndDuration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleScriptQueueTest::RunTest(const FString&)
{
	using namespace AcParticleProgramTests;
	TMap<uint32, FAcParticleScript> Programs;
	// Parent's last supported operation is at .7, but a sound holds the queue to 2.
	Programs.Add(1, {2.0, {Create(0.0, 10), Call(0.7, 2)}});
	Programs.Add(2, {0.5, {Create(0.0, 20), Create(0.5, 21)}});
	Programs.Add(3, {1.0, {Create(0.0, 30)}});
	FAcParticleScriptQueue Queue;
	FRandomStream Random(12);
	TArray<uint32> Seen;
	auto Execute = [&](const FAcParticleOperation& Op) { Seen.Add(Op.EmitterId); };
	double Due = 0.0;
	TestFalse(TEXT("Idle queue has nothing due"), Queue.GetNextDueTime(Programs, Due));
	TestTrue(TEXT("Parent queued"), Queue.Enqueue(1, 10.0, Programs));
	TestTrue(TEXT("An existing tail also owns queue time"), Queue.Enqueue(3, 10.0, Programs));
	TestTrue(TEXT("Queued work is due"), Queue.GetNextDueTime(Programs, Due));
	TestEqual(TEXT("First operation is due at the head script's start"), Due, 10.0);
	TestTrue(TEXT("Normal advance completes"), Queue.AdvanceScripts(10.0, Programs, Random, Execute));
	TestTrue(TEXT("Only the parent begins"), Seen == TArray<uint32>{10});
	Queue.GetNextDueTime(Programs, Due);
	TestEqual(TEXT("Next due is the head script's next operation, not the tail"), Due, 10.7);
	Queue.AdvanceScripts(10.7, Programs, Random, Execute);
	TestEqual(TEXT("Immediate child appends, not flattens"), Queue.NumScripts(), 3);
	Queue.GetNextDueTime(Programs, Due);
	TestEqual(TEXT("A held sound hook keeps the head due at its end"), Due, 12.0);
	Queue.AdvanceScripts(11.99, Programs, Random, Execute);
	TestTrue(TEXT("Unsupported late hook retains queue time"), Seen == TArray<uint32>{10});
	Queue.AdvanceScripts(12.0, Programs, Random, Execute);
	TestTrue(TEXT("Previously queued script runs before child"), Seen == TArray<uint32>{10, 30});
	Queue.AdvanceScripts(13.0, Programs, Random, Execute);
	TestTrue(TEXT("Exact queue boundary starts the child"), Seen == TArray<uint32>{10, 30, 20});
	Queue.AdvanceScripts(13.5, Programs, Random, Execute);
	TestTrue(TEXT("Child keeps its own local operation time"), Seen == TArray<uint32>{10, 30, 20, 21});
	TestTrue(TEXT("Finished queue releases all entries"), Queue.IsIdle());
	TestFalse(TEXT("Unknown script is not invented"), Queue.Enqueue(99, 20.0, Programs));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleCallDelayTest,
	"Mattekar.Particles.Programs.CallDelayAndPhase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleCallDelayTest::RunTest(const FString&)
{
	using namespace AcParticleProgramTests;
	TMap<uint32, FAcParticleScript> Programs;
	// The actual BA8/BA2 pattern: burst at0, CallPES at2, random pause up to38.
	Programs.Add(0x33000BA8, {2.0, {Create(0, 1), Call(2, 0x33000BA2, 38)}});
	Programs.Add(0x33000BA2, {2.0, {Create(0, 2), Call(2, 0x33000BA2, 38)}});
	FAcParticleScriptQueue Queue;
	FRandomStream Random(1234), ExpectedRandom(1234);
	const float Delay = static_cast<float>(ExpectedRandom.FRandRange(0.0f, 38.0f));
	TArray<uint32> Seen;
	auto Execute = [&](const FAcParticleOperation& Op) { Seen.Add(Op.EmitterId); };
	Queue.Enqueue(0x33000BA8, 0.0, Programs);
	Queue.AdvanceScripts(0.0, Programs, Random, Execute);
	Queue.AdvanceScripts(2.0, Programs, Random, Execute);
	TestTrue(TEXT("Child is not flattened into initial burst"), Seen == TArray<uint32>{1});
	TestEqual(TEXT("Call owns an independent timer"), Queue.NumCalls(), 1);
	double Due = 0.0;
	TestTrue(TEXT("A waiting call is due"), Queue.GetNextDueTime(Programs, Due));
	TestEqual(TEXT("Timed call is due at its sampled completion"), Due, 2.0 + Delay);
	Queue.AdvanceCalls(2.0, Programs);
	TestEqual(TEXT("New timer cannot finish at its creation timestamp"), Queue.NumScripts(), 0);
	Queue.AdvanceCalls(2.0 + Delay * 0.5, Programs);
	TestEqual(TEXT("Wait uses the sampled delay"), Queue.NumCalls(), 1);
	Queue.AdvanceCalls(2.0 + Delay + 0.001, Programs);
	TestTrue(TEXT("Call phase only queues, never executes child hooks"), Seen == TArray<uint32>{1});
	Queue.AdvanceScripts(2.0 + Delay + 0.002, Programs, Random, Execute);
	TestTrue(TEXT("Child executes on following script update"), Seen == TArray<uint32>{1, 2});
	Queue.AdvanceScripts(4.0 + Delay + 0.002, Programs, Random, Execute);
	TestEqual(TEXT("Self call remains repeatable, not a visited-set terminal"), Queue.NumCalls(), 1);
	Queue.Reset();
	TestTrue(TEXT("Owner teardown removes scripts and waits"), Queue.IsIdle());

	Programs.Add(4, {0.0, {Call(0, 5, 0.125f), Call(0, 6, 0.125f)}});
	Programs.Add(5, {0.0, {Create(0, 5)}});
	Programs.Add(6, {0.0, {Create(0, 6)}});
	Queue.Enqueue(4, 100.0, Programs);
	Queue.AdvanceScripts(100.0, Programs, Random, Execute);
	TestEqual(TEXT("Fractional pauses are not truncated to immediate calls"), Queue.NumCalls(), 2);
	Queue.AdvanceCalls(100.2, Programs);
	Seen.Reset();
	Queue.AdvanceScripts(100.3, Programs, Random, Execute);
	TestTrue(TEXT("Timers completing together enter newest-first"), Seen == TArray<uint32>{6, 5});

	Queue.Reset();
	Seen.Reset();
	Programs.Add(8, {0.0, {Call(0, 5, 0.0001f), Call(0, 6, 0.0002f)}});
	Queue.Enqueue(8, 200.0, Programs);
	Queue.AdvanceScripts(200.0, Programs, Random, Execute);
	TestTrue(TEXT("Below threshold is an immediate queued call"), Seen == TArray<uint32>{5});
	TestEqual(TEXT("Exact float threshold uses the delayed-hook path"), Queue.NumCalls(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleRepeatingProgramTest,
	"Mattekar.Particles.Programs.RepeatingAndBoundedWork",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleRepeatingProgramTest::RunTest(const FString&)
{
	using namespace AcParticleProgramTests;
	TMap<uint32, FAcParticleScript> Programs;
	// Setup0200165F: six scripts call the next near .7 but each lasts .9.
	for (uint32 Id = 1; Id <= 6; ++Id)
	{
		Programs.Add(Id, {0.9, {Create(0, Id), Call(0.7, Id == 6 ? 1 : Id + 1)}});
	}
	FAcParticleScriptQueue Queue;
	FRandomStream Random(0);
	TArray<uint32> Seen;
	auto Execute = [&](const FAcParticleOperation& Op) { Seen.Add(Op.EmitterId); };
	Queue.Enqueue(1, 0.0, Programs);
	Queue.AdvanceScripts(0.8, Programs, Random, Execute);
	TestTrue(TEXT("A call does not shorten its parent's .9-second duration"), Seen == TArray<uint32>{1});
	for (int32 Frame = 9; Frame <= 200; ++Frame)
	{
		TestTrue(TEXT("Finite per-frame work"), Queue.AdvanceScripts(Frame * 0.1, Programs, Random, Execute));
		Queue.AdvanceCalls(Frame * 0.1, Programs);
	}
	TestTrue(TEXT("Cycle continues beyond its first six scripts"), Seen.Num() > 18);
	for (int32 Index = 0; Index < Seen.Num(); ++Index)
	{
		TestEqual(TEXT("Repeated source order stays sequential"), Seen[Index], static_cast<uint32>(Index % 6 + 1));
	}
	TestFalse(TEXT("Valid repeat is not treated as a completed finite burst"), Queue.IsIdle());
	Queue.Reset();
	Programs.Add(7, {0.0, {Call(0, 7)}});
	Queue.Enqueue(7, 0.0, Programs);
	TestFalse(TEXT("Zero-time cycle yields with explicit diagnostic"), Queue.AdvanceScripts(0.0, Programs, Random, Execute));
	TestFalse(TEXT("Budget does not silently discard pending work"), Queue.IsIdle());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleProgramManifestTest,
	"Mattekar.Particles.Programs.CanonicalManifest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleProgramManifestTest::RunTest(const FString&)
{
	const FString Json = TEXT(R"JSON({
		"schema":"mattekar.particle-programs.v1",
		"emitter_infos":{"0x32000001":{
			"gfx_id":"0x01000011", "hw_gfx_id":"0x01000022", "emitter_type":1, "particle_type":9,
			"birthrate":0.123456789123,"max_particles":8,"initial_particles":1,"total_particles":0,
			"total_seconds":0,"lifespan":2,"lifespan_rand":0.25,"is_parent_local":7,
			"offset_dir":[1,2,3],"min_offset":0,"max_offset":1,
			"a":[4,5,6],"min_a":1,"max_a":2,"b":[7,8,9],"min_b":3,"max_b":4,
			"c":[10,11,12],"min_c":5,"max_c":6,"start_scale":1,"final_scale":2,"scale_rand":0.1,
			"start_trans":0,"final_trans":1,"trans_rand":0.2}},
		"setups":{"0x02000001":{"default_script":"0x33000001","part_count":1,
			"part_frames_present":true,"part_frames":[[1,2,3,1,0,0,0]]}},
		"scripts":{"0x33000001":{"duration":6,"source_count":6,"operations":[
			{"op":"call_pes","source_index":4,"start_time":4,"script":"0x33000001","pause":0.125},
			{"op":"destroy","source_index":3,"start_time":3,"emitter_id":17},
			{"op":"stop","source_index":2,"start_time":2,"emitter_id":17},
			{"op":"create_blocking","source_index":1,"start_time":0,"emitter_id":17,
			 "emitter_info":"0x32000001","part_index":0,"part_offset":[4,5,6,1,0,0,0]},
			{"op":"create","source_index":0,"start_time":0,"emitter_id":0,
			 "emitter_info":"0x32000001","part_index":4294967295,"part_offset":[0,0,9,1,0,0,0]}
		]}}
	})JSON");
	TSharedPtr<FJsonObject> Root;
	TestTrue(TEXT("Synthetic canonical JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root));
	FAcParticleProgramLibrary Library;
	FString Error;
	if (!TestTrue(TEXT("Canonical programs parse"), AcAssetLibraryPrivate::ParseParticleProgramLibrary(Root, Library, Error)))
	{
		AddError(Error);
		return false;
	}
	const FAcEmitterSpec& Info = Library.EmitterInfos.FindChecked(0x32000001);
	TestEqual(TEXT("Retail hardware Gfx selection"), Info.GfxId, 0x01000022u);
	TestTrue(TEXT("Raw nonzero parent-local int"), Info.bParentLocal);
	TestEqual(TEXT("Double precision birth rate"), Info.Birthrate, 0.123456789123);
	TestTrue(TEXT("Raw local axes preserved"), Info.C.Equals(FVector(10, 11, 12)));
	const FAcParticleScript& Script = Library.Scripts.FindChecked(0x33000001);
	TestEqual(TEXT("Unsupported last hook retains full duration"), Script.Duration, 6.0);
	TestEqual(TEXT("Anonymous and root part IDs preserved"), Script.Operations[0].PartIndex, MAX_uint32);
	TestEqual(TEXT("Blocking kind not collapsed"), Script.Operations[1].Kind, EAcParticleOperation::CreateBlocking);
	TestEqual(TEXT("Stop retained"), Script.Operations[2].Kind, EAcParticleOperation::Stop);
	TestEqual(TEXT("Destroy retained separately"), Script.Operations[3].Kind, EAcParticleOperation::Destroy);
	TestEqual(TEXT("Fractional pause preserved"), Script.Operations[4].Pause, 0.125f);
	TestTrue(TEXT("Part frame reflected/scaled once"), Library.Setups[0x02000001].PartFramesUe[0].GetLocation().Equals(FVector(100, -200, 300)));
	const auto RawInfo = Root->GetObjectField(TEXT("emitter_infos"))->GetObjectField(TEXT("0x32000001"));
	RawInfo->SetStringField(TEXT("hw_gfx_id"), TEXT("0x00000000"));
	TestTrue(TEXT("Null hardware fact can be represented"), AcAssetLibraryPrivate::ParseParticleProgramLibrary(Root, Library, Error));
	TestEqual(TEXT("No invented software fallback"), Library.EmitterInfos[0x32000001].GfxId, 0u);
	RawInfo->SetNumberField(TEXT("max_particles"), 1000000);
	TestFalse(TEXT("Unbounded allocation rejected"), AcAssetLibraryPrivate::ParseParticleProgramLibrary(Root, Library, Error));
	TestTrue(TEXT("Failed parse cannot leave partially accepted programs"), Library.EmitterInfos.IsEmpty() && Library.Scripts.IsEmpty());
	return true;
}
#endif
