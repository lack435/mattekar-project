#include "AcRuntimeAnimCodecProof.h"

#include "AcBridgeLog.h"
#include "AcRuntimeAnimCodec.h"
#include "AcRuntimeAnimSequence.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeRigidAnimation.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcRuntimeStaticMesh.h"
#include "Animation/AnimSequenceDecompressionContext.h"
#include "Animation/AnimTypes.h"
#include "Animation/Skeleton.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "UObject/Package.h"

// ADR 0004/0033 feasibility probe. Answers one question: can a bone compression codec whose
// compressed data we produced ourselves be allocated, bound, and decoded in a base-only
// build, with no editor and no cook step? That is the load-bearing unknown for moving
// character content off the cook-to-pak path, because UAnimSequence's authoring side
// (IAnimationDataModel) is WITH_EDITORONLY_DATA and its compression runs in the editor.
//
// What this does NOT cover: USkeleton and UAnimSequence assembly, which need a USkinnedAsset
// (MergeAllBonesToBoneTree / RecreateBoneTree both take one), and so are blocked behind
// runtime skeletal mesh construction rather than behind anything proved here.

namespace
{
	constexpr int32 ProofTrackCount = 3;
	constexpr int32 ProofKeyCount = 5;
	constexpr float ProofTolerance = 0.001f;

	/** Deterministic synthetic pose: distinct per track and per key, and cheap to predict. */
	FTransform3f ExpectedSample(int32 KeyIndex, int32 TrackIndex)
	{
		const float Angle = static_cast<float>(KeyIndex) * 15.0f + static_cast<float>(TrackIndex) * 5.0f;
		return FTransform3f(
			FQuat4f(FVector3f(0.0f, 0.0f, 1.0f), FMath::DegreesToRadians(Angle)),
			FVector3f(static_cast<float>(TrackIndex) * 10.0f, static_cast<float>(KeyIndex), 0.0f),
			FVector3f(1.0f));
	}

	/** Two bones, one quad rigidly bound to each: the smallest mesh that exercises skinning. */
	void BuildProofMesh(FAcRuntimeSkeletalMeshData& OutData)
	{
		OutData.Bones.Add({TEXT("Root"), INDEX_NONE, FTransform::Identity});
		OutData.Bones.Add({TEXT("Child"), 0, FTransform(FVector(0.0, 0.0, 50.0))});

		for (int32 BoneIndex = 0; BoneIndex < 2; ++BoneIndex)
		{
			const float BaseZ = static_cast<float>(BoneIndex) * 50.0f;
			const int32 BaseVertex = OutData.Vertices.Num();
			for (int32 Corner = 0; Corner < 4; ++Corner)
			{
				FAcRuntimeSkinnedVertex Vertex;
				Vertex.Position = FVector3f(
					(Corner == 1 || Corner == 2) ? 25.0f : -25.0f,
					0.0f,
					BaseZ + ((Corner >= 2) ? 25.0f : -25.0f));
				Vertex.TangentX = FVector3f(1.0f, 0.0f, 0.0f);
				Vertex.TangentZ = FVector3f(0.0f, -1.0f, 0.0f);
				Vertex.UV = FVector2f(
					(Corner == 1 || Corner == 2) ? 1.0f : 0.0f, (Corner >= 2) ? 1.0f : 0.0f);
				Vertex.BoneIndex = static_cast<uint16>(BoneIndex);
				OutData.Vertices.Add(Vertex);
			}
			const uint32 Base = static_cast<uint32>(BaseVertex);
			OutData.Indices.Append({Base, Base + 1, Base + 2, Base, Base + 2, Base + 3});
		}
	}

	void BuildSampleStream(TArray<uint8>& OutBytes);

	/** Assembles a UAnimSequence on the runtime skeleton and samples it back. */
	void RunAnimSequenceProof(USkeleton* Skeleton)
	{
		// The engine's uncooked extraction path reads platform data, not the runtime-built
		// CompressedData (GetCompressedData_Internal), so in the editor a runtime sequence
		// samples back as identity. Skip explicitly there rather than run a comparison that
		// could pass on a silently-identity pose; this proof is meaningful only in a
		// game/packaged target where the compressed path is authoritative.
		if (GIsEditor)
		{
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("AC_RUNTIME_ANIM_SEQUENCE_PROOF SKIP reason=editor_extracts_identity ")
				TEXT("is_editor=1"));
			return;
		}
		UAcRuntimeAnimCodec* Codec = NewObject<UAcRuntimeAnimCodec>(GetTransientPackage());
		TArray<uint8> SampleStream;
		BuildSampleStream(SampleStream);

