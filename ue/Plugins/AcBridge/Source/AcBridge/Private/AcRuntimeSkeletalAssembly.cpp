#include "AcRuntimeSkeletalAssembly.h"

#include "AcRuntimeContentArchive.h"
#include "AcRuntimeStaticMesh.h"
#include "Misc/ScopeLock.h"
#include "ac_bridge_protocol.h"

TConstArrayView<uint32> FAcPaletteIndices::Counts() const&
{
	if (!Shared || Shared->Indices.IsEmpty()) { return {}; }
	FScopeLock Lock(&Shared->CountsLock);
	if (Shared->Counts.IsEmpty())
	{
		TArray<uint32> Counts;
		for (const uint16 Index : Shared->Indices)
		{
			const int32 Entry = FMath::Min<int32>(Index, AC_PALETTE_MAX_COLORS - 1);
			if (Entry >= Counts.Num()) { Counts.SetNumZeroed(Entry + 1); }
			++Counts[Entry];
		}
		Counts.Shrink();
		Shared->Counts = MoveTemp(Counts);
	}
	return Shared->Counts;
}

FAcTextureBorderClamp FAcRuntimeSkeletalMaterialSlot::FindSharedBorderClamp(
	TConstArrayView<FAcRuntimeSkeletalMaterialSlot> Slots, uint32 SurfaceId, int32 Part)
{
	FAcTextureBorderClamp Shared;
	bool bFound = false;
	for (const FAcRuntimeSkeletalMaterialSlot& Slot : Slots)
	{
		if (Slot.Binding.SurfaceId == SurfaceId && (Part == INDEX_NONE || Slot.PartIndex == Part))
		{
			Shared = bFound ? Shared.Combine(Slot.BorderClamp) : Slot.BorderClamp;
			bFound = true;
		}
	}
	return Shared;
}

namespace
{
	/** Free any partial mesh/stream/animation the assembly produced before a non-Success return,
	 *  so a rejected or cancelled worker never enqueues (uncharged) partial allocations. */
	EAcSkeletalAssembleResult FailAssembly(
		FAcRuntimeSkeletalAssembly& Out, EAcSkeletalAssembleResult Result)
	{
		Out.MeshData = FAcRuntimeSkeletalMeshData();
		Out.MaterialSlots.Empty();
		Out.Textures.Empty();
		Out.PaletteIndexMaps.Empty();
		Out.PartScales.Empty();
		Out.PartGfx.Empty();
		Out.PartToSlots.Empty();
		Out.PoseStream.Empty();
		Out.Animation = FAcRuntimeRigidAnimationData();
		Out.TrackCount = 0;
		Out.KeyCount = 0;
		Out.Duration = 0.0f;
		return Result;
	}

	int64 MeshDataBytes(const FAcRuntimeSkeletalMeshData& Mesh)
	{
		return static_cast<int64>(Mesh.Vertices.GetAllocatedSize())
			+ static_cast<int64>(Mesh.Indices.GetAllocatedSize())
			+ static_cast<int64>(Mesh.Bones.GetAllocatedSize());
	}

	EAcSkeletalAssembleResult FinishAssembly(
		FAcRuntimeRigidAnimationData& Animation, FAcRuntimeSkeletalAssembly& Out,
		int64 RetainedBytes, FString& OutError, const FAcSkeletalAssembleControl& Control)
	{
		if (RetainedBytes > Control.MaxBytes)
		{
			OutError = TEXT("prepared runtime skeletal data exceeds the cache budget");
			return FailAssembly(Out, EAcSkeletalAssembleResult::BudgetRejected);
		}
		FAcSkeletalAssembleControl PoseControl = Control;
		PoseControl.MaxBytes -= RetainedBytes;
		if (const EAcSkeletalAssembleResult Result =
			AcRuntimeSkeletalAssembly::BuildPoseStream(Animation, Out, OutError, PoseControl);
			Result != EAcSkeletalAssembleResult::Success)
		{
			return FailAssembly(Out, Result);
		}
		if (Control.bRetainAnimation)
		{
			Out.Animation = MoveTemp(Animation);
		}
		return EAcSkeletalAssembleResult::Success;
	}

}

