#include "AcNativeDecalChannel.h"

#include "AcCore/AcConfirmationMessages.h"
#include "AcCore/AcMotionMessages.h"
#include "Containers/StringConv.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Guid.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "ac_decal_message_ring.h"
#include "ac_decal_markers.h"
#include "Windows/HideWindowsPlatformTypes.h"
#endif

// The installed helper answers on a render frame after a 250 ms wait. A slow
// or absent sidecar must leave the same native question available to the player.
static constexpr double DecalConfirmationGraceSeconds = 0.75;

FAcNativeDecalChannel::~FAcNativeDecalChannel()
{
	Close();
}

bool FAcNativeDecalChannel::Open()
{
#if PLATFORM_WINDOWS
	const uint32 ProcessId = FPlatformProcess::GetCurrentProcessId();
	FILETIME Created{}, Exited{}, Kernel{}, User{};
	if (!GetProcessTimes(GetCurrentProcess(), &Created, &Exited, &Kernel, &User))
	{
		return false;
	}
	const uint64 Start = (static_cast<uint64>(Created.dwHighDateTime) << 32) | Created.dwLowDateTime;
	Endpoint = FString::Printf(TEXT("%u.%s"), ProcessId, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!Actions.Open(FString(AcDecal::ActionsPrefix) + Endpoint))
	{
		Endpoint.Reset();
		return false;
	}
	const FString RingName = FString(AcDecal::MessagesPrefix) + Endpoint;
	constexpr uint32 RingBytes = sizeof(AcDecal::FNativeMessageSection);
	RingMapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
		RingBytes, *RingName);
	if (RingMapping && GetLastError() != ERROR_ALREADY_EXISTS)
	{
		Ring = static_cast<AcDecal::FNativeMessageSection*>(
			MapViewOfFile(RingMapping, FILE_MAP_WRITE | FILE_MAP_READ, 0, 0, RingBytes));
	}
	if (!Ring)
	{
		Close();
		return false;
	}
	AcMessageRing_WriterInitSized(&Ring->Header, ProcessId, Start, AcDecal::NativeMessageDataBytes);
	// Bounded by the section's log: past it the log overflows rather than growing.
	ReplayLog = AcCore::FDecalReplayLog(AcDecal::NativeReplayLogBytes);
	AnsweredReplayRequest = 0;
	const FString OverlayName = FString(AcDecal::OverlayPrefix) + Endpoint;
	OverlayMapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
		static_cast<DWORD>(AcDecal::OverlaySectionBytes >> 32), static_cast<DWORD>(AcDecal::OverlaySectionBytes),
		*OverlayName);
	AcDecal::FOverlayHeader* Overlay = nullptr;
	if (OverlayMapping && GetLastError() != ERROR_ALREADY_EXISTS)
	{
		Overlay = static_cast<AcDecal::FOverlayHeader*>(
			MapViewOfFile(OverlayMapping, FILE_MAP_WRITE | FILE_MAP_READ, 0, 0, sizeof(AcDecal::FOverlayHeader)));
	}
	if (!Overlay)
	{
		Close();
		return false;
	}
	Overlay->Control.Version = AcDecal::OverlayVersion;
	UnmapViewOfFile(Overlay);
	// The plugins' D3DService world markers (#5544): the sidecar publishes, UE's marker mirror reads.
	const FString MarkersName = FString(AcDecal::MarkersPrefix) + Endpoint;
	MarkersMapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
		sizeof(AcDecal::FMarkersSection), *MarkersName);
	AcDecal::FMarkersHeader* Markers = nullptr;
	if (MarkersMapping && GetLastError() != ERROR_ALREADY_EXISTS)
	{
		Markers = static_cast<AcDecal::FMarkersHeader*>(
			MapViewOfFile(MarkersMapping, FILE_MAP_WRITE | FILE_MAP_READ, 0, 0, sizeof(AcDecal::FMarkersHeader)));
	}
	if (!Markers)
	{
		Close();
		return false;
	}
	Markers->Version = AcDecal::MarkersVersion;
	UnmapViewOfFile(Markers);
	return true;