		UAcRuntimeAnimSequence* Sequence = UAcRuntimeAnimSequence::CreateRuntime();
		FString Error;
		const FFrameRate FrameRate(ProofKeyCount - 1, 1);
		if (!Sequence->BuildRuntime(
				Skeleton, Codec, MoveTemp(SampleStream), ProofTrackCount, ProofKeyCount,
				FrameRate, 1.0, Error))
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("AC_RUNTIME_ANIM_SEQUENCE_PROOF FAIL reason=build error=%s"), *Error);
			return;
		}

		// Sampling through the sequence rather than the codec is the point: this is the
		// engine's own extraction path, the one AcLocomotionAnimInstance drives.
		// Rotation is checked as well as translation. An earlier revision compared only
		// translation and reported PASS while rotation came back identity, which is
		// exactly the defect this is meant to catch.
		float WorstTranslation = 0.0f;
		float WorstRotation = 0.0f;
		int32 CheckedBones = 0;
		for (int32 KeyIndex = 0; KeyIndex < ProofKeyCount; ++KeyIndex)
		{
			const double Time = FrameRate.AsSeconds(FFrameTime(KeyIndex));
			for (int32 TrackIndex = 0; TrackIndex < ProofTrackCount; ++TrackIndex)
			{
				// Explicit identity so a no-op extraction is compared as identity, never as
				// stack garbage.
				FTransform Atom = FTransform::Identity;
				Sequence->GetBoneTransform(
					Atom, FSkeletonPoseBoneIndex(TrackIndex),
					FAnimExtractContext(Time), /*bUseRawData*/ false);
				const FTransform Expected(ExpectedSample(KeyIndex, TrackIndex));
				WorstTranslation = FMath::Max(WorstTranslation, static_cast<float>(
					FVector::Distance(Atom.GetTranslation(), Expected.GetTranslation())));
				WorstRotation = FMath::Max(WorstRotation, static_cast<float>(
					Atom.GetRotation().AngularDistance(Expected.GetRotation())));
				++CheckedBones;
			}
		}

		const bool bPassed = WorstTranslation <= ProofTolerance
			&& WorstRotation <= ProofTolerance
			&& Sequence->GetNumberOfSampledKeys() == ProofKeyCount
			&& Sequence->IsCompressedDataValid()
			&& CheckedBones == ProofTrackCount * ProofKeyCount;

		UE_LOG(LogAcRuntimeContent, Display,
			TEXT("AC_RUNTIME_ANIM_SEQUENCE_PROOF %s bones=%d keys=%d play_length=%.3f ")
			TEXT("compressed_valid=%d worst_translation=%.6f worst_rotation=%.6f"),
			bPassed ? TEXT("PASS") : TEXT("FAIL"), CheckedBones,
			Sequence->GetNumberOfSampledKeys(), Sequence->GetPlayLength(),
			Sequence->IsCompressedDataValid() ? 1 : 0, WorstTranslation, WorstRotation);
	}

	void RunSkeletalMeshProof()
	{
		FAcRuntimeSkeletalMeshData MeshData;
		BuildProofMesh(MeshData);

		USkeleton* Skeleton = nullptr;
		FString Error;
		USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(MeshData, Skeleton, Error);
		if (Mesh == nullptr || Skeleton == nullptr)
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("AC_RUNTIME_SKELETAL_MESH_PROOF FAIL reason=build error=%s"), *Error);
			return;
		}

		const FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
		const bool bHasLod = RenderData != nullptr && RenderData->LODRenderData.Num() == 1;
		const int32 VertexCount =
			bHasLod ? RenderData->LODRenderData[0].GetNumVertices() : 0;
		const int32 SectionCount =
			bHasLod ? RenderData->LODRenderData[0].RenderSections.Num() : 0;
		const int32 IndexCount = bHasLod
			? RenderData->LODRenderData[0].MultiSizeIndexContainer.GetIndexBuffer()->Num()
			: 0;
		const int32 BoneTreeCount = Skeleton->GetReferenceSkeleton().GetNum();

		const bool bEditorData =
#if WITH_EDITORONLY_DATA
			true;
#else
			false;
#endif

		const bool bPassed = bHasLod && VertexCount == MeshData.Vertices.Num()
			&& IndexCount == MeshData.Indices.Num() && SectionCount == 1
			&& BoneTreeCount == MeshData.Bones.Num()
			&& RenderData->IsInitialized();

		UE_LOG(LogAcRuntimeContent, Display,
			TEXT("AC_RUNTIME_SKELETAL_MESH_PROOF %s vertices=%d indices=%d sections=%d ")
			TEXT("bones=%d initialized=%d is_editor=%d is_commandlet=%d has_editor_data=%d"),
			bPassed ? TEXT("PASS") : TEXT("FAIL"), VertexCount, IndexCount, SectionCount,
			BoneTreeCount, RenderData != nullptr && RenderData->IsInitialized() ? 1 : 0,
			GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0, bEditorData ? 1 : 0);

		RunAnimSequenceProof(Skeleton);
	}

	void BuildSampleStream(TArray<uint8>& OutBytes)
	{
		OutBytes.SetNumUninitialized(
			static_cast<int32>(FAcRuntimeCompressedAnimData::ExpectedByteCount(
				ProofTrackCount, ProofKeyCount)));
		int64 Offset = 0;
		for (int32 KeyIndex = 0; KeyIndex < ProofKeyCount; ++KeyIndex)
		{
			for (int32 TrackIndex = 0; TrackIndex < ProofTrackCount; ++TrackIndex)
			{
				const FTransform3f Sample = ExpectedSample(KeyIndex, TrackIndex);
				FMemory::Memcpy(OutBytes.GetData() + Offset, &Sample, sizeof(FTransform3f));
				Offset += sizeof(FTransform3f);
			}
		}
	}
}

namespace
{
	FTSTicker::FDelegateHandle GPlaybackTicker;

	/**
	 * Loads a real Setup exported by datpipe's export-runtime-rigid-animation and maps it
	 * onto the runtime path. AC rigs are rigid part hierarchies, so each part becomes one
	 * bone and its geometry binds to that bone with a single influence.
	 *
	 * Part geometry is baked into component space by the part's bind transform, because UE
	 * skinning stores vertices in the bind pose and applies BoneTransform * InvRefBase. A
	 * synthetic root is prepended since FReferenceSkeleton wants one root, which also makes
	 * every part's local bone transform equal to its absolute pose.
	 */
	bool LoadRealSetup(
		const FString& ArchivePath, uint32 SetupId, uint32 MotionKey,
		FAcRuntimeSkeletalMeshData& OutMesh, TArray<uint8>& OutStream, int32& OutTrackCount,
		int32& OutKeyCount, float& OutDuration, FString& OutError,
		FAcRuntimeRigidAnimationData* OutAnimation = nullptr)
	{
		TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
			FAcRuntimeContentArchive::Load(ArchivePath, OutError);
		if (!Archive)
		{
			return false;
		}
		FAcRuntimeSkeletalAssembly Assembly;
		if (AcRuntimeSkeletalAssembly::Assemble(*Archive, SetupId, MotionKey, Assembly, OutError)
			!= EAcSkeletalAssembleResult::Success)
		{
			return false;
		}
		OutMesh = MoveTemp(Assembly.MeshData);
		OutStream = MoveTemp(Assembly.PoseStream);
		OutTrackCount = Assembly.TrackCount;
		OutKeyCount = Assembly.KeyCount;
		OutDuration = Assembly.Duration;
		if (OutAnimation != nullptr)
		{
			*OutAnimation = MoveTemp(Assembly.Animation);
		}
		return true;
	}

	/** Monotonic ramp: 0 to 60 degrees about X over the clip, on the child bone only. */
	void BuildPlaybackStream(TArray<uint8>& OutBytes, int32 KeyCount)
	{
		OutBytes.SetNumUninitialized(static_cast<int32>(
			FAcRuntimeCompressedAnimData::ExpectedByteCount(2, KeyCount)));
		int64 Offset = 0;
		for (int32 KeyIndex = 0; KeyIndex < KeyCount; ++KeyIndex)
		{
			const float Alpha = static_cast<float>(KeyIndex) / static_cast<float>(KeyCount - 1);
			const FTransform3f Samples[2] = {
				FTransform3f::Identity,
				FTransform3f(
					FQuat4f(FVector3f(1.0f, 0.0f, 0.0f),
						FMath::DegreesToRadians(Alpha * 60.0f)),
					FVector3f(0.0f, 0.0f, 50.0f), FVector3f(1.0f))};
			for (const FTransform3f& Sample : Samples)
			{
				FMemory::Memcpy(OutBytes.GetData() + Offset, &Sample, sizeof(FTransform3f));
				Offset += sizeof(FTransform3f);
			}
		}
	}

