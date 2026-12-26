#include "AcCore/AcTransportConnection.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcServerStatusProbe.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>

using AcCore::DecodeTransportPacket;
using AcCore::EncodeTransportPacket;
using AcCore::EOldLoginRefusal;
using AcCore::ETransportOption;
using AcCore::ETransportReceiveResult;
using AcCore::ETransportState;
using AcCore::FByteReader;
using AcCore::FTransportConnection;
using AcCore::FTransportEndpoint;
using AcCore::FTransportFragment;
using AcCore::FTransportIsaac;
using AcCore::FTransportLogon;
using AcCore::FTransportMessage;
using AcCore::FTransportOption;
using AcCore::FTransportPacket;
using AcCore::FTransportStep;
using AcCore::IsServerStatusReply;
using AcCore::MakeTransportAccountPasswordAuth;
using AcCore::MakeTransportPasswordAuth;
using AcCore::SplitTransportMessage;

static constexpr FTransportEndpoint Server{{127, 0, 0, 1}, 9000};
static constexpr FTransportEndpoint Peer{{127, 0, 0, 1}, 9002};
static const std::vector<uint8_t> ConnectWire{
	0, 0, 0, 0,  0, 0, 4, 0,  0x80, 0x96, 0xEC, 0x22,  11, 0,  5, 0,  32, 0,  7, 0,
	0, 0, 0, 0, 0, 0, 0x50, 0x40,  0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
	0x33, 0x22, 0xBB, 0xAA,  0x78, 0x56, 0x34, 0x12,  0, 0, 0, 0,  1, 2, 3, 4
};
static const std::vector<uint8_t> CookieWire{
	0, 0, 0, 0,  0, 0, 8, 0,  0xE4, 0x3D, 0x91, 0x21,  0x33, 0x22,  0, 0,  8, 0,  7, 0,
	0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11
};

static FTransportLogon AuthFixture()
{
	FTransportLogon Auth;
	assert(MakeTransportPasswordAuth("LoopbackAccount", "ssssssss", 0x12345678, Auth));
	return Auth;
}

static FTransportStep ReceiveWire(FTransportConnection& Connection, const std::vector<uint8_t>& Bytes,
	double Now, const FTransportEndpoint& Source = Peer)
{
	return Connection.Receive(Source, Bytes.data(), Bytes.size(), Now);
}

static std::vector<uint8_t> PeerPacket(uint32_t Sequence, std::optional<uint32_t> Key,
	std::vector<FTransportOption> Options = {}, std::vector<FTransportFragment> Fragments = {},
	uint16_t Interval = 5, uint32_t Flags = 0, uint16_t Iteration = 7)
{
	FTransportPacket Packet;
	Packet.Header.SenderId = 11;
	Packet.Header.Iteration = Iteration;
	Packet.Header.Sequence = Sequence;
	Packet.Header.Interval = Interval;
	Packet.Header.Flags = Flags;
	Packet.Options = std::move(Options);
	Packet.Fragments = std::move(Fragments);
	std::vector<uint8_t> Bytes;
	assert(EncodeTransportPacket(Packet, Key, Bytes));
	return Bytes;
}

static FTransportPacket ReadDatagram(const FTransportStep& Step, size_t Index, std::optional<uint32_t> Key)
{
	assert(Index < Step.Datagrams.size());
	const std::vector<uint8_t>& Bytes = Step.Datagrams[Index].Bytes;
	FTransportPacket Packet;
	assert(DecodeTransportPacket(Bytes.data(), Bytes.size(), Key, Packet));
	return Packet;
}

static const FTransportOption* FindOption(const FTransportPacket& Packet, ETransportOption Type)
{
	for (const FTransportOption& Option : Packet.Options)
	{
		if (Option.Type == Type)
		{
			return &Option;
		}
	}
	return nullptr;
}

static void ConfirmConnection(FTransportConnection& Connection, double Now = 0)
{
	assert(Connection.BeginLogin(Server, AuthFixture(), Now).State == ETransportState::AwaitingConnect);
	assert(ReceiveWire(Connection, ConnectWire, Now).State == ETransportState::AwaitingConfirmation);
	assert(ReceiveWire(Connection, PeerPacket(1, std::nullopt), Now).State == ETransportState::Connected);
}

