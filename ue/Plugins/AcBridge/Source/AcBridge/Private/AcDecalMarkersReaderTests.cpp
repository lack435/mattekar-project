#include "AcDecalMarkersReader.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "ac_decal_markers.h"

#include <limits>

#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

// Plays the session (owns the section) and the sidecar (publishes markers) around one reader.
class FAcDecalMarkersTestSection
{
public:
	explicit FAcDecalMarkersTestSection(const FString& Name)
	{
		Mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(AcDecal::FMarkersSection), *Name);
		Section = Mapping ? static_cast<AcDecal::FMarkersSection*>(MapViewOfFile(Mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)) : nullptr;
		if (Section)
		{
			Section->Header.Version = AcDecal::MarkersVersion;
		}
	}
	~FAcDecalMarkersTestSection()
	{
		if (Section)
		{
			UnmapViewOfFile(Section);
		}
		if (Mapping)
		{
			CloseHandle(Mapping);
		}
	}

	bool IsValid() const { return Section != nullptr; }

	// Attach as this process (alive) or as a process ID nothing runs under (dead).
	void Attach(bool bAlive)
	{
		FILETIME Created{}, Exited{}, Kernel{}, User{};
		GetProcessTimes(GetCurrentProcess(), &Created, &Exited, &Kernel, &User);
		Section->Header.ProcessId = bAlive ? FPlatformProcess::GetCurrentProcessId() : 0xFFFFFFF0u;
		Section->Header.ProcessCreationTime = (static_cast<uint64>(Created.dwHighDateTime) << 32) | Created.dwLowDateTime;
		++Section->Header.Generation;
	}

	void Publish(const TArray<AcDecal::FWorldMarker>& Markers)
	{
		++Section->Header.Sequence;
		FMemory::Memcpy(Section->Markers, Markers.GetData(), Markers.Num() * sizeof(AcDecal::FWorldMarker));
		Section->Header.Count = static_cast<uint32>(Markers.Num());
		++Section->Header.Sequence;
	}

	AcDecal::FMarkersSection* Section = nullptr;

private:
	HANDLE Mapping = nullptr;
};

static AcDecal::FWorldMarker MakeTestMarker(uint32 Id, const char* Text)
{
	AcMarker Marker{};
	Marker.id = Id;
	Marker.flags = AC_MK_VISIBLE | AC_MK_TEXT_3D;
	Marker.anchor_kind = AC_MK_ANCHOR_OBJECT;
	Marker.anchor_guid = 0x80001234u;
	Marker.orient_kind = AC_MK_ORIENT_CAMERA;
	Marker.visual_kind = AC_MK_VIS_TEXT;
	Marker.scale = 0.3f;
	FCStringAnsi::Strncpy(Marker.text, Text, AC_MARKER_TEXT_MAX);
	return {Marker, 0.3f, 4.0f};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDecalMarkersReaderTest,
	"Mattekar.NativeCore.DecalMarkers.Reader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDecalMarkersReaderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Name = FString(AcDecal::MarkersPrefix) + TEXT("test.") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FAcDecalMarkersTestSection Producer(Name);
	FAcDecalMarkersReader Reader;
	TArray<AcDecal::FWorldMarker> Read;
	if (!TestTrue(TEXT("the section exists"), Producer.IsValid() && Reader.OpenSection(Name)))
	{
		return false;
	}
	Producer.Attach(true);
	Producer.Publish({MakeTestMarker(1, "Drudge Skulker [12]"), MakeTestMarker(2, "Banderling")});
	TestTrue(TEXT("a live producer's set and independent scales are read"), Reader.Read(Read) && Read.Num() == 2
		&& Read[0].Marker.id == 1 && Read[0].Marker.scale == 0.3f && Read[0].ScaleY == 0.3f && Read[0].ScaleZ == 4.0f
		&& FCStringAnsi::Strcmp(Read[1].Marker.text, "Banderling") == 0);
	TestFalse(TEXT("an unchanged set is not read again"), Reader.Read(Read));

	AcDecal::FWorldMarker Broken = MakeTestMarker(3, "Broken");
	Broken.ScaleZ = std::numeric_limits<float>::quiet_NaN();
	Producer.Publish({MakeTestMarker(1, "Drudge Skulker [12]"), Broken});
	TestTrue(TEXT("a changed set drops a non-finite record"), Reader.Read(Read) && Read.Num() == 1 && Read[0].Marker.id == 1);

	Producer.Attach(false);
	TestTrue(TEXT("a dead producer's markers are withdrawn"), Reader.Read(Read) && Read.Num() == 0);
	TestFalse(TEXT("and stay withdrawn"), Reader.Read(Read));
	return true;
}

#endif
