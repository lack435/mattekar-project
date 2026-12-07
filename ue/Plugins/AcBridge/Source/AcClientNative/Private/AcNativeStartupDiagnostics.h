#pragma once

#include "AcCore/AcTransportConnection.h"
#include "AcNativeSessionTypes.h"
#include "HAL/CriticalSection.h"

#include <atomic>

namespace AcCore
{
	class FShadowState;
	struct FInboundDispatchObservation;
	struct FInboundMessage;
	enum class EInboundDecode : uint8_t;
}
enum class EAcNativeFrameGate : uint8;

enum class EAcNativeLoginMark : uint8
{
	DnsResolved,
	SocketReady,
	Challenge,
	Cookie,
	Confirmed,
	FirstMessage,
	DatInterrogation,
	DatEndSent,
	RosterDecoded,
	Count,
};

// A single login attempt owns these counters. Login observations are transport-thread only.
// Entry observations are shared with the game thread until it hands off the first frame.
class FAcNativeStartupDiagnostics final
{
public:
	void BeginLogin(uint16 Port);
	void MarkLogin(EAcNativeLoginMark Mark);
	void RecordPump(double Now);
	void RecordTransport(const AcCore::FTransportStep& Step);
	void RecordSend(AcCore::ETransportState State, bool bSent);
	void FinishLogin(bool bRoster, EAcNativeSessionPhase Phase, AcCore::ETransportState State,
		EAcNativeSessionError Error);

	void ObservePhase(EAcNativeSessionPhase Phase, EAcNativeSessionError Error);
	bool IsTrackingEntry() const { return bEntryPending.load(); }
	uint32 Admit(const AcCore::FTransportMessage& Message, uint32 SelectedId);
	void Reduce(uint32 Admission, const AcCore::FInboundMessage& Message, uint32 SelectedId,
		AcCore::EInboundDecode Decode, const AcCore::FInboundDispatchObservation& Observation,
		const AcCore::FShadowState& World, bool bReplay = false);
	void ObserveFrameGate(EAcNativeFrameGate Gate);
	void ObservePublishedFrame(uint32 Epoch);
	void ReportIfStalled(double Now);

private:
	int32 ElapsedMilliseconds(double Now) const;
	void WriteEntry(const TCHAR* Outcome, uint32 Epoch, EAcNativeSessionError Error, double Now, bool bWarning = false);
	static constexpr uint32 ReceiveSlots = 8;
	static constexpr uint32 EntrySlots = 12;

	struct FReceiveSample
	{
		AcCore::FTransportReceiveObservation Header;
		uint32 Ordinal = 0;
		uint8 PortGroup = 0;
	};
	struct FEntrySample
	{
		uint32 Ordinal = 0;
		uint32 Opcode = 0;
		uint32 Event = 0;
		uint16 Queue = 0;
		uint16 WireInstance = 0;
		uint16 WirePosition = 0;
		uint16 WireTeleport = 0;
		uint16 Instance = 0;
		uint16 Position = 0;
		uint16 Teleport = 0;
		uint8 Placement = 0; // player object, position bit, cell and setup
		uint8 Decode = 0;
		uint8 Disposition = 0;
		bool bReduced = false;
	};

	uint32 Attempt = 0;
	double LoginStart = 0.0;
	bool bLoginActive = false;
	uint16 LoginPort = 0;
	int32 LoginMarks[static_cast<uint8>(EAcNativeLoginMark::Count)]{};
	uint32 PortReceived[3]{};
	uint32 PortRejected[3]{};
	uint32 ReceiveResults[static_cast<uint8>(AcCore::ETransportReceiveResult::Count)]{};
	uint32 ReceiveCount = 0;
	uint32 LastSequence = 0;
	uint32 HighestSequence = 0;
	uint32 ConfirmationSequence = 0;
	uint32 ConfirmationFlags = 0;
	uint32 InitialSends[2]{};
	uint32 FailedSends[2]{};
	double LastPump = 0.0;
	double MaximumPumpGap = 0.0;
	AcCore::ETransportState LastOpenTransport = AcCore::ETransportState::Idle;
	FReceiveSample ReceiveSamples[ReceiveSlots]{};

	std::atomic<bool> bEntryPending{false};
	FCriticalSection EntryMutex;
	double EntryStart = 0.0;
	double WorldEntered = 0.0;
	int32 FirstQueueTen = -1;
	int32 FirstFrameReady = -1;
	uint32 Admitted = 0;
	uint32 QueueTenAdmissions = 0;
	uint32 EntrySampleCount = 0;
	uint32 ReplayCount = 0;
	uint32 LocalEvictions = 0;
	uint32 GateTransitions = 0;
	EAcNativeFrameGate FirstGate{};
	EAcNativeFrameGate LastGate{};
	bool bReportedStall = false;
	FEntrySample EntrySamples[EntrySlots]{};
};