#else
	return false;
#endif
}

void FAcNativeDecalChannel::Close()
{
	ReleaseAutorun();
	ReleasePluginMotion();
	Actions.Close();
#if PLATFORM_WINDOWS
	if (Ring)
	{
		_InterlockedExchange(reinterpret_cast<volatile long*>(&Ring->Header.writer_pid), 0);
		UnmapViewOfFile(Ring);
		Ring = nullptr;
	}
	if (RingMapping)
	{
		CloseHandle(RingMapping);
		RingMapping = nullptr;
	}
	if (OverlayMapping)
	{
		CloseHandle(OverlayMapping);
		OverlayMapping = nullptr;
	}
	if (MarkersMapping)
	{
		CloseHandle(MarkersMapping);
		MarkersMapping = nullptr;
	}
#endif
	Confirmations.Reset();
	Endpoint.Reset();
}

AcDecal::EResult FAcNativeDecalChannel::SetAutorun(bool bEnabled)
{
	using AcDecal::EResult;
#if PLATFORM_WINDOWS
	const bool bWasActive = IsAutorunActive();
	if (!bEnabled && !bWasActive)
	{
		return EResult::Succeeded;
	}
	const uint32 ClientProcess = Actions.GetClientProcessId();
	if (!ClientProcess)
	{
		return EResult::Unavailable;
	}
	if (bWasActive)
	{
		if (ClientProcess != AutorunProcessId)
		{
			return EResult::Refused;
		}
		if (!bEnabled)
		{
			ReleaseAutorun();
		}
		return EResult::Succeeded;
	}
	AutorunProcess = OpenProcess(SYNCHRONIZE, false, ClientProcess);
	AutorunProcessId = AutorunProcess ? ClientProcess : 0;
	return IsAutorunActive() ? EResult::Succeeded : EResult::Unavailable;
#else
	return EResult::Unsupported;
#endif
}

bool FAcNativeDecalChannel::IsAutorunActive()
{
#if PLATFORM_WINDOWS
	if (AutorunProcess)
	{
		if (WaitForSingleObject(AutorunProcess, 0) == WAIT_TIMEOUT)
		{
			return true;
		}
		ReleaseAutorun();
	}
#endif
	return false;
}

void FAcNativeDecalChannel::ReleaseAutorun()
{
#if PLATFORM_WINDOWS
	if (AutorunProcess)
	{
		CloseHandle(AutorunProcess);
		AutorunProcess = nullptr;
	}
#endif
	AutorunProcessId = 0;
}

AcDecal::EResult FAcNativeDecalChannel::SetPluginMotion(uint32 Buttons)
{
	using AcDecal::EResult;
	if (Buttons & ~AcDecal::PluginMotionButtons)
	{
		return EResult::InvalidArgument;
	}
#if PLATFORM_WINDOWS
	ReleasePluginMotion();
	if (!(Buttons & ~AcDecal::PluginMotionRun))
	{
		return EResult::Succeeded;
	}
	const uint32 ClientProcess = Actions.GetClientProcessId();
	MotionProcess = ClientProcess ? OpenProcess(SYNCHRONIZE, false, ClientProcess) : nullptr;
	if (!MotionProcess)
	{
		return EResult::Unavailable;
	}
	PluginMotion = Buttons;
	return EResult::Succeeded;
#else
	return EResult::Unsupported;
#endif
}

uint32 FAcNativeDecalChannel::GetPluginMotion()
{
#if PLATFORM_WINDOWS
	if (MotionProcess && WaitForSingleObject(MotionProcess, 0) != WAIT_TIMEOUT)
	{
		ReleasePluginMotion();
	}
#endif
	return PluginMotion;
}

void FAcNativeDecalChannel::ReleasePluginMotion()
{
#if PLATFORM_WINDOWS
	if (MotionProcess)
	{
		CloseHandle(MotionProcess);
		MotionProcess = nullptr;
	}
#endif
	PluginMotion = 0;
}

