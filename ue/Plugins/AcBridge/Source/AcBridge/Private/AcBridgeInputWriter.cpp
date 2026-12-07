#include "AcBridgeInputWriter.h"
#include "AcBridgeHarnessSection.h"
#include "AcBridgeInstance.h"
#include "ac_legacy_input_policy.h"

#include "Logging/LogMacros.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAcBridgeInputWriter, Log, All);

FAcBridgeInputWriter::~FAcBridgeInputWriter()
{
	Close();
}

bool FAcBridgeInputWriter::EnsureOpen()
{
#if PLATFORM_WINDOWS
	// While the reader is on a synthetic Harness section there is no game behind what UE shows,
	// so open nothing: a live client's mailboxes are the production names below, and a gallery
	// click (Salvage, Buy, an inventory move) would otherwise reach its server (#2110). Checked
	// before the already-open early return so a writer opened before the override was armed
	// lets go of the live section too.
	const FString TestSection = AcBridgeHarnessSection::GetOverride();
	if (!TestSection.IsEmpty())
	{
		if (Shared != nullptr)
		{
			Close();
		}
		// EnsureOpen runs every frame from input and on each submit while disconnected: log once.
		static bool bLoggedHarnessRefusal = false;
		if (!bLoggedHarnessRefusal)
		{
			bLoggedHarnessRefusal = true;
			UE_LOG(LogAcBridgeInputWriter, Warning,
				TEXT("AC_BRIDGE_TEST_SECTION is set ('%s'): the input writer opens no bridge section, ")
				TEXT("so no input or action reaches a client while the override is set"),
				*TestSection);
		}
		return false;
	}
	if (Shared != nullptr)
	{
		return true;
	}

	// Open-existing only (never create): the bridge owns/creates the section. Map
	// read/write so AcBridge_WriteInput's interlocked seq bump (a read-modify-write)
	// works. Try the Global\ name first (the bridge's preferred, cross-session
	// namespace), then fall back to Local\ for a bridge that had to downgrade.
	// This game's own client when several run on the machine (#4238); instance 0 is the plain name.
	FString MutexName = AcBridgeInstance::Name(AC_BRIDGE_MUTEX_NAME);
	const FString SectionName = AcBridgeInstance::Name(AC_BRIDGE_SHMEM_NAME);
	HANDLE Handle = SectionName.IsEmpty() ? nullptr
		: OpenFileMappingW(FILE_MAP_WRITE | FILE_MAP_READ, false, *SectionName);
	if (Handle == nullptr)
	{
		const FString LocalSectionName = AcBridgeInstance::Name(AC_BRIDGE_SHMEM_NAME_LOCAL);
		Handle = LocalSectionName.IsEmpty() ? nullptr
			: OpenFileMappingW(FILE_MAP_WRITE | FILE_MAP_READ, false, *LocalSectionName);
		MutexName = AcBridgeInstance::Name(AC_BRIDGE_MUTEX_NAME_LOCAL);
	}
	if (Handle == nullptr || MutexName.IsEmpty())
	{
		if (Handle != nullptr)
		{
			CloseHandle(Handle);
		}
		return false; // bridge not injected / client not running yet
	}

	void* View = MapViewOfFile(Handle, FILE_MAP_WRITE | FILE_MAP_READ, 0, 0, sizeof(AcBridgeShared));
	if (View == nullptr)
	{
		CloseHandle(Handle);
		return false;
	}
	HANDLE InputMutex = CreateMutexW(nullptr, false, *MutexName);
	if (InputMutex == nullptr)
	{
		UnmapViewOfFile(View);
		CloseHandle(Handle);
		return false;
	}

	MappingHandle = Handle;
	InputMutexHandle = InputMutex;
	Shared = static_cast<AcBridgeShared*>(View);
	return true;
#else
	return false;
#endif
}

void FAcBridgeInputWriter::Close()
{
#if PLATFORM_WINDOWS
	// Drop any in-flight combat-toggle pulse AND deassert the bit in shared memory so a bridge
	// reload cannot latch a stale high AC_IN_COMBAT_TOGGLE as a fresh rising edge and toggle twice
	// (cross-review round 1 finding 8 / round 2 finding 5). Clearing the counter alone is not
	// enough -- the last level write may have left the bit set -- so publish a cleared bit under
	// the input mutex (best-effort; only into a section that is actually the bridge's) before
	// unmapping.
	PendingCombatToggleFrames = 0;
	// Bounded wait (not a zero-timeout try): if the mutex is momentarily contended we still want
	// to clear the bit, since leaving it set lets a reloaded bridge latch it as a fresh edge
	// (round-2 finding 5). 250 ms is ample on the single render thread at teardown.
	if (Shared != nullptr && TryLockInput(250u))
	{
		if (Shared->control.magic == AC_BRIDGE_MAGIC &&
			Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION)
		{
			Shared->input.buttons &= ~static_cast<uint32>(AC_IN_COMBAT_TOGGLE);
		}
		UnlockInput();
	}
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
	if (InputMutexHandle != nullptr)
	{
		CloseHandle(InputMutexHandle);
		InputMutexHandle = nullptr;
	}
#endif
}

