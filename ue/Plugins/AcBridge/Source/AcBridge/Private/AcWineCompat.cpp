#include "AcWineCompat.h"

#include "Containers/StringConv.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace AcWineCompat
{
	FString GetWineVersion()
	{
#if PLATFORM_WINDOWS
		if (const HMODULE Ntdll = ::GetModuleHandleW(L"ntdll.dll"))
		{
			using FWineGetVersion = const char*(__cdecl*)();
			// Through void* so MSVC's C4191 (FARPROC to another function type) stays quiet.
			if (const FWineGetVersion WineGetVersion = reinterpret_cast<FWineGetVersion>(
					reinterpret_cast<void*>(::GetProcAddress(Ntdll, "wine_get_version"))))
			{
				const char* Version = WineGetVersion();
				return Version && *Version ? FString(ANSI_TO_TCHAR(Version)) : FString(TEXT("unknown"));
			}
		}
#endif
		return FString();
	}
}