	/**
	 * Ticks a real USkeletalMeshComponent playing a runtime sequence and samples the
	 * evolving pose. This is the step the editor cannot do: UAnimSequence reads its
	 * compressed data from platform data for an uncooked package, so the pose is always
	 * identity there regardless of what BuildRuntime wrote.
	 */
	void RunPlaybackProof()
	{
		constexpr int32 KeyCount = 9;
		FAcRuntimeSkeletalMeshData MeshData;
		BuildProofMesh(MeshData);

		USkeleton* Skeleton = nullptr;
		FString Error;
		USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(MeshData, Skeleton, Error);
		if (Mesh == nullptr)
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("AC_RUNTIME_ANIM_PLAYBACK_PROOF FAIL reason=mesh error=%s"), *Error);
			return;
		}

		TArray<uint8> Stream;
		BuildPlaybackStream(Stream, KeyCount);
		UAcRuntimeAnimSequence* Sequence = UAcRuntimeAnimSequence::CreateRuntime();
		UAcRuntimeAnimCodec* Codec = NewObject<UAcRuntimeAnimCodec>(GetTransientPackage());
		if (!Sequence->BuildRuntime(
				Skeleton, Codec, MoveTemp(Stream), 2, KeyCount,
				FFrameRate(KeyCount - 1, 1), 1.0, Error))
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("AC_RUNTIME_ANIM_PLAYBACK_PROOF FAIL reason=sequence error=%s"), *Error);
			return;
		}

		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
		Context.SetCurrentWorld(World);
		World->InitializeActorsForPlay(FURL());

		AActor* Actor = World->SpawnActor<AActor>();
		USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(Actor);
		Actor->SetRootComponent(Component);
		Component->SetSkeletalMesh(Mesh);
		Component->RegisterComponent();
		Component->PlayAnimation(Sequence, /*bLooping*/ false);

		// Drive the animation directly rather than relying on world tick scheduling, then
		// force the pose to be evaluated into component space before sampling it.
		constexpr int32 StepCount = 4;
		constexpr float StepSeconds = 0.25f;
		float Angles[StepCount] = {};
		float WorstError = 0.0f;
		for (int32 Step = 0; Step < StepCount; ++Step)
		{
			Component->TickAnimation(StepSeconds, /*bNeedsValidRootMotion*/ false);
			Component->RefreshBoneTransforms();
			const FTransform Bone = Component->GetBoneTransform(1, FTransform::Identity);
			Angles[Step] = FMath::RadiansToDegrees(Bone.GetRotation().GetAngle());
			const float Expected = FMath::Min((Step + 1) * StepSeconds, 1.0f) * 60.0f;
			WorstError = FMath::Max(WorstError, FMath::Abs(Angles[Step] - Expected));
		}

		const bool bAdvancing = Angles[0] < Angles[1] && Angles[1] < Angles[2];
		const bool bPassed = bAdvancing && WorstError <= 1.0f;

		const bool bEditorData =
#if WITH_EDITORONLY_DATA
			true;
#else
			false;