// ACPI v1: "ACPI" | u16 version=1 | u16 reserved | u32 width | u32 height | u32 basePaletteId |
// u32 indexCount | indexCount * u16 index. The 0x04 palette is 2048 entries, so a u16 index is
// exact. width*height must equal indexCount and match the payload length. BasePaletteId is the
// texture's effective palette FAMILY (surface palette, else texture default) that a live palette
// shift matches against -- carried in the payload, not the surface binding (which may be 0).
bool FAcRuntimePaletteIndexMap::Decode(
	const TArray<uint8>& Payload,
	FAcRuntimePaletteIndexMap& Out, FString& OutError)
{
	{
		// Keep the names distinct from HeaderBytes globals in UE's generated unity TU (/W4 C4459).
		constexpr int32 PaletteIndexHeaderBytes = 24;
		if (Payload.Num() < PaletteIndexHeaderBytes || FMemory::Memcmp(Payload.GetData(), "ACPI", 4) != 0)
		{
			OutError = TEXT("palette index map payload is not a valid ACPI record");
			return false;
		}
		auto U16 = [&Payload](int32 Offset) -> uint16
		{
			return static_cast<uint16>(Payload[Offset]) |
				(static_cast<uint16>(Payload[Offset + 1]) << 8);
		};
		auto U32 = [&Payload](int32 Offset) -> uint32
		{
			return static_cast<uint32>(Payload[Offset]) |
				(static_cast<uint32>(Payload[Offset + 1]) << 8) |
				(static_cast<uint32>(Payload[Offset + 2]) << 16) |
				(static_cast<uint32>(Payload[Offset + 3]) << 24);
		};
		if (U16(4) != 1)
		{
			OutError = TEXT("unsupported ACPI palette index map version");
			return false;
		}
		const uint32 Width = U32(8);
		const uint32 Height = U32(12);
		const uint32 BasePaletteId = U32(16);
		const uint32 IndexCount = U32(20);
		if (static_cast<uint64>(Width) * Height != IndexCount ||
			IndexCount == 0 || IndexCount > (1u << 26) ||
			Payload.Num() != PaletteIndexHeaderBytes + static_cast<int64>(IndexCount) * 2)
		{
			OutError = TEXT("ACPI palette index map dimensions disagree with payload length");
			return false;
		}
		Out.Width = static_cast<int32>(Width);
		Out.Height = static_cast<int32>(Height);
		Out.BasePaletteId = BasePaletteId;
		TArray<uint16> Indices;
		Indices.SetNumUninitialized(static_cast<int32>(IndexCount));
		for (uint32 i = 0; i < IndexCount; ++i)
		{
			Indices[static_cast<int32>(i)] = U16(
				PaletteIndexHeaderBytes + static_cast<int32>(i) * 2);
		}
		Out.Indices = MoveTemp(Indices);
		return true;
	}
}

bool FAcRuntimeDefaultPalette::Decode(
	const TArray<uint8>& Payload, uint32 BasePaletteId,
	FAcRuntimeDefaultPalette& Out, FString& OutError)
{
	constexpr int32 DefaultPaletteHeaderBytes = 12;
	if (Payload.Num() < DefaultPaletteHeaderBytes || FMemory::Memcmp(Payload.GetData(), "ACPL", 4) != 0)
	{
		OutError = TEXT("default palette payload is not a valid ACPL record");
		return false;
	}
	auto U16 = [&Payload](int32 Offset) -> uint16
	{
		return static_cast<uint16>(Payload[Offset]) |
			(static_cast<uint16>(Payload[Offset + 1]) << 8);
	};
	auto U32 = [&Payload](int32 Offset) -> uint32
	{
		return static_cast<uint32>(Payload[Offset]) |
			(static_cast<uint32>(Payload[Offset + 1]) << 8) |
			(static_cast<uint32>(Payload[Offset + 2]) << 16) |
			(static_cast<uint32>(Payload[Offset + 3]) << 24);
	};
	if (U16(4) != 1)
	{
		OutError = TEXT("unsupported ACPL default palette version");
		return false;
	}
	const uint32 ColorCount = U32(8);
	// AC 0x04 palettes are at most AC_PALETTE_MAX_COLORS (2048) entries; a value outside [1, 2048] or
	// a length that disagrees with the count is a malformed record -- fail closed.
	if (ColorCount == 0 || ColorCount > 2048u ||
		Payload.Num() != DefaultPaletteHeaderBytes + static_cast<int64>(ColorCount) * 4)
	{
		OutError = TEXT("ACPL default palette count disagrees with payload length");
		return false;
	}
	Out.BasePaletteId = BasePaletteId;
	Out.Colors.SetNumUninitialized(static_cast<int32>(ColorCount));
	for (uint32 i = 0; i < ColorCount; ++i)
	{
		Out.Colors[static_cast<int32>(i)] = U32(
			DefaultPaletteHeaderBytes + static_cast<int32>(i) * 4);
	}
	return true;
}