uint32 FAcNativeDecalChannel::Record(uint8 Direction, uint16 Queue, const uint8* Bytes, uint32 Size)
{
#if PLATFORM_WINDOWS
	if (Ring && AcMessageRing_WriteSized(&Ring->Header, Ring->Data, AcDecal::NativeMessageDataBytes, Direction, Queue,
		FPlatformTime::Seconds(), Bytes, Size))
	{
		const uint32 Sequence = Ring->Header.records_committed;
		ReplayLog.Observe(Sequence, Direction, Queue, Bytes, Size);
		return Sequence;
	}
#endif
	return 0;
}

bool FAcNativeDecalChannel::ServiceReplayLog(uint64& OutBytes, uint32& OutRecords, bool& bOutComplete)
{
#if PLATFORM_WINDOWS
	const uint32 RequestId = Ring ? Ring->ReplayLog.RequestId : 0u;
	if (!RequestId || RequestId == AnsweredReplayRequest)
	{
		return false;
	}
	AnsweredReplayRequest = RequestId;
	const std::vector<const AcCore::FReplayRecord*> Records = ReplayLog.GetRecords();
	const bool bComplete = AcDecal::WriteReplayLog(Ring->ReplayLog, RequestId, Ring->Header.epoch, Ring->Header.commit_cursor,
		Records, [](const AcCore::FReplayRecord* Record, uint32_t& OutSequence, uint8_t& OutDirection, uint16_t& OutQueue,
			const uint8_t*& OutBytes, uint32_t& OutSize)
		{
			OutSequence = Record->Sequence;
			OutDirection = Record->Direction;
			OutQueue = Record->Queue;
			OutBytes = Record->Bytes.data();
			OutSize = static_cast<uint32_t>(Record->Bytes.size());
		}, ReplayLog.IsOverflowed());
	OutBytes = ReplayLog.GetPayloadBytes();
	OutRecords = static_cast<uint32>(ReplayLog.GetRecordCount());
	bOutComplete = bComplete;
	return true;
#else
	return false;
#endif
}

void FAcNativeDecalChannel::RecordVendorClose(uint32 VendorId)
{
	const AcDecal::FNotice Notice{AcDecal::ENotice::VendorClosed, VendorId};
	Record(AcDecal::LocalNoticeDirection, 0, reinterpret_cast<const uint8*>(&Notice), sizeof(Notice));
}

void FAcNativeDecalChannel::PublishSelection(uint32 ObjectId)
{
#if PLATFORM_WINDOWS
	if (Ring && Ring->SelectedObjectId != ObjectId)
	{
		_InterlockedExchange(reinterpret_cast<volatile long*>(&Ring->SelectedObjectId), static_cast<long>(ObjectId));
	}
#endif
}

void FAcNativeDecalChannel::PublishGameClock(double Seconds)
{
#if PLATFORM_WINDOWS
	if (Ring)
	{
		AcDecal::WriteGameClock(Ring->GameClockBits, Seconds);
	}
#endif
}

void FAcNativeDecalChannel::PublishBusyState(AcDecal::EBusyState State, uint32 ItemId)
{
#if PLATFORM_WINDOWS
	if (Ring)
	{
		const bool bIdle = State == AcDecal::EBusyState::Idle;
		AcDecal::WriteBusyState(Ring->BusyStateBits, {State, bIdle ? 0u : ItemId});
	}
#endif
}