#endif

		UE_LOG(LogAcRuntimeContent, Display,
			TEXT("AC_RUNTIME_ANIM_PLAYBACK_PROOF %s angles=%.2f,%.2f,%.2f,%.2f ")
			TEXT("worst_error=%.3f advancing=%d is_editor=%d has_editor_data=%d"),
			bPassed ? TEXT("PASS") : TEXT("FAIL"), Angles[0], Angles[1], Angles[2],
			Angles[3], WorstError, bAdvancing ? 1 : 0, GIsEditor ? 1 : 0,
			bEditorData ? 1 : 0);

		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}

	/**
	 * Runs every archive in a directory through the full path, reusing one world.
	 * Filenames carry the ids: runtime-rig-<setup>-<motion>.accontent.
	 */
	void RunBatchProof(const FString& Directory)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(Directory / TEXT("*.accontent")), true, false);
		if (Files.IsEmpty())
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("AC_RUNTIME_BATCH_PROOF FAIL reason=no-archives dir=%s"), *Directory);
			return;
		}
		Files.Sort();

		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
		Context.SetCurrentWorld(World);
		World->InitializeActorsForPlay(FURL());

		int32 Passed = 0;
		int32 Failed = 0;
		int32 Skipped = 0;
		int32 TotalBones = 0;
		int32 TotalVertices = 0;
		int32 TotalTriangles = 0;
		float WorstDrift = TNumericLimits<float>::Max();
		const double BatchStart = FPlatformTime::Seconds();

		for (const FString& File : Files)
		{
			TArray<FString> Parts;
			FPaths::GetBaseFilename(File).ParseIntoArray(Parts, TEXT("-"));
			if (Parts.Num() < 4)
			{
				// A file the batch cannot parse is a failure of the batch's own inputs, not a
				// free pass: counting it keeps an unparseable corpus from reading as all-clear.
				++Skipped;
				UE_LOG(LogAcRuntimeContent, Warning,
					TEXT("AC_RUNTIME_BATCH_ITEM SKIP file=%s reason=name"), *File);
				continue;
			}
			const uint32 SetupId =
				static_cast<uint32>(FCString::Strtoui64(*Parts[2], nullptr, 0));
			const uint32 MotionKey =
				static_cast<uint32>(FCString::Strtoui64(*Parts[3], nullptr, 0));

			FAcRuntimeSkeletalMeshData MeshData;
			TArray<uint8> Stream;
			int32 TrackCount = 0;
			int32 KeyCount = 0;
			float Duration = 0.0f;
			FString Error;
			USkeleton* Skeleton = nullptr;
			USkeletalMesh* Mesh = nullptr;
			UAcRuntimeAnimSequence* Sequence = nullptr;
			float Drift = 0.0f;

			bool bItemPassed = LoadRealSetup(Directory / File, SetupId, MotionKey, MeshData,
				Stream, TrackCount, KeyCount, Duration, Error);
			if (bItemPassed)
			{
				Mesh = FAcRuntimeSkeletalMesh::Build(MeshData, Skeleton, Error);
				bItemPassed = Mesh != nullptr;
			}
			// Distinguish "the source cycle holds a pose" from "playback failed to move".
			// ACAN v2 cycles loop, so the first and last key always match; comparing only
			// those endpoints would mark every clip static and defeat the moved-or-not check
			// below. A clip is static only if every key block equals the first.
			bool bStaticSource = false;
			if (bItemPassed && KeyCount > 1)
			{
				const int64 BlockBytes = static_cast<int64>(TrackCount) * sizeof(FTransform3f);
				bStaticSource = true;
				for (int32 Key = 1; Key < KeyCount; ++Key)
				{
					if (FMemory::Memcmp(Stream.GetData(),
							Stream.GetData() + static_cast<int64>(Key) * BlockBytes,
							BlockBytes) != 0)
					{
						bStaticSource = false;
						break;
					}
				}
			}
			if (bItemPassed)
			{
				Sequence = UAcRuntimeAnimSequence::CreateRuntime();
				UAcRuntimeAnimCodec* Codec =
					NewObject<UAcRuntimeAnimCodec>(GetTransientPackage());
				const FFrameRate FrameRate(
					FMath::Max(1, FMath::RoundToInt(
						(KeyCount - 1) / FMath::Max(Duration, KINDA_SMALL_NUMBER))), 1);
				bItemPassed = Sequence->BuildRuntime(Skeleton, Codec, MoveTemp(Stream),
					TrackCount, KeyCount, FrameRate, Duration, Error);
			}
			if (bItemPassed)
			{
				AActor* Actor = World->SpawnActor<AActor>();
				USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(Actor);
				Actor->SetRootComponent(Component);
				Component->SetSkeletalMesh(Mesh);
				Component->RegisterComponent();
				Component->PlayAnimation(Sequence, false);

				// Measure every bone, and rotation as well as translation. Sampling one
				// bone's translation reports zero for any cycle that happens to hold that
				// part still, or that rotates parts without moving them.
				const int32 BoneCount = Component->GetNumBones();
				TArray<FTransform> Baseline;
				for (int32 Step = 0; Step < 8; ++Step)
				{
					Component->TickAnimation(Duration / 8.0f, false);
					Component->RefreshBoneTransforms();
					if (Step == 0)
					{
						for (int32 Bone = 0; Bone < BoneCount; ++Bone)
						{
							Baseline.Add(Component->GetBoneTransform(Bone, FTransform::Identity));
						}
						continue;
					}
					for (int32 Bone = 0; Bone < BoneCount; ++Bone)
					{
						const FTransform Now =
							Component->GetBoneTransform(Bone, FTransform::Identity);
						Drift = FMath::Max(Drift, static_cast<float>(FVector::Distance(
							Now.GetTranslation(), Baseline[Bone].GetTranslation())));
						Drift = FMath::Max(Drift, static_cast<float>(
							Now.GetRotation().AngularDistance(Baseline[Bone].GetRotation())));
					}
				}
				// A rig that assembles but never moves is a failure, not a pass.
				// A static source cycle is not a failure; a moving one that does not move is.
				bItemPassed = (Drift > 0.01f || bStaticSource)
					&& Component->GetNumBones() == MeshData.Bones.Num();
				Actor->Destroy();
			}

			if (bItemPassed)
			{
				++Passed;
				TotalBones += MeshData.Bones.Num();
				TotalVertices += MeshData.Vertices.Num();
				TotalTriangles += MeshData.Indices.Num() / 3;
				WorstDrift = FMath::Min(WorstDrift, Drift);
			}
			else
			{
				++Failed;
			}

			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("AC_RUNTIME_BATCH_ITEM %s setup=0x%08X motion=0x%08X bones=%d tracks=%d ")
				TEXT("keys=%d duration=%.3f vertices=%d triangles=%d drift=%.3f ")
				TEXT("static_source=%d error=%s"),
				bItemPassed ? TEXT("PASS") : TEXT("FAIL"), SetupId, MotionKey,
				MeshData.Bones.Num(), TrackCount, KeyCount, Duration,
				MeshData.Vertices.Num(), MeshData.Indices.Num() / 3, Drift,
				bStaticSource ? 1 : 0, Error.IsEmpty() ? TEXT("none") : *Error);
		}

		const double Elapsed = FPlatformTime::Seconds() - BatchStart;
		const int32 EditorData =
#if WITH_EDITORONLY_DATA
			1;
#else
			0;
