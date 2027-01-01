#pragma once

#include "AcCore/AcCoreApi.h"

#include "AcCore/AcTransportLogin.h"

#include <map>

namespace AcCore
{
	struct FTransportEndpoint
	{
		std::array<uint8_t, 4> Address{};
		uint16_t Port = 0; // Host byte order.
	};

	struct FTransportDatagram
	{
		FTransportEndpoint Destination;
		std::vector<uint8_t> Bytes;
	};

	struct FTransportNetError
	{
		uint32_t StringId = 0;
		int32_t TableId = 0;
	};

	enum class ETransportState
	{
		Idle,
		AwaitingConnect,
		AwaitingConfirmation,
		Connected,
		Closed,
		TimedOut,
		Refused,
		PeerReplaced,
	};

	enum class ETransportReceiveResult : uint8_t
	{
		RejectedTimeOrAddress,
		RejectedHeader,
		RejectedPeer,
		RejectedIteration,
		RejectedConnect,
		RejectedPacket,
		Accepted,
		ProvisionalAcknowledgment,
		Confirmed,
		Count,
	};

	// Header metadata only. Populated for Receive, including early rejection.
	struct FTransportReceiveObservation
	{
		ETransportReceiveResult Result = ETransportReceiveResult::RejectedTimeOrAddress;
		uint16_t SourcePort = 0;
		uint32_t Flags = 0;
		uint32_t Sequence = 0;
		bool bHasHeader = false;
	};

	struct FTransportStep
	{
		bool bAccepted = false;
		ETransportState State = ETransportState::Idle;
		std::vector<FTransportDatagram> Datagrams;
		std::vector<FTransportMessage> Messages;
		std::optional<double> Deadline;
		// Samples are present only on the step that receives a matching echo.
		std::optional<double> EchoElapsed;
		// Elapsed less the peer's holding time, when it is a valid duration.
		std::optional<double> RoundTripTime;
		std::optional<FTransportNetError> NetError;
		// Set with the Refused state when an old GDL server refused the login.
		std::optional<EOldLoginRefusal> OldRefusal;
		std::optional<FTransportReceiveObservation> ReceiveObservation;
		// A newer peer TimeSync sample: add this offset to the caller's monotonic clock.
		std::optional<double> ServerClockOffset;
	};

	// The caller serializes events and supplies monotonic time in seconds.
	// Service Deadline with Advance even when there are no incoming datagrams.
	class FTransportConnection final
	{
	public:
		/** RetryInterval is how long the server gets to answer before the login request is sent again; retail's is 2 s. */
		AC_CORE_API FTransportStep BeginLogin(const FTransportEndpoint& Server, const FTransportLogon& Auth, double Now,
			double RetryInterval = 2.0);
		AC_CORE_API FTransportStep Receive(const FTransportEndpoint& Source, const uint8_t* Data, size_t Size, double Now);
		AC_CORE_API FTransportStep SendMessage(const FTransportMessage& Message, double Now);
		AC_CORE_API FTransportStep Advance(double Now);
		/** The login request was sent more than once. */
		bool WasLoginRepeated() const { return LoginAttempts > 1; }
		// Sends every keyed packet the peer has not acknowledged again, flagged as a retransmission, as a
		// negative acknowledgment would. A client about to leave uses it so one lost datagram does not lose its logoff.
		AC_CORE_API FTransportStep RetransmitUnacknowledged(double Now);
		// True when the peer has been silent long enough that the next Advance ends the session as timed out.
		AC_CORE_API bool HasReceiveExpired(double Now) const;
		// Packets the peer sent that have not arrived: each is asked for again until it does.
		size_t GetMissingPacketCount() const { return MissingKeys.size(); }
		// Sends the direct close and ends the session in the same step.
		AC_CORE_API FTransportStep Disconnect(double Now);
		// Existing callers may supply a reason. The direct close has an empty body.
		AC_CORE_API FTransportStep Disconnect(const FTransportNetError& Reason, double Now);

	private:
		struct FRetainedPacket
		{
			FTransportPacket Packet;
			uint32_t Key = 0;
			double EchoArrival = 0;
		};

		bool AcceptTime(double Now);
		bool IsOpen() const;
		double GetSessionTime(double Now) const { return Now - StartTime; }
		std::optional<double> GetDeadline() const;
		void End(ETransportState TerminalState);
		// The kept logon holds the password, so it is overwritten once no retry needs it.
		void ForgetLogin();
		FTransportStep Finish(FTransportStep Step) const;
		void SendCookie(double Now, FTransportStep& OutStep);
		bool ReceiveConnect(const FTransportEndpoint& Source, const FTransportPacket& Packet, double Now,
			FTransportStep& OutStep);
		bool DecodeConnectedPacket(const uint8_t* Data, size_t Size, const FTransportHeader& Header,
			FTransportPacket& OutPacket);
		void DeliverPacket(const FTransportPacket& Packet, double Now, FTransportStep& OutStep);
		void ReceiveNegativeAck(const FTransportOption& Option, double Now, FTransportStep& OutStep);
		void Retransmit(uint32_t Sequence, const FRetainedPacket& Retained, double SessionTime, double Now,
			FTransportStep& OutStep);
		void FlushBefore(uint32_t Sequence);
		bool SendPacket(FTransportPacket Packet, bool bReliable, double Now, FTransportStep& OutStep);
		void CoalesceAcknowledgment(FTransportPacket& Packet, double Now, bool& bOutAcknowledgment) const;
		std::optional<FTransportOption> GetDueAcknowledgment(double Now, size_t MaxBytes) const;
		bool IsStandaloneControlGuarded(double Now) const;
		void SendControls(double Now, FTransportStep& OutStep);
		void AdvanceInterval(double Now, FTransportStep& OutStep);

		ETransportState State = ETransportState::Idle;
		FTransportEndpoint Peer;
		std::vector<uint8_t> LoginDatagram;
		uint32_t LoginAttempts = 0;
		double LogonRetry = 2.0;
		uint64_t Cookie = 0;
		uint16_t RemoteId = 0;
		uint16_t LocalId = 0;
		uint16_t Iteration = 0;
		uint16_t LocalInterval = 1;
		uint16_t RemoteInterval = 0;
		uint32_t RemoteIntervalBytes = 0;
		uint32_t HighestReceived = 1;
		uint32_t HighestSent = 1;
		uint32_t LastFlush = 1;
		uint32_t NextBlobSequence = 1;
		uint16_t OrderingStamp = 0;
		std::optional<FTransportIsaac> ReceiveKeys;
		std::optional<FTransportIsaac> SendKeys;
		std::map<uint32_t, uint32_t> MissingKeys;
		std::map<uint32_t, FRetainedPacket> SentPackets;
		FTransportReassembly Reassembly;
		double StartTime = 0;
		double LastNow = 0;
		double LastReceive = 0;
		double LastAcknowledgment = 0;
		// When the newest keyed packet went out (re/wire/transport.md, "Acknowledgment coalescing").
		std::optional<double> LastReliableSent;
		// Sequences the peer asked for that are no longer retained, owed to it in an EmptyAcks control.
		std::vector<uint32_t> PendingEmptyAcks;
		double HandshakeDeadline = 0;
		double IntervalBoundary = 0;
		double WireClockOffset = 0;
		std::optional<double> EchoSentAt;
	};
}
