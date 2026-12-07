#include "AcMusicBankResidency.h"

#include "Async/MappedFileHandle.h"
#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"
#include "Templates/AlignmentTemplates.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"

// Banks load and release on their own tasks (tests load several), so each quota change is a
// read-modify-write of the process's working-set limits that must not interleave with another.
static FCriticalSection GAcMusicWorkingSetMutex;

static bool AdjustAcMusicWorkingSet(int64 DeltaBytes)
{
	FScopeLock Lock(&GAcMusicWorkingSetMutex);
	SIZE_T Minimum = 0;
	SIZE_T Maximum = 0;
	DWORD Flags = 0;
	if (!::GetProcessWorkingSetSizeEx(::GetCurrentProcess(), &Minimum, &Maximum, &Flags))
	{
		return false;
	}
	const int64 NewMinimum = FMath::Max<int64>(static_cast<int64>(Minimum) + DeltaBytes, 0);
	const int64 NewMaximum = FMath::Max<int64>(static_cast<int64>(Maximum) + DeltaBytes, NewMinimum);
	return ::SetProcessWorkingSetSizeEx(::GetCurrentProcess(), static_cast<SIZE_T>(NewMinimum),
		static_cast<SIZE_T>(NewMaximum), Flags) != 0;
}
#endif

int64 PinAcMusicBankPages(TConstArrayView<IMappedFileRegion*> Regions)
{
#if PLATFORM_WINDOWS
	SYSTEM_INFO System{};
	::GetSystemInfo(&System);
	const int64 PageSize = System.dwPageSize;
	TArray<WIN32_MEMORY_RANGE_ENTRY> Ranges;
	Ranges.Reserve(Regions.Num());
	int64 QuotaBytes = 0;
	for (IMappedFileRegion* Region : Regions)
	{
		WIN32_MEMORY_RANGE_ENTRY& Range = Ranges.AddDefaulted_GetRef();
		Range.VirtualAddress = const_cast<uint8*>(Region->GetMappedPtr());
		Range.NumberOfBytes = static_cast<SIZE_T>(Region->GetMappedSize());
		// A range that does not start on a page boundary spans one page more than its length.
		QuotaBytes += Align(Region->GetMappedSize(), PageSize) + PageSize;
	}
	if (Ranges.IsEmpty())
	{
		return 0;
	}
	// Large concurrent reads instead of one fault per page; VirtualLock below waits for the rest.
	::PrefetchVirtualMemory(::GetCurrentProcess(), static_cast<ULONG_PTR>(Ranges.Num()), Ranges.GetData(), 0);
	if (AdjustAcMusicWorkingSet(QuotaBytes))
	{
		int32 Locked = 0;
		while (Locked < Ranges.Num() && ::VirtualLock(Ranges[Locked].VirtualAddress, Ranges[Locked].NumberOfBytes))
		{
			++Locked;
		}
		if (Locked == Ranges.Num())
		{
			return QuotaBytes;
		}
		for (int32 Index = 0; Index < Locked; ++Index)
		{
			::VirtualUnlock(Ranges[Index].VirtualAddress, Ranges[Index].NumberOfBytes);
		}
		AdjustAcMusicWorkingSet(-QuotaBytes);
	}
#endif
	for (IMappedFileRegion* Region : Regions)
	{
		Region->PreloadHint();
	}
	return 0;
}

void UnpinAcMusicBankPages(int64 PinnedBytes)
{
#if PLATFORM_WINDOWS
	if (PinnedBytes > 0)
	{
		AdjustAcMusicWorkingSet(-PinnedBytes);
	}
#endif
}