#endif
		// Every archive found must pass, none may be skipped, and the corpus must be non-empty:
		// a fail-open on Failed==0 alone would pass on an empty or all-skipped directory.
		const bool bBatchPassed =
			Files.Num() > 0 && Skipped == 0 && Failed == 0 && Passed == Files.Num();
		UE_LOG(LogAcRuntimeContent, Display,
			TEXT("AC_RUNTIME_BATCH_PROOF %s archives=%d passed=%d failed=%d skipped=%d ")
			TEXT("bones=%d vertices=%d triangles=%d min_drift=%.3f seconds=%.2f ")
			TEXT("has_editor_data=%d"),
			bBatchPassed ? TEXT("PASS") : TEXT("FAIL"), Files.Num(), Passed, Failed, Skipped,
			TotalBones, TotalVertices, TotalTriangles,
			Passed > 0 ? WorstDrift : 0.0f, Elapsed, EditorData);

		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}

	/**
	 * Measures the pose discontinuity of a cold switch between two looping cycles.
	 *
	 * ACAN v2 closes looping rigid cycles only; transitions stay cooked until an additive
	 * versioned extension covers source time, range, direction, events and completion
	 * (ADR 0033). That extension is meant to start from measured need, so this measures it:
	 * the snap at the switch, against the cycle's own typical per-frame motion. A snap of
	 * the same order as a normal frame is invisible; many times larger is a visible pop.
	 */
	void RunTransitionProbe(
		const FString& Directory, uint32 SetupId, uint32 MotionA, uint32 MotionB)
	{
		auto ArchiveFor = [&Directory, SetupId](uint32 Motion)
		{
			return Directory / FString::Printf(
				TEXT("runtime-rig-0x%08X-0x%08X.accontent"), SetupId, Motion);
		};

		FAcRuntimeSkeletalMeshData MeshData;
		TArray<uint8> StreamA;
		TArray<uint8> StreamB;
		int32 TracksA = 0, KeysA = 0, TracksB = 0, KeysB = 0;
		float DurationA = 0.0f, DurationB = 0.0f;
		FString Error;
		FAcRuntimeSkeletalMeshData MeshDataB;
		if (!LoadRealSetup(ArchiveFor(MotionA), SetupId, MotionA, MeshData, StreamA, TracksA,
				KeysA, DurationA, Error)
			|| !LoadRealSetup(ArchiveFor(MotionB), SetupId, MotionB, MeshDataB, StreamB,
				TracksB, KeysB, DurationB, Error))
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("AC_RUNTIME_TRANSITION_PROBE FAIL reason=load error=%s"), *Error);
			return;
		}

		USkeleton* Skeleton = nullptr;
		USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(MeshData, Skeleton, Error);
		if (Mesh == nullptr)
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("AC_RUNTIME_TRANSITION_PROBE FAIL reason=mesh error=%s"), *Error);
			return;
		}

		auto MakeSequence = [Skeleton](TArray<uint8>&& Stream, int32 Tracks, int32 Keys,
			float Duration, FString& OutError) -> UAcRuntimeAnimSequence*
		{
			UAcRuntimeAnimSequence* Sequence = UAcRuntimeAnimSequence::CreateRuntime();
			UAcRuntimeAnimCodec* Codec = NewObject<UAcRuntimeAnimCodec>(GetTransientPackage());
			const FFrameRate FrameRate(
				FMath::Max(1, FMath::RoundToInt(
					(Keys - 1) / FMath::Max(Duration, KINDA_SMALL_NUMBER))), 1);
			return Sequence->BuildRuntime(Skeleton, Codec, MoveTemp(Stream), Tracks, Keys,
				FrameRate, Duration, OutError) ? Sequence : nullptr;
		};

		UAcRuntimeAnimSequence* SequenceA =
			MakeSequence(MoveTemp(StreamA), TracksA, KeysA, DurationA, Error);
		UAcRuntimeAnimSequence* SequenceB =
			MakeSequence(MoveTemp(StreamB), TracksB, KeysB, DurationB, Error);
		if (SequenceA == nullptr || SequenceB == nullptr)
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("AC_RUNTIME_TRANSITION_PROBE FAIL reason=sequence error=%s"), *Error);
			return;
		}

		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
		Context.SetCurrentWorld(World);
		World->InitializeActorsForPlay(FURL());
		AActor* Actor = World->SpawnActor<AActor>();
		USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(Actor);
		Actor->SetRootComponent(Component);
		Component->SetSkeletalMesh(Mesh);
		Component->RegisterComponent();

		const int32 BoneCount = Component->GetNumBones();
		const float FrameStep = 1.0f / 30.0f;
		auto CapturePose = [Component, BoneCount](TArray<FTransform>& Out)
		{
			Out.Reset(BoneCount);
			for (int32 Bone = 0; Bone < BoneCount; ++Bone)
			{
				Out.Add(Component->GetBoneTransform(Bone, FTransform::Identity));
			}
		};
		auto MaxDelta = [](const TArray<FTransform>& Lhs, const TArray<FTransform>& Rhs)
		{
			float Worst = 0.0f;
			for (int32 Bone = 0; Bone < Lhs.Num() && Bone < Rhs.Num(); ++Bone)
			{
				Worst = FMath::Max(Worst, static_cast<float>(FVector::Distance(
					Lhs[Bone].GetTranslation(), Rhs[Bone].GetTranslation())));
			}
			return Worst;
		};

		// Run A for most of its cycle, recording what one ordinary frame of motion costs.
		Component->PlayAnimation(SequenceA, true);
		TArray<FTransform> Previous;
		TArray<FTransform> Current;
		float TypicalFrame = 0.0f;
		Component->TickAnimation(FrameStep, false);
		Component->RefreshBoneTransforms();
		CapturePose(Previous);
		const int32 FramesBeforeSwitch = FMath::Max(1, static_cast<int32>(DurationA * 20.0f));
		for (int32 Frame = 0; Frame < FramesBeforeSwitch; ++Frame)
		{
			Component->TickAnimation(FrameStep, false);
			Component->RefreshBoneTransforms();
			CapturePose(Current);
			TypicalFrame = FMath::Max(TypicalFrame, MaxDelta(Previous, Current));
			Previous = Current;
		}

		// Cold switch: no blend, no transition cycle.
		Component->PlayAnimation(SequenceB, true);
		Component->TickAnimation(FrameStep, false);
		Component->RefreshBoneTransforms();
		CapturePose(Current);
		const float SwitchSnap = MaxDelta(Previous, Current);

		const int32 EditorDataFlag =
#if WITH_EDITORONLY_DATA
			1;
#else
			0;
