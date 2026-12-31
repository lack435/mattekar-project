#include "AcBridgeReader.h"
#include "AcBookSessionState.h"
#include "AcBridgeHarnessSection.h"
#include "AcBridgeInstance.h"
#include "AcBridgeReaderHelpers.h"
#include "AcBridgeReaderScratch.h"
#include "AcLobbyDomain.h"
#include "AcNativeCharacterData.h"
#include "AcNativeOriginalViewFrame.h"

THIRD_PARTY_INCLUDES_START
#include "ac_legacy_frame_policy.h"
THIRD_PARTY_INCLUDES_END

#include "HAL/PlatformMisc.h"
#include "Logging/LogMacros.h"

#include <atomic>
#include <cstring>

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include <intrin.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAcBridgeReader, Log, All);

namespace
{
	// A seqlock word lives in another process's mapping: read it through volatile so the
	// compiler re-loads it at the trailing check instead of reusing the leading load.
	uint32 AcSeqLoad(const uint32_t& Word)
	{
		return *reinterpret_cast<const volatile uint32_t*>(&Word);
	}

	// A naturally aligned 64-bit field of the mapping, loaded once (x64 makes it single-copy
	// atomic). Used only as a cache key, never as a substitute for the seqlock.
	uint64 AcWordLoad64(const uint64_t& Word)
	{
		return *reinterpret_cast<const volatile uint64_t*>(&Word);
	}

	// The seqlock reader's barrier, matching AcBridge_TryRead in ac_bridge_protocol.h: a full
	// COMPILER barrier so no payload load is moved across the leading or trailing seq load. The
	// payload is copied with plain (non-atomic) loads, so a std::atomic_thread_fence alone is
	// not formally enough to pin them; x86 hardware already keeps loads in order.
	FORCEINLINE void AcSeqlockBarrier()
	{
#if defined(_MSC_VER)
		_ReadWriteBarrier();
#else
		std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
	}

	// Copies the first Count elements of a protocol array, clamped to the array's capacity so a
	// torn or hostile count can never drive an over-read of the mapping or an over-write of Out.
	template <typename T, uint32 Capacity>
	void CopyPublished(T (&Dst)[Capacity], const T (&Src)[Capacity], uint32 Count)
	{
		const uint32 Bounded = FMath::Min(Count, Capacity);
		if (Bounded > 0u)
		{
			FMemory::Memcpy(Dst, Src, static_cast<size_t>(Bounded) * sizeof(T));
		}
	}
}

FAcBridgeReader::FAcBridgeReader(const UAcLobbyDomain* InNativeLobby)
	: NativeLobby(InNativeLobby)
{
}

FAcBridgeReader::~FAcBridgeReader()
{
	Close();
}

bool FAcBridgeReader::EnsureOpen()
{
	if (IsNative())
	{
		return IsConnected();
	}
#if PLATFORM_WINDOWS
	if (Shared != nullptr)
	{
		return true;
	}

	// Open-existing only (never create): the bridge owns/creates the section. Try
	// the Global\ name first (the bridge's preferred, cross-session namespace),
	// then fall back to Local\ for a bridge that had to downgrade (stripped token
	// without SeCreateGlobalPrivilege).
	FString Name;
	HANDLE Handle = nullptr;
	const FString TestSection = AcBridgeHarnessSection::GetOverride();
	if (!TestSection.IsEmpty())
	{
		// EnsureOpen re-runs on the subsystem's 1 Hz reconnect loop while
		// disconnected, so both override diagnostics log once per run (same
		// reasoning as bWarnedSizeMismatch below).
		if (!TestSection.Contains(TEXT("Harness")))
		{
			static bool bWarnedBadTestSection = false;
			if (!bWarnedBadTestSection)
			{
				bWarnedBadTestSection = true;
				UE_LOG(LogAcBridgeReader, Error,
					TEXT("AC_BRIDGE_TEST_SECTION must name an explicit Harness section, got '%s'"),
					*TestSection);
			}
			return false;
		}
		Handle = OpenFileMappingW(FILE_MAP_READ, false, *TestSection);
		Name = TestSection;
		if (Handle == nullptr)
		{
			// Deliberately no production fallback while the override is armed --
			// but say so, or a stale env var reads as "bridge dead" with a live
			// client publishing.
			static bool bLoggedTestSectionWait = false;
			if (!bLoggedTestSectionWait)
			{
				bLoggedTestSectionWait = true;
				UE_LOG(LogAcBridgeReader, Warning,
					TEXT("AC_BRIDGE_TEST_SECTION is set: waiting for harness section '%s'; ")
					TEXT("production bridge sections will NOT be opened while the override is set"),
					*TestSection);
			}
			return false;
		}
	}
	// This game's own client when several run on the machine (#4238); instance 0 is the plain name.
	for (const char* Base : { AC_BRIDGE_SHMEM_NAME, AC_BRIDGE_SHMEM_NAME_LOCAL })
	{
		if (Handle != nullptr)
		{
			break;
		}
		Name = AcBridgeInstance::Name(Base);
		Handle = Name.IsEmpty() ? nullptr : OpenFileMappingW(FILE_MAP_READ, false, *Name);
	}
	if (Handle == nullptr)
	{
		return false; // bridge not injected / client not running yet
	}

	const void* View = MapViewOfFile(Handle, FILE_MAP_READ, 0, 0, sizeof(AcBridgeShared));
	if (View == nullptr)
	{
		// The section EXISTS but a full-size view failed: almost always a STALE injected
		// bridge whose protocol predates ours (its section is smaller than our struct).
		// This burned a live session as a silent 1 Hz retry loop -- log once per run,
		// as an Error to match the connect-time version-guard loudness (this path never
		// reaches that guard: the open itself fails).
		static bool bWarnedSizeMismatch = false;
		if (!bWarnedSizeMismatch)
		{
			bWarnedSizeMismatch = true;
			UE_LOG(LogAcBridgeReader, Error,
				TEXT("shared section '%s' exists but mapping %llu bytes failed (err %u) -- ")
				TEXT("likely a STALE acbridge.dll from an older protocol; rebuild + re-inject the bridge"),
				*Name, static_cast<unsigned long long>(sizeof(AcBridgeShared)), GetLastError());
		}
		CloseHandle(Handle);
		return false;
	}

	MappingHandle = Handle;
	Shared = static_cast<const AcBridgeShared*>(View);
	MappedName = MoveTemp(Name);
	++MappingGeneration;
	return true;
#else
	return false;
#endif
}

