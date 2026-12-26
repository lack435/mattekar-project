#include "AcCore/AcTransportConnection.h"

#include "AcCore/AcByteReader.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <utility>

namespace AcCore
{
	static constexpr double LogonRetry = 2;
	static constexpr uint32_t MaxLogonAttempts = 20;
	static constexpr double CookieRetry = 0.333333333;
	static constexpr double PositiveAckDelay = 2;
	static constexpr double NegativeAckDelay = 0.6;
	// A standalone unkeyed acknowledgment repeats the newest keyed sequence. Sent before that packet
	// arrives, ACE takes the sequence as received and never accepts the keyed packet (#5829), so it
	// waits until the keyed packet is this old. A deliberate difference from retail.
	static constexpr double StandaloneControlGuard = 0.3;
	// Retail's coalescing limit for an ordinary packet body.
	static constexpr size_t CoalescedBodyLimit = 0x1D0;
	static constexpr double FlowIntervalDuration = 0.5;
	static constexpr double ReceiveTimeout = 140;
	static constexpr uint32_t SequenceWindow = 0x7FFF;
	static constexpr size_t MaxMissingKeys = 40000;
	static constexpr size_t MaxMessageBytes = 4 * 1024 * 1024;

	template<typename ValueType>
	static void AppendControlValue(std::vector<uint8_t>& Bytes, ValueType Value)
	{
		const auto* Begin = reinterpret_cast<const uint8_t*>(&Value);
		Bytes.insert(Bytes.end(), Begin, Begin + sizeof(Value));
	}

	template<typename... ValueTypes>
	static FTransportOption MakeControl(ETransportOption Type, ValueTypes... Values)
	{
		FTransportOption Option{Type, {}};
		(AppendControlValue(Option.Bytes, Values), ...);
		return Option;
	}

	static FTransportOption MakeSequenceList(ETransportOption Type, const std::vector<uint32_t>& Sequences)
	{
		FTransportOption Option = MakeControl(Type, static_cast<uint32_t>(Sequences.size()));
		for (uint32_t Sequence : Sequences)
		{
			AppendControlValue(Option.Bytes, Sequence);
		}
		return Option;
	}

	static FTransportPacket MakeControlPacket(FTransportOption Option)
	{
		FTransportPacket Packet;
		Packet.Options.push_back(std::move(Option));
		return Packet;
	}

	static FTransportNetError ReadNetError(const FTransportOption& Option)
	{
		FByteReader Reader(Option.Bytes.data(), Option.Bytes.size());
		FTransportNetError Reason;
		Reader.ReadU32(Reason.StringId);
		Reader.ReadI32(Reason.TableId);
		return Reason;
	}

	static bool IsNewerSequence(uint32_t Candidate, uint32_t Previous)
	{
		return Candidate > Previous ? Candidate - Previous <= 0x7FFFFFFF : Previous - Candidate > 0x7FFFFFFF;
	}

	static bool IsNewerInterval(uint16_t Candidate, uint16_t Previous)
	{
		return Candidate > Previous ? Candidate - Previous <= 0x7FFF : Previous - Candidate > 0x7FFF;
	}

	static uint32_t NextPacketSequence(uint32_t Sequence)
	{
		++Sequence;
		return Sequence == 0 ? 1 : Sequence;
	}

	static double StrictlyAfter(double Time)
	{
		return std::nextafter(Time, std::numeric_limits<double>::infinity());
	}

	bool FTransportConnection::AcceptTime(double Now)
	{
		if (!std::isfinite(Now) || Now < LastNow)
		{
			return false;
		}
		LastNow = Now;
		return true;
	}

	bool FTransportConnection::IsOpen() const
	{
		return State == ETransportState::AwaitingConfirmation || State == ETransportState::Connected;
	}