namespace
{
	/** One Assemble() run, split into phases (records -> motion -> part geometry -> material slots).
	 *  Holds the archive, the caller's output and error, the budget control, and the retained-record
	 *  charge that every phase threads through ReadChecked. Each phase returns Success to continue,
	 *  or the (already FailAssembly-cleaned) result the caller must return unchanged. */
	class FAcRuntimeSkeletalAssembler final
	{
	public:
		FAcRuntimeSkeletalAssembler(
			FAcRuntimeContentArchive& InArchive, FAcRuntimeSkeletalAssembly& InOut,
			FString& InOutError, const FAcSkeletalAssembleControl& InControl)
			: Archive(InArchive), Out(InOut), OutError(InOutError), Control(InControl)
		{
		}

		EAcSkeletalAssembleResult Run(uint32 SetupId, uint32 MotionKey);

	private:
		bool IsCancelled() const;
		EAcSkeletalAssembleResult ReadChecked(
			EAcRuntimeContentKind Kind, uint32 Id, uint32 Variant, TArray<uint8>& Payload,
			uint64& OutStored);
		EAcSkeletalAssembleResult ReadRigAndAnimation(
			uint32 SetupId, uint32 MotionKey,
			FAcRuntimeRigidRigData& OutRig, FAcRuntimeRigidAnimationData& OutAnimation);
		EAcSkeletalAssembleResult PrepareMotionClips(
			const FAcRuntimeRigidRigData& Rig, FAcRuntimeRigidAnimationData& Animation);
		EAcSkeletalAssembleResult BuildPartGeometry(
			const FAcRuntimeRigidRigData& Rig, TArray<uint32>& OutSlotSurfaces);
		EAcSkeletalAssembleResult BuildMaterialSlots(const TArray<uint32>& SlotSurfaces);
		void SplitMaterialSlotsByPart();
		/** Finds each slot's border clamp from the geometry that draws it, so after the split. */
		void FindBorderClamps();

		FAcRuntimeContentArchive& Archive;
		// The caller's out-params, kept under their Assemble() names.
		FAcRuntimeSkeletalAssembly& Out;
		FString& OutError;
		const FAcSkeletalAssembleControl& Control;
		// MaxBytes is a LOGICAL accounting budget, matching the static runtime-content cache's
		// contract (stored-byte pre-read checks plus a commit-time resident guard), not a hard
		// physical RSS cap on the worker. It bounds cumulative retained data so a run of records
		// cannot collectively blow the budget; raw payloads are freed once decoded, the pose stream
		// is size-checked before allocation and capped at 512 MiB, and the caller re-measures the
		// constructed objects and rejects admission if the resident charge would exceed the budget.
		// Exact per-allocation physical capping (decoded GetAllocatedSize accounting, zero allocator
		// slack) is deliberately out of scope here, as it is for the static cache.
		// Stored size of every decoded record kept live at once (rig, animation, each clip, each
		// unique part mesh).
		int64 CachedStoredBytes = 0;
	};

	bool FAcRuntimeSkeletalAssembler::IsCancelled() const
	{
		return Control.Cancellation != nullptr && Control.Cancellation->Load();
	}

	// Preflight each record's stored size against the REMAINING budget -- everything retained so
	// far, plus the baked mesh, plus this record -- so a run of individually-small records cannot
	// collectively exceed the budget. Mirrors the static cache's ExistingCharge threading.
	EAcSkeletalAssembleResult FAcRuntimeSkeletalAssembler::ReadChecked(
		EAcRuntimeContentKind Kind, uint32 Id, uint32 Variant, TArray<uint8>& Payload,
		uint64& OutStored)
	{
		OutStored = 0;
		if (!Archive.GetPayloadBytes(Kind, Id, Variant, OutStored, OutError))
		{
			return EAcSkeletalAssembleResult::Error;
		}
		const int64 Projected = CachedStoredBytes + MeshDataBytes(Out.MeshData)
			+ static_cast<int64>(OutStored);
		if (OutStored > static_cast<uint64>(MAX_int64) || Projected < 0
			|| Projected > Control.MaxBytes)
		{
			OutError = TEXT("prepared runtime skeletal records exceed the cache budget");
			return EAcSkeletalAssembleResult::BudgetRejected;
		}
		if (!Archive.Read(Kind, Id, Variant, Payload, OutError))
		{
			return EAcSkeletalAssembleResult::Error;
		}
		Out.PayloadBytesRead += OutStored;
		return EAcSkeletalAssembleResult::Success;
	}