static void CheckHandshake()
{
	const std::vector<uint8_t> LogonWire{
		0, 0, 0, 0,  0, 0, 1, 0,  0x35, 0x2C, 0xE1, 0x01,  0, 0, 0, 0,  61, 0, 0, 0,
		4, 0, '1', '8', '0', '2', 0, 0,  49, 0, 0, 0,
		2, 0, 0, 0,  0, 0, 0, 0,  0x78, 0x56, 0x34, 0x12,
		15, 0, 'L', 'o', 'o', 'p', 'b', 'a', 'c', 'k', 'A', 'c', 'c', 'o', 'u', 'n', 't', 0, 0, 0,
		0, 0, 0, 0,  9, 0, 0, 0,  8, 's', 's', 's', 's', 's', 's', 's', 's'
	};
	FTransportConnection Connection;
	auto Start = Connection.BeginLogin(Server, AuthFixture(), 0.75);
	assert(Start.bAccepted && Start.State == ETransportState::AwaitingConnect && Start.Deadline == 2);
	assert(Start.Datagrams.size() == 1 && Start.Datagrams[0].Bytes == LogonWire &&
		Start.Datagrams[0].Destination.Port == Server.Port);
	assert(Connection.Advance(1.99).Datagrams.empty());
	const auto Retry = Connection.Advance(2);
	assert(Retry.Datagrams.size() == 1 && Retry.Datagrams[0].Bytes == LogonWire && Retry.Deadline == 4);
	assert(!ReceiveWire(Connection, ConnectWire, 2.1, {{127, 0, 0, 2}, 9002}).bAccepted);

	const auto Challenge = ReceiveWire(Connection, ConnectWire, 2.2);
	assert(Challenge.bAccepted && Challenge.State == ETransportState::AwaitingConfirmation &&
		Challenge.Datagrams.size() == 1 && Challenge.Datagrams[0].Bytes == CookieWire &&
		Challenge.Datagrams[0].Destination.Port == Peer.Port + 1 && Challenge.Deadline);
	assert(Connection.Advance(*Challenge.Deadline - 0.001).Datagrams.empty());
	const auto CookieRetry = Connection.Advance(*Challenge.Deadline);
	assert(CookieRetry.Datagrams.size() == 1 && CookieRetry.Datagrams[0].Bytes == CookieWire);
	assert(ReceiveWire(Connection, ConnectWire, 2.7).Datagrams.empty());
	const auto Confirmed = ReceiveWire(Connection, PeerPacket(1, std::nullopt), 2.8);
	assert(Confirmed.bAccepted && Confirmed.State == ETransportState::Connected);
	assert(Connection.Advance(2.9).Datagrams.empty());

	FTransportConnection Refused;
	assert(Refused.BeginLogin(Server, AuthFixture(), 0).bAccepted);
	assert(ReceiveWire(Refused, ConnectWire, 0.1).bAccepted);
	const auto Error = PeerPacket(0, std::nullopt, {{ETransportOption::NetError, {5, 0, 0, 0, 8, 0, 0, 0}}});
	const auto Refusal = ReceiveWire(Refused, Error, 0.2);
	assert(Refusal.bAccepted && Refusal.State == ETransportState::Refused && !Refusal.Deadline &&
		Refusal.NetError && Refusal.NetError->StringId == 5 && Refusal.NetError->TableId == 8);

	auto Attempt = Refused.BeginLogin(Server, AuthFixture(), 5);
	for (size_t Index = 0; Index < 20; ++Index)
	{
		assert(Attempt.Datagrams.size() == 1 && Attempt.Deadline);
		Attempt = Refused.Advance(*Attempt.Deadline);
	}
	assert(Attempt.State == ETransportState::TimedOut && Attempt.Datagrams.empty() && !Attempt.Deadline);

	// A classic GDL server gets longer before the request is sent again.
	FTransportConnection Patient;
	assert(Patient.BeginLogin(Server, AuthFixture(), 0.5, 15).Deadline == 15);
	assert(Patient.Advance(14.9).Datagrams.empty());
	assert(Patient.Advance(15).Datagrams.size() == 1);
	assert(Patient.Advance(30).State == ETransportState::TimedOut);
}

static void CheckAccountPasswordLogon()
{
	// A password may hold a colon: the server splits at the first one.
	FTransportLogon Auth;
	assert(MakeTransportAccountPasswordAuth("acct", "pa:ss", 0, Auth));
	const std::vector<uint8_t> Body{
		4, 0, '1', '8', '0', '2', 0, 0,  32, 0, 0, 0,
		1, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,
		10, 0, 'a', 'c', 'c', 't', ':', 'p', 'a', ':', 's', 's',
		0, 0, 0, 0,  0, 0, 0, 0
	};
	FTransportConnection Connection;
	const auto Start = Connection.BeginLogin(Server, Auth, 0);
	assert(Start.Datagrams.size() == 1 && std::equal(Body.begin(), Body.end(),
		Start.Datagrams[0].Bytes.begin() + 20, Start.Datagrams[0].Bytes.end()));
	assert(!MakeTransportAccountPasswordAuth("ac:ct", "pass", 0, Auth) && Auth.Account.empty());
	assert(!MakeTransportAccountPasswordAuth("", "pass", 0, Auth) && !MakeTransportAccountPasswordAuth("acct", "", 0, Auth));
	assert(!MakeTransportAccountPasswordAuth("acct", std::string(AcCore::TransportMaxDatagramSize, 'p'), 0, Auth));
}