AcDecal::EBusyState AcNativeDecalBusyState(AcCore::EInventoryActionType Type, bool bItemOwned)
{
	using AcCore::EInventoryActionType;
	AcDecal::EBusyState State = AcDecal::EBusyState::Idle;
	switch (Type)
	{
	case EInventoryActionType::MergeStacks:
		State = AcDecal::EBusyState::CombineStack;
		break;
	case EInventoryActionType::SplitToContainer:
	case EInventoryActionType::SplitToGround:
	case EInventoryActionType::SplitToWield:
		State = AcDecal::EBusyState::SplitStack;
		break;
	case EInventoryActionType::PutInContainer:
		State = bItemOwned ? AcDecal::EBusyState::Move : AcDecal::EBusyState::PickUp;
		break;
	case EInventoryActionType::Drop:
		State = AcDecal::EBusyState::Drop;
		break;
	case EInventoryActionType::GetAndWield:
		State = AcDecal::EBusyState::Equip;
		break;
	default:
		break;
	}
	return State;
}

void FAcNativeDecalChannel::PublishPlayerPose(uint32 ObjectId, const AcCore::FObjectPosition& Position)
{
#if PLATFORM_WINDOWS
	if (Ring)
	{
		AcDecal::WritePlayerPose(Ring->PlayerPose, {ObjectId, Position.CellId,
			{Position.Origin.X, Position.Origin.Y, Position.Origin.Z},
			{Position.Rotation.W, Position.Rotation.X, Position.Rotation.Y, Position.Rotation.Z}});
	}
#endif
}

void FAcNativeDecalChannel::ResetCharacter()
{
	PublishSelection(0);
	PublishBusyState(AcDecal::EBusyState::Idle, 0);
	PublishPlayerPose(0, {});
	Confirmations.Reset();
	ReleaseAutorun();
	ReleasePluginMotion();
}

void FAcNativeDecalChannel::RecordChatCommand(uint32 Sequence, const FString& Line)
{
	const AcDecal::FNotice Notice{AcDecal::ENotice::ChatCommand, Sequence};
	const int32 Characters = FMath::Min(Line.Len(), static_cast<int32>(AcDecal::ChatCommandMaxChars));
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(sizeof(Notice) + Characters * sizeof(uint16));
	FMemory::Memcpy(Bytes.GetData(), &Notice, sizeof(Notice));
	uint16* Text = reinterpret_cast<uint16*>(Bytes.GetData() + sizeof(Notice));
	for (int32 Index = 0; Index < Characters; ++Index)
	{
		Text[Index] = static_cast<uint16>(Line[Index]);
	}
	Record(AcDecal::LocalNoticeDirection, 0, Bytes.GetData(), static_cast<uint32>(Bytes.Num()));
}

bool FAcNativeDecalChannel::RecordServerChat(uint32 Sequence, const uint8* Bytes, uint32 Size)
{
	const AcDecal::FNotice Notice{AcDecal::ENotice::ServerChat, Sequence};
	if (Size > MAX_int32 - sizeof(Notice))
	{
		return false;
	}
	TArray<uint8> Payload;
	Payload.Append(reinterpret_cast<const uint8*>(&Notice), sizeof(Notice));
	Payload.Append(Bytes, static_cast<int32>(Size));
	return Record(AcDecal::LocalNoticeDirection, 0, Payload.GetData(), static_cast<uint32>(Payload.Num())) != 0;
}