	EAcSkeletalAssembleResult FAcRuntimeSkeletalAssembler::Run(uint32 SetupId, uint32 MotionKey)
	{
		if (IsCancelled())
		{
			return FailAssembly(Out, EAcSkeletalAssembleResult::Cancelled);
		}

		FAcRuntimeRigidRigData Rig;
		FAcRuntimeRigidAnimationData Animation;
		if (const EAcSkeletalAssembleResult Result =
				ReadRigAndAnimation(SetupId, MotionKey, Rig, Animation);
			Result != EAcSkeletalAssembleResult::Success)
		{
			return Result;
		}
		if (const EAcSkeletalAssembleResult Result = PrepareMotionClips(Rig, Animation);
			Result != EAcSkeletalAssembleResult::Success)
		{
			return Result;
		}

		if (!Control.bPrepareSetup)
		{
			return FinishAssembly(Animation, Out, CachedStoredBytes, OutError, Control);
		}
		FAcRuntimeSkeletalMeshData& OutMesh = Out.MeshData;

		TArray<uint32> SlotSurfaces;
		if (const EAcSkeletalAssembleResult Result = BuildPartGeometry(Rig, SlotSurfaces);
			Result != EAcSkeletalAssembleResult::Success)
		{
			return Result;
		}
		if (const EAcSkeletalAssembleResult Result = BuildMaterialSlots(SlotSurfaces);
			Result != EAcSkeletalAssembleResult::Success)
		{
			return Result;
		}
		SplitMaterialSlotsByPart();
		FindBorderClamps();

		// The pose builder owns stream bounds and cancellation. Give it only the budget
		// remaining after retained records and geometry so rejection precedes allocation.
		return FinishAssembly(Animation, Out, CachedStoredBytes + MeshDataBytes(OutMesh),
			OutError, Control);
	}

	EAcSkeletalAssembleResult FAcRuntimeSkeletalAssembler::ReadRigAndAnimation(
		uint32 SetupId, uint32 MotionKey,
		FAcRuntimeRigidRigData& OutRig, FAcRuntimeRigidAnimationData& OutAnimation)
	{
		TArray<uint8> RigPayload;
		TArray<uint8> AnimationPayload;
		uint64 RigStored = 0;
		if (const EAcSkeletalAssembleResult R =
				ReadChecked(EAcRuntimeContentKind::Skeleton, SetupId, 0, RigPayload, RigStored);
			R != EAcSkeletalAssembleResult::Success)
		{
			return FailAssembly(Out, R);
		}
		if (!FAcRuntimeRigidAnimation::DecodeRig(RigPayload, OutRig, OutError))
		{
			return FailAssembly(Out, EAcSkeletalAssembleResult::Error);
		}
		RigPayload.Empty();
		CachedStoredBytes += static_cast<int64>(RigStored);
		uint64 AnimationStored = 0;
		if (const EAcSkeletalAssembleResult R = ReadChecked(
				EAcRuntimeContentKind::Animation, SetupId, MotionKey, AnimationPayload, AnimationStored);
			R != EAcSkeletalAssembleResult::Success)
		{
			return FailAssembly(Out, R);
		}
		if (!FAcRuntimeRigidAnimation::DecodeAnimation(AnimationPayload, OutAnimation, OutError))
		{
			return FailAssembly(Out, EAcSkeletalAssembleResult::Error);
		}
		AnimationPayload.Empty();
		CachedStoredBytes += static_cast<int64>(AnimationStored);
		return EAcSkeletalAssembleResult::Success;
	}