static void CheckOldLoginRefusal()
{
	// As an old GDL server's source builds it; the last dword is the reason.
	const std::vector<uint8_t> BadLogin{
		0, 0, 0, 0,  0, 0, 0x80, 0,  0xEC, 0x70, 0x76, 0xBB,  11, 0,  0, 0,  4, 0,  1, 0,  0, 0, 0, 0
	};
	std::vector<uint8_t> ServerFull = BadLogin;
	ServerFull[8] = 0xF1;
	ServerFull[20] = 5;
	for (const std::vector<uint8_t>& Wire : {BadLogin, ServerFull})
	{
		assert(IsServerStatusReply(Wire.data(), Wire.size()));
		FTransportConnection Connection;
		assert(Connection.BeginLogin(Server, AuthFixture(), 0).bAccepted);
		const auto Refusal = ReceiveWire(Connection, Wire, 0.1, Server);
		assert(Refusal.bAccepted && Refusal.State == ETransportState::Refused && !Refusal.Deadline &&
			Refusal.OldRefusal == (Wire == ServerFull ? EOldLoginRefusal::ServerFull : EOldLoginRefusal::BadLogin));
	}

	// Each has a good checksum for what it carries except the first, so only the named part is wrong.
	std::vector<uint8_t> WrongChecksum = BadLogin;
	WrongChecksum[8] ^= 1;
	std::vector<uint8_t> WrongSequence = BadLogin;
	WrongSequence[0] = 1;
	WrongSequence[8] = 0xED;
	std::vector<uint8_t> OtherFlag = BadLogin;
	OtherFlag[4] = 1;
	OtherFlag[8] = 0xED;
	std::vector<uint8_t> WrongSize = BadLogin; // Eight bytes: 4 more in the size field, and 4 << 16 in the body sum.
	WrongSize[16] = 8;
	WrongSize[8] = 0xF0;
	WrongSize[10] = 0x7A;
	WrongSize.resize(28);
	std::vector<uint8_t> UnknownReason = BadLogin;
	UnknownReason[8] = 0xED;
	UnknownReason[20] = 1;
	for (const std::vector<uint8_t>& Wire : {WrongChecksum, WrongSequence, OtherFlag, WrongSize, UnknownReason})
	{
		assert(!IsServerStatusReply(Wire.data(), Wire.size()));
		FTransportConnection Connection;
		assert(Connection.BeginLogin(Server, AuthFixture(), 0).bAccepted);
		const auto Ignored = ReceiveWire(Connection, Wire, 0.1, Server);
		assert(!Ignored.bAccepted && Ignored.State == ETransportState::AwaitingConnect && Ignored.Deadline == 2);
	}

	// Once the server has answered with a challenge, the packet means nothing.
	FTransportConnection Connection;
	assert(Connection.BeginLogin(Server, AuthFixture(), 0).bAccepted);
	assert(ReceiveWire(Connection, ConnectWire, 0.1).State == ETransportState::AwaitingConfirmation);
	std::vector<uint8_t> SameIteration = BadLogin;
	SameIteration[18] = 7;
	SameIteration[10] = 0x7C;
	const auto Late = ReceiveWire(Connection, SameIteration, 0.2);
	assert(!Late.bAccepted && Late.State == ETransportState::AwaitingConfirmation && !Late.OldRefusal);
	assert(ReceiveWire(Connection, PeerPacket(1, std::nullopt), 0.3).State == ETransportState::Connected);
	assert(!ReceiveWire(Connection, SameIteration, 0.4).bAccepted);
}

static void CheckProvisionalAcknowledgments()
{
	FTransportConnection Connection;
	assert(Connection.BeginLogin(Server, AuthFixture(), 0).bAccepted);
	const auto Challenge = ReceiveWire(Connection, ConnectWire, 0, Server);
	assert(Challenge.State == ETransportState::AwaitingConfirmation && Challenge.Deadline);

	const FTransportEndpoint World{{127, 0, 0, 1}, Server.Port + 1};
	const auto Malformed = ReceiveWire(Connection, {0}, 0.1, World);
	assert(!Malformed.bAccepted && Malformed.ReceiveObservation &&
		Malformed.ReceiveObservation->Result == ETransportReceiveResult::RejectedHeader &&
		Malformed.ReceiveObservation->SourcePort == World.Port && !Malformed.ReceiveObservation->bHasHeader);

	const auto PositiveAck = PeerPacket(0, std::nullopt, {{ETransportOption::PositiveAck, {1, 0, 0, 0}}}, {}, 6);
	const auto NegativeAck = PeerPacket(0, std::nullopt, {{ETransportOption::NegativeAck, {1, 0, 0, 0, 2, 0, 0, 0}}}, {}, 6);
	for (const std::vector<uint8_t>& Acknowledgment : {PositiveAck, NegativeAck})
	{
		const auto Step = ReceiveWire(Connection, Acknowledgment, 0.2, Server);
		assert(Step.bAccepted && Step.State == ETransportState::AwaitingConfirmation &&
			Step.Deadline == Challenge.Deadline && Step.Datagrams.empty());
		assert(Step.ReceiveObservation && Step.ReceiveObservation->Result == ETransportReceiveResult::ProvisionalAcknowledgment &&
			Step.ReceiveObservation->SourcePort == Server.Port && Step.ReceiveObservation->bHasHeader &&
			Step.ReceiveObservation->Sequence == 0);
	}
	const auto Retry = Connection.Advance(*Challenge.Deadline);
	assert(Retry.Datagrams.size() == 1 && Retry.Datagrams[0].Bytes == CookieWire &&
		Retry.Datagrams[0].Destination.Port == Server.Port + 1);

	const FTransportMessage Message{5, {0xE5, 0xF7, 0, 0}};
	std::vector<FTransportFragment> Fragments;
	assert(SplitTransportMessage(6, Message, Fragments));
	FTransportIsaac PeerKeys(0x12345678);
	const auto FirstMessage = ReceiveWire(Connection, PeerPacket(2, PeerKeys.Next(), {}, Fragments), 0.4, World);
	assert(FirstMessage.bAccepted && FirstMessage.State == ETransportState::Connected &&
		FirstMessage.Messages.size() == 1 && FirstMessage.Messages[0].QueueId == Message.QueueId &&
		FirstMessage.Messages[0].Bytes == Message.Bytes);
	assert(FirstMessage.ReceiveObservation && FirstMessage.ReceiveObservation->Result == ETransportReceiveResult::Confirmed &&
		FirstMessage.ReceiveObservation->SourcePort == World.Port && FirstMessage.ReceiveObservation->Sequence == 2 &&
		(FirstMessage.ReceiveObservation->Flags & AcCore::TransportKeyedChecksum));
	assert(Connection.Advance(0.7).Datagrams.empty());
}

