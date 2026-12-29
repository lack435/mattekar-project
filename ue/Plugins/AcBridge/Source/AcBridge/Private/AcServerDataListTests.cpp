#if WITH_DEV_AUTOMATION_TESTS
#include "AcServerDataList.h"

#include "Misc/AutomationTest.h"

// Written and signed by tools/server_data_list.py with a key made for this test.
static const TCHAR* const ServerDataTestKey = TEXT("MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEX4q1GnH7VnBMK7DFg0Dpm/mrlstWqLH5vSCSTQ1VULuxfJsv5W62W9VRh9Hdhy3Em1MXwUyf7yKz2zb1i5N8BQ==");
static const ANSICHAR ServerDataTestList[] =
	"MATTEKAR-SERVER-DATA 1\n"
	"NUMBER 7\n"
	"DATE 2026-12-28\n"
	"SERVER play.example.org:9000 https://data.example.org/overlay\n"
	"SERVER second.example:9010 https://two.example/x\n"
	"SIG MEQCIFkP+kzwm0HhqFgPHlxxweZ6wLYXsD50bu23mq/JRvxmAiBfETKXGTcX3GirUG/5/78XeIN+larWtCIweYd0ZY6aqg==\n";
static const ANSICHAR ServerDataTestHttpList[] =
	"MATTEKAR-SERVER-DATA 1\n"
	"NUMBER 7\n"
	"DATE 2026-12-28\n"
	"SERVER x.example:1 http://127.0.0.1:81/a\n"
	"SIG MEQCIHmqVV+VJyxezrBhTmatXM75nCaaYF/uSGWkMSuz07UfAiBnexQQagYSJ3hWYJR2plGKbfg9RxTNykAyS3ISe59Row==\n";

static bool ReadServerDataTest(const FString& Text, FAcServerDataList& OutList, bool bAllowPlainHttp = false,
	const FString& Key = ServerDataTestKey)
{
	const FTCHARToUTF8 Bytes(*Text, Text.Len());
	FString Error;
	const bool bRead = AcServerDataList::Read(
		MakeArrayView(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()), Key, bAllowPlainHttp, OutList, Error);
	return bRead == Error.IsEmpty() && bRead;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDataListTest, "Mattekar.Lobby.ServerData.SignedList",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDataListTest::RunTest(const FString&)
{
	FAcServerDataList List;
	const FString Whole(ServerDataTestList);
	TestTrue(TEXT("a signed list reads"), ReadServerDataTest(Whole, List));
	TestEqual(TEXT("number"), List.Number, 7u);
	TestEqual(TEXT("date"), List.Date, FString(TEXT("2026-12-28")));
	TestEqual(TEXT("servers"), List.Servers.Num(), 2);
	const FAcServerDataEntry* Entry = List.Find(TEXT("PLAY.example.org"), 9000);
	TestTrue(TEXT("found whatever its case"), Entry && Entry->BaseUrl == TEXT("https://data.example.org/overlay"));
	TestNull(TEXT("another port is another server"), List.Find(TEXT("play.example.org"), 9001));

	const auto Refuses = [this, &List](const TCHAR* What, const FString& Text, const FString& Key = ServerDataTestKey)
	{
		TestFalse(What, ReadServerDataTest(Text, List, false, Key));
		TestTrue(TEXT("a refused list names no servers"), List.Servers.IsEmpty() && List.Number == 0);
	};
	Refuses(TEXT("nothing"), FString());
	Refuses(TEXT("a web page"), TEXT("<html>Not found</html>"));
	Refuses(TEXT("a changed server"), Whole.Replace(TEXT("play.example.org"), TEXT("evil.example.org")));
	Refuses(TEXT("a changed number"), Whole.Replace(TEXT("NUMBER 7"), TEXT("NUMBER 8")));
	Refuses(TEXT("a line put in before the signature"), Whole.Replace(TEXT("SIG "), TEXT("SERVER a.example:1 https://a.example\nSIG ")));
	Refuses(TEXT("the list without its first line"), Whole.Mid(Whole.Find(TEXT("\n")) + 1));
	Refuses(TEXT("a list cut off"), Whole.LeftChop(12));
	Refuses(TEXT("a list without a signature"), Whole.Left(Whole.Find(TEXT("SIG "))));
	Refuses(TEXT("our release key did not sign the test list"), Whole, AcServerDataList::GetProductionPublicKey());
	Refuses(TEXT("no key"), Whole, FString());

	TestTrue(TEXT("a list with a plain http address reads"), ReadServerDataTest(FString(ServerDataTestHttpList), List));
	TestTrue(TEXT("but not that server"), List.Servers.IsEmpty());
	TestTrue(TEXT("except for a developer"), ReadServerDataTest(FString(ServerDataTestHttpList), List, true) && List.Servers.Num() == 1);
	return true;
}

#endif