	EAcSkeletalAssembleResult FAcRuntimeSkeletalAssembler::PrepareMotionClips(
		const FAcRuntimeRigidRigData& Rig, FAcRuntimeRigidAnimationData& Animation)
	{
		// The runtime skeletal mesh caps at 256 bones (root + parts) for its 8-bit skin-weight
		// index, and the rig decoder permits far more parts. Reject an oversized rig here, before
		// its geometry is expanded and cached and the pose stream is allocated.
		if (Rig.Parts.Num() + 1 > 256)
		{
			OutError = FString::Printf(
				TEXT("rig has %d parts; the 256-bone render limit allows at most 255"),
				Rig.Parts.Num());
			return FailAssembly(Out, EAcSkeletalAssembleResult::Error);
		}

		Animation.PartCount = Rig.Parts.Num();
		Animation.BindPose.Reset(Rig.Parts.Num());
		for (const FAcRuntimeRigidPart& Part : Rig.Parts)
		{
			Animation.BindPose.Add(Part.BindTransform);
		}
		for (const FAcRuntimeRigidAnimationData::FSegment& Segment : Animation.Segments)
		{
			if (Animation.Clips.Contains(Segment.AnimationId)) continue;
			if (IsCancelled())
			{
				return FailAssembly(Out, EAcSkeletalAssembleResult::Cancelled);
			}
			TArray<uint8> ClipPayload;
			FAcRuntimeRigidAnimationData::FClip Clip;
			uint64 ClipStored = 0;
			if (const EAcSkeletalAssembleResult R = ReadChecked(
					EAcRuntimeContentKind::Animation, Segment.AnimationId, 0, ClipPayload, ClipStored);
				R != EAcSkeletalAssembleResult::Success)
			{
				return FailAssembly(Out, R);
			}
			if (!FAcRuntimeRigidAnimation::DecodeClip(ClipPayload, Clip, OutError))
			{
				return FailAssembly(Out, EAcSkeletalAssembleResult::Error);
			}
			Animation.Clips.Add(Clip.AnimationId, MoveTemp(Clip));
			CachedStoredBytes += static_cast<int64>(ClipStored);
		}
		return EAcSkeletalAssembleResult::Success;
	}