#endif
		// KNOWN_INVALID, not MEASURED: PlayAnimation resets the playhead, so switch_snap folds
		// in a phase reset this probe never subtracts, and the ratio it used to print is
		// withdrawn (see the handoff). A valid probe must hold phase across the switch and
		// re-establish a zero self-switch control first; until then no transition-cost number
		// is emitted, only the raw inputs, so no reader mistakes this for a measurement.
		UE_LOG(LogAcRuntimeContent, Display,
			TEXT("AC_RUNTIME_TRANSITION_PROBE KNOWN_INVALID setup=0x%08X from=0x%08X to=0x%08X ")
			TEXT("bones=%d typical_frame=%.3f switch_snap=%.3f ")
			TEXT("note=measures_playhead_reset_not_transition_cost has_editor_data=%d"),
			SetupId, MotionA, MotionB, BoneCount, TypicalFrame, SwitchSnap, EditorDataFlag);

		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}

	/** Same playback path, but fed by a real Setup rather than a synthetic fixture. */
	void RunRealSetupProof(const FString& ArchivePath, uint32 SetupId, uint32 MotionKey)
	{
		FAcRuntimeSkeletalMeshData MeshData;
		TArray<uint8> Stream;
		int32 TrackCount = 0;
		int32 KeyCount = 0;
		float Duration = 0.0f;
		FString Error;
		if (!LoadRealSetup(ArchivePath, SetupId, MotionKey, MeshData, Stream, TrackCount,
				KeyCount, Duration, Error))
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("AC_RUNTIME_REAL_SETUP_PROOF FAIL reason=load error=%s"), *Error);
			return;
		}

		USkeleton* Skeleton = nullptr;
		USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(MeshData, Skeleton, Error);
		if (Mesh == nullptr)
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("AC_RUNTIME_REAL_SETUP_PROOF FAIL reason=mesh error=%s"), *Error);
			return;
		}

		UAcRuntimeAnimSequence* Sequence = UAcRuntimeAnimSequence::CreateRuntime();
		UAcRuntimeAnimCodec* Codec = NewObject<UAcRuntimeAnimCodec>(GetTransientPackage());
		const FFrameRate FrameRate(
			FMath::Max(1, static_cast<int32>(FMath::RoundToInt(
				(KeyCount - 1) / FMath::Max(Duration, KINDA_SMALL_NUMBER)))), 1);
		if (!Sequence->BuildRuntime(
				Skeleton, Codec, MoveTemp(Stream), TrackCount, KeyCount, FrameRate, Duration, Error))
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("AC_RUNTIME_REAL_SETUP_PROOF FAIL reason=sequence error=%s"), *Error);
			return;
		}

		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
		Context.SetCurrentWorld(World);
		World->InitializeActorsForPlay(FURL());

		AActor* Actor = World->SpawnActor<AActor>();
		USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(Actor);
		Actor->SetRootComponent(Component);
		Component->SetSkeletalMesh(Mesh);
		Component->RegisterComponent();
		Component->PlayAnimation(Sequence, /*bLooping*/ false);

		// Motion is measured against each bone's first evaluated pose -- a real cycle has no
		// single expected angle to assert against. Every bone is checked, and rotation as well
		// as translation: sampling one bone's translation reads zero for any cycle that holds
		// that part still or rotates parts without moving them.
		const int32 BoneCount = Component->GetNumBones();
		const float StepSeconds = Duration / 8.0f;
		TArray<FTransform> Baseline;
		float MaxDrift = 0.0f;
		for (int32 Step = 0; Step < 8; ++Step)
		{
			Component->TickAnimation(StepSeconds, /*bNeedsValidRootMotion*/ false);
			Component->RefreshBoneTransforms();
			if (Step == 0)
			{
				Baseline.Reset(BoneCount);
				for (int32 Bone = 0; Bone < BoneCount; ++Bone)
				{
					Baseline.Add(Component->GetBoneTransform(Bone, FTransform::Identity));
				}
				continue;
			}
			for (int32 Bone = 0; Bone < BoneCount; ++Bone)
			{
				const FTransform Now = Component->GetBoneTransform(Bone, FTransform::Identity);
				MaxDrift = FMath::Max(MaxDrift, static_cast<float>(FVector::Distance(
					Now.GetTranslation(), Baseline[Bone].GetTranslation())));
				MaxDrift = FMath::Max(MaxDrift, static_cast<float>(
					Now.GetRotation().AngularDistance(Baseline[Bone].GetRotation())));
			}
		}

		const bool bEditorData =
#if WITH_EDITORONLY_DATA
			true;
#else
			false;
#endif
		const bool bPassed = MeshData.Vertices.Num() > 0 && MaxDrift > 0.01f
			&& Component->GetNumBones() == MeshData.Bones.Num();

		UE_LOG(LogAcRuntimeContent, Display,
			TEXT("AC_RUNTIME_REAL_SETUP_PROOF %s setup=0x%08X motion=0x%08X bones=%d ")
			TEXT("tracks=%d keys=%d duration=%.3f vertices=%d triangles=%d drift=%.3f ")
			TEXT("is_editor=%d has_editor_data=%d"),
			bPassed ? TEXT("PASS") : TEXT("FAIL"), SetupId, MotionKey,
			Component->GetNumBones(), TrackCount, KeyCount, Duration,
			MeshData.Vertices.Num(), MeshData.Indices.Num() / 3, MaxDrift,
			GIsEditor ? 1 : 0, bEditorData ? 1 : 0);

		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}
}

namespace
{
	// Visual confirmation aid, editor only. Spawns a real Setup in front of the camera and
	// drives its bones straight from the ACAN evaluator each tick.
	//
	// This deliberately bypasses UAnimSequence, because the editor reads platform data
	// rather than the CompressedData member for an uncooked package, so a runtime-built
	// sequence is always identity in PIE. The sequence path is proved headlessly in the
	// game target instead. What this confirms is the part-to-bone mapping and the ACAN
	// content -- whether the object assembles and moves the way the source data says --
	// which no automated assertion here can judge.
	FAcRuntimeRigidAnimationData GVisualAnimation;
	TWeakObjectPtr<UPoseableMeshComponent> GVisualComponent;
	FTSTicker::FDelegateHandle GVisualTicker;

	FAutoConsoleCommandWithWorldAndArgs GRuntimeSetupSpawnCmd(
		TEXT("ac.RuntimeSetupSpawn"),
		TEXT("ac.RuntimeSetupSpawn <archive> <setupHex> <motionHex> -- spawn a real DAT "
			 "Setup built at runtime and drive it from the ACAN evaluator."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				if (World == nullptr || Args.Num() < 3)
				{
					UE_LOG(LogAcRuntimeContent, Error,
						TEXT("AC_RUNTIME_SETUP_SPAWN FAIL reason=usage"));
					return;
				}

				const uint32 SetupId =
					static_cast<uint32>(FCString::Strtoui64(*Args[1], nullptr, 0));
				const uint32 MotionKey =
					static_cast<uint32>(FCString::Strtoui64(*Args[2], nullptr, 0));

				FAcRuntimeSkeletalMeshData MeshData;
				TArray<uint8> Stream;
				int32 TrackCount = 0;
				int32 KeyCount = 0;
				float Duration = 0.0f;
				FString Error;
				if (!LoadRealSetup(Args[0], SetupId, MotionKey, MeshData, Stream, TrackCount,
						KeyCount, Duration, Error, &GVisualAnimation))
				{
					UE_LOG(LogAcRuntimeContent, Error,
						TEXT("AC_RUNTIME_SETUP_SPAWN FAIL reason=load error=%s"), *Error);
					return;
				}

				USkeleton* Skeleton = nullptr;
				USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(MeshData, Skeleton, Error);
				if (Mesh == nullptr)
				{
					UE_LOG(LogAcRuntimeContent, Error,
						TEXT("AC_RUNTIME_SETUP_SPAWN FAIL reason=mesh error=%s"), *Error);
					return;
				}

				FVector ViewLocation = FVector::ZeroVector;
				FRotator ViewRotation = FRotator::ZeroRotator;
				if (APlayerController* Controller = World->GetFirstPlayerController())
				{
					Controller->GetPlayerViewPoint(ViewLocation, ViewRotation);
				}
				const FVector SpawnLocation = ViewLocation + ViewRotation.Vector() * 200.0
					+ FRotationMatrix(ViewRotation).GetScaledAxis(EAxis::Y) * 120.0
					- FVector(0.0, 0.0, 60.0);

				AActor* Actor = World->SpawnActor<AActor>(SpawnLocation, FRotator::ZeroRotator);
				UPoseableMeshComponent* Component = NewObject<UPoseableMeshComponent>(Actor);
				Actor->SetRootComponent(Component);
				Component->SetSkeletalMesh(Mesh);
				Component->RegisterComponent();
				GVisualComponent = Component;

				if (GVisualTicker.IsValid())
				{
					FTSTicker::GetCoreTicker().RemoveTicker(GVisualTicker);
				}
				float Elapsed = 0.0f;
				const bool bLoopSeamContinuous =
					FAcRuntimeRigidAnimation::IsLoopSeamContinuous(GVisualAnimation);
				GVisualTicker = FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda(
						[Elapsed, bLoopSeamContinuous](float Delta) mutable -> bool
						{
							UPoseableMeshComponent* Target = GVisualComponent.Get();
							if (Target == nullptr)
							{
								return false;
							}
							Elapsed = FMath::Fmod(
								Elapsed + Delta,
								FMath::Max(GVisualAnimation.DurationSeconds, 0.01f));
							TArray<FTransform3f> Pose;
							FString PoseError;
							if (FAcRuntimeRigidAnimation::Evaluate(
									GVisualAnimation, Elapsed, bLoopSeamContinuous, Pose, PoseError))
							{
								for (int32 PartIndex = 0; PartIndex < Pose.Num(); ++PartIndex)
								{
									Target->SetBoneTransformByName(
										FName(*FString::Printf(TEXT("Part%02d"), PartIndex)),
										FTransform(Pose[PartIndex]),
										EBoneSpaces::ComponentSpace);
								}
							}
							return true;
						}));

				UE_LOG(LogAcRuntimeContent, Display,
					TEXT("AC_RUNTIME_SETUP_SPAWN OK setup=0x%08X motion=0x%08X location=%s ")
					TEXT("bones=%d vertices=%d triangles=%d duration=%.3f"),
					SetupId, MotionKey, *SpawnLocation.ToCompactString(),
					MeshData.Bones.Num(), MeshData.Vertices.Num(),
					MeshData.Indices.Num() / 3, Duration);
			}));
}

