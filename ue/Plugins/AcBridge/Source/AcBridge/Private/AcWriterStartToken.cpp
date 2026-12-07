#include "AcWriterStartToken.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

uint64 AcQueryWriterStartToken(uint32 Pid)
{
#if PLATFORM_WINDOWS
	if (Pid == 0u)
	{
		return 0u;
	}
	HANDLE Proc = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, 0 /*bInheritHandle*/, Pid);
	if (Proc == nullptr)
	{
		return 0u;
	}
	uint64 Token = 0u;
	// A Windows process object (and its creation time) outlives the process while any handle to it
	// is open, so the creation time alone does not prove liveness: WAIT_TIMEOUT means still running;
	// WAIT_OBJECT_0 means the process has exited even if a lingering handle keeps it readable.
	if (::WaitForSingleObject(Proc, 0) == WAIT_TIMEOUT)
	{
		FILETIME Creation{}, Exit{}, Kernel{}, User{};
		if (::GetProcessTimes(Proc, &Creation, &Exit, &Kernel, &User))
		{
			Token = (static_cast<uint64>(Creation.dwHighDateTime) << 32) | Creation.dwLowDateTime;
		}
	}
	::CloseHandle(Proc);
	return Token;
#else
	return 0u;
#endif
}
