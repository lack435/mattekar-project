#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"

class FInternetAddr;

enum class EAcLobbyServerStatus : uint8
{
	Checking,
	Up,
	Down,
};

struct FAcLobbyServerAddress
{
	FString Host;
	int32 Port = 0;

	bool operator==(const FAcLobbyServerAddress& Other) const
	{
		return Port == Other.Port && Host == Other.Host;
	}

	friend uint32 GetTypeHash(const FAcLobbyServerAddress& Address)
	{
		return HashCombine(GetTypeHash(Address.Host), GetTypeHash(Address.Port));
	}
};

/** Game-thread scheduler for lobby reachability, with asynchronous DNS and nonblocking UDP. */
class FAcLobbyServerStatus final
{
public:
	using FResolved = TFunction<void(TSharedPtr<FInternetAddr>)>;
	/** Looks a hostname up and reports its IPv4 address, or null, once and on any thread. */
	using FResolver = TFunction<void(const FString& Host, FResolved Done)>;

	/** Uses the platform's asynchronous DNS lookup. */
	FAcLobbyServerStatus();
	explicit FAcLobbyServerStatus(FResolver InResolver);
	~FAcLobbyServerStatus();

	void SetTargets(TArray<FAcLobbyServerAddress> InAddresses, const FAcLobbyServerAddress& InPriority);
	void RefreshSoon(const FAcLobbyServerAddress& Address);
	bool Tick(double Now);
	EAcLobbyServerStatus GetStatus(const FAcLobbyServerAddress& Address) const;
	/** The server's last answer was the refusal only old GDL servers send: they take a login only in GDLE's form. */
	bool IsOldGdl(const FAcLobbyServerAddress& Address) const;

private:
	struct FRequest;
	struct FEntry
	{
		TUniquePtr<FRequest> Request;
		double LastCheck = -1.0;
		double Jitter = 0.0;
		EAcLobbyServerStatus Status = EAcLobbyServerStatus::Checking;
		int32 Misses = 0;
		bool bOldGdl = false;

		bool IsDue(double Now, bool bIsSelected) const;
	};

	FResolver Resolver;
	TArray<FAcLobbyServerAddress> Targets;
	TMap<FAcLobbyServerAddress, FEntry> Entries;
	FAcLobbyServerAddress Priority;
	double NextPoll = 0.0;
	double NextLaunch = 0.0;
};
