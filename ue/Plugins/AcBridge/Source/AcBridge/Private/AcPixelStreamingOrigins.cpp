#include "AcPixelStreamingOrigins.h"

#include "AcBridgeLog.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"

#if WITH_EDITOR && PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include "Windows/HideWindowsPlatformTypes.h"

// Every IPv4 address on an adapter that is up, but loopback. Not ISocketSubsystem::GetLocalAdapterAddresses: it keeps
// only Ethernet and Wi-Fi adapters, which drops virtual ones such as Tailscale's.
static void AddAdapterAddresses(TArray<FString>& OutOrigins)
{
	const ULONG Flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER |
		GAA_FLAG_SKIP_FRIENDLY_NAME;
	ULONG Size = 0;
	if (::GetAdaptersAddresses(AF_INET, Flags, nullptr, nullptr, &Size) != ERROR_BUFFER_OVERFLOW)
	{
		return;
	}
	TArray<uint8> Buffer;
	Buffer.SetNumZeroed(static_cast<int32>(Size));
	IP_ADAPTER_ADDRESSES* Adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(Buffer.GetData());
	if (::GetAdaptersAddresses(AF_INET, Flags, nullptr, Adapters, &Size) != ERROR_SUCCESS)
	{
		return;
	}
	for (const IP_ADAPTER_ADDRESSES* Adapter = Adapters; Adapter; Adapter = Adapter->Next)
	{
		if (Adapter->OperStatus != IfOperStatusUp || Adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
		{
			continue;
		}
		for (const IP_ADAPTER_UNICAST_ADDRESS* Unicast = Adapter->FirstUnicastAddress; Unicast; Unicast = Unicast->Next)
		{
			const sockaddr_in* Address = reinterpret_cast<const sockaddr_in*>(Unicast->Address.lpSockaddr);
			char Text[INET_ADDRSTRLEN] = {};
			if (Address && Address->sin_family == AF_INET && ::inet_ntop(AF_INET, &Address->sin_addr, Text, sizeof(Text)))
			{
				OutOrigins.AddUnique(FString::Printf(TEXT("http://%hs"), Text));
			}
		}
	}
}
#endif

void AcPixelStreamingOrigins::AllowHostAddresses()
{
#if WITH_EDITOR && PLATFORM_WINDOWS
	// Absent when the plugin is not loaded (packaged builds, a project without it).
	IConsoleVariable* Origins = IConsoleManager::Get().FindConsoleVariable(
		TEXT("PixelStreaming2.InternalSignallingServer.AllowedOrigins"));
	if (!Origins)
	{
		return;
	}
	const FString Configured = Origins->GetString();
	if (Configured.IsEmpty())
	{
		return; // An empty list disables the filter; adding to it would turn the filter on.
	}
	TArray<FString> Allowed;
	Configured.ParseIntoArray(Allowed, TEXT(","), true);
	for (FString& Origin : Allowed)
	{
		Origin.TrimStartAndEndInline();
	}
	// A browser writes an IPv6 host in brackets; IPv4 and the name cover the LAN and the tailnet.
	Allowed.AddUnique(FString::Printf(TEXT("http://%s"), FPlatformProcess::ComputerName()));
	AddAdapterAddresses(Allowed);
	const FString Joined = FString::Join(Allowed, TEXT(","));
	Origins->Set(*Joined, ECVF_SetByCode);
	UE_LOG(LogAcBridge, Log, TEXT("Pixel Streaming allowed origins: %s"), *Joined);
#endif
}