void AcRuntimeAnimCodecProof::RunIfRequested()
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("AcRuntimeAnimCodecProof")))
	{
		return;
	}

	UAcRuntimeAnimCodec* Codec = NewObject<UAcRuntimeAnimCodec>(GetTransientPackage());
	Codec->TrackCount = ProofTrackCount;
	Codec->KeyCount = ProofKeyCount;

	TArray<uint8> SampleStream;
	BuildSampleStream(SampleStream);

	// The engine-side plumbing under test: the codec allocates its own data structure and the
	// stream is bound into it exactly as a loaded sequence would be.
	TUniquePtr<ICompressedAnimData> AnimData = Codec->AllocateAnimData();
	static_cast<FAcRuntimeCompressedAnimData&>(*AnimData).DurationSeconds = 1.0;
	AnimData->Bind(SampleStream);
	if (!AnimData->IsValid())
	{
		UE_LOG(LogAcRuntimeContent, Error,
			TEXT("AC_RUNTIME_ANIM_CODEC_PROOF FAIL reason=bind-invalid bytes=%d"),
			SampleStream.Num());
		return;
	}

	TArray<FTransform> RefPoses;
	TArray<FTrackToSkeletonMap> TrackToSkeletonMap;
	BoneTrackArray RotationPairs;
	BoneTrackArray TranslationPairs;
	BoneTrackArray ScalePairs;
	for (int32 TrackIndex = 0; TrackIndex < ProofTrackCount; ++TrackIndex)
	{
		RefPoses.Add(FTransform::Identity);
		TrackToSkeletonMap.Add(FTrackToSkeletonMap(TrackIndex));
		RotationPairs.Add(BoneTrackPair(TrackIndex, TrackIndex));
		TranslationPairs.Add(BoneTrackPair(TrackIndex, TrackIndex));
		ScalePairs.Add(BoneTrackPair(TrackIndex, TrackIndex));
	}

	const FFrameRate SamplingRate(ProofKeyCount - 1, 1);
	FAnimSequenceDecompressionContext DecompContext(
		SamplingRate, ProofKeyCount - 1, EAnimInterpolationType::Linear,
		TEXT("AcRuntimeAnimCodecProof"), *AnimData, RefPoses, TrackToSkeletonMap,
		/*SourceSkeleton*/ nullptr, /*bIsBakedAdditive*/ false,
		EAdditiveAnimationType::AAT_None);

	// Sample on the authored keys, where the expected pose is exact rather than interpolated.
	int32 CheckedSamples = 0;
	float WorstRotationError = 0.0f;
	float WorstTranslationError = 0.0f;
	for (int32 KeyIndex = 0; KeyIndex < ProofKeyCount; ++KeyIndex)
	{
		DecompContext.Seek(SamplingRate.AsSeconds(FFrameTime(KeyIndex)));

		TArray<FTransform> Atoms;
		Atoms.SetNum(ProofTrackCount);
		TArrayView<FTransform> AtomsView(Atoms);
		Codec->DecompressPose(
			DecompContext, RotationPairs, TranslationPairs, ScalePairs, AtomsView);

		for (int32 TrackIndex = 0; TrackIndex < ProofTrackCount; ++TrackIndex)
		{
			const FTransform Expected(ExpectedSample(KeyIndex, TrackIndex));
			WorstRotationError = FMath::Max(
				WorstRotationError,
				static_cast<float>(Atoms[TrackIndex].GetRotation().AngularDistance(
					Expected.GetRotation())));
			WorstTranslationError = FMath::Max(
				WorstTranslationError,
				static_cast<float>(FVector::Distance(
					Atoms[TrackIndex].GetTranslation(), Expected.GetTranslation())));
			++CheckedSamples;
		}
	}

	// Interpolation: on the authored keys above the pose is exact, so a no-op interpolator
	// would pass. Sample the midpoint between key 0 and key 1, where linear translation must be
	// the exact midpoint (a broken alpha returns an endpoint) and rotation must sit strictly
	// between the two keys rather than snap to either.
	float WorstInterpError = 0.0f;
	{
		DecompContext.Seek(SamplingRate.AsSeconds(FFrameTime(0, 0.5f)));
		TArray<FTransform> Atoms;
		Atoms.SetNum(ProofTrackCount);
		TArrayView<FTransform> AtomsView(Atoms);
		Codec->DecompressPose(
			DecompContext, RotationPairs, TranslationPairs, ScalePairs, AtomsView);
		for (int32 TrackIndex = 0; TrackIndex < ProofTrackCount; ++TrackIndex)
		{
			const FTransform KeyA(ExpectedSample(0, TrackIndex));
			const FTransform KeyB(ExpectedSample(1, TrackIndex));
			const FVector ExpectedMid = 0.5 * (KeyA.GetTranslation() + KeyB.GetTranslation());
			WorstInterpError = FMath::Max(WorstInterpError, static_cast<float>(
				FVector::Distance(Atoms[TrackIndex].GetTranslation(), ExpectedMid)));
			// Independent expected: slerp is the mathematically correct interpolation, so
			// comparing against it rejects any wrong rotation between the keys, not just one
			// snapped to an endpoint. For these same-axis fixture rotations slerp equals the
			// codec's blend exactly.
			const FQuat ExpectedMidRotation =
				FQuat::Slerp(KeyA.GetRotation(), KeyB.GetRotation(), 0.5);
			WorstInterpError = FMath::Max(WorstInterpError, static_cast<float>(
				Atoms[TrackIndex].GetRotation().AngularDistance(ExpectedMidRotation)));
		}
	}

	// Non-identity mapping: the codec must honor the atom<-track pairing rather than assume
	// identity. Reverse it (atom i reads track N-1-i) and confirm each atom carries the
	// reversed track's authored sample.
	float WorstMappingError = 0.0f;
	{
		BoneTrackArray ReversedRotation;
		BoneTrackArray ReversedTranslation;
		BoneTrackArray ReversedScale;
		for (int32 AtomIndex = 0; AtomIndex < ProofTrackCount; ++AtomIndex)
		{
			const int32 TrackIndex = ProofTrackCount - 1 - AtomIndex;
			ReversedRotation.Add(BoneTrackPair(AtomIndex, TrackIndex));
			ReversedTranslation.Add(BoneTrackPair(AtomIndex, TrackIndex));
			ReversedScale.Add(BoneTrackPair(AtomIndex, TrackIndex));
		}
		DecompContext.Seek(SamplingRate.AsSeconds(FFrameTime(ProofKeyCount - 1)));
		TArray<FTransform> Atoms;
		Atoms.SetNum(ProofTrackCount);
		TArrayView<FTransform> AtomsView(Atoms);
		Codec->DecompressPose(
			DecompContext, ReversedRotation, ReversedTranslation, ReversedScale, AtomsView);
		for (int32 AtomIndex = 0; AtomIndex < ProofTrackCount; ++AtomIndex)
		{
			const FTransform Expected(
				ExpectedSample(ProofKeyCount - 1, ProofTrackCount - 1 - AtomIndex));
			WorstMappingError = FMath::Max(WorstMappingError, static_cast<float>(
				FVector::Distance(Atoms[AtomIndex].GetTranslation(), Expected.GetTranslation())));
			WorstMappingError = FMath::Max(WorstMappingError, static_cast<float>(
				Atoms[AtomIndex].GetRotation().AngularDistance(Expected.GetRotation())));
		}
	}

	// DecompressBone is the single-track path the engine uses for bone-by-bone extraction.
	FTransform SingleBone = FTransform::Identity;
	DecompContext.Seek(SamplingRate.AsSeconds(FFrameTime(ProofKeyCount - 1)));
	Codec->DecompressBone(DecompContext, ProofTrackCount - 1, SingleBone);
	const FTransform ExpectedSingle(ExpectedSample(ProofKeyCount - 1, ProofTrackCount - 1));
	const float SingleBoneError = static_cast<float>(
		FVector::Distance(SingleBone.GetTranslation(), ExpectedSingle.GetTranslation()));

	const bool bEditorData =