void FAcBridgeReader::Close()
{
	NativeFrame.Reset();
	NativeAttachments.Reset();
	NativeOriginalView.Reset();
	bNativeOriginalViewRequested = false;
	NativeEpoch = 0;
	NativeInventoryRevision = 0;
	NativeCharacterRevision = 0;
	NativeCharacterData.Reset();
	NativeTitleRevision = 0;
	NativeTeleportStamp = 0;
#if PLATFORM_WINDOWS
	if (LegacyFrames != nullptr)
	{
		UnmapViewOfFile(LegacyFrames);
		LegacyFrames = nullptr;
	}
	if (LegacyMappingHandle != nullptr)
	{
		CloseHandle(LegacyMappingHandle);
		LegacyMappingHandle = nullptr;
	}
	LegacyMappedName.Reset();
	if (Shared != nullptr)
	{
		UnmapViewOfFile(Shared);
		Shared = nullptr;
	}
	if (MappingHandle != nullptr)
	{
		CloseHandle(MappingHandle);
		MappingHandle = nullptr;
	}
	MappedName.Reset();
	LastReadBufferIndex = 0;
	LastReadSeq = 0;
	LastReadFrameIndex = 0;
	LastReadOut = nullptr;
	LastReadPartsOut = nullptr;
#endif
	ClearCoreInventory();
	ClearCoreCommerce();
	ClearCoreFellowship();
	ClearCoreTitles();
	ClearCoreFriends();
	ClearCoreAllegiance();
	ClearCoreMagic();
	ClearCoreHousing();
	ClearCoreBook();
	ClearCoreJournal();
	RetailInventorySequence = 0;
	RetailInventoryBridgeEpoch = 0;
	ClearCoreCharacter();
}

bool FAcBridgeReader::EnsureLegacyFrameOpen(uint32 WriterPid,
	uint32 BridgeEpoch) const
{
#if PLATFORM_WINDOWS
	if (LegacyFrames != nullptr)
	{
		const AcLegacyFrameControl& Control = LegacyFrames->control;
		if (Control.magic == AC_LEGACY_FRAME_MAGIC &&
			Control.version == AC_LEGACY_FRAME_PROTOCOL_VERSION &&
			Control.writer_pid == WriterPid && Control.bridge_epoch == BridgeEpoch)
		{
			return true;
		}
		UnmapViewOfFile(LegacyFrames);
		LegacyFrames = nullptr;
		CloseHandle(LegacyMappingHandle);
		LegacyMappingHandle = nullptr;
		LegacyMappedName.Reset();
	}
	auto TryName = [&](const char* Base) -> bool
	{
		const FString Name = AcBridgeInstance::Name(Base);
		HANDLE Handle = Name.IsEmpty() ? nullptr : OpenFileMappingW(FILE_MAP_READ, false, *Name);
		if (Handle == nullptr) return false;
		const void* View = MapViewOfFile(Handle, FILE_MAP_READ, 0, 0,
			sizeof(AcLegacyFrameShared));
		if (View == nullptr)
		{
			CloseHandle(Handle);
			return false;
		}
		const AcLegacyFrameShared* Candidate =
			static_cast<const AcLegacyFrameShared*>(View);
		const AcLegacyFrameControl& Control = Candidate->control;
		const bool bValid = Control.magic == AC_LEGACY_FRAME_MAGIC &&
			Control.version == AC_LEGACY_FRAME_PROTOCOL_VERSION &&
			Control.writer_pid == WriterPid && Control.bridge_epoch == BridgeEpoch &&
			Control.slot_count == AC_LEGACY_FRAME_SLOT_COUNT &&
			Control.max_width == AC_LEGACY_FRAME_MAX_W &&
			Control.max_height == AC_LEGACY_FRAME_MAX_H &&
			Control.max_bytes == AC_LEGACY_FRAME_MAX_BYTES;
		if (!bValid)
		{
			UnmapViewOfFile(View);
			CloseHandle(Handle);
			return false;
		}
		LegacyMappingHandle = Handle;
		LegacyFrames = Candidate;
		LegacyMappedName = Name;
		return true;
	};
	return TryName(AC_LEGACY_FRAME_SHMEM_NAME) ||
		TryName(AC_LEGACY_FRAME_SHMEM_NAME_LOCAL);
#else
	return false;
#endif
}