	EAcSkeletalAssembleResult FAcRuntimeSkeletalAssembler::BuildPartGeometry(
		const FAcRuntimeRigidRigData& Rig, TArray<uint32>& OutSlotSurfaces)
	{
		FAcRuntimeSkeletalMeshData& OutMesh = Out.MeshData;

		// Bone 0 is the synthetic root; bone i+1 is part i.
		OutMesh.Bones.Add({TEXT("Root"), INDEX_NONE, FTransform::Identity});
		Out.PartScales.SetNum(Rig.Parts.Num());
		Out.PartGfx.SetNum(Rig.Parts.Num());
		for (int32 PartIndex = 0; PartIndex < Rig.Parts.Num(); ++PartIndex)
		{
			const FAcRuntimeRigidPart& Part = Rig.Parts[PartIndex];
			OutMesh.Bones.Add({
				FName(*FString::Printf(TEXT("Part%02d"), PartIndex)), 0,
				FTransform(Part.BindTransform)});
			// Scale is applied to the base vertices (below), not the bone; a part-swap follower attached
			// to this bone must re-apply it (A2b-2b).
			Out.PartScales[PartIndex] = Part.Scale;
			Out.PartGfx[PartIndex] = Part.GfxId;
		}

		TMap<uint32, FAcRuntimeStaticMeshData> MeshCache;
		// Read each surface once. Split shared slots after their bindings are known.
		TMap<uint32, int32> SurfaceToSlot;
		for (int32 PartIndex = 0; PartIndex < Rig.Parts.Num(); ++PartIndex)
		{
			if (IsCancelled())
			{
				return FailAssembly(Out, EAcSkeletalAssembleResult::Cancelled);
			}
			const FAcRuntimeRigidPart& Part = Rig.Parts[PartIndex];
			// A rig may carry parts with no renderable GfxObj: the exporter drops an empty/malformed part
			// mesh but keeps its rig slot with GfxId == 0 (see datpipe TryAppendSetupRig -- "rigidly skinned
			// parts tolerate a missing slot"). The bone for this part was already added in the loop above, so
			// skip only its geometry -- reading StaticMesh record 0 would miss and fail the WHOLE rig to a
			// cube, defeating the intended graceful degradation.
			if (Part.GfxId == 0)
			{
				continue;
			}
			FAcRuntimeStaticMeshData* PartMesh = MeshCache.Find(Part.GfxId);
			if (PartMesh == nullptr)
			{
				TArray<uint8> MeshPayload;
				FAcRuntimeStaticMeshData Decoded;
				uint64 MeshStored = 0;
				if (const EAcSkeletalAssembleResult R = ReadChecked(
						EAcRuntimeContentKind::StaticMesh, Part.GfxId, 0, MeshPayload, MeshStored);
					R != EAcSkeletalAssembleResult::Success)
				{
					return FailAssembly(Out, R);
				}
				if (!FAcRuntimeStaticMesh::Decode(MeshPayload, Decoded, OutError))
				{
					return FailAssembly(Out, EAcSkeletalAssembleResult::Error);
				}
				PartMesh = &MeshCache.Add(Part.GfxId, MoveTemp(Decoded));
				CachedStoredBytes += static_cast<int64>(MeshStored);
			}

			const int32 BaseVertex = OutMesh.Vertices.Num();
			const FTransform3f& Bind = Part.BindTransform;
			for (const FAcRuntimeStaticMeshVertex& Source : PartMesh->Vertices)
			{
				FAcRuntimeSkinnedVertex Vertex;
				Vertex.Position = Bind.TransformPosition(Source.Position * Part.Scale);
				Vertex.TangentZ = Bind.TransformVector(Source.Normal).GetSafeNormal();
				Vertex.TangentX =
					FVector3f::CrossProduct(Vertex.TangentZ, FVector3f(0.0f, 0.0f, 1.0f))
						.GetSafeNormal();
				if (Vertex.TangentX.IsNearlyZero())
				{
					Vertex.TangentX = FVector3f(1.0f, 0.0f, 0.0f);
				}
				Vertex.UV = Source.Uv;
				Vertex.BoneIndex = static_cast<uint16>(PartIndex + 1);
				OutMesh.Vertices.Add(Vertex);
			}
			const int32 BaseIndexGlobal = OutMesh.Indices.Num();
			for (uint32 Index : PartMesh->Indices)
			{
				OutMesh.Indices.Add(static_cast<uint32>(BaseVertex) + Index);
			}
			// Partition this part's indices into global surface sections. The part mesh's own sections
			// are canonical (contiguous, covering all its indices), and parts append contiguously, so the
			// resulting global section list stays contiguous and gapless for the mesh builder.
			for (const FAcRuntimeStaticMeshSection& PartSection : PartMesh->Sections)
			{
				int32 Slot;
				if (const int32* Existing = SurfaceToSlot.Find(PartSection.SurfaceId))
				{
					Slot = *Existing;
				}
				else
				{
					Slot = OutSlotSurfaces.Num();
					OutSlotSurfaces.Add(PartSection.SurfaceId);
					SurfaceToSlot.Add(PartSection.SurfaceId, Slot);
				}
				OutMesh.Sections.Add({
					PartSection.SurfaceId,
					static_cast<uint32>(BaseIndexGlobal) + PartSection.FirstIndex,
					PartSection.IndexCount, Slot, PartIndex});
				// Keep the pre-split membership for legacy palette shifts.
				Out.PartToSlots.FindOrAdd(PartIndex).AddUnique(Slot);
			}

			// Stop accumulating geometry as soon as retained records + the baked mesh would exceed
			// the caller's budget, rather than baking every part and rejecting only afterwards.
			if (CachedStoredBytes + MeshDataBytes(OutMesh) > Control.MaxBytes)
			{
				OutError = TEXT("prepared runtime skeletal mesh exceeds the cache budget");
				return FailAssembly(Out, EAcSkeletalAssembleResult::BudgetRejected);
			}
		}
		return EAcSkeletalAssembleResult::Success;
	}

	void FAcRuntimeSkeletalAssembler::FindBorderClamps()
	{
		TArray<TArray<FAcTextureCorner>> CornersBySlot;
		CornersBySlot.SetNum(Out.MaterialSlots.Num());
		const FAcRuntimeSkeletalMeshData& Mesh = Out.MeshData;
		for (const FAcRuntimeSkeletalMeshSection& Section : Mesh.Sections)
		{
			TArray<FAcTextureCorner>& Corners = CornersBySlot[Section.MaterialIndex];
			for (uint32 Index = 0; Index < Section.IndexCount; ++Index)
			{
				const FAcRuntimeSkinnedVertex& Vertex = Mesh.Vertices[Mesh.Indices[Section.FirstIndex + Index]];
				Corners.Add({ Vertex.Position, Vertex.UV });
			}
		}
		for (int32 SlotIndex = 0; SlotIndex < CornersBySlot.Num(); ++SlotIndex)
		{
			Out.MaterialSlots[SlotIndex].BorderClamp = FAcTextureBorderClamp::Find(CornersBySlot[SlotIndex]);
		}
	}