static void CheckReceiveReliability()
{
	FTransportConnection Connection;
	ConfirmConnection(Connection);
	const FTransportMessage Message{9, std::vector<uint8_t>(1100, 0x5A)};
	std::vector<FTransportFragment> Fragments;
	assert(SplitTransportMessage(6, Message, Fragments));
	FTransportIsaac PeerKeys(0x12345678);
	const uint32_t First = PeerKeys.Next();
	const uint32_t Second = PeerKeys.Next();
	const uint32_t Third = PeerKeys.Next();
	const auto Head = PeerPacket(2, First, {}, {Fragments[0]});
	const auto Tail = PeerPacket(4, Third, {}, {Fragments[2]});
	assert(ReceiveWire(Connection, Tail, 0.1).Messages.empty());
	assert(ReceiveWire(Connection, Head, 0.15).bAccepted);
	assert(!ReceiveWire(Connection, Head, 0.16).bAccepted);
	auto Damaged = PeerPacket(3, Second, {}, {Fragments[1]});
	Damaged.back() ^= 1;
	assert(!ReceiveWire(Connection, Damaged, 0.2).bAccepted);
	assert(Connection.Advance(0.6).Datagrams.empty());
	const auto Gap = Connection.Advance(0.601);
	assert(Gap.Datagrams.size() == 1);
	const FTransportPacket Nak = ReadDatagram(Gap, 0, std::nullopt);
	assert(Nak.Header.Sequence == 1 && Nak.Options.size() == 1 &&
		Nak.Options[0].Type == ETransportOption::NegativeAck &&
		Nak.Options[0].Bytes == (std::vector<uint8_t>{1, 0, 0, 0, 3, 0, 0, 0}));

	const auto Repair = PeerPacket(3, Second, {}, {Fragments[1]}, 5, AcCore::TransportRetransmitted);
	const auto Complete = ReceiveWire(Connection, Repair, 0.65);
	assert(Complete.bAccepted && Complete.Messages.size() == 1 &&
		Complete.Messages[0].QueueId == 9 && Complete.Messages[0].Bytes == Message.Bytes);
	const auto BeforeAck = Connection.Advance(2.59);
	assert(BeforeAck.Datagrams.size() == 1);
	const auto Probe = ReadDatagram(BeforeAck, 0, 0x182600F3u);
	assert(Probe.Options[0].Type == ETransportOption::TimeSync);
	// The acknowledgment falls due 11 ms after the keyed probe, so it waits out the guard.
	const auto Guarded = Connection.Advance(2.601);
	assert(Guarded.Datagrams.empty() && Guarded.Deadline && *Guarded.Deadline > 2.88 && *Guarded.Deadline < 2.9);
	const auto Ack = ReadDatagram(Connection.Advance(*Guarded.Deadline), 0, std::nullopt);
	assert(Ack.Header.Sequence == 2 && Ack.Options[0].Type == ETransportOption::PositiveAck &&
		Ack.Options[0].Bytes == (std::vector<uint8_t>{4, 0, 0, 0}));

	const auto Horizon = PeerPacket(5, std::nullopt, {{ETransportOption::PositiveAck, {1, 0, 0, 0}}});
	assert(ReceiveWire(Connection, Horizon, 2.95).bAccepted);
	assert(Connection.Advance(3.48).Datagrams.empty());
	assert(ReadDatagram(Connection.Advance(3.5), 0, std::nullopt).Options[0].Bytes ==
		(std::vector<uint8_t>{1, 0, 0, 0, 5, 0, 0, 0}));
	const auto Empty = PeerPacket(5, std::nullopt, {{ETransportOption::EmptyAcks, {1, 0, 0, 0, 5, 0, 0, 0}}});
	assert(ReceiveWire(Connection, Empty, 3.6).bAccepted);
	assert(Connection.Advance(4.2).Datagrams.empty());
}

