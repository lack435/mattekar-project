#include "AcNativeOldGdlCheck.h"
#include "AcNativeSessionWorker.h"

#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcServerStatusProbe.h"
#include "AcCore/AcTransportConnection.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"

static constexpr double AcOldGdlRepeatSeconds = 0.5;
// How long the character list waits for the answer. The login itself was just answered, so only loss takes this long.
static constexpr double AcOldGdlHoldSeconds = 2.0;

FAcNativeOldGdlCheck::FAcNativeOldGdlCheck(ISocketSubsystem& Sockets, const AcCore::FTransportEndpoint& Server)
{
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Destination->SetIp((uint32{Server.Address[0]} << 24) | (uint32{Server.Address[1]} << 16) |
		(uint32{Server.Address[2]} << 8) | uint32{Server.Address[3]});
	Destination->SetPort(Server.Port);
	Socket = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Mattekar classic GDL check"), FNetworkProtocolTypes::IPv4);
	if (Socket && (!Socket->SetNonBlocking(true) || !Socket->Connect(*Destination)))
	{
		Socket.Reset();
	}
}

TOptional<bool> FAcNativeOldGdlCheck::Poll(double Now)
{
	if (!Socket)
	{
		return {};
	}
	if (Now >= NextSend)
	{
		NextSend = Now + AcOldGdlRepeatSeconds;
		const std::vector<uint8_t> Probe = AcCore::MakeServerStatusProbe();
		int32 Sent = 0;
		Socket->Send(Probe.data(), static_cast<int32>(Probe.size()), Sent);
	}
	uint8 Response[64]{};
	int32 Received = 0;
	while (Socket->Recv(Response, sizeof(Response), Received) && Received > 0)
	{
		if (AcCore::IsServerStatusReply(Response, Received))
		{
			return AcCore::IsOldGdlStatusReply(Response, Received);
		}
	}
	return {};
}

bool FAcNativeSessionWorker::IsServerSettled(double Now)
{
	if (!OldGdlCheck)
	{
		return true;
	}
	if (OldGdlCheckDeadline == 0.0)
	{
		OldGdlCheckDeadline = Now + AcOldGdlHoldSeconds;
	}
	return Now >= OldGdlCheckDeadline;
}

void FAcNativeSessionWorker::ApplyClassicGdlRules()
{
	GdlRules = AcCore::MakeClassicGdlRules(GetClientRules());
	ClientRules.store(&GdlRules);
}

void FAcNativeSessionWorker::ApplyGdleRules()
{
	GdlRules = AcCore::MakeGdleRules(GetClientRules());
	ClientRules.store(&GdlRules);
}

void FAcNativeSessionWorker::PumpOldGdlCheck(double Now)
{
	if (!OldGdlCheck)
	{
		return;
	}
	if (Phase > EAcNativeSessionPhase::CharacterList)
	{
		// The classic rules never start under a character in the world, even for an answer already waiting here.
		UE_LOG(LogAcNativeSession, Warning, TEXT("Native server rules: GDLE (no answer to the status check in time)"));
		ApplyGdleRules();
		OldGdlCheck.Reset();
	}
	else if (const TOptional<bool> bOldGdl = OldGdlCheck->Poll(Now))
	{
		if (*bOldGdl)
		{
			ApplyClassicGdlRules();
		}
		else
		{
			ApplyGdleRules();
		}
		UE_LOG(LogAcNativeSession, Log, TEXT("Native server rules: %s"),
			*bOldGdl ? TEXT("classic GDL") : TEXT("GDLE"));
		OldGdlCheck.Reset();
	}
	if (PendingRoster && bSentDatEnd && Phase == EAcNativeSessionPhase::Connecting && IsServerSettled(Now))
	{
		if (OldGdlCheck && bKnownClassicGdl)
		{
			UE_LOG(LogAcNativeSession, Log, TEXT("Native server rules: classic GDL, as before (no answer to the status check in time)"));
			ApplyClassicGdlRules();
			OldGdlCheck.Reset();
		}
		PublishRoster(*PendingRoster);
		PendingRoster.reset();
	}
}