	std::optional<double> FTransportConnection::GetDeadline() const
	{
		if (State == ETransportState::AwaitingConnect)
		{
			return HandshakeDeadline;
		}
		if (!IsOpen())
		{
			return std::nullopt;
		}
		const double Timeout = StrictlyAfter(LastReceive + ReceiveTimeout);
		if (State == ETransportState::AwaitingConfirmation)
		{
			return std::min(Timeout, HandshakeDeadline);
		}
		double Control = MissingKeys.empty() ? LastAcknowledgment + PositiveAckDelay :
			StrictlyAfter(LastAcknowledgment + NegativeAckDelay);
		if (!PendingEmptyAcks.empty())
		{
			Control = LastNow;
		}
		if (LastReliableSent)
		{
			Control = std::max(Control, *LastReliableSent + StandaloneControlGuard);
		}
		return std::min({Timeout, Control, StrictlyAfter(IntervalBoundary),
			Reassembly.NextExpiry().value_or(Timeout)});
	}

	void FTransportConnection::End(ETransportState TerminalState)
	{
		const double Time = LastNow;
		ForgetLogin();
		*this = {};
		LastNow = Time;
		State = TerminalState;
	}

	void FTransportConnection::ForgetLogin()
	{
		// Volatile, so the optimizer keeps the stores to memory that is about to be released.
		volatile uint8_t* Bytes = LoginDatagram.data();
		for (size_t Index = 0; Index < LoginDatagram.size(); ++Index)
		{
			Bytes[Index] = 0;
		}
		LoginDatagram.clear();
	}

	FTransportStep FTransportConnection::Finish(FTransportStep Step) const
	{
		Step.State = State;
		Step.Deadline = GetDeadline();
		return Step;
	}

	FTransportStep FTransportConnection::BeginLogin(const FTransportEndpoint& Server,
		const FTransportLogon& Auth, double Now)
	{
		FTransportOption Option;
		std::vector<uint8_t> Bytes;
		if (IsOpen() || State == ETransportState::AwaitingConnect || !std::isfinite(Now) || Now < 0 ||
			Server.Port == 0 || !EncodeTransportLogon(Auth, Option) ||
			!EncodeTransportPacket(MakeControlPacket(std::move(Option)), std::nullopt, Bytes))
		{
			return Finish({});
		}
		*this = {};
		Peer = Server;
		StartTime = LastNow = Now;
		State = ETransportState::AwaitingConnect;
		LoginAttempts = 1;
		HandshakeDeadline = std::floor(Now) + LogonRetry;
		LoginDatagram = Bytes;
		FTransportStep Step;
		Step.bAccepted = true;
		Step.Datagrams.push_back({Peer, std::move(Bytes)});
		return Finish(std::move(Step));
	}

	void FTransportConnection::SendCookie(double Now, FTransportStep& OutStep)
	{
		FTransportPacket Packet = MakeControlPacket(MakeTransportConnectResponse(Cookie));
		Packet.Header.SenderId = LocalId;
		Packet.Header.Iteration = Iteration;
		FTransportEndpoint Target = Peer;
		++Target.Port;
		std::vector<uint8_t> Bytes;
		if (EncodeTransportPacket(Packet, std::nullopt, Bytes))
		{
			OutStep.Datagrams.push_back({Target, std::move(Bytes)});
		}
		HandshakeDeadline = StrictlyAfter(Now + CookieRetry);
	}

	bool FTransportConnection::ReceiveConnect(const FTransportEndpoint& Source, const FTransportPacket& Packet,
		double Now, FTransportStep& OutStep)
	{
		if (Packet.Header.Sequence != 0 || Packet.Options.size() != 1 || !Packet.Fragments.empty())
		{
			return false;
		}
		const FTransportOption& Option = Packet.Options.front();
		if (State == ETransportState::AwaitingConnect && Option.Type == ETransportOption::NetError)
		{
			const FTransportNetError Reason = ReadNetError(Option);
			if (Reason.StringId || Reason.TableId)
			{
				OutStep.NetError = Reason;
				End(ETransportState::Refused);
			}
			return true;
		}
		FTransportConnectRequest Request;
		if (!DecodeTransportConnectRequest(Option, Request) || Packet.Header.SenderId == 0 ||
			Packet.Header.SenderId >= 256 || Source.Port == 0 || Source.Port == std::numeric_limits<uint16_t>::max())
		{
			return false;
		}
		if (IsOpen())
		{
			if (Packet.Header.Iteration == Iteration)
			{
				return true;
			}
			if (!IsNewerInterval(Packet.Header.Iteration, Iteration))
			{
				return false;
			}
			if (State == ETransportState::Connected)
			{
				End(ETransportState::PeerReplaced);
				return true;
			}
		}
		const double LogonStart = StartTime;
		ForgetLogin();
		*this = {};
		StartTime = LogonStart;
		LastNow = Now;
		Peer = Source;
		RemoteId = Packet.Header.SenderId;
		LocalId = static_cast<uint16_t>(Request.WireAssignedId);
		Iteration = Packet.Header.Iteration;
		RemoteInterval = Packet.Header.Interval;
		Cookie = Request.Cookie;
		ReceiveKeys.emplace(Request.ReceiveSeed);
		SendKeys.emplace(Request.SendSeed);
		LastReceive = LastAcknowledgment = IntervalBoundary = Now;
		State = ETransportState::AwaitingConfirmation;
		SendCookie(Now, OutStep);
		return true;
	}