static void CheckSendReliability()
{
	FTransportConnection Connection;
	ConfirmConnection(Connection);
	const auto Sent = Connection.SendMessage({5, std::vector<uint8_t>(600, 0xBB)}, 0.1);
	assert(Sent.bAccepted && Sent.Datagrams.size() == 2 && Sent.Datagrams[1].Destination.Port == Peer.Port);
	FTransportIsaac ClientKeys(0);
	const uint32_t FirstKey = ClientKeys.Next();
	const uint32_t SecondKey = ClientKeys.Next();
	const auto First = ReadDatagram(Sent, 0, FirstKey);
	const auto Second = ReadDatagram(Sent, 1, SecondKey);
	assert(First.Header.Sequence == 2 && Second.Header.Sequence == 3);
	assert(First.Header.SenderId == 0x2233 && First.Header.Iteration == 7 &&
		First.Fragments[0].BlobId == 0x2300000000000001ull && First.Fragments[0].QueueId == 5);
	assert(First.Fragments[0].Index == 0 && Second.Fragments[0].Index == 1 &&
		First.Fragments[0].Bytes.size() == 448 && Second.Fragments[0].Bytes.size() == 152);

	assert(Connection.Advance(0.55).Datagrams.empty());
	const auto Acknowledge = PeerPacket(1, std::nullopt, {{ETransportOption::PositiveAck, {3, 0, 0, 0}}});
	assert(ReceiveWire(Connection, Acknowledge, 0.6).bAccepted);
	const auto Request = PeerPacket(1, std::nullopt,
		{{ETransportOption::NegativeAck, {2, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0}}});
	// Sequence 2 is flushed, so it is owed an EmptyAcks. That control repeats sequence 3, just retransmitted,
	// so it waits out the guard. It never rides in a keyed packet: Classic Dereth 1.17 would end the session.
	const auto Retransmit = ReceiveWire(Connection, Request, 0.7);
	assert(Retransmit.bAccepted && Retransmit.Datagrams.size() == 1);
	const auto Again = ReadDatagram(Retransmit, 0, SecondKey);
	assert(Again.Header.Sequence == 3 && Again.Header.Flags == 7 &&
		Again.Header.Interval != Second.Header.Interval && Again.Fragments[0].Bytes == Second.Fragments[0].Bytes);
	assert(Retransmit.Deadline && *Retransmit.Deadline > 0.99 && *Retransmit.Deadline < 1.01);
	const auto Next = ReadDatagram(Connection.SendMessage({9, {0x11}}, 0.8), 0, ClientKeys.Next());
	assert(Next.Header.Sequence == 4 && Next.Fragments[0].BlobId == 0x0300000100000002ull &&
		!FindOption(Next, ETransportOption::EmptyAcks));
	const auto Released = Connection.Advance(1.11);
	const auto Unavailable = ReadDatagram(Released, 0, std::nullopt);
	assert(Released.Datagrams.size() == 1 && Unavailable.Options.size() == 1 && Unavailable.Fragments.empty() &&
		Unavailable.Options[0].Type == ETransportOption::EmptyAcks &&
		Unavailable.Options[0].Bytes == (std::vector<uint8_t>{1, 0, 0, 0, 2, 0, 0, 0}));
	assert(Connection.Advance(1.2).Datagrams.empty());

	// Asked again once 0.3 s have passed since the newest keyed packet, the EmptyAcks goes alone at once.
	const auto Late = ReceiveWire(Connection, PeerPacket(1, std::nullopt,
		{{ETransportOption::NegativeAck, {1, 0, 0, 0, 2, 0, 0, 0}}}), 1.3);
	const auto Alone = ReadDatagram(Late, 0, std::nullopt);
	assert(Late.Datagrams.size() == 1 && Alone.Header.Sequence == 4 &&
		Alone.Options[0].Type == ETransportOption::EmptyAcks);
}

static void CheckRetransmitUnacknowledged()
{
	FTransportConnection Connection;
	assert(!Connection.RetransmitUnacknowledged(0).bAccepted);
	ConfirmConnection(Connection);
	const auto Sent = Connection.SendMessage({5, std::vector<uint8_t>(600, 0xBB)}, 0.1);
	assert(Sent.bAccepted && Sent.Datagrams.size() == 2);
	FTransportIsaac ClientKeys(0);
	ClientKeys.Next();
	const uint32_t SecondKey = ClientKeys.Next();
	const auto Second = ReadDatagram(Sent, 1, SecondKey);
	// The peer has sequence 2: only sequence 3 goes again, under its own key, flagged as a retransmission.
	assert(ReceiveWire(Connection, PeerPacket(1, std::nullopt, {{ETransportOption::PositiveAck, {3, 0, 0, 0}}}), 0.2)
		.bAccepted);
	const auto Repeat = Connection.RetransmitUnacknowledged(0.25);
	assert(Repeat.bAccepted && Repeat.State == ETransportState::Connected && Repeat.Datagrams.size() == 1);
	const auto Again = ReadDatagram(Repeat, 0, SecondKey);
	assert(Again.Header.Sequence == 3 && Again.Header.Flags == 7 && Again.Fragments[0].Bytes == Second.Fragments[0].Bytes);
	// Repeating is idempotent for the peer and leaves the packet retained.
	assert(Connection.RetransmitUnacknowledged(0.3).Datagrams.size() == 1);
	// A quitting caller closes first when the peer's silence would end the session at the next Advance.
	assert(!Connection.HasReceiveExpired(140.2) && Connection.HasReceiveExpired(140.21));
	assert(Connection.Disconnect(0.35).bAccepted && !Connection.HasReceiveExpired(500));
	const auto Closed = Connection.RetransmitUnacknowledged(0.4);
	assert(!Closed.bAccepted && Closed.Datagrams.empty());
}

static void CheckMaintenance()
{
	FTransportConnection Connection;
	ConfirmConnection(Connection);
	FTransportIsaac PeerKeys(0x12345678);
	FTransportIsaac ClientKeys(0);
	const auto Probe = PeerPacket(2, PeerKeys.Next(),
		{{ETransportOption::TimeSync, {0, 0, 0, 0, 0, 0, 0x59, 0x40}}, // 100.0
			{ETransportOption::EchoRequest, {0, 0, 0x80, 0x3F}}}, {}, 6); // 1.0f
	const auto Sample = ReceiveWire(Connection, Probe, 1);
	assert(Sample.ServerClockOffset == 99);
	const auto Reply = ReadDatagram(Sample, 0, ClientKeys.Next());
	assert(Reply.Header.Sequence == 2 && Reply.Options.size() == 2 &&
		Reply.Options[0].Type == ETransportOption::EchoResponse &&
		Reply.Options[0].Bytes == (std::vector<uint8_t>{0, 0, 0x80, 0x3F, 0, 0, 0, 0}) &&
		Reply.Options[1].Type == ETransportOption::Flow &&
		Reply.Options[1].Bytes == (std::vector<uint8_t>{20, 0, 0, 0, 5, 0}));
	const auto Response = PeerPacket(3, PeerKeys.Next(),
		{{ETransportOption::EchoResponse, {0, 0, 0x80, 0x3F, 0, 0, 0, 0x3E}}}, {}, 6); // held 0.125
	const auto Unmatched = ReceiveWire(Connection, Response, 1.5);
	assert(Unmatched.bAccepted && !Unmatched.EchoElapsed && !Unmatched.RoundTripTime && !Unmatched.ServerClockOffset);
	// The due acknowledgment rides in the keyed probe instead of going alone.
	const auto Periodic = Connection.Advance(2.6);
	assert(Periodic.Datagrams.size() == 1);
	const auto Sync = ReadDatagram(Periodic, 0, ClientKeys.Next());
	const FTransportOption* SyncTime = FindOption(Sync, ETransportOption::TimeSync);
	const FTransportOption* SyncAck = FindOption(Sync, ETransportOption::PositiveAck);
	assert(Sync.Options.size() == 3 && SyncTime && FindOption(Sync, ETransportOption::EchoRequest) && SyncAck &&
		SyncAck->Bytes == (std::vector<uint8_t>{3, 0, 0, 0}));
	FByteReader TimeReader(SyncTime->Bytes.data(), SyncTime->Bytes.size());
	double Time = 0;
	assert(TimeReader.ReadF64(Time) && std::abs(Time - 101.6) < 0.0001);
}