bool FAcBridgeReader::GetControl(uint32& OutMagic, uint32& OutVersion) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	OutMagic = Shared->control.magic;
	OutVersion = Shared->control.version;
	return true;
}

bool FAcBridgeReader::GetBridgeEpoch(uint32& OutBridgeEpoch) const
{
	if (IsNative() && NativeEpoch)
	{
		OutBridgeEpoch = NativeEpoch;
		return true;
	}
	if (Shared == nullptr)
	{
		return false;
	}
	const AcInventoryExtensionHeader& Directory = Shared->inventory_extension.header;
	if (Directory.magic != AC_INVENTORY_EXTENSION_MAGIC ||
		Directory.schema != AC_INVENTORY_EXTENSION_SCHEMA ||
		Directory.byte_size != sizeof(AcInventoryExtension) ||
		Directory.bridge_epoch == 0u)
	{
		return false;
	}
	OutBridgeEpoch = Directory.bridge_epoch;
	return true;
}

bool FAcBridgeReader::GetWriterPid(uint32& OutPid) const
{
	if (Shared == nullptr || Shared->control.writer_pid == 0)
	{
		return false;
	}
	OutPid = Shared->control.writer_pid;
	return true;
}

bool FAcBridgeReader::ReadFrame(AcBridgeFrame& Out, AcAnimationPartFrame* OutParts,
	AcTranslucencyFrame* OutTranslucency, AcAttachmentFrame* OutAttachments, FAcNativePaletteStamps* OutPalettes) const
{
	if (IsNative())
	{
		if (!NativeFrame || !CopyPublishedFrame(*NativeFrame, Out, OutParts ? NativeParts.Get() : nullptr, OutParts,
			nullptr, nullptr, OutAttachments ? NativeAttachments.Get() : nullptr, OutAttachments,
			NativeOriginalView ? &NativeOriginalView->Palettes : nullptr, OutPalettes))
		{
			return false;
		}
		if (OutTranslucency)
		{
			// Only the records in use: the rest of the bounded table is never read.
			const uint32 Count = FMath::Min<uint32>(NativeTranslucency->count, AC_TRANSLUCENCY_MAX_OBJECTS);
			OutTranslucency->frame_index = NativeTranslucency->frame_index;
			OutTranslucency->count = Count;
			OutTranslucency->flags = NativeTranslucency->flags;
			FMemory::Memcpy(OutTranslucency->objects, NativeTranslucency->objects, Count * sizeof(AcObjectTranslucency));
		}
		return true;
	}
	if (OutPalettes)
	{
		*OutPalettes = {}; // The retail client does not number its palettes.
	}
	if (Shared == nullptr)
	{
		return false;
	}

	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false; // not initialized yet, or contract drift
	}

	// Seqlock copy with a few retries in case the writer laps us mid-read.
	// Returns true for ANY consistent frame -- in-world or not. The bridge now
	// publishes AC_FRAME_IN_WORLD (object_walk.cpp) once a local player object is
	// present; callers consult Out.header.flags to distinguish a pre-login frame
	// (empty table / stale cell ids) from a live one. We deliberately do NOT gate
	// here: the subsystem still needs out-of-world frames flowing through it to
	// track writer-liveness (frame_index) and to despawn its mirror on logout.
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Index = AcSeqLoad(Shared->control.active_index) & 1u;
		const AcBridgeFrame& Source = Shared->buffers[Index];
		const uint32 Seq = AcSeqLoad(Source.header.seq);
		// The writer publishes at the client's frame rate and UE ticks at its own; a tick that
		// lands between two publishes would re-copy the frame it already holds. Same buffer,
		// same (even) seq, same 64-bit frame index, same destination => Out already IS that
		// frame. The frame index is monotonic, so a per-buffer seq that wrapped 2^32 across a
		// long pause cannot alias; a torn read of it here can only cost a copy, never skip one
		// (the copy itself is seqlock-validated).
		if ((Seq & 1u) == 0u && LastReadOut == &Out && LastReadPartsOut == OutParts &&
			LastReadTranslucencyOut == OutTranslucency && LastReadAttachmentsOut == OutAttachments &&
			LastReadBufferIndex == Index &&
			LastReadSeq == Seq && LastReadFrameIndex == AcWordLoad64(Source.header.frame_index))
		{
			return true;
		}
		if (CopyPublishedFrame(Source, Out, OutParts ? &Shared->animation_parts[Index] : nullptr, OutParts,
				OutTranslucency ? &Shared->translucency[Index] : nullptr, OutTranslucency,
				OutAttachments ? &Shared->attachments[Index] : nullptr, OutAttachments))
		{
			LastReadBufferIndex = Index;
			LastReadSeq = Out.header.seq;
			LastReadFrameIndex = Out.header.frame_index;
			LastReadOut = &Out;
			LastReadPartsOut = OutParts;
			LastReadTranslucencyOut = OutTranslucency;
			LastReadAttachmentsOut = OutAttachments;
			return true;
		}
	}
	return false;
}