	bool FTransportConnection::DecodeConnectedPacket(const uint8_t* Data, size_t Size, const FTransportHeader& Header,
		FTransportPacket& OutPacket)
	{
		const uint32_t Sequence = Header.Sequence;
		const bool bKeyed = (Header.Flags & TransportKeyedChecksum) != 0;
		const bool bNew = Sequence != 0 && IsNewerSequence(Sequence, HighestReceived);
		if ((bKeyed && Sequence == 0) || (bNew && Sequence - HighestReceived > SequenceWindow))
		{
			return false;
		}
		if (!bKeyed && !DecodeTransportPacket(Data, Size, std::nullopt, OutPacket))
		{
			return false;
		}
		if (!bNew)
		{
			if (!bKeyed)
			{
				return true;
			}
			const auto Missing = MissingKeys.find(Sequence);
			if (Missing == MissingKeys.end() || !DecodeTransportPacket(Data, Size, Missing->second, OutPacket))
			{
				return false;
			}
			MissingKeys.erase(Missing);
			return true;
		}

		if (MissingKeys.size() + (Sequence - HighestReceived) > MaxMissingKeys)
		{
			return false;
		}
		for (uint32_t Gap = NextPacketSequence(HighestReceived); Gap != Sequence; Gap = NextPacketSequence(Gap))
		{
			MissingKeys.emplace(Gap, ReceiveKeys->Next());
		}
		HighestReceived = Sequence;
		const uint32_t Key = ReceiveKeys->Next();
		if (bKeyed && DecodeTransportPacket(Data, Size, Key, OutPacket))
		{
			return true;
		}
		MissingKeys.emplace(Sequence, Key);
		return !bKeyed;
	}