// #5829: an unkeyed control repeats the newest keyed sequence. Sent at the same instant as that keyed
// packet it can arrive first, and ACE then never accepts the keyed packet or its retransmissions.
static void CheckAcknowledgmentNeverOvertakesKeyedPacket()
{
	FTransportConnection Connection;
	ConfirmConnection(Connection);
	FTransportIsaac PeerKeys(0x12345678);
	FTransportIsaac ClientKeys(0);
	const auto Probe = PeerPacket(2, PeerKeys.Next(),
		{{ETransportOption::TimeSync, {0, 0, 0, 0, 0, 0, 0x59, 0x40}},
			{ETransportOption::EchoRequest, {0, 0, 0x80, 0x3F}}}, {}, 6);

	// The keyed reply and a due acknowledgment leave in one packet, not as reply N plus control N.
	const auto Replied = ReceiveWire(Connection, Probe, 2.1);
	assert(Replied.Datagrams.size() == 1);
	const auto Reply = ReadDatagram(Replied, 0, ClientKeys.Next());
	const FTransportOption* Carried = FindOption(Reply, ETransportOption::PositiveAck);
	assert(Reply.Header.Sequence == 2 && FindOption(Reply, ETransportOption::EchoResponse) && Carried &&
		Carried->Bytes == (std::vector<uint8_t>{2, 0, 0, 0}));
	assert(Connection.Advance(2.1).Datagrams.empty());

	// A retransmission of the reply drops the acknowledgment it carried.
	const auto Request = PeerPacket(2, std::nullopt, {{ETransportOption::NegativeAck, {1, 0, 0, 0, 2, 0, 0, 0}}});
	const auto Resent = ReadDatagram(ReceiveWire(Connection, Request, 2.2), 0, 0x182600F3u);
	assert(Resent.Header.Sequence == 2 && !FindOption(Resent, ETransportOption::PositiveAck) &&
		FindOption(Resent, ETransportOption::EchoResponse));

	// A gap makes a NAK due 0.6 s later; it may not go alone within the guard of the newest keyed packet.
	PeerKeys.Next();
	const auto Ahead = PeerPacket(4, PeerKeys.Next(), {{ETransportOption::TimeSync, {0, 0, 0, 0, 0, 0, 0x59, 0x40}}});
	assert(ReceiveWire(Connection, Ahead, 2.25).bAccepted);
	const auto Interval = Connection.Advance(2.6);
	const auto Keyed = ReadDatagram(Interval, 0, ClientKeys.Next());
	assert(Interval.Datagrams.size() == 1 && Keyed.Header.Sequence == 3 &&
		!FindOption(Keyed, ETransportOption::NegativeAck));
	const auto Guarded = Connection.Advance(2.75);
	assert(Guarded.Datagrams.empty() && Guarded.Deadline && *Guarded.Deadline > 2.89 && *Guarded.Deadline < 2.91);
	const auto Released = Connection.Advance(*Guarded.Deadline);
	const auto Nak = ReadDatagram(Released, 0, std::nullopt);
	assert(Released.Datagrams.size() == 1 && Nak.Header.Sequence == 3 &&
		Nak.Options[0].Type == ETransportOption::NegativeAck &&
		Nak.Options[0].Bytes == (std::vector<uint8_t>{1, 0, 0, 0, 3, 0, 0, 0}));
}

// A full fragment leaves no room for an acknowledgment, and full packets every 0.2 s keep the guard closed.
// The interval probe has room, so the acknowledgment still goes within one probe period.
static void CheckAcknowledgmentDuringFullPackets()
{
	FTransportConnection Connection;
	ConfirmConnection(Connection);
	FTransportIsaac ClientKeys(0);
	const std::vector<uint8_t> Full(AcCore::TransportFragmentPayloadSize, 0x42);
	for (const double Now : {2.0, 2.2, 2.4})
	{
		const auto Sent = Connection.SendMessage({9, Full}, Now);
		assert(Sent.Datagrams.size() == 1 && ReadDatagram(Sent, 0, ClientKeys.Next()).Options.empty());
		assert(Connection.Advance(Now).Datagrams.empty());
	}
	assert(Connection.SendMessage({9, Full}, 2.6).Datagrams.size() == 1);
	ClientKeys.Next();
	const auto Interval = Connection.Advance(2.6);
	const auto Probe = ReadDatagram(Interval, 0, ClientKeys.Next());
	const FTransportOption* Carried = FindOption(Probe, ETransportOption::PositiveAck);
	assert(Interval.Datagrams.size() == 1 && FindOption(Probe, ETransportOption::TimeSync) && Carried &&
		Carried->Bytes == (std::vector<uint8_t>{1, 0, 0, 0}));
}

