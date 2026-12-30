#include "AcCreaturePayloadMeshBake.h"
#include "AcCreaturePilotMaterial.h"
#include "AcCreaturePilotMeshBin.h"
#include "AcCreaturePilotPayloadLoads.h"
#include "AcCreaturePilotSetComponent.h"
#include "AcTestScratch.h"
#include "AcVideoMemory.h"
#include "DDSFile.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "TextureResource.h"
#include "Templates/UniquePtr.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHICommandList.h"
#include "RenderingThread.h"
#include "Tasks/Task.h"
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotPayloadLoadsTest,
	"AcBridge.CreaturePilot.PayloadLoads", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A minimal payload: one bone, one triangle and a 4x4 base colour.
static bool WriteTinyCreaturePayload(const FString& Directory)
{
	auto Row = [](int32 X, int32 Y)
	{ return FString::Printf(TEXT("[%d,%d,0, 0,0,1, 1,0,0, 1, 0,0, 0,0,0,0, 1,0,0,0]"),X,Y); };
	const FString Mesh = FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-pilot-1\",")
		TEXT("\"bones\":[[\"Root\",-1,0,0,0,0,0,0,1]],\"vertices\":[%s,%s,%s],\"indices\":[0,1,2]}"),
		*Row(0,0),*Row(10,0),*Row(0,10));
	FImage BaseColor(4,4,ERawImageFormat::BGRA8,EGammaSpace::sRGB);
	return FFileHelper::SaveStringToFile(Mesh,*FPaths::Combine(Directory,TEXT("mesh.json"))) &&
		FImageUtils::SaveImageByExtension(*FPaths::Combine(Directory,TEXT("base-color.png")),BaseColor);
}

