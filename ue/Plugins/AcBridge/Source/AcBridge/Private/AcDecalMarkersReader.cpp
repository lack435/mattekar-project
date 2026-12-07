#include "AcDecalMarkersReader.h"

#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "ac_decal_markers.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

// A dead sidecar is found within this many seconds; checking costs a process handle.
static constexpr double MarkersLivenessCheckSeconds = 0.25;

static bool IsMarkerFinite(const AcDecal::FWorldMarker& Record)
{
	const AcMarker& Marker = Record.Marker;
	const float Values[] = {Marker.anchor_coords.x, Marker.anchor_coords.y, Marker.anchor_coords.z, Marker.anchor_frac,
		Marker.anchor_offset.x, Marker.anchor_offset.y, Marker.anchor_offset.z, Marker.orient_coords.x,
		Marker.orient_coords.y, Marker.orient_coords.z, Marker.orient_frac, Marker.scale,
		Record.ScaleY, Record.ScaleZ};
	for (const float Value : Values)
	{
		if (!FMath::IsFinite(Value))
		{
			return false;
		}
	}
	return true;
}

FAcDecalMarkersReader::~FAcDecalMarkersReader()
{
	Close();
}

bool FAcDecalMarkersReader::Open(const FString& InEndpoint)
{
	if (!OpenSection(FString(AcDecal::MarkersPrefix) + InEndpoint))
	{
		return false;
	}
	Endpoint = InEndpoint;
	return true;
}

bool FAcDecalMarkersReader::OpenSection(const FString& SectionName)
{
	Close();
#if PLATFORM_WINDOWS
	HANDLE NewMapping = OpenFileMappingW(FILE_MAP_READ, false, *SectionName);
	if (!NewMapping)
	{
		return false;
	}
	void* View = MapViewOfFile(NewMapping, FILE_MAP_READ, 0, 0, sizeof(AcDecal::FMarkersSection));
	if (!View)
	{
		CloseHandle(NewMapping);
		return false;
	}
	Mapping = NewMapping;
	Section = static_cast<AcDecal::FMarkersSection*>(View);
	if (Section->Header.Version != AcDecal::MarkersVersion)
	{
		Close();
		return false;
	}
	return true;
#else
	return false;
#endif
}

void FAcDecalMarkersReader::Close()
{
#if PLATFORM_WINDOWS
	if (Section)
	{
		UnmapViewOfFile(Section);
	}
	if (Mapping)
	{
		CloseHandle(Mapping);
	}
#endif
	Section = nullptr;
	Mapping = nullptr;
	Endpoint.Reset();
	LastSequence = 0;
	LastGeneration = 0;
	CheckedProcessId = 0;
	CheckedCreationTime = 0;
	NextLivenessCheck = 0.0;
	bProducerAlive = false;
	bHaveSet = false;
}

bool FAcDecalMarkersReader::IsProducerAlive()
{
#if PLATFORM_WINDOWS
	const uint32 ProcessId = Section->Header.ProcessId;
	const uint64 CreationTime = Section->Header.ProcessCreationTime;
	const double Now = FPlatformTime::Seconds();
	if (ProcessId == CheckedProcessId && CreationTime == CheckedCreationTime && Now < NextLivenessCheck)
	{
		return bProducerAlive;
	}
	CheckedProcessId = ProcessId;
	CheckedCreationTime = CreationTime;
	NextLivenessCheck = Now + MarkersLivenessCheckSeconds;
	bProducerAlive = false;
	if (ProcessId)
	{
		// The creation time pins the process: Windows reuses process IDs.
		HANDLE Process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, ProcessId);
		if (Process)
		{
			FILETIME Created{}, Exited{}, Kernel{}, User{};
			DWORD ExitCode = 0;
			bProducerAlive = GetProcessTimes(Process, &Created, &Exited, &Kernel, &User)
				&& ((static_cast<uint64>(Created.dwHighDateTime) << 32) | Created.dwLowDateTime) == CreationTime
				&& GetExitCodeProcess(Process, &ExitCode) && ExitCode == STILL_ACTIVE;
			CloseHandle(Process);
		}
	}
	return bProducerAlive;
#else
	return false;
#endif
}

bool FAcDecalMarkersReader::Read(TArray<AcDecal::FWorldMarker>& Out)
{
	Out.Reset();
	if (!Section)
	{
		return false;
	}
	if (!IsProducerAlive())
	{
		const bool bWithdrawn = bHaveSet;
		bHaveSet = false;
		LastSequence = 0;
		LastGeneration = 0;
		return bWithdrawn;
	}
	const volatile uint32* SequenceWord = &Section->Header.Sequence;
	const uint32 Sequence = *SequenceWord;
	FPlatformMisc::MemoryBarrier();
	const uint32 Generation = Section->Header.Generation;
	if ((Sequence & 1u) || (bHaveSet && Sequence == LastSequence && Generation == LastGeneration))
	{
		return false; // the sidecar is writing, or nothing changed
	}
	const uint32 Count = FMath::Min<uint32>(Section->Header.Count, AC_BRIDGE_MAX_MARKERS);
	Out.SetNumUninitialized(static_cast<int32>(Count));
	if (Count)
	{
		FMemory::Memcpy(Out.GetData(), Section->Markers, Count * sizeof(AcDecal::FWorldMarker));
	}
	FPlatformMisc::MemoryBarrier();
	if (*SequenceWord != Sequence)
	{
		Out.Reset();
		return false; // written during the copy: the next tick reads it whole
	}
	Out.RemoveAll([](const AcDecal::FWorldMarker& Record) { return !IsMarkerFinite(Record); });
	for (AcDecal::FWorldMarker& Record : Out)
	{
		Record.Marker.text[AC_MARKER_TEXT_MAX - 1] = '\0';
	}
	LastSequence = Sequence;
	LastGeneration = Generation;
	bHaveSet = true;
	return true;
}