static void AppendU32(std::vector<uint8_t>& Bytes, uint32_t Value)
{
	for (int32_t Shift = 0; Shift < 32; Shift += 8)
	{
		Bytes.push_back(static_cast<uint8_t>(Value >> Shift));
	}
}

// A keyed probe that is due first carries none of a full EmptyAcks list: the whole list follows alone.
static void CheckLongEmptyAcksList()
{
	FTransportConnection Connection;
	ConfirmConnection(Connection);
	FTransportIsaac ClientKeys(0);
	ClientKeys.Next();
	assert(Connection.SendMessage({9, {0x11}}, 2.35).Datagrams.size() == 1);
	const uint32_t Listed = static_cast<uint32_t>(AcCore::TransportMaxSequenceListSize);
	std::vector<uint8_t> Request;
	AppendU32(Request, Listed);
	for (uint32_t Sequence = 1000; Sequence < 1000 + Listed; ++Sequence)
	{
		AppendU32(Request, Sequence);
	}
	const auto Owed = ReceiveWire(Connection, PeerPacket(1, std::nullopt, {{ETransportOption::NegativeAck, Request}}), 2.4);
	assert(Owed.bAccepted && Owed.Datagrams.empty());
	const auto Probe = ReadDatagram(Connection.Advance(2.6), 0, ClientKeys.Next());
	assert(!FindOption(Probe, ETransportOption::EmptyAcks));
	const auto Rest = Connection.Advance(2.9);
	const auto Alone = ReadDatagram(Rest, 0, std::nullopt);
	assert(Rest.Datagrams.size() == 1 && Alone.Options.size() == 1 &&
		Alone.Options[0].Type == ETransportOption::EmptyAcks && Alone.Options[0].Bytes == Request);
}

static void CheckShutdown()
{
	FTransportConnection Connection;
	assert(Connection.BeginLogin(Server, AuthFixture(), 0).bAccepted);
	const auto Cancel = Connection.Disconnect(0.1);
	assert(Cancel.bAccepted && Cancel.State == ETransportState::Closed && !Cancel.Deadline && Cancel.Datagrams.empty());

	assert(Connection.BeginLogin(Server, AuthFixture(), 0.2).bAccepted);
	assert(ReceiveWire(Connection, ConnectWire, 0.3).State == ETransportState::AwaitingConfirmation);
	const auto CancelConfirmation = Connection.Disconnect(0.4);
	assert(CancelConfirmation.State == ETransportState::Closed && !CancelConfirmation.Deadline &&
		ReadDatagram(CancelConfirmation, 0, std::nullopt).Header.Flags == 0x8000);

	ConfirmConnection(Connection, 1);
	assert(Connection.SendMessage({9, {1}}, 1.1).bAccepted);
	const auto Close = Connection.Disconnect({7, 8}, 1.2);
	assert(Close.bAccepted && Close.State == ETransportState::Closed && !Close.Deadline && !Close.NetError &&
		Close.Datagrams.size() == 1 && Close.Datagrams[0].Destination.Port == Peer.Port);
	const auto Request = ReadDatagram(Close, 0, std::nullopt);
	assert(Request.Header.Sequence == 0 && Request.Header.Interval == 0 && Request.Header.SenderId == 0x2233 &&
		Request.Header.Iteration == 7 && Request.Header.Flags == 0x8000 && Request.Header.BodySize == 0 &&
		Request.Options.size() == 1 && Request.Options[0].Type == ETransportOption::DisconnectRequest);
	assert(!Connection.SendMessage({9, {1}}, 1.3).bAccepted);
	assert(!Connection.Disconnect(1.4).bAccepted && Connection.Advance(150).Datagrams.empty());

	ConfirmConnection(Connection, 151);
	const auto RemoteClose = PeerPacket(2, 0xFDD4AFEBu,
		{{ETransportOption::Disconnect, {1, 0, 0, 0, 2, 0, 0, 0}}});
	const auto CloseReply = ReceiveWire(Connection, RemoteClose, 151.5);
	assert(CloseReply.State == ETransportState::Closed && !CloseReply.Deadline && CloseReply.NetError &&
		CloseReply.NetError->StringId == 1 && CloseReply.NetError->TableId == 2);
	const auto ReplyPacket = ReadDatagram(CloseReply, 0, 0x182600F3u);
	assert(ReplyPacket.Header.Flags == 0x200002 && ReplyPacket.Header.Sequence == 2 &&
		ReplyPacket.Options[0].Type == ETransportOption::Disconnect &&
		ReplyPacket.Options[0].Bytes == std::vector<uint8_t>(8));
	assert(!ReceiveWire(Connection, RemoteClose, 151.6).bAccepted);
}

static std::vector<uint8_t> ConnectAtIteration(uint16_t Iteration)
{
	FTransportPacket Packet;
	assert(DecodeTransportPacket(ConnectWire.data(), ConnectWire.size(), std::nullopt, Packet));
	Packet.Header.Iteration = Iteration;
	std::vector<uint8_t> Bytes;
	assert(EncodeTransportPacket(Packet, std::nullopt, Bytes));
	return Bytes;
}