bool FAcNativeDecalChannel::RecordServerChatLine(uint32 Sequence, uint32 ChatType, const FString& Line)
{
	if (Line.IsEmpty())
	{
		return false;
	}
	const AcDecal::FNotice Notice{AcDecal::ENotice::ServerChatLine, Sequence};
	int32 Characters = FMath::Min(Line.Len(), static_cast<int32>(AcDecal::ChatTextMaxChars));
	// A cut between a surrogate pair would hand plugins invalid UTF-16; end before the pair instead.
	if (Characters < Line.Len() && StringConv::IsHighSurrogate(Line[Characters - 1]))
	{
		--Characters;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(sizeof(Notice) + sizeof(ChatType) + Characters * sizeof(uint16));
	FMemory::Memcpy(Bytes.GetData(), &Notice, sizeof(Notice));
	FMemory::Memcpy(Bytes.GetData() + sizeof(Notice), &ChatType, sizeof(ChatType));
	uint16* Units = reinterpret_cast<uint16*>(Bytes.GetData() + sizeof(Notice) + sizeof(ChatType));
	for (int32 Index = 0; Index < Characters; ++Index)
	{
		Units[Index] = static_cast<uint16>(Line[Index]);
	}
	return Record(AcDecal::LocalNoticeDirection, 0, Bytes.GetData(), static_cast<uint32>(Bytes.Num())) != 0;
}

void FAcNativeDecalChannel::RecordChatClick(uint32 Id, const FString& Text)
{
	const AcDecal::FNotice Notice{AcDecal::ENotice::ChatClick, Id};
	const int32 Characters = FMath::Min(Text.Len(), static_cast<int32>(AcDecal::ChatCommandMaxChars));
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(sizeof(Notice) + Characters * sizeof(uint16));
	FMemory::Memcpy(Bytes.GetData(), &Notice, sizeof(Notice));
	uint16* Units = reinterpret_cast<uint16*>(Bytes.GetData() + sizeof(Notice));
	for (int32 Index = 0; Index < Characters; ++Index)
	{
		Units[Index] = static_cast<uint16>(Text[Index]);
	}
	Record(AcDecal::LocalNoticeDirection, 0, Bytes.GetData(), static_cast<uint32>(Bytes.Num()));
}

TOptional<uint32> FAcNativeDecalChannel::ObserveConfirmation(const AcCore::FConfirmationEvent& Event,
	uint32 RecordSequence, double Now)
{
	TOptional<uint32> PreviouslyDeferred;
	if (Event.Envelope.EventType == AcCore::ConfirmationDoneEventType)
	{
		const FConfirmation* Current = Confirmations.Find(Event.Type);
		if (Current && Current->Context == Event.Context)
		{
			Confirmations.Remove(Event.Type);
		}
	}
	else
	{
		const FConfirmation* Previous = Confirmations.Find(Event.Type);
		if (Previous && Previous->PresentAfter > 0.0 && (Previous->Context != Event.Context || !RecordSequence))
		{
			PreviouslyDeferred = Previous->Context;
		}
		if (RecordSequence)
		{
			const double PresentAfter = Previous && Previous->Context == Event.Context
				? Previous->PresentAfter : Now + DecalConfirmationGraceSeconds;
			Confirmations.Add(Event.Type, FConfirmation{Event.Context, RecordSequence, PresentAfter});
		}
		else
		{
			Confirmations.Remove(Event.Type);
		}
	}
	return PreviouslyDeferred;
}

uint32 FAcNativeDecalChannel::GetConfirmationRecord(uint32 Type, uint32 Context) const
{
	const FConfirmation* Current = Confirmations.Find(Type);
	return Current && Current->Context == Context ? Current->RecordSequence : 0;
}

void FAcNativeDecalChannel::ConsumeConfirmation(uint32 Type)
{
	Confirmations.Remove(Type);
}

bool FAcNativeDecalChannel::IsPromptDeferred(uint32 Type, uint32 Context) const
{
	const FConfirmation* Current = Confirmations.Find(Type);
	return Current && Current->Context == Context && Current->PresentAfter > 0.0;
}

bool FAcNativeDecalChannel::PresentConfirmation(uint32 Type, uint32 Context)
{
	FConfirmation* Current = Confirmations.Find(Type);
	if (!Current || Current->Context != Context || Current->PresentAfter <= 0.0)
	{
		return false;
	}
	Current->PresentAfter = 0.0;
	return true;
}

void FAcNativeDecalChannel::PresentExpiredConfirmations(double Now, TFunctionRef<void(uint32, uint32)> OnVisible)
{
	for (TPair<uint32, FConfirmation>& Entry : Confirmations)
	{
		if (Entry.Value.PresentAfter > 0.0 && Now >= Entry.Value.PresentAfter)
		{
			Entry.Value.PresentAfter = 0.0;
			OnVisible(Entry.Key, Entry.Value.Context);
		}
	}
}