	FTransportStep FTransportConnection::Receive(const FTransportEndpoint& Source,
		const uint8_t* Data, size_t Size, double Now)
	{
		FTransportStep Step;
		FTransportReceiveObservation& Observation = Step.ReceiveObservation.emplace();
		Observation.SourcePort = Source.Port;
		if (!AcceptTime(Now) || Source.Address != Peer.Address)
		{
			return Finish(std::move(Step));
		}
		FTransportHeader Header;
		if (!DecodeTransportHeader(Data, Size, Header))
		{
			Observation.Result = ETransportReceiveResult::RejectedHeader;
			return Finish(std::move(Step));
		}
		Observation.bHasHeader = true;
		Observation.Flags = Header.Flags;
		Observation.Sequence = Header.Sequence;
		FTransportPacket Packet;
		if (State == ETransportState::AwaitingConnect)
		{
			EOldLoginRefusal OldRefusal{};
			if (DecodeOldLoginRefusal(Data, Size, OldRefusal))
			{
				Step.OldRefusal = OldRefusal;
				Step.bAccepted = true;
				Observation.Result = ETransportReceiveResult::Accepted;
				End(ETransportState::Refused);
				return Finish(std::move(Step));
			}
			Step.bAccepted = DecodeTransportPacket(Data, Size, std::nullopt, Packet) &&
				ReceiveConnect(Source, Packet, Now, Step);
			Observation.Result = Step.bAccepted ? ETransportReceiveResult::Accepted :
				ETransportReceiveResult::RejectedConnect;
			return Finish(std::move(Step));
		}
		if (!IsOpen() || Header.SenderId != RemoteId)
		{
			Observation.Result = ETransportReceiveResult::RejectedPeer;
			return Finish(std::move(Step));
		}
		if (Header.Flags & static_cast<uint32_t>(ETransportOption::ConnectRequest))
		{
			Step.bAccepted = Source.Port == Peer.Port && DecodeTransportPacket(Data, Size, std::nullopt, Packet) &&
				ReceiveConnect(Source, Packet, Now, Step);
			Observation.Result = Step.bAccepted ? ETransportReceiveResult::Accepted :
				ETransportReceiveResult::RejectedConnect;
			return Finish(std::move(Step));
		}
		if (Header.Iteration != Iteration)
		{
			Observation.Result = ETransportReceiveResult::RejectedIteration;
			return Finish(std::move(Step));
		}
		Step.bAccepted = DecodeConnectedPacket(Data, Size, Header, Packet);
		// ACE's login port can acknowledge before its world session accepts the cookie.
		// Keep retrying without starting connected-session flow on that acknowledgment.
		const bool bProvisionalAcknowledgment = State == ETransportState::AwaitingConfirmation && Header.Sequence == 0 &&
			(Header.Flags == static_cast<uint32_t>(ETransportOption::PositiveAck) ||
			Header.Flags == static_cast<uint32_t>(ETransportOption::NegativeAck));
		Observation.Result = !Step.bAccepted ? ETransportReceiveResult::RejectedPacket :
			bProvisionalAcknowledgment ? ETransportReceiveResult::ProvisionalAcknowledgment : ETransportReceiveResult::Accepted;
		if (Step.bAccepted && !bProvisionalAcknowledgment)
		{
			LastReceive = Now;
			DeliverPacket(Packet, Now, Step);
			if (State == ETransportState::AwaitingConfirmation)
			{
				State = ETransportState::Connected;
				Cookie = 0;
				Observation.Result = ETransportReceiveResult::Confirmed;
			}
		}
		return Finish(std::move(Step));
	}

	void FTransportConnection::DeliverPacket(const FTransportPacket& Packet, double Now, FTransportStep& OutStep)
	{
		FTransportPacket Reply;
		if (RemoteInterval == 0 || IsNewerInterval(Packet.Header.Interval, RemoteInterval))
		{
			if (RemoteInterval != 0)
			{
				Reply.Options.push_back(MakeControl(ETransportOption::Flow, RemoteIntervalBytes, RemoteInterval));
			}
			RemoteInterval = Packet.Header.Interval;
			RemoteIntervalBytes = 0;
		}
		RemoteIntervalBytes += Packet.Header.BodySize + static_cast<uint32_t>(TransportHeaderSize);
		for (const FTransportOption& Option : Packet.Options)
		{
			FByteReader Reader(Option.Bytes.data(), Option.Bytes.size());
			switch (Option.Type)
			{
			case ETransportOption::PositiveAck:
			{
				uint32_t Sequence = 0;
				Reader.ReadU32(Sequence);
				FlushBefore(Sequence);
				break;
			}
			case ETransportOption::NegativeAck:
				ReceiveNegativeAck(Option, Now, OutStep);
				break;
			case ETransportOption::EmptyAcks:
			{
				uint32_t Count = 0;
				Reader.ReadU32(Count);
				for (uint32_t Index = 0; Index < Count; ++Index)
				{
					uint32_t Sequence = 0;
					Reader.ReadU32(Sequence);
					MissingKeys.erase(Sequence);
				}
				break;
			}
			case ETransportOption::TimeSync:
			{
				double ServerTime = 0;
				Reader.ReadF64(ServerTime);
				const double SessionTime = GetSessionTime(Now);
				if (std::isfinite(ServerTime) && ServerTime > SessionTime + WireClockOffset)
				{
					WireClockOffset = ServerTime - SessionTime;
					OutStep.ServerClockOffset = ServerTime - Now;
				}
				break;
			}
			case ETransportOption::EchoRequest:
			{
				float Origin = 0;
				Reader.ReadF32(Origin);
				Reply.Options.push_back(MakeControl(ETransportOption::EchoResponse, Origin, 0.0f));
				break;
			}
			case ETransportOption::EchoResponse:
			{
				float Origin = 0;
				float Held = 0;
				Reader.ReadF32(Origin);
				Reader.ReadF32(Held);
				if (EchoSentAt && Origin == static_cast<float>(GetSessionTime(*EchoSentAt)))
				{
					const double Elapsed = Now - *EchoSentAt;
					OutStep.EchoElapsed = Elapsed;
					if (Held >= 0 && Held <= Elapsed)
					{
						OutStep.RoundTripTime = Elapsed - Held;
					}
					EchoSentAt.reset();
				}
				break;
			}
			case ETransportOption::NetError:
			{
				const FTransportNetError Reason = ReadNetError(Option);
				if (Reason.StringId || Reason.TableId)
				{
					OutStep.NetError = Reason;
					if (State == ETransportState::AwaitingConfirmation)
					{
						End(ETransportState::Refused);
						return;
					}
				}
				break;
			}
			case ETransportOption::Disconnect:
				OutStep.NetError = ReadNetError(Option);
				SentPackets.clear(); // The final reply does not need room in the retransmit window.
				SendPacket(MakeControlPacket(MakeControl(ETransportOption::Disconnect, uint32_t{0}, int32_t{0})),
					true, Now, OutStep);
				End(ETransportState::Closed);
				return;
			default:
				break;
			}
		}
		for (const FTransportFragment& Fragment : Packet.Fragments)
		{
			if (std::optional<FTransportMessage> Message = Reassembly.Accept(Fragment, Now))
			{
				OutStep.Messages.push_back(std::move(*Message));
			}
		}
		if (!Reply.Options.empty())
		{
			SendPacket(std::move(Reply), true, Now, OutStep);
		}
	}