	void FAcRuntimeSkeletalAssembler::SplitMaterialSlotsByPart()
	{
		TMap<TPair<int32, int32>, int32> SlotBySurfaceAndPart;
		TMap<int32, TArray<int32>> ExtraSlotsBySurface;
		for (FAcRuntimeSkeletalMeshSection& Section : Out.MeshData.Sections)
		{
			const int32 SharedSlot = Section.MaterialIndex;
			FAcRuntimeSkeletalMaterialSlot& Slot = Out.MaterialSlots[SharedSlot];
			if (Slot.PartIndex == INDEX_NONE)
			{
				Slot.PartIndex = Section.PartIndex;
			}
			else if (Slot.PartIndex != Section.PartIndex)
			{
				const TPair<int32, int32> Key(SharedSlot, Section.PartIndex);
				int32& PartSlot = SlotBySurfaceAndPart.FindOrAdd(Key, INDEX_NONE);
				if (PartSlot == INDEX_NONE)
				{
					FAcRuntimeSkeletalMaterialSlot Copy = Slot;
					Copy.PartIndex = Section.PartIndex;
					Copy.SharedDefaultSlot = SharedSlot;
					PartSlot = Out.MaterialSlots.Add(Copy);
					ExtraSlotsBySurface.FindOrAdd(SharedSlot).Add(PartSlot);
				}
				Section.MaterialIndex = PartSlot;
			}
		}
		if (ExtraSlotsBySurface.IsEmpty())
		{
			return;
		}

		Out.LegacyPalettePartToSlots = MoveTemp(Out.PartToSlots);
		for (TPair<int32, TArray<int32>>& Entry : Out.LegacyPalettePartToSlots)
		{
			const int32 OriginalCount = Entry.Value.Num();
			for (int32 Index = 0; Index < OriginalCount; ++Index)
			{
				if (const TArray<int32>* Extra = ExtraSlotsBySurface.Find(Entry.Value[Index]))
				{
					Entry.Value.Append(*Extra);
				}
			}
		}
		for (const FAcRuntimeSkeletalMeshSection& Section : Out.MeshData.Sections)
		{
			Out.PartToSlots.FindOrAdd(Section.PartIndex).AddUnique(Section.MaterialIndex);
		}
	}

