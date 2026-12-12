#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"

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
	FAcLobbyServerStatus();
	~FAcLobbyServerStatus();

	void SetTargets(TArray<FAcLobbyServerAddress> InAddresses, const FAcLobbyServerAddress& InPriority);
	void RefreshSoon(const FAcLobbyServerAddress& Address);
	bool Tick(double Now);
	EAcLobbyServerStatus GetStatus(const FAcLobbyServerAddress& Address) const;

private:
	struct FRequest;
	struct FEntry
	{
		TUniquePtr<FRequest> Request;
		double LastCheck = -1.0;
		double Jitter = 0.0;
		EAcLobbyServerStatus Status = EAcLobbyServerStatus::Checking;
		int32 Misses = 0;

		bool IsDue(double Now, bool bIsSelected) const;
	};

	TArray<FAcLobbyServerAddress> Targets;
	TMap<FAcLobbyServerAddress, FEntry> Entries;
	FAcLobbyServerAddress Priority;
	double NextPoll = 0.0;
	double NextLaunch = 0.0;
};