#if WITH_EDITORONLY_DATA
		true;
#else
		false;
#endif

	const bool bPassed = WorstRotationError <= ProofTolerance
		&& WorstTranslationError <= ProofTolerance && SingleBoneError <= ProofTolerance
		&& WorstInterpError <= ProofTolerance && WorstMappingError <= ProofTolerance
		&& CheckedSamples == ProofTrackCount * ProofKeyCount;

	UE_LOG(LogAcRuntimeContent, Display,
		TEXT("AC_RUNTIME_ANIM_CODEC_PROOF %s samples=%d tracks=%d keys=%d bytes=%d ")
		TEXT("worst_rotation=%.6f worst_translation=%.6f single_bone=%.6f ")
		TEXT("worst_interp=%.6f worst_mapping=%.6f ")
		TEXT("is_editor=%d is_commandlet=%d has_editor_data=%d"),
		bPassed ? TEXT("PASS") : TEXT("FAIL"), CheckedSamples, ProofTrackCount, ProofKeyCount,
		SampleStream.Num(), WorstRotationError, WorstTranslationError, SingleBoneError,
		WorstInterpError, WorstMappingError,
		GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0, bEditorData ? 1 : 0);

	RunSkeletalMeshProof();

	// GEngine does not exist yet at module startup, and playback needs a world.
	GPlaybackTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda(
			[](float) -> bool
			{
				if (GEngine == nullptr)
				{
					return true;
				}
				RunPlaybackProof();

				FString ArchivePath;
				if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeRealSetup="),
						ArchivePath))
				{
					FString SetupText;
					FString MotionText;
					FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeRealSetupId="), SetupText);
					FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeRealMotionKey="),
						MotionText);
					RunRealSetupProof(
						ArchivePath,
						static_cast<uint32>(FCString::Strtoui64(*SetupText, nullptr, 0)),
						static_cast<uint32>(FCString::Strtoui64(*MotionText, nullptr, 0)));
				}

				FString TransitionDirectory;
				if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeTransitionDir="),
						TransitionDirectory))
				{
					FString SetupText, FromText, ToText;
					FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeTransitionSetup="),
						SetupText);
					FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeTransitionFrom="),
						FromText);
					FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeTransitionTo="), ToText);
					RunTransitionProbe(TransitionDirectory,
						static_cast<uint32>(FCString::Strtoui64(*SetupText, nullptr, 0)),
						static_cast<uint32>(FCString::Strtoui64(*FromText, nullptr, 0)),
						static_cast<uint32>(FCString::Strtoui64(*ToText, nullptr, 0)));
				}

				FString BatchDirectory;
				if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeBatchSetups="),
						BatchDirectory))
				{
					RunBatchProof(BatchDirectory);
				}

				GPlaybackTicker.Reset();
				return false;
			}));
}