bool FAcBridgeReader::CopyPublishedFrame(const AcBridgeFrame& Source, AcBridgeFrame& Out,
	const AcAnimationPartFrame* SourceParts, AcAnimationPartFrame* OutParts,
	const AcTranslucencyFrame* SourceTranslucency, AcTranslucencyFrame* OutTranslucency,
	const AcAttachmentFrame* SourceAttachments, AcAttachmentFrame* OutAttachments,
	const FAcNativePaletteStamps* SourcePalettes, FAcNativePaletteStamps* OutPalettes)
{
	// Same seqlock contract as AcBridge_TryRead (ac_bridge_protocol.h), copying the published
	// prefix of every array instead of the whole 6.5 MB struct. Every count is taken from the
	// bytes copied inside the window, so if the writer moved under us the trailing seq check
	// rejects the whole copy -- a count and the entries it bounds are never from different
	// publishes. The prefixes before each array (frame header, radar/particle sub-frame headers)
	// are copied whole so their scalar fields arrive with the frame. The barriers are the
	// protocol header's: a compiler barrier after the leading seq load and before the trailing
	// one, so no payload load is moved outside the window.
	if ((SourceParts == nullptr) != (OutParts == nullptr)) return false;
	if ((SourceTranslucency == nullptr) != (OutTranslucency == nullptr)) return false;
	if ((SourceAttachments == nullptr) != (OutAttachments == nullptr)) return false;
	const uint32 Seq0 = AcSeqLoad(Source.header.seq);
	if (Seq0 & 1u)
	{
		return false; // writer mid-update on this buffer
	}
	AcSeqlockBarrier();
	FMemory::Memcpy(&Out.header, &Source.header, sizeof(AcFrameHeader));
	CopyPublished(Out.objects, Source.objects, Out.header.object_count);
	CopyPublished(Out.overrides, Source.overrides, Out.header.override_count);
	CopyPublished(Out.part_swaps, Source.part_swaps, Out.header.part_swap_count);
	CopyPublished(Out.pal_shifts, Source.pal_shifts, Out.header.pal_shift_count);
	const uint32 PaletteCount = FMath::Min<uint32>(Out.header.palette_count, AC_BRIDGE_MAX_PALETTES);
	for (uint32 Slot = 0; Slot < PaletteCount; ++Slot)
	{
		if (!OutPalettes || !OutPalettes->TakeSlot(Slot, SourcePalettes ? SourcePalettes->Slots[Slot] : 0))
		{
			FMemory::Memcpy(&Out.palettes[Slot], &Source.palettes[Slot], sizeof(AcPalette));
		}
	}
	FMemory::Memcpy(&Out.radar, &Source.radar, offsetof(AcRadarFrame, contacts));
	CopyPublished(Out.radar.contacts, Source.radar.contacts, Out.radar.contact_count);
	FMemory::Memcpy(&Out.weather, &Source.weather, sizeof(AcWeather));
	FMemory::Memcpy(&Out.sky, &Source.sky, sizeof(AcSky)); // v94 celestial bodies (#1437), fixed-size POD
	FMemory::Memcpy(&Out.particles, &Source.particles, offsetof(AcParticleFrame, owners));
	// owners[i] pairs with objects[i] (AcParticleOwnerState), so object_count bounds it.
	CopyPublished(Out.particles.owners, Source.particles.owners, Out.header.object_count);
	CopyPublished(Out.particles.emitters, Source.particles.emitters, Out.particles.emitter_count);
	FMemory::Memcpy(&Out.particle_visuals, &Source.particle_visuals,
		offsetof(AcParticleVisualFrame, ranges));
	CopyPublished(Out.particle_visuals.ranges, Source.particle_visuals.ranges,
		Out.particle_visuals.emitter_count);
	CopyPublished(Out.particle_visuals.states, Source.particle_visuals.states,
		Out.particle_visuals.state_count);
	FMemory::Memcpy(&Out.particle_cells, &Source.particle_cells,
		offsetof(AcParticleCellFrame, cells));
	CopyPublished(Out.particle_cells.cells, Source.particle_cells.cells, Out.particle_cells.count);
	if (OutParts)
	{
		FMemory::Memcpy(OutParts, SourceParts, offsetof(AcAnimationPartFrame, ranges));
		if (OutParts->frame_index != Out.header.frame_index ||
			OutParts->object_count != Out.header.object_count ||
			OutParts->object_count > AC_BRIDGE_MAX_OBJECTS || OutParts->pose_count > AC_ANIMATION_MAX_POSES)
		{
			return false;
		}
		CopyPublished(OutParts->ranges, SourceParts->ranges, OutParts->object_count);
		CopyPublished(OutParts->poses, SourceParts->poses, OutParts->pose_count);
	}
	if (OutTranslucency)
	{
		FMemory::Memcpy(OutTranslucency, SourceTranslucency, offsetof(AcTranslucencyFrame, objects));
		if (OutTranslucency->frame_index != Out.header.frame_index ||
			OutTranslucency->count > AC_TRANSLUCENCY_MAX_OBJECTS)
		{
			return false;
		}
		CopyPublished(OutTranslucency->objects, SourceTranslucency->objects, OutTranslucency->count);
	}
	if (OutAttachments)
	{
		// v95 child attachments (issue #1504): same pairing contract as translucency.
		FMemory::Memcpy(OutAttachments, SourceAttachments, offsetof(AcAttachmentFrame, records));
		if (OutAttachments->frame_index != Out.header.frame_index ||
			OutAttachments->count > AC_ATTACHMENT_MAX_RECORDS)
		{
			return false;
		}
		CopyPublished(OutAttachments->records, SourceAttachments->records, OutAttachments->count);
	}
	AcSeqlockBarrier(); // finish the payload loads before re-checking seq
	return AcSeqLoad(Source.header.seq) == Seq0; // unchanged across the copy => consistent
}