bool FAcBridgeInputWriter::TryLockInput(uint32 WaitMilliseconds)
{
#if PLATFORM_WINDOWS
	if (InputMutexHandle == nullptr)
	{
		return false;
	}
	const DWORD WaitResult = WaitForSingleObject(
		static_cast<HANDLE>(InputMutexHandle), WaitMilliseconds);
	return WaitResult == WAIT_OBJECT_0 || WaitResult == WAIT_ABANDONED;
#else
	return false;
#endif
}

void FAcBridgeInputWriter::UnlockInput()
{
#if PLATFORM_WINDOWS
	if (InputMutexHandle != nullptr)
	{
		ReleaseMutex(static_cast<HANDLE>(InputMutexHandle));
	}
#endif
}

void FAcBridgeInputWriter::Write(uint32 Flags, uint32 Buttons, float DesiredHeadingDeg,
	uint32 AttackHeight)
{
	if (Shared == nullptr)
	{
		return;
	}
	if (!TryLockInput())
	{
		return;
	}
	// Only write into a section that is actually the bridge's AND matches our contract
	// version (the input struct's offset could move on a bump), lest we scribble on a
	// stale/foreign/mismatched mapping.
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return;
	}
	// C1d-A: hold the combat/peace toggle set across a few writes so the bridge's rising-edge
	// detector (ApplyCombatToggle, ~100 Hz) reliably observes it. Decremented per write; released
	// automatically when it reaches 0, producing exactly one rising then falling edge -> one
	// ToggleCombatMode. The funnel for every button write, so it covers all Tick paths.
	if (PendingCombatToggleFrames > 0)
	{
		Buttons |= AC_IN_COMBAT_TOGGLE;
		--PendingCombatToggleFrames;
	}
	AcBridge_WriteInput(Shared, Flags, Buttons, 0.0f, DesiredHeadingDeg, AttackHeight);
	UnlockInput();
}

bool FAcBridgeInputWriter::RequestCombatToggle(int32 Frames)
{
	if (Shared == nullptr)
	{
		return false;
	}
	if (!TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	// Extend (never shorten) any pulse already in flight; clamp to a sane bound.
	const int32 Clamped = FMath::Clamp(Frames, 1, 240);
	PendingCombatToggleFrames = FMath::Max(PendingCombatToggleFrames, Clamped);
	UnlockInput();
	NoteCommand();
	return true;
}

void FAcBridgeInputWriter::RequestObjectCommand(uint32 Verb, uint32 ObjectId)
{
	if (Shared == nullptr)
	{
		return;
	}
	if (!TryLockInput())
	{
		return;
	}
	// Same guard as Write(): only touch a section that is the bridge's and matches
	// our contract version (iid/seq were _reserved before v18, the verb before v19).
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return;
	}
	AcBridge_RequestObjectCommand(Shared, Verb, ObjectId);
	UnlockInput();
	NoteCommand();
}

void FAcBridgeInputWriter::RequestReady(uint32 Landblock)
{
	if (Shared == nullptr)
	{
		return;
	}
	if (!TryLockInput())
	{
		return;
	}
	// Same guard as the other one-shots: only touch the bridge's section at our contract
	// version (ue_ready_* were absent before v27).
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return;
	}
	AcBridge_PublishReady(Shared, Landblock);
	UnlockInput();
}

bool FAcBridgeInputWriter::SetFastPortal(bool bEnabled)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	AcBridge_SetFastPortal(Shared, bEnabled ? 1 : 0);
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::RequestAnimationEmote(uint32 MotionId)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	const bool bPublished = AcBridge_RequestAnimationEmote(Shared, MotionId) != 0;
	UnlockInput();
	if (bPublished)
	{
		NoteCommand();
	}
	return bPublished;
}

bool FAcBridgeInputWriter::QueueRetailAction(uint32 Action, uint32 InputMap, bool bStart)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	const bool bQueued = AcBridge_QueueRetailAction(&Shared->retail_actions, Action, InputMap,
		bStart ? AC_RETAIL_ACTION_START : 0u) != 0;
	UnlockInput();
	if (bQueued)
	{
		NoteCommand();
	}
	return bQueued;
}

