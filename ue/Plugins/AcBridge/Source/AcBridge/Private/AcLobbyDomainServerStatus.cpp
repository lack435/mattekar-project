#include "AcLobbyDomain.h"

#include "AcLobbyNativeSession.h"
#include "AcLobbyNativeStatus.h"
#include "AcLobbyServerStatus.h"
#include "AcLobbyScreen.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"

static constexpr const TCHAR* AcLobbyStatusPreviewHost = TEXT("example.invalid");
static constexpr int32 AcLobbyStatusPreviewUpPort = 9000;
static constexpr int32 AcLobbyStatusPreviewDownPort = 9001;

void UAcLobbyDomain::TickServerStatus()
{
	if (!Screen || !Screen->IsVisible() || bPreview ||
		Phase == EAcLobbyPhase::HostLost || Phase == EAcLobbyPhase::ClientEnding ||
		(!IsNativeBackend() && bReaderConnected))
	{
		ServerStatus.Reset();
		return;
	}
	if (!ServerStatus)
	{
		ServerStatus = MakeShared<FAcLobbyServerStatus>();
		bServerStatusTargetsDirty = true;
	}
	if (bServerStatusTargetsDirty)
	{
		bServerStatusTargetsDirty = false;
		TArray<FAcLobbyServerAddress> Addresses;
		Addresses.Reserve(State.Servers.Num() + Directory.Num());
		for (const FAcLobbyServer& Server : State.Servers)
		{
			Addresses.Add({Server.Host, Server.Port});
		}
		for (const FAcLobbyDirectoryEntry& Server : Directory)
		{
			Addresses.Add({Server.Host, Server.Port});
		}
		const FAcLobbyServer* Selected = State.FindServer(ServerStatusPriorityId);
		const FAcLobbyServerAddress Priority = Selected
			? FAcLobbyServerAddress{Selected->Host, Selected->Port} : FAcLobbyServerAddress{};
		ServerStatus->SetTargets(MoveTemp(Addresses), Priority);
	}
	if (ServerStatus->Tick(FPlatformTime::Seconds()))
	{
		ServerStatusChanged.Broadcast();
	}
}

EAcLobbyServerStatus UAcLobbyDomain::GetServerStatus(const FString& Host, int32 Port) const
{
	if (bServerStatusPreview && Host == AcLobbyStatusPreviewHost)
	{
		if (Port == AcLobbyStatusPreviewUpPort)
		{
			return EAcLobbyServerStatus::Up;
		}
		if (Port == AcLobbyStatusPreviewDownPort)
		{
			return EAcLobbyServerStatus::Down;
		}
	}
	return ServerStatus ? ServerStatus->GetStatus({Host, Port}) : EAcLobbyServerStatus::Checking;
}

bool UAcLobbyDomain::IsKnownClassicGdl(const FString& Host, int32 Port) const
{
	if (ServerStatus && ServerStatus->GetStatus({Host, Port}) == EAcLobbyServerStatus::Up)
	{
		return ServerStatus->IsOldGdl({Host, Port});
	}
	return ClassicGdlServers.Contains(FString::Printf(TEXT("%s:%d"), *Host, Port));
}

FString UAcLobbyDomain::GetSessionServerName() const
{
	const FAcLobbyServer* Server = State.FindServerAt(LoginServerHost, LoginServerPort);
	return Server ? Server->Name : FString();
}

bool UAcLobbyDomain::IsSessionServerAce() const
{
	const FAcLobbyServer* Server = State.FindServerAt(LoginServerHost, LoginServerPort);
	return Server && Server->Emulator == EAcLobbyEmulator::Ace;
}

void UAcLobbyDomain::SetServerStatusPriority(const FString& ServerId)
{
	if (ServerStatusPriorityId != ServerId)
	{
		ServerStatusPriorityId = ServerId;
		bServerStatusTargetsDirty = true;
	}
}

void UAcLobbyDomain::RefreshFailedLoginServerStatus()
{
	if (ServerStatus)
	{
		ServerStatus->RefreshSoon({LoginServerHost, LoginServerPort});
	}
}

FAcLobbyStatusMessage UAcLobbyDomain::DescribeNativeFailure() const
{
	const EAcNativeSessionError Error = Native->Update.Error;
	const FAcLobbyServer* Server = State.FindServerAt(LoginServerHost, LoginServerPort);
	return AcLobbyNativeStatus::DescribeError(Error, Error == EAcNativeSessionError::NoServerResponse && Server &&
		Server->Emulator != EAcLobbyEmulator::Gdle && ServerStatus &&
		ServerStatus->IsOldGdl({LoginServerHost, LoginServerPort}));
}

void UAcLobbyDomain::PrepareServerStatusPreview()
{
	ServerStatus.Reset();
	StoreDirectory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"), TEXT("LobbyStatusPreview"));
	State = {};
	Directory.Reset();
	DirectoryStatus = FText::GetEmpty();
	AccountsWithPassword.Reset();

	const auto AddServer = [this](const TCHAR* Name, int32 Port, EAcLobbyEmulator Emulator)
	{
		FAcLobbyServer& Server = State.Servers.AddDefaulted_GetRef();
		Server.Id = AcLobbyStore::NewId();
		Server.Name = Name;
		Server.Host = AcLobbyStatusPreviewHost;
		Server.Port = Port;
		Server.Emulator = Emulator;
	};
	AddServer(TEXT("Holtburg"), AcLobbyStatusPreviewUpPort, EAcLobbyEmulator::Ace);
	AddServer(TEXT("Lytelthorpe"), AcLobbyStatusPreviewDownPort, EAcLobbyEmulator::Gdle);
	AddServer(TEXT("Yaraq"), 9002, EAcLobbyEmulator::Ace);
	State.LastServerId = State.Servers[0].Id;
	SetStatus(FText::GetEmpty(), EAcUiTone::Muted);
	Broadcast();
}