static void CheckReconnect()
{
	FTransportConnection Connection;
	assert(Connection.BeginLogin(Server, AuthFixture(), 0).bAccepted);
	const auto First = ReceiveWire(Connection, ConnectAtIteration(0xFFFF), 0.1);
	assert(First.State == ETransportState::AwaitingConfirmation && First.Deadline);
	const auto Repeated = ReceiveWire(Connection, ConnectAtIteration(0xFFFF), 0.2);
	assert(Repeated.bAccepted && Repeated.Datagrams.empty() && Repeated.Deadline == First.Deadline);
	const auto Next = ReceiveWire(Connection, ConnectAtIteration(0), 0.3);
	assert(Next.State == ETransportState::AwaitingConfirmation &&
		ReadDatagram(Next, 0, std::nullopt).Header.Iteration == 0);
	assert(!ReceiveWire(Connection, ConnectAtIteration(0xFFFF), 0.4).bAccepted);
	assert(!ReceiveWire(Connection, PeerPacket(1, std::nullopt), 0.5).bAccepted);
	assert(ReceiveWire(Connection, PeerPacket(1, std::nullopt, {}, {}, 5, 0, 0), 1).State ==
		ETransportState::Connected);

	// Late and invalid traffic cannot refresh the peer's inactivity timer.
	const auto Newer = ConnectAtIteration(1);
	assert(!ReceiveWire(Connection, Newer, 100, {{127, 0, 0, 1}, 9123}).bAccepted);
	assert(!ReceiveWire(Connection, PeerPacket(1, std::nullopt), 120).bAccepted);
	assert(Connection.Advance(141).State == ETransportState::Connected);
	const auto Timeout = Connection.Advance(141.01);
	assert(Timeout.State == ETransportState::TimedOut && !Timeout.Deadline && Timeout.Datagrams.empty());

	ConfirmConnection(Connection, 142);
	const auto Replaced = ReceiveWire(Connection, ConnectAtIteration(8), 143);
	assert(Replaced.bAccepted && Replaced.State == ETransportState::PeerReplaced &&
		!Replaced.Deadline && Replaced.Datagrams.empty());
	ConfirmConnection(Connection, 144);
	const auto Sent = Connection.SendMessage({9, {1}}, 145);
	assert(Sent.bAccepted && ReadDatagram(Sent, 0, 0x182600F3u).Header.Sequence == 2);
}

static void CheckEchoAfterCallerStall()
{
	constexpr double ClockBase = 16777216.0;
	FTransportConnection Connection;
	ConfirmConnection(Connection, ClockBase);
	const auto IntervalSix = Connection.Advance(ClockBase + 2.125);
	// The interval advances before the acknowledgment goes out, so it carries the current interval.
	assert(IntervalSix.Datagrams.size() == 1 && ReadDatagram(IntervalSix, 0, std::nullopt).Header.Interval == 6);
	const auto CatchUp = Connection.Advance(ClockBase + 3.125); // Advance from interval 6 through 8.
	const auto Probe = ReadDatagram(CatchUp, 0, 0x182600F3u);
	const FTransportOption* Request = FindOption(Probe, ETransportOption::EchoRequest);
	assert(Probe.Header.Interval == 8 && Request);
	FByteReader OriginReader(Request->Bytes.data(), Request->Bytes.size());
	float Origin = 0;
	assert(OriginReader.ReadF32(Origin) && Origin == 3.125f);

	auto Response = *Request;
	Response.Type = ETransportOption::EchoResponse;
	Response.Bytes.resize(8);
	const float Held = 0.03125f;
	std::memcpy(Response.Bytes.data() + 4, &Held, sizeof(Held));
	const auto Echo = PeerPacket(2, 0xFDD4AFEBu, {Response});
	const auto Measured = ReceiveWire(Connection, Echo, ClockBase + 3.25);
	assert(Measured.EchoElapsed == 0.125 && Measured.RoundTripTime == 0.09375);
	const auto NoEcho = Connection.Advance(ClockBase + 3.5);
	assert(!NoEcho.EchoElapsed && !NoEcho.RoundTripTime);

	const auto Next = Connection.Advance(ClockBase + 6.125);
	FTransportIsaac ClientKeys(0);
	ClientKeys.Next();
	const auto NextProbe = ReadDatagram(Next, 0, ClientKeys.Next());
	assert(Next.Datagrams.size() == 1 && FindOption(NextProbe, ETransportOption::PositiveAck));
	Response.Bytes = FindOption(NextProbe, ETransportOption::EchoRequest)->Bytes;
	Response.Bytes.resize(8);
	const float ServerClock = 310054528.0f; // Observed in the holding-time field on ACE.
	std::memcpy(Response.Bytes.data() + 4, &ServerClock, sizeof(ServerClock));
	FTransportIsaac ServerKeys(0x12345678u);
	ServerKeys.Next();
	const auto ClockEcho = PeerPacket(3, ServerKeys.Next(), {Response});
	const auto Raw = ReceiveWire(Connection, ClockEcho, ClockBase + 6.25);
	assert(Raw.bAccepted && Raw.EchoElapsed == 0.125 && !Raw.RoundTripTime);
}

int main()
{
	CheckHandshake();
	CheckAccountPasswordLogon();
	CheckOldLoginRefusal();
	CheckProvisionalAcknowledgments();
	CheckReceiveReliability();
	CheckSendReliability();
	CheckRetransmitUnacknowledged();
	CheckMaintenance();
	CheckAcknowledgmentNeverOvertakesKeyedPacket();
	CheckAcknowledgmentDuringFullPackets();
	CheckLongEmptyAcksList();
	CheckShutdown();
	CheckReconnect();
	CheckEchoAfterCallerStall();
}