bool FAcBridgeReader::ReadNameplates(uint64 FrameIndex, AcNameplateFrame& Out) const
{
	if (NativeLobby)
	{
		// The native session builds the roster with its world frame (#5664). An invalid roster is
		// returned too, so leaving the world clears the plates rather than keeping the last ones.
		if (!NativeNameplates || NativeNameplates->frame_index != FrameIndex)
		{
			return false;
		}
		Out = *NativeNameplates;
		return true;
	}
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const uint32 Index = AcSeqLoad(Shared->control.active_index) & 1u;
	return CopyPublishedNameplates(Shared->buffers[Index], Shared->nameplates[Index], FrameIndex, Out);
}

bool FAcBridgeReader::CopyPublishedNameplates(const AcBridgeFrame& Source,
	const AcNameplateFrame& SourceNameplates, uint64 FrameIndex, AcNameplateFrame& Out)
{
	// The roster rides the world buffer's seqlock (like the v95 attachments): copy inside the
	// window, then trust it only when both the buffer and the roster name FrameIndex.
	const uint32 Seq0 = AcSeqLoad(Source.header.seq);
	if (Seq0 & 1u)
	{
		return false;
	}
	AcSeqlockBarrier();
	const uint64 BufferFrameIndex = AcWordLoad64(Source.header.frame_index);
	FMemory::Memcpy(&Out, &SourceNameplates, offsetof(AcNameplateFrame, entries));
	if (BufferFrameIndex != FrameIndex || Out.frame_index != FrameIndex ||
		Out.count > AC_NAMEPLATE_MAX_ENTRIES)
	{
		return false;
	}
	CopyPublished(Out.entries, SourceNameplates.entries, Out.count);
	AcSeqlockBarrier();
	return AcSeqLoad(Source.header.seq) == Seq0;
}