	void FTransportConnection::FlushBefore(uint32_t Sequence)
	{
		if (Sequence == 0 || !IsNewerSequence(Sequence, LastFlush) || IsNewerSequence(Sequence, HighestSent))
		{
			return;
		}
		LastFlush = Sequence;
		for (auto Position = SentPackets.begin(); Position != SentPackets.end();)
		{
			if (IsNewerSequence(Sequence, Position->first))
			{
				Position = SentPackets.erase(Position);
			}
			else
			{
				++Position;
			}
		}
	}

	void FTransportConnection::ReceiveNegativeAck(const FTransportOption& Option, double Now, FTransportStep& OutStep)
	{
		FByteReader Reader(Option.Bytes.data(), Option.Bytes.size());
		const double SessionTime = GetSessionTime(Now);
		uint32_t Count = 0;
		Reader.ReadU32(Count);
		uint32_t First = 0;
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			uint32_t Sequence = 0;
			Reader.ReadU32(Sequence);
			if (Index == 0)
			{
				First = Sequence;
			}
			const auto Found = SentPackets.find(Sequence);
			if (Found == SentPackets.end())
			{
				if (PendingEmptyAcks.size() < TransportMaxSequenceListSize &&
					std::find(PendingEmptyAcks.begin(), PendingEmptyAcks.end(), Sequence) == PendingEmptyAcks.end())
				{
					PendingEmptyAcks.push_back(Sequence);
				}
				continue;
			}
			Retransmit(Sequence, Found->second, SessionTime, Now, OutStep);
		}
		// EmptyAcks is an unkeyed control too: it rides in the next keyed packet or waits out the guard.
		SendControls(Now, OutStep);
		FlushBefore(First);
	}

	void FTransportConnection::Retransmit(uint32_t Sequence, const FRetainedPacket& Retained, double SessionTime, double Now,
		FTransportStep& OutStep)
	{
		FTransportPacket Packet = Retained.Packet;
		Packet.Header.Flags |= TransportRetransmitted;
		Packet.Header.Interval = LocalInterval;
		for (FTransportOption& RetainedOption : Packet.Options)
		{
			switch (RetainedOption.Type)
			{
			case ETransportOption::TimeSync:
				RetainedOption = MakeControl(ETransportOption::TimeSync, SessionTime + WireClockOffset);
				break;
			case ETransportOption::EchoRequest:
				RetainedOption = MakeControl(ETransportOption::EchoRequest, static_cast<float>(SessionTime));
				break;
			case ETransportOption::EchoResponse:
			{
				const float Held = static_cast<float>(Now - Retained.EchoArrival);
				std::memcpy(RetainedOption.Bytes.data() + sizeof(float), &Held, sizeof(Held));
				break;
			}
			default:
				break;
			}
		}
		std::vector<uint8_t> Bytes;
		if (EncodeTransportPacket(Packet, Retained.Key, Bytes))
		{
			if (std::any_of(Packet.Options.begin(), Packet.Options.end(), [](const FTransportOption& Value)
				{ return Value.Type == ETransportOption::EchoRequest; }))
			{
				EchoSentAt = Now;
			}
			if (Sequence == HighestSent)
			{
				// A control repeats this sequence, so its retransmission restarts the guard as well.
				LastReliableSent = Now;
			}
			OutStep.Datagrams.push_back({Peer, std::move(Bytes)});
		}
	}

	bool FTransportConnection::HasReceiveExpired(double Now) const
	{
		return IsOpen() && Now > LastReceive + ReceiveTimeout;
	}

	FTransportStep FTransportConnection::RetransmitUnacknowledged(double Now)
	{
		FTransportStep Step;
		if (!AcceptTime(Now) || State != ETransportState::Connected)
		{
			return Finish(std::move(Step));
		}
		const double SessionTime = GetSessionTime(Now);
		for (const auto& [Sequence, Retained] : SentPackets)
		{
			Retransmit(Sequence, Retained, SessionTime, Now, Step);
		}
		Step.bAccepted = true;
		return Finish(std::move(Step));
	}

	bool FTransportConnection::SendPacket(FTransportPacket Packet, bool bReliable, double Now, FTransportStep& OutStep)
	{
		if (bReliable && SentPackets.size() >= SequenceWindow)
		{
			return false;
		}
		Packet.Header.Sequence = bReliable ? NextPacketSequence(HighestSent) : HighestSent;
		Packet.Header.SenderId = LocalId;
		Packet.Header.Interval = LocalInterval;
		Packet.Header.Iteration = Iteration;
		std::vector<uint8_t> Bytes;
		const size_t OwnOptions = Packet.Options.size();
		bool bCarriesAcknowledgment = false;
		size_t CarriedEmptyAcks = 0;
		if (bReliable)
		{
			FTransportPacket Coalesced = Packet;
			CoalesceControls(Coalesced, Now, bCarriesAcknowledgment, CarriedEmptyAcks);
			if (Coalesced.Options.size() != OwnOptions && EncodeTransportPacket(Coalesced, uint32_t{0}, Bytes))
			{
				Packet = std::move(Coalesced);
			}
			else
			{
				bCarriesAcknowledgment = false;
				CarriedEmptyAcks = 0;
				// The keystream advances once per keyed packet: never take a key for a packet that cannot be sent.
				if (!EncodeTransportPacket(Packet, uint32_t{0}, Bytes))
				{
					return false;
				}
			}
		}
		const std::optional<uint32_t> Key = bReliable ? std::optional<uint32_t>(SendKeys->Next()) : std::nullopt;
		if (!EncodeTransportPacket(Packet, Key, Bytes))
		{
			return false;
		}
		if (bCarriesAcknowledgment)
		{
			LastAcknowledgment = Now;
		}
		PendingEmptyAcks.erase(PendingEmptyAcks.begin(), PendingEmptyAcks.begin() + static_cast<std::ptrdiff_t>(CarriedEmptyAcks));
		if (Key)
		{
			HighestSent = Packet.Header.Sequence;
			LastReliableSent = Now;
			// A retransmission carries no disposable option (re/wire/transport.md).
			FTransportPacket Retained = Packet;
			Retained.Options.erase(Retained.Options.begin() + static_cast<std::ptrdiff_t>(OwnOptions), Retained.Options.end());
			SentPackets.emplace(HighestSent, FRetainedPacket{std::move(Retained), *Key, Now});
		}
		OutStep.Datagrams.push_back({Peer, std::move(Bytes)});
		return true;
	}

	FTransportStep FTransportConnection::SendMessage(const FTransportMessage& Message, double Now)
	{
		FTransportStep Step;
		if (!AcceptTime(Now) || State != ETransportState::Connected || Message.Bytes.empty() ||
			Message.Bytes.size() > MaxMessageBytes)
		{
			return Finish(std::move(Step));
		}
		const size_t Count = (Message.Bytes.size() + TransportFragmentPayloadSize - 1) / TransportFragmentPayloadSize;
		if (Count > SequenceWindow - SentPackets.size())
		{
			return Finish(std::move(Step));
		}
		const bool bLoginQueue = Message.QueueId == 4 || Message.QueueId == 5 || Message.QueueId == 8;
		const uint64_t OrderingType = bLoginQueue ? 0x23 : 0x03;
		const uint64_t BlobId = (OrderingType << 56) | (static_cast<uint64_t>(OrderingStamp) << 32) | NextBlobSequence;
		std::vector<FTransportFragment> Fragments;
		if (!SplitTransportMessage(BlobId, Message, Fragments))
		{
			return Finish(std::move(Step));
		}
		++NextBlobSequence;
		++OrderingStamp;
		Step.bAccepted = true;
		for (FTransportFragment& Fragment : Fragments)
		{
			FTransportPacket Packet;
			Packet.Fragments.push_back(std::move(Fragment));
			Step.bAccepted &= SendPacket(std::move(Packet), true, Now, Step);
		}
		return Finish(std::move(Step));
	}

	void FTransportConnection::CoalesceControls(FTransportPacket& Packet, double Now, bool& bOutAcknowledgment,
		size_t& OutEmptyAcks) const
	{
		// Retail coalesces due controls into the packet going out instead of sending them alone, when the
		// packet has room and may carry them (re/wire/transport.md, "Acknowledgment coalescing").
		size_t Body = 0;
		for (const FTransportOption& Option : Packet.Options)
		{
			Body += Option.Bytes.size();
		}
		for (const FTransportFragment& Fragment : Packet.Fragments)
		{
			Body += TransportFragmentHeaderSize + Fragment.Bytes.size();
		}
		if (Body >= CoalescedBodyLimit)
		{
			return;
		}
		size_t Room = CoalescedBodyLimit - Body;
		if (std::optional<FTransportOption> Acknowledgment = GetDueAcknowledgment(Now, Room))
		{
			Room -= Acknowledgment->Bytes.size();
			Packet.Options.push_back(std::move(*Acknowledgment));
			bOutAcknowledgment = true;
		}
		// Like a NAK, an EmptyAcks list carries as many of the owed sequences as fit; the rest stay owed.
		if (!PendingEmptyAcks.empty() && Room >= 2 * sizeof(uint32_t))
		{
			const size_t Count = std::min(PendingEmptyAcks.size(), Room / sizeof(uint32_t) - 1);
			const std::vector<uint32_t> Sequences(PendingEmptyAcks.begin(),
				PendingEmptyAcks.begin() + static_cast<std::ptrdiff_t>(Count));
			Packet.Options.push_back(MakeSequenceList(ETransportOption::EmptyAcks, Sequences));
			OutEmptyAcks = Count;
		}
	}

	std::optional<FTransportOption> FTransportConnection::GetDueAcknowledgment(double Now, size_t MaxBytes) const
	{
		if (MissingKeys.empty())
		{
			if (Now >= LastAcknowledgment + PositiveAckDelay && MaxBytes >= sizeof(uint32_t))
			{
				return MakeControl(ETransportOption::PositiveAck, HighestReceived);
			}
			return std::nullopt;
		}
		// A NAK names at least one sequence after its count; a coalesced one names as many as fit.
		if (Now <= LastAcknowledgment + NegativeAckDelay || MaxBytes < 2 * sizeof(uint32_t))
		{
			return std::nullopt;
		}
		const size_t Limit = std::min(TransportMaxSequenceListSize, MaxBytes / sizeof(uint32_t) - 1);
		std::vector<uint32_t> Sequences;
		Sequences.reserve(std::min(Limit, MissingKeys.size()));
		for (const auto& Entry : MissingKeys)
		{
			if (Sequences.size() == Limit)
			{
				break;
			}
			Sequences.push_back(Entry.first);
		}
		return MakeSequenceList(ETransportOption::NegativeAck, Sequences);
	}

	bool FTransportConnection::IsStandaloneControlGuarded(double Now) const
	{
		return LastReliableSent && Now < *LastReliableSent + StandaloneControlGuard;
	}

	void FTransportConnection::SendControls(double Now, FTransportStep& OutStep)
	{
		if (IsStandaloneControlGuarded(Now))
		{
			return;
		}
		if (std::optional<FTransportOption> Acknowledgment = GetDueAcknowledgment(Now, std::numeric_limits<size_t>::max()))
		{
			SendPacket(MakeControlPacket(std::move(*Acknowledgment)), false, Now, OutStep);
			LastAcknowledgment = Now;
		}
		if (!PendingEmptyAcks.empty())
		{
			SendPacket(MakeControlPacket(MakeSequenceList(ETransportOption::EmptyAcks, PendingEmptyAcks)), false, Now, OutStep);
			PendingEmptyAcks.clear();
		}
	}

	void FTransportConnection::AdvanceInterval(double Now, FTransportStep& OutStep)
	{
		if (Now <= IntervalBoundary)
		{
			return;
		}
		const double Count = std::ceil((Now - IntervalBoundary) / FlowIntervalDuration);
		IntervalBoundary += Count * FlowIntervalDuration;
		const uint32_t UntilNextProbe = 6 - (static_cast<uint32_t>(LocalInterval) + 5) % 6;
		const uint32_t Delta = static_cast<uint32_t>(std::fmod(Count, 65536.0));
		LocalInterval = static_cast<uint16_t>(LocalInterval + Delta);
		if (Count >= UntilNextProbe)
		{
			const double SessionTime = GetSessionTime(Now);
			FTransportPacket Packet;
			Packet.Options.push_back(MakeControl(ETransportOption::TimeSync, SessionTime + WireClockOffset));
			Packet.Options.push_back(MakeControl(ETransportOption::EchoRequest, static_cast<float>(SessionTime)));
			if (SendPacket(std::move(Packet), true, Now, OutStep))
			{
				EchoSentAt = Now;
			}
		}
	}

	FTransportStep FTransportConnection::Advance(double Now)
	{
		FTransportStep Step;
		Step.bAccepted = AcceptTime(Now);
		if (!Step.bAccepted)
		{
			return Finish(std::move(Step));
		}
		if (State == ETransportState::AwaitingConnect && Now >= HandshakeDeadline)
		{
			if (LoginAttempts >= MaxLogonAttempts)
			{
				End(ETransportState::TimedOut);
			}
			else
			{
				++LoginAttempts;
				HandshakeDeadline = std::floor(Now) + LogonRetry;
				Step.Datagrams.push_back({Peer, LoginDatagram});
			}
		}
		else if (IsOpen())
		{
			if (Now > LastReceive + ReceiveTimeout)
			{
				End(ETransportState::TimedOut);
			}
			else if (State == ETransportState::AwaitingConfirmation && Now >= HandshakeDeadline)
			{
				SendCookie(Now, Step);
			}
			else if (State != ETransportState::AwaitingConfirmation)
			{
				Reassembly.Expire(Now);
				// The interval's keyed probe goes first, so due controls ride in it.
				AdvanceInterval(Now, Step);
				SendControls(Now, Step);
			}
		}
		return Finish(std::move(Step));
	}

	FTransportStep FTransportConnection::Disconnect(double Now)
	{
		FTransportStep Step;
		if (!AcceptTime(Now) || (!IsOpen() && State != ETransportState::AwaitingConnect))
		{
			return Finish(std::move(Step));
		}

		if (IsOpen())
		{
			FTransportPacket Packet = MakeControlPacket(MakeControl(ETransportOption::DisconnectRequest));
			Packet.Header.SenderId = LocalId;
			Packet.Header.Iteration = Iteration;
			std::vector<uint8_t> Bytes;
			if (EncodeTransportPacket(Packet, std::nullopt, Bytes))
			{
				Step.Datagrams.push_back({Peer, std::move(Bytes)});
			}
		}
		End(ETransportState::Closed);
		Step.bAccepted = true;
		return Finish(std::move(Step));
	}

	FTransportStep FTransportConnection::Disconnect(const FTransportNetError&, double Now)
	{
		return Disconnect(Now);
	}
}