	EAcSkeletalAssembleResult FAcRuntimeSkeletalAssembler::BuildMaterialSlots(
		const TArray<uint32>& SlotSurfaces)
	{
		// Materialize each slot's AC surface: read its material binding (ACMB) and, if it names one, its
		// texture (ACTX). Both are optional -- an untextured or legacy corpus carries no binding, so the
		// slot stays on the default material (bHasBinding=false) and the section still draws. Textures
		// dedup across slots by (source, variant); UMIDs/UTexture2Ds are built later on the game thread.
		Out.MaterialSlots.SetNum(SlotSurfaces.Num());
		TMap<uint64, int32> TextureSlots;
		TMap<uint64, int32> IndexMapSlots;
		for (int32 SlotIndex = 0; SlotIndex < SlotSurfaces.Num(); ++SlotIndex)
		{
			if (IsCancelled())
			{
				return FailAssembly(Out, EAcSkeletalAssembleResult::Cancelled);
			}
			const uint32 SurfaceId = SlotSurfaces[SlotIndex];
			FAcRuntimeSkeletalMaterialSlot& Slot = Out.MaterialSlots[SlotIndex];
			if (!Archive.Contains(EAcRuntimeContentKind::MaterialBinding, SurfaceId, 0))
			{
				continue;
			}
			TArray<uint8> BindingPayload;
			uint64 BindingStored = 0;
			if (const EAcSkeletalAssembleResult R = ReadChecked(
					EAcRuntimeContentKind::MaterialBinding, SurfaceId, 0, BindingPayload, BindingStored);
				R != EAcSkeletalAssembleResult::Success)
			{
				return FailAssembly(Out, R);
			}
			if (!FAcRuntimeMaterialBinding::Decode(BindingPayload, Slot.Binding, OutError)
				|| Slot.Binding.SurfaceId != SurfaceId)
			{
				if (OutError.IsEmpty())
				{
					OutError = TEXT("runtime material binding key disagrees with mesh section");
				}
				return FailAssembly(Out, EAcSkeletalAssembleResult::Error);
			}
			CachedStoredBytes += static_cast<int64>(BindingStored);
			Slot.bHasBinding = true;
			if (Slot.Binding.TextureSourceId == 0)
			{
				continue;
			}
			const uint64 TextureKey =
				(static_cast<uint64>(Slot.Binding.TextureSourceId) << 32) | Slot.Binding.TextureVariant;
			if (const int32* Existing = TextureSlots.Find(TextureKey))
			{
				Slot.TextureIndex = *Existing;
				if (const int32* ExistingIndexMap = IndexMapSlots.Find(TextureKey))
				{
					Slot.PaletteIndexMap = *ExistingIndexMap;
				}
				continue;
			}
			if (!Archive.Contains(EAcRuntimeContentKind::Texture2D,
					Slot.Binding.TextureSourceId, Slot.Binding.TextureVariant))
			{
				continue;
			}
			TArray<uint8> TexturePayload;
			uint64 TextureStored = 0;
			if (const EAcSkeletalAssembleResult R = ReadChecked(
					EAcRuntimeContentKind::Texture2D, Slot.Binding.TextureSourceId,
					Slot.Binding.TextureVariant, TexturePayload, TextureStored);
				R != EAcSkeletalAssembleResult::Success)
			{
				return FailAssembly(Out, R);
			}
			const int32 TextureIndex = Out.Textures.AddDefaulted();
			if (!FAcRuntimeTexture::Decode(TexturePayload, Out.Textures[TextureIndex], OutError))
			{
				return FailAssembly(Out, EAcSkeletalAssembleResult::Error);
			}
			CachedStoredBytes += static_cast<int64>(TextureStored);
			Slot.TextureIndex = TextureIndex;
			TextureSlots.Add(TextureKey, TextureIndex);

			// A2b-2b: decode the per-pixel palette index buffer when this surface is palette-indexed and
			// the corpus carries one (keyed by the same (texture source, variant) as the ACTX). Optional --
			// a legacy corpus or an unpaletted surface leaves the slot on the flattened default-palette
			// ACTX. Dedup by the same texture key: two parts sharing a texture share one index buffer.
			int32 IndexMapIndex = INDEX_NONE;
			if (Archive.Contains(EAcRuntimeContentKind::PaletteIndex,
					Slot.Binding.TextureSourceId, Slot.Binding.TextureVariant))
			{
				TArray<uint8> IndexPayload;
				uint64 IndexStored = 0;
				if (const EAcSkeletalAssembleResult R = ReadChecked(
						EAcRuntimeContentKind::PaletteIndex, Slot.Binding.TextureSourceId,
						Slot.Binding.TextureVariant, IndexPayload, IndexStored);
					R != EAcSkeletalAssembleResult::Success)
				{
					return FailAssembly(Out, R);
				}
				FAcRuntimePaletteIndexMap Map;
				if (!FAcRuntimePaletteIndexMap::Decode(IndexPayload, Map, OutError))
				{
					return FailAssembly(Out, EAcSkeletalAssembleResult::Error);
				}
				CachedStoredBytes += static_cast<int64>(IndexStored);
				IndexMapIndex = Out.PaletteIndexMaps.Add(MoveTemp(Map));
			}
			IndexMapSlots.Add(TextureKey, IndexMapIndex);
			Slot.PaletteIndexMap = IndexMapIndex;
		}
		return EAcSkeletalAssembleResult::Success;
	}
}

EAcSkeletalAssembleResult AcRuntimeSkeletalAssembly::Assemble(
	FAcRuntimeContentArchive& Archive, uint32 SetupId, uint32 MotionKey,
	FAcRuntimeSkeletalAssembly& Out, FString& OutError,
	const FAcSkeletalAssembleControl& Control)
{
	// Start clean: callers may reuse the output object, and the success path appends geometry.
	Out = FAcRuntimeSkeletalAssembly();

	FAcRuntimeSkeletalAssembler Assembler(Archive, Out, OutError, Control);
	return Assembler.Run(SetupId, MotionKey);
}
