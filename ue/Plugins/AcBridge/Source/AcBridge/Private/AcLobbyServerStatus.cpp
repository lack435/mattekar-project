#include "AcLobbyServerStatus.h"

#include "AcCore/AcServerStatusProbe.h"
#include "AddressInfoTypes.h"
#include "Async/Future.h"
#include "Containers/Set.h"
#include "IPAddress.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

static constexpr double AcLobbySelectedProbeInterval = 30.0;
static constexpr double AcLobbyOtherProbeInterval = 55.0;
static constexpr double AcLobbyProbeTimeout = 3.0;
static constexpr double AcLobbyProbeSpacing = 0.25;
static constexpr int32 AcLobbyProbeConcurrency = 8;

struct FAcLobbyServerStatus::FRequest
{
	FRequest(ISocketSubsystem& Sockets, const FResolver& Resolver, const FAcLobbyServerAddress& Address, double Now);
	TOptional<EAcLobbyServerStatus> Poll(double Now);
	bool IsResolving() const { return !Socket; }
	bool IsOldGdl() const { return bOldGdl; }

private:
	bool Send();

	ISocketSubsystem& Sockets;
	FUniqueSocket Socket;
	TFuture<TSharedPtr<FInternetAddr>> Resolution;
	TSharedPtr<FInternetAddr> Destination;
	int32 Port = 0;
	double Deadline = 0.0;
	bool bOldGdl = false;
};

static void AcLobbyResolveHost(const FString& Host, FAcLobbyServerStatus::FResolved Done)
{
	ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetAddressInfoAsync([Done = MoveTemp(Done)](FAddressInfoResult Result)
	{
		Done(Result.Results.IsEmpty() ? nullptr : TSharedPtr<FInternetAddr>(Result.Results[0].Address));
	}, *Host, nullptr, EAddressInfoFlags::Default, FNetworkProtocolTypes::IPv4, SOCKTYPE_Datagram);
}

FAcLobbyServerStatus::FRequest::FRequest(ISocketSubsystem& InSockets, const FResolver& Resolver,
	const FAcLobbyServerAddress& Address, double Now)
	: Sockets(InSockets)
	, Port(Address.Port)
	, Deadline(Now + AcLobbyProbeTimeout)
{
	FIPv4Address NumericAddress{};
	// Parse locally. FInternetAddr's string overload can assert on hostnames
	// on Windows. The round trip also rejects partial numeric parses.
	if (FIPv4Address::Parse(Address.Host, NumericAddress) && NumericAddress.ToString() == Address.Host)
	{
		Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Destination->SetIp(NumericAddress.Value);
		return;
	}

	const TSharedRef<TPromise<TSharedPtr<FInternetAddr>>> Promise = MakeShared<TPromise<TSharedPtr<FInternetAddr>>>();
	Resolution = Promise->GetFuture();
	Resolver(Address.Host, [Promise](TSharedPtr<FInternetAddr> Resolved) { Promise->SetValue(MoveTemp(Resolved)); });
}

bool FAcLobbyServerStatus::FRequest::Send()
{
	// A connected UDP socket accepts only replies from the game endpoint and
	// uses an ephemeral source port distinct from the game session's socket.
	Destination->SetPort(Port);
	Socket = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Mattekar server status"), FNetworkProtocolTypes::IPv4);
	if (!Socket || !Socket->SetNonBlocking(true) || !Socket->Connect(*Destination))
	{
		return false;
	}
	static const std::vector<uint8_t> Probe = AcCore::MakeServerStatusProbe();
	const int32 Size = static_cast<int32>(Probe.size());
	int32 Sent = 0;
	return Size > 0 && Socket->Send(Probe.data(), Size, Sent) && Sent == Size;
}

TOptional<EAcLobbyServerStatus> FAcLobbyServerStatus::FRequest::Poll(double Now)
{
	if (Now >= Deadline)
	{
		return EAcLobbyServerStatus::Down;
	}
	if (!Socket)
	{
		if (Resolution.IsValid())
		{
			if (!Resolution.IsReady())
			{
				return {};
			}
			Destination = Resolution.Get();
		}
		if (!Destination || !Send())
		{
			return EAcLobbyServerStatus::Down;
		}
		Deadline = Now + AcLobbyProbeTimeout;
	}

	// Each recognized status reply fits in 52 bytes. Bound reads per tick even
	// if the endpoint sends an unexpected stream of datagrams.
	uint8 Response[64]{};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		int32 Received = 0;
		if (!Socket->Recv(Response, sizeof(Response), Received))
		{
			const ESocketErrors Error = Sockets.GetLastErrorCode();
			if (Error == SE_EWOULDBLOCK)
			{
				return {};
			}
			if (Error == SE_EMSGSIZE)
			{
				continue;
			}
			return EAcLobbyServerStatus::Down;
		}
		if (Received > 0 && AcCore::IsServerStatusReply(Response, Received))
		{
			bOldGdl = AcCore::IsOldGdlStatusReply(Response, Received);
			return EAcLobbyServerStatus::Up;
		}
	}
	return {};
}

FAcLobbyServerStatus::FAcLobbyServerStatus()
	: FAcLobbyServerStatus(FResolver(&AcLobbyResolveHost))
{
}

