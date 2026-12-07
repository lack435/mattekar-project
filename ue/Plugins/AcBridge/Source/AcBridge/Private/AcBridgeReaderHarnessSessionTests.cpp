#include "AcBridgeReader.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "AcBridgeInputWriter.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"

#include <cstring>

#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

// #3021: the UI gallery publishes the barber session and the server's dialogs into a synthetic Harness section,
// which only the reader maps (the writer opens nothing then, #2110). Both sessions must therefore read through the
// reader, or their windows never show from the gallery's data. The section name carries the process id so a
// parallel run cannot share it, and it never takes a production name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBridgeReaderHarnessSessionTest,
	"Mattekar.Bridge.Reader.HarnessSessionsRead",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBridgeReaderHarnessSessionTest::RunTest(const FString&)
{
	const FString SectionName = FString::Printf(TEXT("Local\\AC1Bridge.Harness.SessionReadTest.%u"),
		FPlatformProcess::GetCurrentProcessId());
	const uint64 SectionBytes = sizeof(AcBridgeShared);
	HANDLE Mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
		static_cast<DWORD>(SectionBytes >> 32), static_cast<DWORD>(SectionBytes & 0xFFFFFFFFull), *SectionName);
	if (!TestNotNull(TEXT("the synthetic section is created"), Mapping))
	{
		return false;
	}
	AcBridgeShared* Shared = static_cast<AcBridgeShared*>(MapViewOfFile(Mapping, FILE_MAP_WRITE, 0, 0, SectionBytes));
	if (!TestNotNull(TEXT("and mapped"), Shared))
	{
		CloseHandle(Mapping);
		return false;
	}
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;

	AcBarberSession& Barber = Shared->barber.session;
	Barber.schema = AC_BARBER_SCHEMA;
	Barber.flags = AC_BARBER_SESSION_VALID | AC_BARBER_SESSION_OPEN;
	Barber.bridge_epoch = 7u;
	Barber.session_generation = 3u;
	Barber.seq = 2u;

	AcServerDialogSnapshot& Dialogs = Shared->server_dialogs.snapshot;
	Dialogs.schema = AC_SERVER_DIALOG_SCHEMA;
	Dialogs.bridge_epoch = 7u;
	Dialogs.latest_serial = 1u;
	AcServerDialogEntry& Question = Dialogs.entries[0];
	Question.serial = 1u;
	Question.kind = AC_SERVER_DIALOG_KIND_YES_NO;
	Question.flags = AC_SERVER_DIALOG_ENTRY_OPEN;
	const char Text[] = "Join the fellowship?";
	FMemory::Memcpy(Question.text, Text, sizeof(Text));
	Question.text_length = static_cast<uint32>(std::strlen(Text));
	Dialogs.seq = 2u;

	const TCHAR* const OverrideVariable = TEXT("AC_BRIDGE_TEST_SECTION");
	const FString PriorOverride = FPlatformMisc::GetEnvironmentVariable(OverrideVariable);
	FPlatformMisc::SetEnvironmentVar(OverrideVariable, *SectionName);
	{
		FAcBridgeInputWriter Writer;
		TestFalse(TEXT("the writer maps nothing under the override"), Writer.EnsureOpen());

		FAcBridgeReader Reader;
		if (TestTrue(TEXT("the reader maps the Harness section"), Reader.EnsureOpen()))
		{
			uint32 BarberSeq = 0u;
			FAcBarberSessionState Session;
			TestTrue(TEXT("the barber session reads"), Reader.ReadBarberSession(BarberSeq, Session));
			TestTrue(TEXT("and is open"), Session.bOpen);
			TestEqual(TEXT("for its generation"), Session.SessionGeneration, 3u);
			TestFalse(TEXT("an unchanged session reads as nothing new"), Reader.ReadBarberSession(BarberSeq, Session));

			uint32 DialogSeq = 0u;
			FAcServerDialogSnapshotState Snapshot;
			TestTrue(TEXT("the server's dialogs read"), Reader.ReadServerDialogs(DialogSeq, Snapshot));
			if (TestEqual(TEXT("one dialog"), Snapshot.Entries.Num(), 1))
			{
				TestTrue(TEXT("an open question"), Snapshot.Entries[0].bOpen);
				TestEqual(TEXT("with its text"), Snapshot.Entries[0].Text, FString(TEXT("Join the fellowship?")));
			}
		}
		Reader.Close();
	}
	FPlatformMisc::SetEnvironmentVar(OverrideVariable, *PriorOverride);
	UnmapViewOfFile(Shared);
	CloseHandle(Mapping);
	return true;
}
#endif