bool FAcBridgeReader::ReadOriginalViewSky(uint64 FrameIndex, AcOriginalViewSky& OutBackground,
	AcOriginalViewSkyParticleFrame& OutParticles) const
{
	if (!Shared || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const uint32 Active = AcSeqLoad(Shared->control.active_index) & 1u;
	for (uint32 Attempt = 0; Attempt < 2; ++Attempt)
	{
		const uint32 Index = Active ^ Attempt;
		const AcBridgeFrame& Source = Shared->buffers[Index];
		const uint32 Sequence = AcSeqLoad(Source.header.seq);
		if ((Sequence & 1u) != 0)
		{
			continue;
		}
		AcSeqlockBarrier();
		const uint64 BufferFrameIndex = AcWordLoad64(Source.header.frame_index);
		AcOriginalViewSky Snapshot{};
		FMemory::Memcpy(&Snapshot, &Shared->original_view_sky[Index], sizeof(Snapshot));
		const AcOriginalViewSkyParticleFrame& SourceParticles = Shared->original_view_sky_particles[Index];
		AcOriginalViewSkyParticleFrame Particles{};
		FMemory::Memcpy(&Particles, &SourceParticles, offsetof(AcOriginalViewSkyParticleFrame, parts));
		if (BufferFrameIndex != FrameIndex || Snapshot.frame_index != FrameIndex ||
			Particles.frame_index != FrameIndex || Particles.count > AC_ORIGINAL_VIEW_MAX_SKY_PARTICLES)
		{
			continue;
		}
		CopyPublished(Particles.parts, SourceParticles.parts, Particles.count);
		AcSeqlockBarrier();
		if (AcSeqLoad(Source.header.seq) == Sequence)
		{
			OutBackground = Snapshot;
			OutParticles = Particles;
			return true;
		}
	}
	return false;
}

uint32 FAcBridgeReader::ReadOriginalViewLandscapeRadius() const
{
	return Shared && Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION
		? Shared->original_view_landscape_radius : 0;
}

bool FAcBridgeReader::ReadOriginalViewEntities(uint64 FrameIndex, AcOriginalViewEntityFrame& Out,
	AcOriginalViewActorRoomFrame& OutActorRooms) const
{
	if (!Shared || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const uint32 Active = AcSeqLoad(Shared->control.active_index) & 1u;
	for (uint32 Attempt = 0; Attempt < 2; ++Attempt)
	{
		const uint32 Index = Active ^ Attempt;
		const AcBridgeFrame& Frame = Shared->buffers[Index];
		const AcOriginalViewEntityFrame& Source = Shared->original_view_entities[Index];
		const AcOriginalViewActorRoomFrame& ActorRooms = Shared->original_view_actor_rooms[Index];
		const uint32 Sequence = AcSeqLoad(Frame.header.seq);
		if ((Sequence & 1u) != 0)
		{
			continue;
		}
		AcSeqlockBarrier();
		FMemory::Memcpy(&Out, &Source, offsetof(AcOriginalViewEntityFrame, parts));
		FMemory::Memcpy(&Out.door_room_count, &Source.door_room_count, sizeof(Out.door_room_count));
		FMemory::Memcpy(&OutActorRooms.count, &ActorRooms.count, sizeof(OutActorRooms.count));
		if (AcWordLoad64(Frame.header.frame_index) != FrameIndex || Out.frame_index != FrameIndex ||
			Out.part_count > AC_ORIGINAL_VIEW_MAX_ENTITY_PARTS || Out.texture_count > AC_ORIGINAL_VIEW_MAX_ENTITY_TEXTURES ||
			Out.door_room_count > AC_ORIGINAL_VIEW_MAX_DOOR_ROOMS ||
			OutActorRooms.count > AC_ORIGINAL_VIEW_MAX_ACTOR_ROOMS)
		{
			continue;
		}
		CopyPublished(Out.parts, Source.parts, Out.part_count);
		CopyPublished(Out.textures, Source.textures, Out.texture_count);
		CopyPublished(Out.door_rooms, Source.door_rooms, Out.door_room_count);
		CopyPublished(OutActorRooms.rooms, ActorRooms.rooms, OutActorRooms.count);
		FMemory::Memcpy(&Out.fog, &Source.fog, sizeof(Out.fog));
		AcSeqlockBarrier();
		if (AcSeqLoad(Frame.header.seq) == Sequence)
		{
			return true;
		}
	}
	return false;
}

bool FAcBridgeReader::ReadOverlay(uint32& InOutLastSeq, FAcOverlayFrame& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcOverlay& O = Shared->overlay;
	const uint32 S0 = O.seq;
	if (S0 & 1u)
	{
		return false; // writer mid-update on the overlay
	}
	if (S0 == InOutLastSeq)
	{
		return false; // unchanged since our last read (dirty check)
	}
	// Acquire barrier AFTER loading seq, BEFORE reading any protected field: the header
	// (width/pitch/...) and pixels must all be read inside the seqlock window, else a torn
	// dimension could slip through.
	FPlatformMisc::MemoryBarrier();
	const uint32 Flags = O.flags;
	const uint32 W = O.width, H = O.height, Pitch = O.pitch, Fmt = O.format;
	if (!(Flags & AC_OVERLAY_PRESENT) || W == 0 || H == 0)
	{
		InOutLastSeq = S0;      // consume this update
		// Signal "went not-present" so the caller hides it. Clear all dims so the struct is
		// self-consistent (W=0 with a stale Pitch/Format would be a trap for future callers).
		Out.Width = 0; Out.Height = 0; Out.Pitch = 0; Out.Format = 0; Out.Flags = Flags;
		return true;
	}
	// Bound the dimensions defensively: a torn/garbage header must not drive an overflowing
	// allocation downstream (UpdateOverlay does Malloc(W*H*4)). Require a sane pitch too.
	if (W > AC_OVERLAY_MAX_W || H > AC_OVERLAY_MAX_H || Pitch < W * 4)
	{
		return false;
	}
	const uint32 Need = Pitch * H;
	if (Need == 0 || Need > AC_OVERLAY_MAX_BYTES)
	{
		return false;
	}
	Out.Pixels.SetNumUninitialized(static_cast<int32>(Need));
	FMemory::Memcpy(Out.Pixels.GetData(), O.pixels, Need);
	FPlatformMisc::MemoryBarrier(); // finish the payload read before re-checking seq
	if (O.seq != S0)
	{
		return false; // lapped mid-copy -> retry next tick
	}
	Out.Width = W; Out.Height = H; Out.Pitch = Pitch; Out.Format = Fmt; Out.Flags = Flags;
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadLegacyFrameDescriptor(uint32& InOutLastSeq,
	FAcLegacyFrameDescriptorState& Out) const
{
	if (Shared == nullptr) return false;
	const AcLegacyFrameDescriptor& D = Shared->legacy_view.descriptor;
	const uint32 S0 = D.seq;
	if ((S0 & 1u) != 0u || S0 == InOutLastSeq) return false;
	FPlatformMisc::MemoryBarrier();
	FAcLegacyFrameDescriptorState Tmp;
	Tmp.FrameVersion = D.frame_version;
	Tmp.Flags = D.flags;
	Tmp.RequestSeq = D.request_seq;
	Tmp.BridgeEpoch = D.bridge_epoch;
	Tmp.FrameSequence = D.frame_sequence;
	Tmp.Width = D.width;
	Tmp.Height = D.height;
	Tmp.Pitch = D.pitch;
	Tmp.Format = D.format;
	Tmp.ColorSpace = D.color_space;
	Tmp.SlotIndex = D.slot_index;
	Tmp.CaptureTickMs = D.capture_tick_ms;
	Tmp.Failure = D.failure;
	Tmp.PrewarmCount = D.prewarm_count;
	Tmp.DroppedFrames = D.dropped_frames;
	FPlatformMisc::MemoryBarrier();
	if (D.seq != S0) return false;
	Out = Tmp;
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadCursorState(uint32& InOutLastSeq,
	uint32 ExpectedBridgeEpoch, FAcCursorCommit& Out) const
{
	if (Shared == nullptr || ExpectedBridgeEpoch == 0u) return false;
	const AcCursorState& State = Shared->cursor_state;
	const uint32 S0 = State.seq;
	if ((S0 & 1u) != 0u || S0 == InOutLastSeq) return false;
	FPlatformMisc::MemoryBarrier();
	FAcCursorCommit Tmp;
	Tmp.BridgeEpoch = State.bridge_epoch;
	Tmp.CommitSequence = State.commit_seq;
	Tmp.ClientTickMs = State.client_tick_ms;
	Tmp.InputFence = State.input_fence;
	Tmp.SourceDid = State.source_did;
	Tmp.HotspotX = State.hotspot_x;
	Tmp.HotspotY = State.hotspot_y;
	Tmp.Role = State.role;
	Tmp.Mode = State.mode;
	Tmp.Flags = State.flags;
	Tmp.Classification = State.classification;
	Tmp.ApplicationGeneration = State.application_generation;
	Tmp.BusyCounter = State.busy_counter;
	const uint32 Reserved0 = State._reserved[0];
	const uint32 Reserved1 = State._reserved[1];
	FPlatformMisc::MemoryBarrier();
	if (State.seq != S0 || Tmp.BridgeEpoch != ExpectedBridgeEpoch ||
		Reserved0 != 0u || Reserved1 != 0u) return false;
	Out = Tmp;
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadLegacyFrame(
	const FAcLegacyFrameDescriptorState& D, uint32 ExpectedBridgeEpoch,
	uint32 ExpectedRequestSeq, uint32 AfterFrameSequence,
	FAcLegacyFrame& Out, FString& OutError) const
{
	OutError.Reset();
	AcLegacyFrameDescriptor Raw = {};
	Raw.frame_version = D.FrameVersion;
	Raw.flags = D.Flags;
	Raw.request_seq = D.RequestSeq;
	Raw.bridge_epoch = D.BridgeEpoch;
	Raw.frame_sequence = D.FrameSequence;
	Raw.width = D.Width;
	Raw.height = D.Height;
	Raw.pitch = D.Pitch;
	Raw.format = D.Format;
	Raw.color_space = D.ColorSpace;
	Raw.slot_index = D.SlotIndex;
	Raw.capture_tick_ms = D.CaptureTickMs;
	Raw.failure = D.Failure;
	Raw.prewarm_count = D.PrewarmCount;
	Raw.dropped_frames = D.DroppedFrames;
	if (AcLegacy_ValidateDescriptor(&Raw, ExpectedBridgeEpoch, ExpectedRequestSeq,
		AfterFrameSequence) != AC_LEGACY_VALIDATE_OK)
	{
		OutError = TEXT("malformed_descriptor");
		return false;
	}
	uint32 WriterPid = 0;
	if (!GetWriterPid(WriterPid) ||
		!EnsureLegacyFrameOpen(WriterPid, D.BridgeEpoch))
	{
		OutError = TEXT("mapping_unavailable");
		return false;
	}
	const AcLegacyFrameSlot& Slot = LegacyFrames->slots[D.SlotIndex];
	const uint32 S0 = Slot.seq;
	if ((S0 & 1u) != 0u)
	{
		OutError = TEXT("slot_busy");
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	const bool bIdentityMatches = AcLegacy_SlotMatchesDescriptor(&Slot, &Raw) != 0;
	if (!bIdentityMatches)
	{
		OutError = TEXT("slot_identity_mismatch");
		return false;
	}
	const uint32 Need = D.Pitch * D.Height;
	Out.Pixels.SetNumUninitialized(static_cast<int32>(Need), EAllowShrinking::No);
	FMemory::Memcpy(Out.Pixels.GetData(), Slot.pixels, Need);
	FPlatformMisc::MemoryBarrier();
	if (Slot.seq != S0)
	{
		OutError = TEXT("slot_lapped");
		return false;
	}
	static_cast<FAcLegacyFrameDescriptorState&>(Out) = D;
	return true;
}

bool FAcBridgeReader::ReadMarkers(uint32& InOutLastSeq, TArray<AcMarker>& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcMarkers& M = Shared->markers;
	const uint32 S0 = M.seq;
	if (S0 & 1u)
	{
		return false; // writer mid-update
	}
	if (S0 == InOutLastSeq)
	{
		return false; // unchanged set since our last read (dirty check)
	}
	// Acquire barrier AFTER loading seq, BEFORE reading count/markers -- both must be read
	// inside the seqlock window so a torn count can't drive an over-read.
	FPlatformMisc::MemoryBarrier();
	const uint32 Count = FMath::Min<uint32>(M.count, AC_BRIDGE_MAX_MARKERS);
	Out.SetNumUninitialized(static_cast<int32>(Count));
	if (Count > 0)
	{
		FMemory::Memcpy(Out.GetData(), M.markers, Count * sizeof(AcMarker));
	}
	FPlatformMisc::MemoryBarrier(); // finish the copy before re-checking seq
	if (M.seq != S0)
	{
		return false; // lapped mid-copy -> retry next tick
	}
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadBridgeVitals(uint32& InOutLastSeq, FAcVitalsState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcVitals& V = Shared->vitals;
	const uint32 S0 = V.seq;
	if (S0 & 1u)
	{
		return false; // writer mid-update
	}
	if (S0 == InOutLastSeq)
	{
		return false; // unchanged since our last read (dirty check)
	}
	// Acquire barrier AFTER loading seq, BEFORE reading the payload -- read inside the
	// seqlock window, then re-check seq for a lap (same contract as ReadMarkers).
	FPlatformMisc::MemoryBarrier();
	FAcVitalsState Tmp;
	Tmp.bValid = (V.flags & AC_VITALS_VALID) != 0u;
	Tmp.PlayerIid = V.player_iid;
	Tmp.HealthCurrent = V.health.current;   Tmp.HealthMax = V.health.max;
	Tmp.StaminaCurrent = V.stamina.current; Tmp.StaminaMax = V.stamina.max;
	Tmp.ManaCurrent = V.mana.current;       Tmp.ManaMax = V.mana.max;
	FPlatformMisc::MemoryBarrier(); // finish the copy before re-checking seq
	if (V.seq != S0)
	{
		return false; // lapped mid-copy -> retry next tick
	}
	Out = Tmp;
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadSelection(uint32& InOutLastSeq, FAcSelectionState& Out) const
{
	if (NativeLobby)
	{
		FAcSelectionState Selection;
		if (!NativeLobby->ReadNativeSelection(InOutLastSeq, Selection.SelectedIid, Selection.Name, Selection.Use,
			Selection.bHealthValid, Selection.HealthFraction, Selection.Mana, Selection.CastFlags))
		{
			return false;
		}
		Selection.bValid = NativeEpoch != 0;
		Selection.bHasTarget = Selection.SelectedIid != 0;
		Out = MoveTemp(Selection);
		return true;
	}
	if (Shared == nullptr)
	{
		return false;
	}
	const AcSelection& Sel = Shared->selection;
	const uint32 S0 = Sel.seq;
	if (S0 & 1u)
	{
		return false; // writer mid-update
	}
	if (S0 == InOutLastSeq)
	{
		return false; // unchanged since our last read (dirty check)
	}
	// Acquire barrier after loading seq, before the payload; re-check seq for a lap (ReadVitals).
	FPlatformMisc::MemoryBarrier();
	FAcSelectionState Tmp;
	Tmp.bValid = (Sel.flags & AC_SEL_VALID) != 0u;
	Tmp.bHasTarget = (Sel.flags & AC_SEL_HAS_TARGET) != 0u;
	Tmp.bHealthValid = (Sel.flags & AC_SEL_HEALTH_VALID) != 0u;
	Tmp.SelectedIid = Sel.selected_iid;
	Tmp.HealthFraction = Sel.health_fraction;
	Tmp.Name = AcCopyInlineName(Sel.name, AC_SELECTION_NAME_MAX);
	Tmp.Use = Shared->selection_use;
	Tmp.Mana = Shared->selection_mana;
	Tmp.CastFlags = Sel.flags & (AC_SEL_CAST_STACKED | AC_SEL_CAST_PLAYER_OR_ATTACKABLE | AC_SEL_CAST_PET);
	FPlatformMisc::MemoryBarrier(); // finish the copy before re-checking seq
	if (Sel.seq != S0)
	{
		return false; // lapped mid-copy -> retry next tick
	}
	Out = MoveTemp(Tmp);
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadSelectionIndicator(uint32& InOutLastSeq, FAcSelectionIndicatorState& Out) const
{
	AcSelectionIndicator Copy{};
	uint32 S0 = InOutLastSeq;
	if (NativeLobby)
	{
		// The native session publishes the same inputs with a change revision (#5672).
		if (!NativeLobby->CopyNativeSelectionIndicator(S0, Copy))
		{
			return false;
		}
	}
	else
	{
		if (Shared == nullptr)
		{
			return false;
		}
		const AcSelectionIndicator& Source = Shared->selection_indicator;
		S0 = Source.seq;
		if ((S0 & 1u) != 0u || S0 == InOutLastSeq)
		{
			return false; // mid-update or unchanged
		}
		FPlatformMisc::MemoryBarrier();
		Copy = Source;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != S0)
		{
			return false; // lapped mid-copy -> retry next tick
		}
	}

	FAcSelectionIndicatorState Tmp;
	Tmp.bValid = (Copy.flags & AC_SELECTION_INDICATOR_VALID) != 0u;
	Tmp.bDisplayOn = (Copy.flags & AC_SELECTION_INDICATOR_DISPLAY_ON) != 0u;
	const FLinearColor Color(Copy.color_rgba[0], Copy.color_rgba[1], Copy.color_rgba[2], Copy.color_rgba[3]);
	const FVector3f Center(Copy.sphere_center.x, Copy.sphere_center.y, Copy.sphere_center.z);
	const bool bFinite = FMath::IsFinite(Color.R) && FMath::IsFinite(Color.G) &&
		FMath::IsFinite(Color.B) && FMath::IsFinite(Color.A) && FMath::IsFinite(Center.X) &&
		FMath::IsFinite(Center.Y) && FMath::IsFinite(Center.Z) &&
		FMath::IsFinite(Copy.sphere_radius) && Copy.sphere_radius >= 0.0f;
	if ((Copy.flags & AC_SELECTION_INDICATOR_HAS_TARGET) != 0u && Copy.target_iid != 0u && bFinite)
	{
		Tmp.bHasTarget = true;
		Tmp.TargetIid = Copy.target_iid;
		Tmp.Color = Color;
		Tmp.SphereCenter = Center;
		Tmp.SphereRadius = Copy.sphere_radius;
	}
	Out = Tmp;
	InOutLastSeq = S0;
	return true;
}