FAcLobbyServerStatus::FAcLobbyServerStatus(FResolver InResolver)
	: Resolver(MoveTemp(InResolver))
{
}

FAcLobbyServerStatus::~FAcLobbyServerStatus() = default;

bool FAcLobbyServerStatus::FEntry::IsDue(double Now, bool bIsSelected) const
{
	const double Interval = bIsSelected ? AcLobbySelectedProbeInterval : AcLobbyOtherProbeInterval;
	// A selected server keeps a roughly minute-long retry interval. Background checks back off
	// twice on silence, with jitter to keep clients from checking in lockstep.
	const double Backoff = 1 << FMath::Min(Misses, bIsSelected ? 1 : 2);
	return !Request && (LastCheck < 0.0 || Now >= LastCheck + Interval * Backoff + Jitter);
}

void FAcLobbyServerStatus::SetTargets(TArray<FAcLobbyServerAddress> InAddresses, const FAcLobbyServerAddress& InPriority)
{
	Priority = InPriority;
	Targets.Reset();
	TSet<FAcLobbyServerAddress> Unique;
	for (FAcLobbyServerAddress& Address : InAddresses)
	{
		if (!Address.Host.IsEmpty() && Address.Port > 0 && Address.Port <= MAX_uint16 && !Unique.Contains(Address))
		{
			Unique.Add(Address);
			Targets.Add(MoveTemp(Address));
		}
	}
	for (auto Entry = Entries.CreateIterator(); Entry; ++Entry)
	{
		if (!Unique.Contains(Entry.Key()))
		{
			Entry.RemoveCurrent();
		}
	}
	for (const FAcLobbyServerAddress& Address : Targets)
	{
		Entries.FindOrAdd(Address);
	}
}

void FAcLobbyServerStatus::RefreshSoon(const FAcLobbyServerAddress& Address)
{
	if (FEntry* Entry = Entries.Find(Address); Entry && !Entry->Request)
	{
		Entry->LastCheck = -1.0;
		NextPoll = 0.0;
	}
}

bool FAcLobbyServerStatus::Tick(double Now)
{
	if (Now < NextPoll)
	{
		return false;
	}
	NextPoll = Now + 0.1;
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Sockets)
	{
		return false;
	}

	bool bChanged = false;
	int32 InFlight = 0;
	const auto Poll = [&bChanged, &InFlight, Now](FEntry& Entry)
	{
		if (const TOptional<EAcLobbyServerStatus> Result = Entry.Request->Poll(Now))
		{
			bChanged |= Entry.Status != *Result;
			Entry.Status = *Result;
			Entry.Misses = *Result == EAcLobbyServerStatus::Down ? FMath::Min(Entry.Misses + 1, 2) : 0;
			if (*Result == EAcLobbyServerStatus::Up)
			{
				Entry.bOldGdl = Entry.Request->IsOldGdl();
			}
			Entry.Request.Reset();
		}
		else
		{
			++InFlight;
		}
	};
	for (auto& Pair : Entries)
	{
		if (Pair.Value.Request)
		{
			Poll(Pair.Value);
		}
	}

	if (InFlight == AcLobbyProbeConcurrency || Now < NextLaunch)
	{
		return bChanged;
	}

	const auto Begin = [this, Sockets, &Poll, Now](const FAcLobbyServerAddress& Address, FEntry& Entry)
	{
		NextLaunch = Now + AcLobbyProbeSpacing;
		Entry.LastCheck = Now;
		Entry.Jitter = FMath::FRandRange(0.0, Address == Priority ? 2.0 : 5.0);
		Entry.Request = MakeUnique<FRequest>(*Sockets, Resolver, Address, Now);
		Poll(Entry);
	};
	if (FEntry* Selected = Entries.Find(Priority))
	{
		if (Selected->IsDue(Now, true))
		{
			Begin(Priority, *Selected);
			return bChanged;
		}
		if (Selected->Request && Selected->Request->IsResolving())
		{
			return bChanged;
		}
	}

	// New endpoints and the longest-unchecked endpoints get the available slot.
	int32 NextIndex = INDEX_NONE;
	double OldestCheck = TNumericLimits<double>::Max();
	for (int32 Index = 0; Index < Targets.Num(); ++Index)
	{
		const FAcLobbyServerAddress& Address = Targets[Index];
		const FEntry& Entry = Entries.FindChecked(Address);
		if (!(Address == Priority) && Entry.IsDue(Now, false) && Entry.LastCheck < OldestCheck)
		{
			NextIndex = Index;
			OldestCheck = Entry.LastCheck;
		}
	}
	if (NextIndex != INDEX_NONE)
	{
		const FAcLobbyServerAddress& Address = Targets[NextIndex];
		Begin(Address, Entries.FindChecked(Address));
	}
	return bChanged;
}

EAcLobbyServerStatus FAcLobbyServerStatus::GetStatus(const FAcLobbyServerAddress& Address) const
{
	const FEntry* Entry = Entries.Find(Address);
	return Entry ? Entry->Status : EAcLobbyServerStatus::Checking;
}

bool FAcLobbyServerStatus::IsOldGdl(const FAcLobbyServerAddress& Address) const
{
	const FEntry* Entry = Entries.Find(Address);
	return Entry && Entry->bOldGdl;
}
