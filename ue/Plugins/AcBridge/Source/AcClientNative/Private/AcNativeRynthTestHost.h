#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeRynthLink.h"
#include "AcTestScratch.h"
#include "AcCore/AcRynthLink.h"
#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#include <initializer_list>
#include <vector>

// Shared by the RynthLink tests: a fake Rynth on loopback.

namespace RynthFrames = AcCore::RynthLink;

/** A stand-in Rynth: a loopback listener, its discovery file, and the one connection it accepted. */
class FFakeRynth final
{
public:
	explicit FFakeRynth(ISocketSubsystem& InSockets)
		: Sockets(InSockets)
	{
		Listener = Sockets.CreateUniqueSocket(NAME_Stream, TEXT("Fake Rynth"), FNetworkProtocolTypes::IPv4);
		const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Address->SetLoopbackAddress();
		Address->SetPort(0);
		if (!Listener || !Listener->Bind(*Address) || !Listener->Listen(4) || !Listener->SetNonBlocking(true))
		{
			Listener.Reset();
			return;
		}
		DiscoveryPath = FPaths::Combine(AcTestScratch::Dir(), TEXT("RynthLink"),
			FGuid::NewGuid().ToString(), TEXT("link.json"));
		FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"port\":%d,\"token\":\"%s\"}"), Listener->GetPortNo(), Token),
			*DiscoveryPath);
	}

	~FFakeRynth()
	{
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(DiscoveryPath), false, true);
	}

	bool IsListening() const { return Listener.IsValid(); }

	/** Pumps the link until this fake has accepted its connection. */
	bool Accept(FAcNativeRynthLink& Link, double Now, FAcRynthLinkRequests& OutRequests, double WaitSeconds = 3.0)
	{
		Client.Reset();
		Reader.Reset();
		const double Deadline = FPlatformTime::Seconds() + WaitSeconds;
		while (FPlatformTime::Seconds() < Deadline)
		{
			Link.Pump(Now, OutRequests);
			bool bPending = false;
			if (Listener->HasPendingConnection(bPending) && bPending)
			{
				Client = FUniqueSocket(Listener->Accept(TEXT("Fake Rynth client")), FSocketDeleter(&Sockets));
				if (Client)
				{
					Client->SetNonBlocking(true);
					return true;
				}
			}
			FPlatformProcess::Sleep(0.005f);
		}
		return false;
	}

	/** The next frame the link sent, pumping it meanwhile; false after a timeout or once the link closed. */
	bool Read(FAcNativeRynthLink& Link, double Now, FAcRynthLinkRequests& OutRequests, RynthFrames::FFrame& OutFrame)
	{
		const double Deadline = FPlatformTime::Seconds() + 3.0;
		while (FPlatformTime::Seconds() < Deadline)
		{
			if (Reader.Next(OutFrame) == RynthFrames::FFrameReader::EStatus::Frame)
			{
				return true;
			}
			Link.Pump(Now, OutRequests);
			uint8 Buffer[4096];
			int32 Count = 0;
			if (!Client->Recv(Buffer, sizeof(Buffer), Count))
			{
				return false;
			}
			if (Count > 0)
			{
				Reader.Append(Buffer, static_cast<size_t>(Count));
				continue;
			}
			FPlatformProcess::Sleep(0.005f);
		}
		return false;
	}

	/** Pumps the link until a frame arrives and returns its type; 0 when none came. */
	int32 ReadType(FAcNativeRynthLink& Link, double Now, FAcRynthLinkRequests& OutRequests, RynthFrames::FFrame& OutFrame)
	{
		return Read(Link, Now, OutRequests, OutFrame) ? OutFrame.Type : 0;
	}

	void Send(uint8 Type, const std::vector<uint8_t>& Body)
	{
		std::vector<uint8_t> Frame;
		RynthFrames::AppendFrame(Frame, Type, Body.data(), Body.size());
		SendRaw(Frame);
	}

	void SendText(uint8 Type, const FString& Text)
	{
		const FTCHARToUTF8 Utf8(*Text);
		Send(Type, std::vector<uint8_t>(reinterpret_cast<const uint8*>(Utf8.Get()), reinterpret_cast<const uint8*>(Utf8.Get()) + Utf8.Length()));
	}

	void SendRaw(const std::vector<uint8_t>& Bytes)
	{
		int32 Sent = 0;
		Client->Send(Bytes.data(), static_cast<int32>(Bytes.size()), Sent);
	}

	/** Sends a frame larger than the socket takes at once, pumping the link meanwhile. */
	bool SendLarge(FAcNativeRynthLink& Link, double Now, FAcRynthLinkRequests& OutRequests, uint8 Type, const std::vector<uint8_t>& Body)
	{
		std::vector<uint8_t> Frame;
		RynthFrames::AppendFrame(Frame, Type, Body.data(), Body.size());
		size_t Offset = 0;
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (Offset < Frame.size() && FPlatformTime::Seconds() < Deadline)
		{
			int32 Sent = 0;
			Client->Send(Frame.data() + Offset, static_cast<int32>(FMath::Min<size_t>(Frame.size() - Offset, 1024 * 1024)), Sent);
			Offset += static_cast<size_t>(FMath::Max(Sent, 0));
			Link.Pump(Now, OutRequests);
		}
		return Offset == Frame.size();
	}

	void Drop() { Client.Reset(); }

	static constexpr const TCHAR* Token = TEXT("fixture-token");
	FString DiscoveryPath;

private:
	ISocketSubsystem& Sockets;
	FUniqueSocket Listener;
	FUniqueSocket Client;
	RynthFrames::FFrameReader Reader;
};

inline std::vector<uint8_t> RynthTestWords(std::initializer_list<uint32> Values)
{
	std::vector<uint8_t> Bytes;
	for (const uint32 Value : Values)
	{
		for (int32 Shift = 0; Shift < 32; Shift += 8)
		{
			Bytes.push_back(static_cast<uint8_t>(Value >> Shift));
		}
	}
	return Bytes;
}

#endif