bool FAcBridgeInputWriter::RequestSpellCast(uint32 SpellId)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	const bool bPublished = AcBridge_RequestSpellCast(Shared, SpellId) != 0;
	UnlockInput();
	if (bPublished)
	{
		NoteCommand();
	}
	return bPublished;
}

bool FAcBridgeInputWriter::RequestSpellSelection(uint32 SpellId)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	const bool bPublished = AcBridge_RequestSpellSelection(Shared, SpellId) != 0;
	UnlockInput();
	if (bPublished)
	{
		NoteCommand();
	}
	return bPublished;
}

bool FAcBridgeInputWriter::RequestFavoriteSpellCast(uint32 SpellId)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	const bool bPublished = AcBridge_RequestFavoriteSpellCast(Shared, SpellId) != 0;
	UnlockInput();
	if (bPublished)
	{
		NoteCommand();
	}
	return bPublished;
}

bool FAcBridgeInputWriter::RequestAttackPower(float Power)
{
	if (Shared == nullptr || !FMath::IsFinite(Power) || Power < 0.0f || Power > 1.0f ||
		!TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	const bool bPublished = AcBridge_RequestAttackPower(Shared, Power) != 0;
	UnlockInput();
	return bPublished;
}

bool FAcBridgeInputWriter::RequestChatCommand(const FString& Command)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	bool bPublished = false;
	if (Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION)
	{
		FTCHARToUTF8 Utf8(*Command);
		bPublished = AcBridge_RequestChatCommand(Shared, Utf8.Get()) != 0;
	}
	UnlockInput();
	if (bPublished)
	{
		NoteCommand();
	}
	return bPublished;
}

bool FAcBridgeInputWriter::RequestLogoff()
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	// Same version guard as the other one-shots: only touch the bridge's section at our
	// contract version (logoff_seq was absent before v54, so at any other version this
	// offset belongs to a different field).
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	const bool bPublished = AcBridge_RequestLogoff(Shared) != 0;
	UnlockInput();
	if (bPublished)
	{
		NoteCommand();
	}
	return bPublished;
}

bool FAcBridgeInputWriter::WriteLegacyViewControl(bool bConsumerReady,
	bool bRequested, uint32 RequestSeq, bool bHideClientUi)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	const uint32 Flags = AcBridge_LegacyControlFlags(bConsumerReady ? 1 : 0, bRequested ? 1 : 0,
		RequestSeq, bHideClientUi ? 1 : 0);
#if PLATFORM_WINDOWS
	const uint32 HeartbeatMs = bConsumerReady ? static_cast<uint32>(GetTickCount()) : 0u;
#else
	const uint32 HeartbeatMs = 0u;
#endif
	AcBridge_WriteLegacyControl(&Shared->legacy_view.control, Flags,
		(Flags & AC_LEGACY_CONTROL_REQUESTED) != 0u ? RequestSeq : 0u,
		HeartbeatMs);
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::WriteClientDisplayRequest(uint32 Width, uint32 Height)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	AcBridge_WriteClientDisplayRequest(&Shared->client_display, Width, Height);
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::WriteRetailCameraRequest(bool bEnabled, uint32 CellId, const float Origin[3],
	const float Rotation[4], float VerticalFov)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	AcBridge_WriteRetailCameraRequest(&Shared->retail_camera.request,
		bEnabled ? AC_RETAIL_CAMERA_ENABLED : 0u, CellId, Origin, Rotation, VerticalFov);
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::ReadRetailCameraStatus(uint32& OutState, uint32& OutRequestSeq,
	uint32& OutHeldFrames) const
{
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	AcRetailCameraStatus Status{};
	if (!AcBridge_ReadRetailCameraStatus(&Shared->retail_camera.status, &Status))
	{
		return false;
	}
	OutState = Status.state;
	OutRequestSeq = Status.request_seq;
	OutHeldFrames = Status.held_frames;
	return true;
}