// #4390: registration rows that name one directory share one load (its maps and runtime mesh);
// rows naming different directories never share.
bool FAcCreaturePilotPayloadLoadsTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(AcTestScratch::Dir(),TEXT("CreaturePayloadLoads"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root,false,true); };
	const FString First = FPaths::Combine(Root,TEXT("first"));
	const FString Second = FPaths::Combine(Root,TEXT("second"));
	if (!TestTrue(TEXT("fixture payloads written"),WriteTinyCreaturePayload(First) && WriteTinyCreaturePayload(Second)))
	{ return false; }

	FAcCreaturePilotPayloadLoads Loads;
	FString Error;
	TSharedPtr<const FAcCreaturePilotAuthored> A = Loads.Find(First,Error);
	if (!TestTrue(FString::Printf(TEXT("first payload loads: %s"),*Error),A.IsValid() && A->SkeletalMesh.IsValid()))
	{ return false; }
	TSharedPtr<const FAcCreaturePilotAuthored> AAgain = Loads.Find(First,Error);
	TestTrue(TEXT("a second row naming the directory shares its load"),AAgain == A);
	const TSharedPtr<const FAcCreaturePilotAuthored> B = Loads.Find(Second,Error);
	if (TestTrue(TEXT("second payload loads"),B.IsValid()))
	{
		TestTrue(TEXT("another directory gets its own load"),B != A && B->SkeletalMesh.Get() != A->SkeletalMesh.Get());
		TestEqual(TEXT("each load keeps its directory"),B->Directory,Second);
	}
	const TSharedPtr<const FAcCreaturePilotAuthored> Fresh = FAcCreaturePilotPayloadLoads::Load(First,Error);
	TestTrue(TEXT("an audition load shares nothing"),Fresh.IsValid() && Fresh != A &&
		Fresh->SkeletalMesh.Get() != A->SkeletalMesh.Get());
	// #4776: the loader does not keep a load alive; once no row holds it, its mesh and maps can go, and the next
	// row to name the directory loads it again.
	const USkeletalMesh* FirstMesh = A->SkeletalMesh.Get();
	A.Reset();
	AAgain.Reset();
	const TSharedPtr<const FAcCreaturePilotAuthored> Reloaded = Loads.Find(First,Error);
	TestTrue(TEXT("a load nothing holds is loaded again"),Reloaded.IsValid() && Reloaded->SkeletalMesh.Get() != FirstMesh);
	Error.Reset();
	TestFalse(TEXT("a missing directory is refused"),Loads.Find(FPaths::Combine(Root,TEXT("missing")),Error).IsValid());
	TestFalse(TEXT("the refusal says why"),Error.IsEmpty());
	// A failed directory is refused again with the same reason, without a second attempt: a payload
	// written there afterwards is not picked up within the pass.
	const FString FirstError = Error;
	const FString Missing = FPaths::Combine(Root,TEXT("missing"));
	TestTrue(TEXT("fixture written after the failure"),WriteTinyCreaturePayload(Missing));
	Error.Reset();
	TestFalse(TEXT("a failed directory is not loaded again"),Loads.Find(Missing,Error).IsValid());
	TestEqual(TEXT("the repeated refusal keeps its reason"),Error,FirstError);
	// fx-5's glow pulse breathes emissive.png: a payload that asks for it without the map is refused, as promotion
	// refuses it.
	const FString Pulsing = FPaths::Combine(Root,TEXT("pulsing"));
	TestTrue(TEXT("pulse fixture written"),WriteTinyCreaturePayload(Pulsing) && FFileHelper::SaveStringToFile(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-5\",\"glow_pulse\":{\"period_s\":5,\"depth\":0.45}}"),
		*FPaths::Combine(Pulsing,TEXT("fx.json"))));
	Error.Reset();
	TestFalse(TEXT("a glow pulse without emissive.png is refused"),
		FAcCreaturePilotPayloadLoads::Load(Pulsing,Error).IsValid());
	TestTrue(TEXT("the refusal names the pulse"),Error.Contains(TEXT("glow_pulse")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotPayloadRequestTest,
	"AcBridge.CreaturePilot.PayloadRequests", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #4776: a registration's payload loads when a creature first asks for it: the read runs on a worker and a later
// request builds it, one build a frame; a directory whose read failed is refused without another read.
bool FAcCreaturePilotPayloadRequestTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(AcTestScratch::Dir(),TEXT("CreaturePayloadRequests"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root,false,true); };
	const FString First = FPaths::Combine(Root,TEXT("first"));
	const FString Second = FPaths::Combine(Root,TEXT("second"));
	const FString Missing = FPaths::Combine(Root,TEXT("missing"));
	if (!TestTrue(TEXT("fixture payloads written"),WriteTinyCreaturePayload(First) && WriteTinyCreaturePayload(Second)))
	{ return false; }

	FAcCreaturePilotPayloadLoads Loads;
	FString Error;
	bool bPending = false;
	// Requests until the answer is no longer pending, as a registration's tick does frame after frame.
	const auto Await = [&Loads,&Error,&bPending](const FString& Directory)
	{
		TSharedPtr<const FAcCreaturePilotAuthored> Result;
		const double Deadline = FPlatformTime::Seconds() + 30.0;
		do
		{
			Result = Loads.Request(Directory,bPending,Error);
			if (!bPending) { break; }
			FPlatformProcess::Sleep(0.005f);
		}
		while (FPlatformTime::Seconds() < Deadline);
		return Result;
	};

	TestFalse(TEXT("the first request returns nothing yet"),Loads.Request(First,bPending,Error).IsValid());
	TestTrue(TEXT("and reads on a worker"),bPending);
	const TSharedPtr<const FAcCreaturePilotAuthored> A = Await(First);
	if (!TestTrue(FString::Printf(TEXT("a later request returns the built load: %s"),*Error),
		A.IsValid() && A->SkeletalMesh.IsValid() && !bPending)) { return false; }
	TestTrue(TEXT("then the same load, at once"),Loads.Request(First,bPending,Error) == A && !bPending);

	// This test runs within one frame, which has built First: once Second's read has finished, its build still waits
	// for the next frame, and a synchronous Find completes it now.
	TestFalse(TEXT("a second directory starts its own read"),Loads.Request(Second,bPending,Error).IsValid());
	if (!TestTrue(TEXT("its read is running"),Loads.Reading.Contains(Second))) { return false; }
	Loads.Reading[Second].Task.Wait();
	TestFalse(TEXT("a finished read"),Loads.Request(Second,bPending,Error).IsValid());
	TestTrue(TEXT("waits for the next frame's build"),bPending);
	const TSharedPtr<const FAcCreaturePilotAuthored> B = Loads.Find(Second,Error);
	TestTrue(TEXT("Find completes a running read"),B.IsValid() && B != A && B->Directory == Second);
	TestTrue(TEXT("and later requests share it"),Loads.Request(Second,bPending,Error) == B && !bPending);

	TestFalse(TEXT("a missing directory reads on a worker too"),Loads.Request(Missing,bPending,Error).IsValid());
	Error.Reset();
	TestFalse(TEXT("then is refused"),Await(Missing).IsValid());
	TestFalse(TEXT("without waiting for a build"),bPending);
	TestFalse(TEXT("saying why"),Error.IsEmpty());
	const FString FirstError = Error;
	TestTrue(TEXT("fixture written after the failure"),WriteTinyCreaturePayload(Missing));
	Error.Reset();
	TestFalse(TEXT("a failed directory is not read again"),Loads.Request(Missing,bPending,Error).IsValid() || bPending);
	TestEqual(TEXT("the repeated refusal keeps its reason"),Error,FirstError);

	// A creature that leaves before its payload is built stops asking: its read is kept through the release window
	// and then dropped, finished or not, and a later request starts a fresh one.
	const FString Third = FPaths::Combine(Root,TEXT("third"));
	if (!TestTrue(TEXT("third fixture written"),WriteTinyCreaturePayload(Third))) { return false; }
	Loads.Request(Third,bPending,Error);
	const double Asked = FPlatformTime::Seconds();
	Loads.DropUnrequestedReads(Asked + 1.0,60.0);
	TestTrue(TEXT("a read asked for within the window is kept"),Loads.Reading.Contains(Third));
	Loads.Reading[Third].Task.Wait();
	Loads.DropUnrequestedReads(Asked + 61.0,60.0);
	TestFalse(TEXT("a read nobody asked for since is dropped, result and all"),Loads.Reading.Contains(Third));
	TestFalse(TEXT("a later request reads again"),Loads.Request(Third,bPending,Error).IsValid());
	TestTrue(TEXT("on a worker"),bPending && Loads.Reading.Contains(Third));
	// Finish it before the fixture directory goes.
	Loads.Reading[Third].Task.Wait();

	// ADR 0057: reads beyond the free slots wait, and start Far first, then the most prominent Near.
	FAcCreaturePilotPayloadLoads Queued;
	Queued.MaxReads = 0;
	Queued.NoteNearWanted(Second,0.0,0.2);
	Queued.NoteNearWanted(Third,0.0,0.5);
	Queued.Request(Second,EAcCreaturePayloadTier::Near,bPending,Error);
	Queued.Request(Third,EAcCreaturePayloadTier::Near,bPending,Error);
	Queued.Request(First,EAcCreaturePayloadTier::Far,bPending,Error);
	const FString FarFirst = FAcCreaturePilotPayloadLoads::LoadKey(First,EAcCreaturePayloadTier::Far);
	const auto Started = [&Queued](const FString& Key) { return Queued.Reading.Contains(Key) && Queued.Reading[Key].Task.IsValid(); };
	TestTrue(TEXT("with no free slot every read waits"),bPending && Queued.Reading.Num() == 3 && !Started(FarFirst) &&
		!Started(Second) && !Started(Third));
	Queued.MaxReads = 1;
	const auto StartNext = [&Queued,&Started](const FString& Key)
	{
		Queued.Update(1.0,1ll << 40);
		const bool bStarted = Started(Key);
		if (bStarted) { Queued.Reading[Key].Task.Wait(); }
		return bStarted;
	};
	TestTrue(TEXT("a slot frees: Far first"),StartNext(FarFirst) && !Started(Second) && !Started(Third));
	TestTrue(TEXT("then the most prominent Near"),StartNext(Third) && !Started(Second));
	Error.Reset();
	TestTrue(FString::Printf(TEXT("Find reads one still waiting at once: %s"),*Error),Queued.Find(Second,Error).IsValid() &&
		!Queued.Reading.Contains(Second));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotNearBudgetTest,
	"AcBridge.CreaturePilot.NearBudget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

struct FAcSizedPayloadFile
{
	const TCHAR* Name = nullptr;
	int32 Bytes = 0;
};

/** Writes a payload directory of zeroed files of the given sizes: all a cost estimate looks at. */
static bool WriteSizedPayload(const FString& Directory, const TArray<FAcSizedPayloadFile>& Files)
{
	for (const FAcSizedPayloadFile& File : Files)
	{
		TArray<uint8> Bytes;
		Bytes.SetNumZeroed(File.Bytes);
		if (!FFileHelper::SaveArrayToFile(Bytes,*FPaths::Combine(Directory,File.Name))) { return false; }
	}
	return true;
}

// ADR 0057 phase 3: Near payloads together hold at most a budget, the Character Detail tier's capped by the video memory
// headroom; the most prominent are granted first, and a held grant needs a clearly more prominent payload to lose it.
bool FAcCreaturePilotNearBudgetTest::RunTest(const FString& Parameters)
{
	constexpr int64 MB = 1ll << 20;
	FAcVideoMemoryReading Live;
	TestEqual(TEXT("no reading: the tier's"),AcCreaturePilotPayload::NearBudgetBytes(1024 * MB,Live,0),1024 * MB);
	Live.BudgetBytes = 8000 * MB;
	Live.UsageBytes = 5000 * MB;
	TestEqual(TEXT("room to spare: the tier's"),AcCreaturePilotPayload::NearBudgetBytes(1024 * MB,Live,500 * MB),1024 * MB);
	Live.UsageBytes = 6500 * MB;
	// 85% of 8000 is 6800; the rest of the game uses 6500 - 200.
	TestEqual(TEXT("tight: what is left under the line"),AcCreaturePilotPayload::NearBudgetBytes(1024 * MB,Live,200 * MB),500 * MB);
	Live.UsageBytes = 7500 * MB;
	TestEqual(TEXT("over: nothing Near"),AcCreaturePilotPayload::NearBudgetBytes(1024 * MB,Live,0),0ll);

	const FString Root = FPaths::Combine(AcTestScratch::Dir(),TEXT("CreatureNearBudget"),FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root,false,true); };
	const FString A = FPaths::Combine(Root,TEXT("a")), B = FPaths::Combine(Root,TEXT("b")), C = FPaths::Combine(Root,TEXT("c"));
	if (!TestTrue(TEXT("fixtures written"),WriteSizedPayload(A,{{TEXT("base-color.dds"),60},{TEXT("mesh.bin"),40}}) &&
		WriteSizedPayload(B,{{TEXT("base-color.dds"),150},{TEXT("normal.dds"),50}}) &&
		WriteSizedPayload(C,{{TEXT("base-color.dds"),300},{TEXT("base-color.png"),1000}})))
	{ return false; }
	TestEqual(TEXT("a payload costs its baked maps and mesh"),AcCreaturePilotPayload::EstimateNearBytes(A),100ll);
	TestEqual(TEXT("not its sources"),AcCreaturePilotPayload::EstimateNearBytes(C),300ll);
	TestEqual(TEXT("nothing baked: the measured size"),AcCreaturePilotPayload::EstimateNearBytes(FPaths::Combine(Root,TEXT("none"))),45 * MB);

	FAcCreaturePilotPayloadLoads Loads;
	const auto Near = [&Loads](const FString& Directory) { return Loads.WantedTier(Directory) == EAcCreaturePayloadTier::Near; };
	Loads.NoteNearWanted(A,10.0,0.1);
	Loads.NoteNearWanted(B,10.0,0.5);
	Loads.NoteNearWanted(C,10.0,0.3);
	Loads.Update(10.0,500);
	TestTrue(TEXT("the most prominent that fit go Near"),Near(B) && Near(C) && !Near(A));
	Loads.Update(10.0,250);
	TestTrue(TEXT("the least prominent go Far first, and none past the first that does not fit"),Near(B) && !Near(C) && !Near(A));
	Loads.Update(10.0,500);
	Loads.NoteNearWanted(A,10.0,0.35);
	Loads.Update(10.0,500);
	TestTrue(TEXT("a little more prominent does not take a held grant"),Near(C) && !Near(A));
	Loads.NoteNearWanted(A,10.0,0.4);
	Loads.Update(10.0,500);
	TestTrue(TEXT("clearly more prominent does"),Near(A) && Near(B) && !Near(C));
	Loads.Update(11.0 + FAcCreaturePilotPayloadLoads::NearHoldSeconds,500);
	TestTrue(TEXT("none wanted for the hold: all Far"),!Near(A) && !Near(B) && !Near(C));

	// A review capture's hold (#10272) needs no room and no wish; the rest share what it leaves.
	Loads.HoldNear(A,40.0);
	Loads.Update(30.0,0);
	TestTrue(TEXT("held: Near with no budget at all"),Near(A));
	Loads.NoteNearWanted(B,30.0,0.9);
	Loads.Update(30.0,250);
	TestTrue(TEXT("a held one takes its room from the others"),Near(A) && !Near(B));
	Loads.Update(40.0,250);
	TestTrue(TEXT("the hold over, only the wanted one"),!Near(A) && Near(B));

	// A payload that loses its grant stays loaded until its creatures swap to Far: until then it takes room, and a newly
	// granted one waits for it to go.
	const FString P = FPaths::Combine(Root,TEXT("p")), Q = FPaths::Combine(Root,TEXT("q"));
	if (!TestTrue(TEXT("loadable fixtures written"),WriteTinyCreaturePayload(P) && WriteTinyCreaturePayload(Q) &&
		WriteSizedPayload(P,{{TEXT("pad.dds"),100}}) && WriteSizedPayload(Q,{{TEXT("pad.dds"),100}})))
	{ return false; }
	FAcCreaturePilotPayloadLoads Held;
	const auto HeldNear = [&Held](const FString& Directory) { return Held.WantedTier(Directory) == EAcCreaturePayloadTier::Near; };
	FString Error;
	TSharedPtr<const FAcCreaturePilotAuthored> PLoad = Held.Find(P,Error);
	if (!TestTrue(FString::Printf(TEXT("P loads Near: %s"),*Error),PLoad.IsValid())) { return false; }
	Held.NoteNearWanted(P,20.0,0.5);
	Held.Update(20.0,150);
	TestTrue(TEXT("a resident payload holds its grant"),HeldNear(P) && Held.ResidentNearBytes() == 100);
	Held.NoteNearWanted(Q,20.0,0.9);
	Held.Update(20.0,150);
	TestTrue(TEXT("outranked, it loses its grant, and the newcomer waits while it is still loaded"),!HeldNear(P) && !HeldNear(Q));
	PLoad.Reset();
	Held.Update(20.0,150);
	TestTrue(TEXT("once it has gone, the newcomer is granted"),HeldNear(Q) && Held.ResidentNearBytes() == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotMeshBinTest,
	"AcBridge.CreaturePilot.MeshBin", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// ADR 0057: mesh.bin carries exactly what reading mesh.json and splitting its seams gives, refuses bytes that are not
// a mesh.bin of this build, and a payload reads its meshes from it, with or without mesh.json beside it.
bool FAcCreaturePilotMeshBinTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(AcTestScratch::Dir(),TEXT("CreatureMeshBin"),FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root,false,true); };
	if (!TestTrue(TEXT("fixture payload written"),WriteTinyCreaturePayload(Root))) { return false; }
	FString Error;
	FAcCreaturePilotBakedMesh Source;
	if (!TestTrue(FString::Printf(TEXT("sources read: %s"),*Error),AcCreaturePilotPayload::ReadMeshSource(Root,Source,Error))) { return false; }
	TArray<uint8> Bytes;
	AcCreaturePilotMeshBin::Write(Source,Bytes);
	FAcCreaturePilotBakedMesh Back;
	if (!TestTrue(FString::Printf(TEXT("bytes read back: %s"),*Error),AcCreaturePilotMeshBin::Read(Bytes,Back,Error))) { return false; }
	TestEqual(TEXT("authored bones"),Back.Bones.Num(),Source.Bones.Num());
	TestEqual(TEXT("bone names"),Back.Bones[0].Name,Source.Bones[0].Name);
	TestTrue(TEXT("bone poses"),Back.Bones[0].Pose.Equals(Source.Bones[0].Pose,0.0));
	TestEqual(TEXT("render vertices"),Back.Split.Render.Vertices.Num(),Source.Split.Render.Vertices.Num());
	TestTrue(TEXT("vertex positions"),Back.Split.Render.Vertices[1].Position == Source.Split.Render.Vertices[1].Position);
	TestTrue(TEXT("vertex weights"),FMemory::Memcmp(Back.Split.Render.Vertices[1].BoneWeights,Source.Split.Render.Vertices[1].BoneWeights,
		sizeof(Source.Split.Render.Vertices[1].BoneWeights)) == 0);
	TestTrue(TEXT("indices"),Back.Split.Render.Indices == Source.Split.Render.Indices);
	TestEqual(TEXT("levels"),Back.Split.Coarser.Num(),Source.Split.Coarser.Num());
	TestEqual(TEXT("seam state"),Back.Split.bSplit,Source.Split.bSplit);
	TestEqual(TEXT("authored bone count"),Back.Split.AuthoredBones,Source.Split.AuthoredBones);
	TestEqual(TEXT("bounds basis"),Back.BoundsBasis.BoneBoxes.Num(),Source.BoundsBasis.BoneBoxes.Num());
	TArray<uint8> Again;
	AcCreaturePilotMeshBin::Write(Back,Again);
	TestTrue(TEXT("the format is deterministic"),Again == Bytes);
	// A humanoid's sole and fist samples ride the shared section, exactly.
	FAcCreaturePilotBakedMesh Humanoid = Source;
	FAcCreaturePilotSurface::FSoleSample Sole;
	Sole.Influences[0] = {0,FVector4(1.25,-2.5,0.125,0.95)};
	Sole.Influences[1] = {0,FVector4(0.0,0.5,1.0,0.05)};
	Sole.Count = 2;
	Humanoid.Surface.Soles[1].Add(Sole);
	Humanoid.Surface.Fists[0].Add({0,FVector3f(3.0f,-4.0f,5.5f)});
	AcCreaturePilotMeshBin::Write(Humanoid,Again);
	if (TestTrue(FString::Printf(TEXT("a surface reads back: %s"),*Error),AcCreaturePilotMeshBin::Read(Again,Back,Error)))
	{
		TestTrue(TEXT("sole samples"),Back.Surface.Soles[0].IsEmpty() && Back.Surface.Soles[1].Num() == 1 &&
			Back.Surface.Soles[1][0].Count == 2 && Back.Surface.Soles[1][0].Influences[0].WeightedPosition == Sole.Influences[0].WeightedPosition &&
			Back.Surface.Soles[1][0].Influences[1].WeightedPosition == Sole.Influences[1].WeightedPosition);
		TestTrue(TEXT("fist samples"),Back.Surface.Fists[0].Num() == 1 && Back.Surface.Fists[0][0].Position == FVector3f(3.0f,-4.0f,5.5f));
	}
	Humanoid.Surface.Fists[0][0].Bone = Humanoid.Bones.Num();
	AcCreaturePilotMeshBin::Write(Humanoid,Again);
	TestFalse(TEXT("a surface naming a missing bone is refused"),AcCreaturePilotMeshBin::Read(Again,Back,Error));

	// Bytes that are not a mesh.bin of this build are refused, never read past.
	TArray<uint8> Truncated(Bytes.GetData(),Bytes.Num() - 1);
	TestFalse(TEXT("a truncated file is refused"),AcCreaturePilotMeshBin::Read(Truncated,Back,Error));
	TArray<uint8> Foreign = Bytes;
	Foreign[0] = 'X';
	TestFalse(TEXT("another file is refused"),AcCreaturePilotMeshBin::Read(Foreign,Back,Error));
	TArray<uint8> Stale = Bytes;
	Stale[8] = static_cast<uint8>(AcCreaturePilotMeshBin::ReaderVersion + 1);
	TestFalse(TEXT("another reader's bake is refused"),AcCreaturePilotMeshBin::Read(Stale,Back,Error));
	TestTrue(TEXT("saying to bake again"),Error.Contains(TEXT("bake again")));
	FAcCreaturePilotBakedMesh Broken = Source;
	Broken.Split.Render.Indices[0] = Broken.Split.Render.Vertices.Num();
	TArray<uint8> BrokenBytes;
	AcCreaturePilotMeshBin::Write(Broken,BrokenBytes);
	TestFalse(TEXT("an index past the vertices is refused"),AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error));
	Broken = Source;
	Broken.Bones[0].ParentIndex = 0;
	AcCreaturePilotMeshBin::Write(Broken,BrokenBytes);
	TestFalse(TEXT("a bone out of parent order is refused"),AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error));
	Broken = Source;
	Broken.Split.Render.Vertices[1].Position.X = std::numeric_limits<float>::quiet_NaN();
	AcCreaturePilotMeshBin::Write(Broken,BrokenBytes);
	TestFalse(TEXT("a non-finite vertex is refused"),AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error));
	Broken = Source;
	Broken.Split.Render.Vertices[1].TangentZ = FVector3f::ZeroVector;
	AcCreaturePilotMeshBin::Write(Broken,BrokenBytes);
	TestFalse(TEXT("a zero tangent is refused"),AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error));
	Broken = Source;
	Broken.Bones[0].Pose.SetRotation(FQuat(0.0,0.0,0.0,2.0));
	AcCreaturePilotMeshBin::Write(Broken,BrokenBytes);
	TestFalse(TEXT("a bone rotation that is not a unit quaternion is refused"),AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error));
	Broken = Source;
	Broken.Bones[0].Pose.SetScale3D(FVector(2.0));
	AcCreaturePilotMeshBin::Write(Broken,BrokenBytes);
	TestFalse(TEXT("a scaled bone is refused"),AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error));
	Broken = Source;
	Broken.Bones[0].Name = FName(*FString::ChrN(400,TEXT('B')));
	AcCreaturePilotMeshBin::Write(Broken,BrokenBytes);
	TestFalse(TEXT("a bone name past its cap is refused"),AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error));
	// Both skeletons renamed alike, so only the authored-name rule refuses it.
	Broken = Source;
	Broken.Bones[0].Name = TEXT("Part00");
	Broken.Split.Render.Bones[0].Name = TEXT("Part00");
	AcCreaturePilotMeshBin::Write(Broken,BrokenBytes);
	TestFalse(TEXT("an authored bone named as a Local part is refused"),AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error));
	Broken = Source;
	Broken.BoundsBasis.ReferencePoses[0].AddToTranslation(FVector(1.0,0.0,0.0));
	AcCreaturePilotMeshBin::Write(Broken,BrokenBytes);
	TestFalse(TEXT("a bounds basis off the render bones is refused"),AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error));
	Broken = Source;
	Broken.Split.Render.Bones[0].Pose.AddToTranslation(FVector(1.0,0.0,0.0));
	Broken.BoundsBasis.ReferencePoses[0] = Broken.Split.Render.Bones[0].Pose;
	AcCreaturePilotMeshBin::Write(Broken,BrokenBytes);
	TestFalse(TEXT("a render skeleton resting off the authored one is refused"),AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error));
	// A coarser level reads on the render skeleton, and is refused on another one of the same size.
	FAcCreaturePilotBakedMesh Levelled = Source;
	Levelled.Split.Coarser.Add(Levelled.Split.Render);
	Levelled.Split.CapStarts.Add(Levelled.Split.Render.Vertices.Num());
	Levelled.Split.Lods.RadiusCm = 50.0;
	Levelled.Split.Lods.MinScreenSizes = {0.25};
	Levelled.Split.Coarser[0].Vertices[0].Position.X += 1.0f;
	AcCreaturePilotMeshBin::Write(Levelled,BrokenBytes);
	TestTrue(FString::Printf(TEXT("a coarser level on the render bones reads: %s"),*Error),
		AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error) && Back.Split.Coarser.Num() == 1);
	// ADR 0057 Far: a file read of the coarsest level alone gives it as Render, its own cap start and the whole LOD rule.
	const FString LevelledPath = FPaths::Combine(Root,TEXT("levelled.bin"));
	if (TestTrue(TEXT("levelled bin written"),FFileHelper::SaveArrayToFile(BrokenBytes,*LevelledPath)))
	{
		FAcCreaturePilotBakedMesh Whole;
		TestTrue(FString::Printf(TEXT("the whole file reads as the bytes do: %s"),*Error),
			AcCreaturePilotMeshBin::ReadFile(LevelledPath,false,Whole,Error) && Whole.Split.Coarser.Num() == 1 &&
			Whole.Split.Render.Vertices[0].Position == Levelled.Split.Render.Vertices[0].Position);
		FAcCreaturePilotBakedMesh Coarsest;
		if (TestTrue(FString::Printf(TEXT("its coarsest level reads alone: %s"),*Error),
			AcCreaturePilotMeshBin::ReadFile(LevelledPath,true,Coarsest,Error)))
		{
			TestTrue(TEXT("as Render, with no coarser level"),Coarsest.Split.Coarser.IsEmpty() &&
				Coarsest.Split.Render.Vertices[0].Position == Levelled.Split.Coarser[0].Vertices[0].Position);
			TestTrue(TEXT("its own cap start"),Coarsest.Split.CapStarts == TArray<int32>({Levelled.Split.CapStarts.Last()}));
			TestTrue(TEXT("and the whole LOD rule"),Coarsest.Split.Lods.MinScreenSizes.Num() == 1 && Coarsest.Split.Lods.RadiusCm == 50.0);
			TestTrue(TEXT("the skeleton and surface ride along"),Coarsest.Bones.Num() == Levelled.Bones.Num() &&
				Coarsest.Split.Render.Bones.Num() == Levelled.Split.Render.Bones.Num());
		}
	}
	Levelled.Split.Coarser[0].Bones[0].Name = TEXT("Other");
	AcCreaturePilotMeshBin::Write(Levelled,BrokenBytes);
	TestFalse(TEXT("a coarser level on other bones is refused"),AcCreaturePilotMeshBin::Read(BrokenBytes,Back,Error));

	// A baked payload reads its meshes from mesh.bin, and still does with mesh.json gone (a game build stages only the
	// bake); a mesh.bin this build cannot read, with no mesh.json to fall back to, refuses the payload.
	int64 Baked = 0;
	if (!TestTrue(FString::Printf(TEXT("payload baked: %s"),*Error),AcBakeCreaturePayloadMesh(Root,Baked,Error) && Baked > 0)) { return false; }
	FAcCreaturePilotPayloadRead Read;
	TestTrue(FString::Printf(TEXT("baked payload reads: %s"),*Error),AcCreaturePilotPayload::Read(Root,Read,Error) && Read.bBakedMesh);
	IFileManager::Get().Delete(*FPaths::Combine(Root,TEXT("mesh.json")));
	TestTrue(FString::Printf(TEXT("and without mesh.json: %s"),*Error),AcCreaturePilotPayload::Read(Root,Read,Error) && Read.bBakedMesh);
	TestTrue(TEXT("corrupt bake written"),FFileHelper::SaveArrayToFile(Foreign,*FPaths::Combine(Root,AcCreaturePilotMeshBin::FileName)));
	TestFalse(TEXT("a corrupt bake with no mesh.json refuses the payload"),AcCreaturePilotPayload::Read(Root,Read,Error));

	// A body and a head blended across the neck, in two Local parts: the split makes seam ghosts, which a baked payload
	// reads only under the bone groups they were cut for.
	const FString Seamed = FPaths::Combine(Root,TEXT("seamed"));
	auto Row = [](int32 X, int32 Z, int32 First, double FirstWeight)
	{
		return FString::Printf(TEXT("[%d,0,%d, 0,0,1, 1,0,0, 1, 0,0, %d,%d,0,0, %g,%g,0,0]"),X,Z,First,1 - First,FirstWeight,1.0 - FirstWeight);
	};
	const FString SeamedMesh = FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-pilot-1\",")
		TEXT("\"bones\":[[\"Body\",-1,0,0,100,0,0,0,1],[\"Head\",0,0,0,40,0,0,0,1]],\"vertices\":[%s,%s,%s,%s],\"indices\":[0,2,3,1,3,2]}"),
		*Row(0,90,0,1.0),*Row(0,150,1,1.0),*Row(-5,130,0,0.6),*Row(5,135,0,0.3));
	const auto WriteBones = [&Seamed](int32 BodyPart, int32 HeadPart)
	{
		return FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-bones-1\",")
			TEXT("\"local_parts\":2,\"bones\":{\"Body\":%d,\"Head\":%d}}"),BodyPart,HeadPart),*FPaths::Combine(Seamed,TEXT("bones.json")));
	};
	if (!TestTrue(TEXT("seamed fixture written"),WriteTinyCreaturePayload(Seamed) &&
		FFileHelper::SaveStringToFile(SeamedMesh,*FPaths::Combine(Seamed,TEXT("mesh.json"))) && WriteBones(0,1))) { return false; }
	if (!TestTrue(FString::Printf(TEXT("seamed payload baked: %s"),*Error),AcBakeCreaturePayloadMesh(Seamed,Baked,Error))) { return false; }
	TestTrue(FString::Printf(TEXT("its ghosts read under their groups: %s"),*Error),AcCreaturePilotPayload::Read(Seamed,Read,Error) &&
		Read.bBakedMesh && Read.Authored.Split.Ghosts.Num() > 0);
	// The rigid fit's surface facts come baked, as measured from the authored mesh under the bone map.
	FAcCreaturePilotBakedMesh SeamedSource;
	if (TestTrue(TEXT("seamed sources read"),AcCreaturePilotPayload::ReadMeshSource(Seamed,SeamedSource,Error)))
	{
		TestTrue(TEXT("baked rigid flags are the measured ones"),Read.Authored.Surface.Skinned == SeamedSource.Surface.Skinned &&
			Read.Authored.Surface.Blended == SeamedSource.Surface.Blended && Read.Authored.Surface.Skinned.Num() == 2);
		TestTrue(TEXT("a vertex weighs each bone"),Read.Authored.Surface.Skinned[0] && Read.Authored.Surface.Skinned[1]);
		TestTrue(TEXT("the head blends with the body's part"),Read.Authored.Surface.Blended[1]);
	}
	TestTrue(TEXT("bone groups swapped"),WriteBones(1,0));
	TestFalse(TEXT("and are refused under other groups"),AcCreaturePilotPayload::Read(Seamed,Read,Error));
	// A bones-2 keep_parts_attached payload never detaches a part, so ReadMeshSource draws it whole without seam
	// cuts, ghost bones, or stump-cap fans across hollow joints (such as a wide-open jaw/throat).
	const FString Attached = FPaths::Combine(Root,TEXT("attached"));
	const FString AttachedBones = TEXT("{\"format\":\"mattekar-authored-creature-bones-2\",\"local_parts\":2,\"bones\":{\"Body\":0,\"Head\":1},\"keep_parts_attached\":true}");
	if (TestTrue(TEXT("attached fixture written"),WriteTinyCreaturePayload(Attached) &&
		FFileHelper::SaveStringToFile(SeamedMesh,*FPaths::Combine(Attached,TEXT("mesh.json"))) &&
		FFileHelper::SaveStringToFile(AttachedBones,*FPaths::Combine(Attached,TEXT("bones.json")))))
	{
		FAcCreaturePilotBakedMesh AttachedSource;
		if (TestTrue(FString::Printf(TEXT("attached sources read: %s"),*Error),
			AcCreaturePilotPayload::ReadMeshSource(Attached,AttachedSource,Error)))
		{
			TestFalse(TEXT("keep_parts_attached skips seam splitting"),AttachedSource.Split.bSplit);
			TestTrue(TEXT("keep_parts_attached adds no seam ghosts"),AttachedSource.Split.Ghosts.IsEmpty());
			TestEqual(TEXT("keep_parts_attached adds no cap triangles"),AttachedSource.Split.Render.Indices.Num(),6);
			TestEqual(TEXT("keep_parts_attached cap start is vertex count"),AttachedSource.Split.CapStarts,
				TArray<int32>({AttachedSource.Split.Render.Vertices.Num()}));
		}
	}
	// A rigid payload with no seam ghosts still binds its bake only under the bone map it was measured with.
	const FString Unseamed = FPaths::Combine(Root,TEXT("unseamed"));
	const auto WriteRootPart = [&Unseamed](int32 Part)
	{
		return FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-bones-1\",")
			TEXT("\"local_parts\":2,\"bones\":{\"Root\":%d}}"),Part),*FPaths::Combine(Unseamed,TEXT("bones.json")));
	};
	if (TestTrue(TEXT("unseamed fixture written"),WriteTinyCreaturePayload(Unseamed) && WriteRootPart(0)) &&
		TestTrue(FString::Printf(TEXT("unseamed payload baked: %s"),*Error),AcBakeCreaturePayloadMesh(Unseamed,Baked,Error)))
	{
		TestTrue(TEXT("it reads under its bone map"),AcCreaturePilotPayload::Read(Unseamed,Read,Error) && Read.Authored.Split.Ghosts.IsEmpty() &&
			Read.Authored.Surface.PartOfBone == TArray<int32>({0}));
		TestTrue(TEXT("bone map changed"),WriteRootPart(1));
		TestFalse(TEXT("and is refused under another"),AcCreaturePilotPayload::Read(Unseamed,Read,Error));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotBakedMapsTest,
	"AcBridge.CreaturePilot.BakedMaps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** Writes base-color.dds: a 4x4 image with its 2x2 and 1x1 mips, in Format. */
static bool WriteBaseColorDds(const FString& Directory, UE::DDS::EDXGIFormat Format)
{
	const TUniquePtr<UE::DDS::FDDSFile> Dds(UE::DDS::FDDSFile::CreateEmpty2D(4, 4, 3, Format, UE::DDS::FDDSFile::CREATE_FLAG_NONE));
	if (!Dds) { return false; }
	// Mips that differ, so the map is not one the loader reduces to a single block (#9608).
	for (uint32 Mip = 0; Mip < Dds->MipCount; ++Mip) { Dds->Mips[Mip].Data[0] = static_cast<uint8>(Mip); }
	TArray64<uint8> Bytes;
	return Dds->WriteDDS(Bytes, UE::DDS::EDDSFormatVersion::D3D10) == UE::DDS::EDDSError::OK &&
		FFileHelper::SaveArrayToFile(Bytes, *FPaths::Combine(Directory, TEXT("base-color.dds")));
}

// #4394: a baked map uploads as its block-compressed DDS with the whole mip chain, in place of the
// PNG's single uncompressed mip; a DDS in a format the payload never bakes is refused, not drawn.
bool FAcCreaturePilotBakedMapsTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(AcTestScratch::Dir(),TEXT("CreatureBakedMaps"),FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root,false,true); };
	if (!TestTrue(TEXT("fixture written"),WriteTinyCreaturePayload(Root) &&
		WriteBaseColorDds(Root, UE::DDS::EDXGIFormat::BC7_UNORM_SRGB))) { return false; }
	FString Error;
	const TSharedPtr<const FAcCreaturePilotAuthored> Baked = FAcCreaturePilotPayloadLoads::Load(Root,Error);
	if (!TestTrue(FString::Printf(TEXT("baked payload loads: %s"),*Error),Baked.IsValid())) { return false; }
	const UMaterialInterface* Material = Baked->SkeletalMesh->GetMaterials()[0].MaterialInterface;
	UTexture* BaseColor = nullptr;
	const UTexture2D* Texture = Material && Material->GetTextureParameterValue(TEXT("BaseColor"), BaseColor) ?
		Cast<UTexture2D>(BaseColor) : nullptr;
	if (TestNotNull(TEXT("base colour bound"), Texture))
	{
		TestEqual(TEXT("uploaded block-compressed"), Texture->GetPixelFormat(), PF_BC7);
		TestTrue(TEXT("colour stays sRGB"), Texture->SRGB);
		TestEqual(TEXT("with its whole mip chain"), Texture->GetNumMips(), 3);
		// #4776: the upload takes the mips; the map costs video memory alone. The null RHI (-nullrhi) creates no
		// texture, so it keeps them.
		bool bAnyMipInRam = false;
		for (const FTexture2DMipMap& Mip : Texture->GetPlatformData()->Mips)
		{
			bAnyMipInRam |= Mip.BulkData.IsBulkDataLoaded();
		}
		TestFalse(TEXT("and no copy left in RAM"), bAnyMipInRam && FApp::CanEverRender());
	}
	// #4807: a map that ships only as a PNG (a garment audition) uploads its pixels once and leaves no copy in RAM.
	const FString PngOnly = FPaths::Combine(Root, TEXT("png-only"));
	FImage Patterned(4, 4, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	for (FColor& Pixel : Patterned.AsBGRA8()) { Pixel = FColor(10, 20, 30, 255); }
	if (TestTrue(TEXT("PNG-only fixture written"), WriteTinyCreaturePayload(PngOnly) &&
		FImageUtils::SaveImageByExtension(*FPaths::Combine(PngOnly, TEXT("base-color.png")), Patterned)))
	{
		const UMaterialInstanceDynamic* PngMaterial = AcLoadCreaturePilotMaterial(PngOnly, Error);
		UTexture* PngColor = nullptr;
		const UTexture2D* PngTexture = PngMaterial && PngMaterial->GetTextureParameterValue(TEXT("BaseColor"), PngColor) ?
			Cast<UTexture2D>(PngColor) : nullptr;
		if (TestNotNull(FString::Printf(TEXT("PNG base colour bound: %s"), *Error), PngTexture))
		{
			TestTrue(TEXT("the PNG colour stays sRGB"), PngTexture->SRGB);
			// The resource takes and discards the mip as it is constructed in UpdateResource; the flush makes the
			// order explicit and lets the readback below see the initialized texture.
			FlushRenderingCommands();
			if (!FApp::CanEverRender())
			{
				AddInfo(TEXT("No renderer: the PNG upload's memory and readback checks are skipped"));
			}
			else
			{
				bool bPngMipInRam = false;
				for (const FTexture2DMipMap& Mip : PngTexture->GetPlatformData()->Mips)
				{
					bPngMipInRam |= Mip.BulkData.IsBulkDataLoaded();
				}
				TestFalse(TEXT("the PNG leaves no copy in RAM"), bPngMipInRam);
				TArray<FColor> Uploaded;
				if (const FTextureResource* Resource = PngTexture->GetResource())
				{
					ENQUEUE_RENDER_COMMAND(AcReadPngMap)([Resource, &Uploaded](FRHICommandListImmediate& RHICmdList)
					{
						RHICmdList.ReadSurfaceData(Resource->GetTexture2DRHI(), FIntRect(0, 0, 4, 4), Uploaded, FReadSurfaceDataFlags());
					});
					FlushRenderingCommands();
				}
				TestTrue(TEXT("and the video memory copy holds its pixels"),
					Uploaded.Num() == 16 && Uploaded[0] == FColor(10, 20, 30, 255) && Uploaded[15] == FColor(10, 20, 30, 255));
			}
		}
	}
	// ADR 0057 Far maps: a read capped at an edge starts at the largest mip within it, those bytes exactly.
	{
		const TUniquePtr<UE::DDS::FDDSFile> Dds(UE::DDS::FDDSFile::CreateEmpty2D(8, 8, 4, UE::DDS::EDXGIFormat::BC7_UNORM_SRGB,
			UE::DDS::FDDSFile::CREATE_FLAG_NONE));
		TArray64<uint8> Bytes;
		if (TestTrue(TEXT("patterned DDS"), Dds.IsValid()))
		{
			for (uint32 Mip = 0; Mip < Dds->MipCount; ++Mip)
			{
				for (int64 Byte = 0; Byte < Dds->Mips[Mip].DataSize; ++Byte) { Dds->Mips[Mip].Data[Byte] = static_cast<uint8>(Mip * 37 + Byte); }
			}
			TestTrue(TEXT("patterned DDS written"), Dds->WriteDDS(Bytes, UE::DDS::EDDSFormatVersion::D3D10) == UE::DDS::EDDSError::OK &&
				FFileHelper::SaveArrayToFile(Bytes, *FPaths::Combine(Root, TEXT("base-color.dds"))));
			FAcCreaturePilotMaterialMaps Full, Far;
			if (TestTrue(FString::Printf(TEXT("full maps read: %s"), *Error), AcReadCreaturePilotMaterialMaps(Root, Full, Error)) &&
				TestTrue(FString::Printf(TEXT("far maps read: %s"), *Error), AcReadCreaturePilotMaterialMaps(Root, Far, Error, 2)))
			{
				const FAcCreaturePilotMaterialMaps::FMipChain& Chain = Far.Maps[0].Dds;
				TestEqual(TEXT("the full read keeps every mip"), Full.Maps[0].Dds.Mips.Num(), 4);
				TestTrue(TEXT("a capped read starts at the 2x2 mip"), Chain.Mips.Num() == 2 && Chain.Mips[0].Width == 2 &&
					Chain.Mips[0].Height == 2 && Chain.Format == PF_BC7 && Chain.bSRGB);
				bool bSame = Chain.Mips.Num() == 2;
				for (int32 Mip = 0; bSame && Mip < 2; ++Mip)
				{
					const UE::DDS::FDDSMip& Source = Dds->Mips[Mip + 2];
					bSame = Chain.Mips[Mip].Size == Source.DataSize &&
						FMemory::Memcmp(Chain.Bytes.GetData() + Chain.Mips[Mip].Offset, Source.Data, Source.DataSize) == 0;
				}
				TestTrue(TEXT("with those mips' bytes"), bSame);
				// #9362: a worker puts the map in the form its texture uploads from, the same bytes, and frees the read.
				FString PrepareError;
				const bool bPrepared = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Full, &PrepareError]()
				{
					return AcPrepareCreaturePilotMaterialMaps(Full, PrepareError);
				}).GetResult();
				if (TestTrue(FString::Printf(TEXT("the maps prepare on a worker: %s"), *PrepareError), bPrepared && Full.Maps[0].Texture))
				{
					FTexturePlatformData& Prepared = *Full.Maps[0].Texture;
					bool bSameTexture = Prepared.SizeX == 8 && Prepared.SizeY == 8 && Prepared.PixelFormat == PF_BC7 &&
						Prepared.Mips.Num() == 4 && Full.Maps[0].bSRGB && !Full.Maps[0].Dds.IsSet();
					for (int32 Mip = 0; bSameTexture && Mip < 4; ++Mip)
					{
						const UE::DDS::FDDSMip& Source = Dds->Mips[Mip];
						FByteBulkData& Bulk = Prepared.Mips[Mip].BulkData;
						bSameTexture = Bulk.GetBulkDataSize() == Source.DataSize &&
							FMemory::Memcmp(Bulk.LockReadOnly(), Source.Data, Source.DataSize) == 0;
						Bulk.Unlock();
					}
					TestTrue(TEXT("with every mip's bytes"), bSameTexture);
				}
			}
		}
		TestTrue(TEXT("base colour restored"), WriteBaseColorDds(Root, UE::DDS::EDXGIFormat::BC7_UNORM_SRGB));
	}
	if (!TestTrue(TEXT("foreign DDS written"), WriteBaseColorDds(Root, UE::DDS::EDXGIFormat::R8G8B8A8_UNORM))) { return false; }
	Error.Reset();
	TestFalse(TEXT("a format the bake never writes is refused"), FAcCreaturePilotPayloadLoads::Load(Root,Error).IsValid());
	TestTrue(TEXT("the refusal names the file"), Error.Contains(TEXT("base-color.dds")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotFlatMapsTest,
	"AcBridge.CreaturePilot.FlatMaps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #9608: a map of one block throughout loads as that block alone, so every sample still decodes the same bytes; a map
// that differs in any block of any mip, or within its block, loads whole.
bool FAcCreaturePilotFlatMapsTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(AcTestScratch::Dir(), TEXT("CreatureFlatMaps"), FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	if (!TestTrue(TEXT("fixture written"), WriteTinyCreaturePayload(Root))) { return false; }
	using EFormat = UE::DDS::EDXGIFormat;
	// The two blocks the shipped payloads' flat maps repeat: a normal of 128, 127, 255 and a metallic of 0.
	const TArray<uint8> Normal = {0x20,0xC0,0x1F,0xF0,0xF7,0xFF,0xFF,0x03,0xAC,0xAA,0xAA,0xAA,0,0,0,0};
	const TArray<uint8> Metallic = {0,1,0,0,0,0,0,0};
	// Endpoints 100 and 101 with one selector apart: equal in 8 bits, not to the GPU.
	const TArray<uint8> NearlyFlat = {101,100,0x02,0,0,0,0,0};
	const auto Read = [this, &Root](EFormat Format, const TArray<uint8>& Block, bool bChangeLastMip,
		FAcCreaturePilotMaterialMaps& OutMaps)
	{
		const TUniquePtr<UE::DDS::FDDSFile> Dds(UE::DDS::FDDSFile::CreateEmpty2D(16, 16, 5, Format,
			UE::DDS::FDDSFile::CREATE_FLAG_NONE));
		if (!Dds) { return false; }
		for (uint32 Mip = 0; Mip < Dds->MipCount; ++Mip)
		{
			for (int64 Byte = 0; Byte < Dds->Mips[Mip].DataSize; ++Byte) { Dds->Mips[Mip].Data[Byte] = Block[Byte % Block.Num()]; }
		}
		if (bChangeLastMip) { Dds->Mips[4].Data[1] ^= 1; }
		TArray64<uint8> Bytes;
		FString Error;
		return Dds->WriteDDS(Bytes, UE::DDS::EDDSFormatVersion::D3D10) == UE::DDS::EDDSError::OK &&
			FFileHelper::SaveArrayToFile(Bytes, *FPaths::Combine(Root, TEXT("base-color.dds"))) &&
			AcReadCreaturePilotMaterialMaps(Root, OutMaps, Error);
	};
	struct FCase { const TCHAR* Name; EFormat Format; const TArray<uint8>& Block; bool bFlat; };
	for (const FCase& Case : {FCase{TEXT("linear BC7"), EFormat::BC7_UNORM, Normal, true},
		FCase{TEXT("sRGB BC7"), EFormat::BC7_UNORM_SRGB, Normal, true}, FCase{TEXT("BC4"), EFormat::BC4_UNORM, Metallic, true},
		FCase{TEXT("nearly flat BC4"), EFormat::BC4_UNORM, NearlyFlat, false}})
	{
		FAcCreaturePilotMaterialMaps Maps, Changed;
		if (!TestTrue(FString::Printf(TEXT("%s reads"), Case.Name), Read(Case.Format, Case.Block, false, Maps) &&
			Read(Case.Format, Case.Block, true, Changed))) { continue; }
		const FAcCreaturePilotMaterialMaps::FMipChain& Chain = Maps.Maps[0].Dds;
		TestEqual(FString::Printf(TEXT("%s keeps its mips only when not flat"), Case.Name), Chain.Mips.Num(), Case.bFlat ? 1 : 5);
		TestEqual(FString::Printf(TEXT("%s keeps its color space"), Case.Name), Chain.bSRGB, Case.Format == EFormat::BC7_UNORM_SRGB);
		if (Case.bFlat)
		{
			TestTrue(FString::Printf(TEXT("%s is its own block, 4x4"), Case.Name), Chain.Mips[0].Width == 4 &&
				Chain.Mips[0].Height == 4 && Chain.Bytes.Num() == Case.Block.Num() &&
				FMemory::Memcmp(Chain.Bytes.GetData(), Case.Block.GetData(), Case.Block.Num()) == 0);
		}
		TestEqual(FString::Printf(TEXT("%s with another smallest mip is whole"), Case.Name), Changed.Maps[0].Dds.Mips.Num(), 5);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotBakedMapPixelsTest,
	"AcBridge.CreaturePilot.BakedMapPixels", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** Writes Path: one 4x4 mip that is the single Block, in Format. */
static bool WriteOneBlockDds(const FString& Path, UE::DDS::EDXGIFormat Format, TConstArrayView<uint8> Block)
{
	const TUniquePtr<UE::DDS::FDDSFile> Dds(UE::DDS::FDDSFile::CreateEmpty2D(4, 4, 1, Format, UE::DDS::FDDSFile::CREATE_FLAG_NONE));
	if (!Dds || Dds->Mips[0].DataSize != Block.Num()) { return false; }
	FMemory::Memcpy(Dds->Mips[0].Data, Block.GetData(), Block.Num());
	TArray64<uint8> Bytes;
	return Dds->WriteDDS(Bytes, UE::DDS::EDDSFormatVersion::D3D10) == UE::DDS::EDDSError::OK &&
		FFileHelper::SaveArrayToFile(Bytes, *Path);
}

// #4394: a game build ships an item's maps as .dds alone, so recolour reads their pixels by decoding mip 0 on
// the CPU: BC7 in RGBA order, BC4's single channel as grey (what the PNG stored), with the map's own gamma.
bool FAcCreaturePilotBakedMapPixelsTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(AcTestScratch::Dir(),TEXT("BakedMapPixels"),FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root,false,true); };
	// BC7 mode 6, one colour: red and alpha endpoints 0x7F, green and blue 0, both p-bits set -> (255, 1, 1, 255).
	const uint8 Bc7[] = {0xC0,0xFF,0x1F,0x00,0x00,0x00,0xFE,0xFF,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00};
	// BC4 with both endpoints 200 and every index 0 -> 200.
	const uint8 Bc4[] = {200,200,0,0,0,0,0,0};
	if (!TestTrue(TEXT("fixture written"),
		WriteOneBlockDds(FPaths::Combine(Root,TEXT("base-color.dds")),UE::DDS::EDXGIFormat::BC7_UNORM_SRGB,Bc7) &&
		WriteOneBlockDds(FPaths::Combine(Root,TEXT("roughness.dds")),UE::DDS::EDXGIFormat::BC4_UNORM,Bc4))) { return false; }
	FImage Color;
	if (TestTrue(TEXT("BC7 base colour decodes"),AcLoadPayloadMapPixels(Root,TEXT("base-color.png"),Color)))
	{
		TestEqual(TEXT("at the map's size"),Color.SizeX,4);
		TestTrue(TEXT("as sRGB"),Color.GammaSpace == EGammaSpace::sRGB);
		TestEqual(TEXT("channels in order"),Color.AsBGRA8()[15],FColor(255,1,1,255));
	}
	FImage Roughness;
	if (TestTrue(TEXT("BC4 roughness decodes"),AcLoadPayloadMapPixels(Root,TEXT("roughness.png"),Roughness)))
	{
		TestTrue(TEXT("as linear"),Roughness.GammaSpace == EGammaSpace::Linear);
		TestEqual(TEXT("its channel as grey"),Roughness.AsBGRA8()[5],FColor(200,200,200,255));
	}
	// The PNG wins where it ships (the editor): its pixels are the authored ones.
	FImage Png(4,4,ERawImageFormat::BGRA8,EGammaSpace::sRGB);
	for (FColor& Pixel : Png.AsBGRA8()) { Pixel = FColor(10,20,30,255); }
	FImage FromPng;
	TestTrue(TEXT("PNG written"),FImageUtils::SaveImageByExtension(*FPaths::Combine(Root,TEXT("base-color.png")),Png));
	if (TestTrue(TEXT("PNG loads"),AcLoadPayloadMapPixels(Root,TEXT("base-color.png"),FromPng)))
	{
		FromPng.ChangeFormat(ERawImageFormat::BGRA8,EGammaSpace::sRGB);
		TestEqual(TEXT("the PNG's pixels"),FromPng.AsBGRA8()[0],FColor(10,20,30,255));
	}
	FImage Missing;
	TestFalse(TEXT("a map with neither file is refused"),AcLoadPayloadMapPixels(Root,TEXT("metallic.png"),Missing));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotFxSurfaceSpecularPbrTest,
	"AcBridge.CreaturePilot.FxSurfaceSpecularRequiresPbr", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreaturePilotFxSurfaceSpecularPbrTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(AcTestScratch::Dir(),TEXT("CreatureFxSpecular"),FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root,false,true); };
	if (!TestTrue(TEXT("fixture written"),WriteTinyCreaturePayload(Root))) { return false; }
	const FString FxJson = TEXT("{\"format\":\"mattekar-authored-creature-fx-6\",\"surface_specular\":0.5}");
	if (!TestTrue(TEXT("fx.json written"),FFileHelper::SaveStringToFile(FxJson,*FPaths::Combine(Root,TEXT("fx.json"))))) { return false; }
	FAcCreaturePilotPayloadRead Read;
	FString Error;
	TestFalse(TEXT("positive surface_specular without PBR maps is refused"),AcCreaturePilotPayload::Read(Root,Read,Error));
	TestTrue(TEXT("the refusal names surface_specular"),Error.Contains(TEXT("surface_specular")));
	FImage LinearMap(4,4,ERawImageFormat::BGRA8,EGammaSpace::Linear);
	for (const TCHAR* Name : {TEXT("normal.png"),TEXT("roughness.png"),TEXT("metallic.png")})
	{
		if (!TestTrue(FString::Printf(TEXT("%s written"),Name),
			FImageUtils::SaveImageByExtension(*FPaths::Combine(Root,Name),LinearMap))) { return false; }
	}
	Error.Reset();
	const bool bReadWithPbr = AcCreaturePilotPayload::Read(Root,Read,Error);
	TestTrue(FString::Printf(TEXT("positive surface_specular reads with PBR maps: %s"),*Error),
		bReadWithPbr && Read.Maps.bPbr && FMath::IsNearlyEqual(Read.SurfaceSpecular,0.5f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotAoMapTest,
	"AcBridge.CreaturePilot.AoMap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #8962: ao.png, the baked occlusion, reads as the PBR master's AoMap; a base-colour-only payload ignores it.
bool FAcCreaturePilotAoMapTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(AcTestScratch::Dir(),TEXT("CreatureAoMap"),FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root,false,true); };
	if (!TestTrue(TEXT("fixture written"),WriteTinyCreaturePayload(Root))) { return false; }
	FImage LinearMap(4,4,ERawImageFormat::BGRA8,EGammaSpace::Linear);
	if (!TestTrue(TEXT("ao.png written"),FImageUtils::SaveImageByExtension(*FPaths::Combine(Root,TEXT("ao.png")),LinearMap))) { return false; }
	const auto HasAoMap = [](const FAcCreaturePilotMaterialMaps& Maps)
	{
		return Maps.Maps.ContainsByPredicate([](const FAcCreaturePilotMaterialMaps::FMap& Map) { return Map.Parameter == TEXT("AoMap"); });
	};
	FAcCreaturePilotMaterialMaps Maps;
	FString Error;
	TestTrue(FString::Printf(TEXT("base colour with ao.png reads: %s"),*Error),AcReadCreaturePilotMaterialMaps(Root,Maps,Error));
	TestFalse(TEXT("without the PBR maps ao.png is not read"),Maps.bPbr || HasAoMap(Maps));
	for (const TCHAR* Name : {TEXT("normal.png"),TEXT("roughness.png"),TEXT("metallic.png")})
	{
		if (!TestTrue(FString::Printf(TEXT("%s written"),Name),
			FImageUtils::SaveImageByExtension(*FPaths::Combine(Root,Name),LinearMap))) { return false; }
	}
	TestTrue(FString::Printf(TEXT("PBR maps with ao.png read: %s"),*Error),AcReadCreaturePilotMaterialMaps(Root,Maps,Error));
	TestTrue(TEXT("ao.png reads as AoMap"),Maps.bPbr && HasAoMap(Maps));
	return true;
}
#endif