bool FAcBridgeInputWriter::WriteAudioRequest(uint32 ModeGen, uint32 DesiredMode)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return false;
	}
	// Seqlock write (UE is the sole writer of AcAudioRequest): write_seq odd (update in
	// progress) -> store the fields -> write_seq even (published). Matches the bridge's
	// ReadRequest, which skips an odd seq and re-reads for a stable snapshot. NORMALIZE the base to
	// even first (& ~1u): if a prior writer died mid-write leaving write_seq ODD, `+1` would land
	// on an even value (briefly exposing a half-written request) and then leave it ODD forever, so
	// the bridge would reject every subsequent read as "writer in progress" (rv-19824-12 finding 2).
	AcAudioRequest& Req = Shared->audio_request;
	const uint32 Base = Req.write_seq & ~1u; // even base regardless of a stranded odd seq
	Req.write_seq = Base + 1u; // odd: update in progress
	FPlatformMisc::MemoryBarrier();
	Req.mode_gen = ModeGen;
	Req.desired_mode = DesiredMode;
	Req._reserved = 0u;
	FPlatformMisc::MemoryBarrier();
	Req.write_seq = Base + 2u; // even: published
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::SubmitLegacyInput(AcLegacyInputEvent Event,
	uint32& OutSequence)
{
	OutSequence = 0u;
	if (Shared == nullptr || Event.bridge_epoch == 0u ||
		Event.mode_generation == 0u || !TryLockInput(2u))
	{
		return false;
	}
	AcLegacyInput& Channel = Shared->legacy_input;
	const bool bValid = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Shared->inventory_extension.header.bridge_epoch == Event.bridge_epoch &&
		(Channel.status_flags & AC_LEGACY_INPUT_STATUS_READY) != 0u &&
		Channel.failure == AC_LEGACY_INPUT_FAILURE_NONE;
	if (!bValid)
	{
		UnlockInput();
		return false;
	}
#if PLATFORM_WINDOWS
	Event.source_tick_ms = static_cast<uint32>(GetTickCount());
#else
	Event.source_tick_ms = 0u;
#endif
	const uint32 WriteSeq = Channel.event_write_seq;
	const uint32 ReadSeq = static_cast<uint32>(FPlatformAtomics::InterlockedCompareExchange(
		reinterpret_cast<volatile int32*>(&Channel.event_read_seq), 0, 0));
	if (!AcLegacyInput_CanPublish(WriteSeq, ReadSeq))
	{
		UnlockInput();
		return false;
	}
	const uint32 Sequence = AcLegacyInput_NextSequence(WriteSeq);
	Event.sequence = Sequence;
	Channel.events[AcLegacyInput_SlotIndex(Sequence)] = Event;
	_ReadWriteBarrier();
	FPlatformAtomics::InterlockedExchange(
		reinterpret_cast<volatile int32*>(&Channel.event_write_seq),
		static_cast<int32>(Sequence));
	OutSequence = Sequence;
	UnlockInput();
	return true;
}

uint32 FAcBridgeInputWriter::DrainLegacyInputResults(
	TArray<AcLegacyInputResult>& Out, uint32& OutStatusFlags,
	uint32& OutFailure, uint32& OutCursorDid, uint32& OutCursorSeq)
{
	if (Shared == nullptr || !TryLockInput())
	{
		return 0u;
	}
	AcLegacyInput& Channel = Shared->legacy_input;
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		UnlockInput();
		return 0u;
	}
	OutStatusFlags = Channel.status_flags;
	OutFailure = Channel.failure;
	OutCursorDid = Channel.cursor_did;
	OutCursorSeq = Channel.cursor_seq;
	uint32 ReadSeq = Channel.result_read_seq;
	const uint32 WriteSeq = static_cast<uint32>(FPlatformAtomics::InterlockedCompareExchange(
		reinterpret_cast<volatile int32*>(&Channel.result_write_seq), 0, 0));
	if (AcLegacyInput_QueueDepth(WriteSeq, ReadSeq) >
		AC_LEGACY_INPUT_CAPACITY)
	{
		UnlockInput();
		return 0u;
	}
	const int32 Before = Out.Num();
	while (ReadSeq != WriteSeq)
	{
		const uint32 Publication = AcLegacyInput_NextSequence(ReadSeq);
		_ReadWriteBarrier();
		Out.Add(Channel.results[AcLegacyInput_SlotIndex(Publication)]);
		ReadSeq = Publication;
	}
	FPlatformAtomics::InterlockedExchange(
		reinterpret_cast<volatile int32*>(&Channel.result_read_seq),
		static_cast<int32>(ReadSeq));
	UnlockInput();
	return static_cast<uint32>(Out.Num() - Before);
}

void FAcBridgeInputWriter::WriteDebug(uint32 Flags, const FVector3f& SunDir,
                                      const FVector3f& SunColor, const FVector3f& AmbientColor)
{
	if (Shared == nullptr)
	{
		return;
	}
	// Same guard as Write(): only touch a section that is the bridge's and matches
	// our contract version (debug block offset moved between versions).
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return;
	}
	const AcVec3 Dir = { SunDir.X, SunDir.Y, SunDir.Z };
	const AcVec3 Sun = { SunColor.X, SunColor.Y, SunColor.Z };
	const AcVec3 Amb = { AmbientColor.X, AmbientColor.Y, AmbientColor.Z };
	AcBridge_WriteDebugControl(Shared, Flags, Dir, Sun, Amb);
}
