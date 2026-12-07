#include "AcFeedback.h"

#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

// A log as the game writes it, with every kind of private value the excerpt must not carry (#7423).
static const TCHAR* const FixtureLog =
	TEXT("[2026.12.06-10.11.12:345][  0]LogInit: Command Line: -MattekarLobby=pipe -a tester:hunter22\n")
	TEXT("[2026.12.06-10.11.12:346][  0]LogInit: Base directory: C:/Users/Jane Doe/AppData/Local/Mattekar/Binaries/\n")
	TEXT("[2026.12.06-10.11.12:347][  0]LogInit: User: JaneD on JANES-PC\n")
	TEXT("[2026.12.06-10.11.13:000][  1]LogAcUi: Lobby: connecting to play.example.org (10.0.0.42:9000)\n")
	TEXT("[2026.12.06-10.11.13:001][  1]LogAcUi: Lobby: account Tester7 ready; Tester7x is someone else\n")
	TEXT("[2026.12.06-10.11.14:000][  2]LogAcNativeSession: Entered the world as Sir Bob of Holtburg\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcNativeDecal: A Decal plugin handled the chat line Hello Sir Bob\n")
	TEXT("[2026.12.06-10.11.14:002][  2]Cmd: ac.Native.Say /tell Friend meet me at the bank\n")
	TEXT("[2026.12.06-10.11.14:003][  2]LogAcUi: Lobby: the account's password could not be saved\n")
	TEXT("[2026.12.06-10.11.14:004][  2]LogAcUi: ac.Native.Say: sent: /tell Friend see you at the bank\n")
	TEXT("[2026.12.06-10.11.14:005][  2]LogNet: bound ::1 and 2001:0:0:0:0:0:0:1 for pi on a pc via ::\n")
	TEXT("[2026.12.06-10.11.15:000][  3]LogNet: peer fe80::1ff:fe23:4567:890a dropped; mail me at jane.doe@example.com\n")
	TEXT("[2026.12.06-10.11.15:001][  3]LogTemp: AcFeedback::Send took 12:34:56 at engine 5.6.1 on C:\\Users\\Other\\Saved\n");

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackRedactLogTest,
	"Mattekar.Feedback.RedactsTheLog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackRedactLogTest::RunTest(const FString& Parameters)
{
	AcFeedback::FRedactor Redactor;
	Redactor.Add(TEXT("C:\\Users\\Jane Doe\\AppData\\Local"), TEXT("<appdata>"));
	Redactor.Add(TEXT("JaneD"), TEXT("<user>"));
	Redactor.Add(TEXT("JANES-PC"), TEXT("<computer>"));
	Redactor.Add(TEXT("tester7"), TEXT("<account>"));
	Redactor.Add(TEXT("play.example.org"), TEXT("<server>"));
	Redactor.Add(TEXT("Sir Bob"), TEXT("<character>"));
	Redactor.Add(TEXT("pi"), TEXT("<user>"));
	const TArray<FString> Lines = Redactor.RedactLog(FixtureLog);
	const FString Text = FString::Join(Lines, TEXT("\n"));

	TestEqual(TEXT("the command line, the chat line, the console command, the Say result and the password line are dropped"), Lines.Num(), 8);
	for (const TCHAR* Gone : {TEXT("hunter22"), TEXT("Jane Doe"), TEXT("JaneD"), TEXT("JANES-PC"), TEXT("play.example.org"),
		TEXT("10.0.0.42"), TEXT("Tester7 "), TEXT("Sir Bob"), TEXT("Hello"), TEXT("meet me"), TEXT("fe80"),
		TEXT("jane.doe@example.com"), TEXT("Other"), TEXT("see you"), TEXT("2001:")})
	{
		TestFalse(FString::Printf(TEXT("the excerpt has no %s"), Gone), Text.Contains(Gone, ESearchCase::IgnoreCase));
	}
	TestTrue(TEXT("the appdata folder is named"), Text.Contains(TEXT("<appdata>/Mattekar/Binaries/")));
	TestTrue(TEXT("the account is replaced in any case"), Text.Contains(TEXT("account <account> ready")));
	TestTrue(TEXT("a longer word holding the account stays"), Text.Contains(TEXT("Tester7x is someone else")));
	TestTrue(TEXT("the server and its address go"), Text.Contains(TEXT("connecting to <server> (<ip>:9000)")));
	TestTrue(TEXT("the character goes"), Text.Contains(TEXT("as <character> of Holtburg")));
	TestTrue(TEXT("IPv6 and e-mail go"), Text.Contains(TEXT("peer <ip> dropped; mail me at <email>")));
	TestTrue(TEXT("another user's folder goes"), Text.Contains(TEXT("C:\\Users\\<user>\\Saved")));
	TestTrue(TEXT("a C++ scope, a clock time and a version stay"), Text.Contains(TEXT("AcFeedback::Send took 12:34:56 at engine 5.6.1")));
	TestTrue(TEXT("loopback, a full IPv6 address and a two-letter user go, as whole words only"),
		Text.Contains(TEXT("bound <ip> and <ip> for <user> on a pc via <ip>")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackLogLimitsTest,
	"Mattekar.Feedback.LogExcerptIsBounded",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackLogLimitsTest::RunTest(const FString& Parameters)
{
	const AcFeedback::FRedactor Redactor;
	FString Many;
	for (int32 Index = 0; Index < 1000; ++Index)
	{
		Many += FString::Printf(TEXT("LogTemp: line %d\n"), Index);
	}
	const TArray<FString> Lines = Redactor.RedactLog(Many);
	TestEqual(TEXT("at most the line cap"), Lines.Num(), AcFeedback::MaximumLogLines);
	TestEqual(TEXT("the newest line is last"), Lines.Last(), FString(TEXT("LogTemp: line 999")));

	FString Long;
	for (int32 Index = 0; Index < 1000; ++Index)
	{
		Long += FString::ChrN(AcFeedback::MaximumLogLineCharacters * 2, TEXT('x')) + TEXT("\n");
	}
	const TArray<FString> LongLines = Redactor.RedactLog(Long);
	int32 Characters = 0;
	for (const FString& Line : LongLines)
	{
		TestTrue(TEXT("a long line is cut"), Line.Len() <= AcFeedback::MaximumLogLineCharacters);
		Characters += Line.Len() + 1;
	}
	TestTrue(TEXT("the excerpt stays under the character cap"), Characters <= AcFeedback::MaximumLogCharacters);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackDsnTest,
	"Mattekar.Feedback.ParsesTheDsn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackDsnTest::RunTest(const FString& Parameters)
{
	AcFeedback::FDsn Dsn;
	TestTrue(TEXT("a Sentry DSN"), AcFeedback::ParseDsn(TEXT("https://abc123@o1.ingest.us.sentry.io/4567"), Dsn));
	TestEqual(TEXT("its envelope endpoint"), Dsn.EnvelopeUrl(), FString(TEXT("https://o1.ingest.us.sentry.io/api/4567/envelope/")));
	TestTrue(TEXT("the key rides in the auth header"), Dsn.AuthHeader().EndsWith(TEXT("sentry_key=abc123")));
	TestTrue(TEXT("a local capture with a port"), AcFeedback::ParseDsn(TEXT(" http://key@127.0.0.1:8765/1 "), Dsn));
	TestEqual(TEXT("the port is kept"), Dsn.EnvelopeUrl(), FString(TEXT("http://127.0.0.1:8765/api/1/envelope/")));
	TestTrue(TEXT("a legacy key:secret keeps the key"), AcFeedback::ParseDsn(TEXT("https://key:secret@host/2"), Dsn) && Dsn.PublicKey == TEXT("key"));
	for (const TCHAR* Bad : {TEXT(""), TEXT("ftp://key@host/1"), TEXT("https://host/1"), TEXT("https://key@host/abc"),
		TEXT("https://key@host/sub/1"), TEXT("https://k-y@host/1"), TEXT("https://key@host:port/1"), TEXT("https://key@ho st/1")})
	{
		TestFalse(FString::Printf(TEXT("refuses '%s'"), Bad), AcFeedback::ParseDsn(Bad, Dsn));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackShippedDsnTest,
	"Mattekar.Feedback.ReadsTheShippedDsn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackShippedDsnTest::RunTest(const FString& Parameters)
{
	// Shipping reads the key through the same config reader (UMattekarFeedbackSubsystem::ResolveDsn). An unquoted
	// // in the ini is a comment to that reader, so the value came back as "https:" and Shipping hid the feature.
	FString Text;
	TestTrue(TEXT("the engine config has [Mattekar.Feedback] Dsn"),
		GConfig->GetString(TEXT("Mattekar.Feedback"), TEXT("Dsn"), Text, GEngineIni));
	AcFeedback::FDsn Dsn;
	TestTrue(FString::Printf(TEXT("the shipped DSN parses as read ('%s')"), *Text), AcFeedback::ParseDsn(Text, Dsn));
	return true;
}

// Reads an envelope back the way Sentry does: a header line, then items of a header line and length bytes.
static bool ReadEnvelope(const TArray<uint8>& Bytes, TSharedPtr<FJsonObject>& OutHeader,
	TArray<TPair<TSharedPtr<FJsonObject>, TArray<uint8>>>& OutItems)
{
	int32 Position = 0;
	auto ReadLine = [&Bytes, &Position](TSharedPtr<FJsonObject>& OutObject)
	{
		const int32 Start = Position;
		while (Position < Bytes.Num() && Bytes[Position] != '\n')
		{
			++Position;
		}
		const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Start), Position - Start);
		++Position;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get())), OutObject) && OutObject.IsValid();
	};
	if (!ReadLine(OutHeader))
	{
		return false;
	}
	while (Position < Bytes.Num())
	{
		TSharedPtr<FJsonObject> ItemHeader;
		int32 Length = 0;
		if (!ReadLine(ItemHeader) || !ItemHeader->TryGetNumberField(TEXT("length"), Length) || Position + Length > Bytes.Num())
		{
			return false;
		}
		OutItems.Emplace(ItemHeader, TArray<uint8>(Bytes.GetData() + Position, Length));
		Position += Length;
		if (Position < Bytes.Num() && Bytes[Position++] != '\n')
		{
			return false;
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackEnvelopeTest,
	"Mattekar.Feedback.BuildsTheEnvelope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackEnvelopeTest::RunTest(const FString& Parameters)
{
	AcFeedback::FReport Report;
	Report.Kind = EAcFeedbackKind::Bug;
	Report.Message = TEXT("  The door in Holtburg \"won't\" open\nat all  ");
	Report.Release = TEXT("mattekar@0.9.1");
	Report.Environment = TEXT("beta");
	Report.GpuName = TEXT("Test GPU");
	Report.Tags.Emplace(TEXT("cell"), TEXT("0xA9B40021"));
	Report.Attachments.Add({TEXT("screenshot.jpg"), TEXT("image/jpeg"), {0xFF, 0xD8, '\n', 0x00, '\n', 0xD9}});
	Report.Attachments.Add({TEXT("mattekar-log.txt"), TEXT("text/plain"), {'a', '\n'}});
	const FString EventId = AcFeedback::NewEventId();
	TestEqual(TEXT("an event id is 32 hex digits"), EventId.Len(), 32);
	const TArray<uint8> Bytes = AcFeedback::BuildEnvelope(Report, EventId, 1796558400);

	TSharedPtr<FJsonObject> Header;
	TArray<TPair<TSharedPtr<FJsonObject>, TArray<uint8>>> Items;
	if (!TestTrue(TEXT("the envelope reads back"), ReadEnvelope(Bytes, Header, Items)) || !TestEqual(TEXT("three items"), Items.Num(), 3))
	{
		return false;
	}
	TestEqual(TEXT("the header names the event"), Header->GetStringField(TEXT("event_id")), EventId);
	TestEqual(TEXT("the first item is the feedback"), Items[0].Key->GetStringField(TEXT("type")), FString(TEXT("feedback")));
	const FUTF8ToTCHAR EventText(reinterpret_cast<const ANSICHAR*>(Items[0].Value.GetData()), Items[0].Value.Num());
	TSharedPtr<FJsonObject> Event;
	if (!TestTrue(TEXT("the feedback is JSON"), FJsonSerializer::Deserialize(
		TJsonReaderFactory<>::Create(FString(EventText.Length(), EventText.Get())), Event) && Event.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("the event id matches"), Event->GetStringField(TEXT("event_id")), EventId);
	TestEqual(TEXT("platform native"), Event->GetStringField(TEXT("platform")), FString(TEXT("native")));
	TestEqual(TEXT("the release"), Event->GetStringField(TEXT("release")), FString(TEXT("mattekar@0.9.1")));
	TestEqual(TEXT("the environment"), Event->GetStringField(TEXT("environment")), FString(TEXT("beta")));
	TestFalse(TEXT("no user, so no address"), Event->HasField(TEXT("user")));
	const TSharedPtr<FJsonObject> Tags = Event->GetObjectField(TEXT("tags"));
	TestEqual(TEXT("the kind is a tag"), Tags->GetStringField(TEXT("feedback_kind")), FString(TEXT("bug")));
	TestEqual(TEXT("the cell is a tag"), Tags->GetStringField(TEXT("cell")), FString(TEXT("0xA9B40021")));
	const TSharedPtr<FJsonObject> Contexts = Event->GetObjectField(TEXT("contexts"));
	TestEqual(TEXT("the message, trimmed and escaped"), Contexts->GetObjectField(TEXT("feedback"))->GetStringField(TEXT("message")),
		FString(TEXT("The door in Holtburg \"won't\" open\nat all")));
	TestEqual(TEXT("the GPU"), Contexts->GetObjectField(TEXT("gpu"))->GetStringField(TEXT("name")), FString(TEXT("Test GPU")));
	TestEqual(TEXT("the screenshot item"), Items[1].Key->GetStringField(TEXT("filename")), FString(TEXT("screenshot.jpg")));
	TestTrue(TEXT("the screenshot bytes, newlines and all"), Items[1].Value == Report.Attachments[0].Bytes);
	TestEqual(TEXT("the log item type"), Items[2].Key->GetStringField(TEXT("type")), FString(TEXT("attachment")));
	TestTrue(TEXT("the log bytes"), Items[2].Value == Report.Attachments[1].Bytes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackLimitsTest,
	"Mattekar.Feedback.LimitsSends",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackLimitsTest::RunTest(const FString& Parameters)
{
	const int64 Day = 20000;
	const int64 Noon = Day * 86400 + 43200;
	AcFeedback::FSendHistory History;
	bool bDaily = false;
	TestEqual(TEXT("a first report goes at once"), AcFeedback::SecondsUntilAllowed(History, Noon, 0, bDaily), int64{0});
	AcFeedback::RecordSend(History, Noon, 0);
	TestEqual(TEXT("the next waits a minute"), AcFeedback::SecondsUntilAllowed(History, Noon, 0, bDaily), AcFeedback::MinimumSecondsBetweenSends);
	TestEqual(TEXT("and goes after it"), AcFeedback::SecondsUntilAllowed(History, Noon + 60, 0, bDaily), int64{0});
	TestEqual(TEXT("a clock set back does not hold it"), AcFeedback::SecondsUntilAllowed(History, Noon - 3600, 0, bDaily), int64{0});
	for (int32 Index = 1; Index < AcFeedback::MaximumSendsPerDay; ++Index)
	{
		AcFeedback::RecordSend(History, Noon + Index * 60, 0);
	}
	const int64 Wait = AcFeedback::SecondsUntilAllowed(History, Noon + 3600, 0, bDaily);
	TestTrue(TEXT("today's reports are spent"), bDaily);
	TestEqual(TEXT("until tomorrow"), Wait, int64{(Day + 1) * 86400 - (Noon + 3600)});
	TestEqual(TEXT("tomorrow they go again"), AcFeedback::SecondsUntilAllowed(History, (Day + 1) * 86400, 0, bDaily), int64{0});
	TestFalse(TEXT("with no daily limit"), bDaily);

	// The day turns over at the player's midnight: ten hours east of UTC, local midnight is 14:00 UTC.
	const int64 East = 10 * 3600;
	AcFeedback::FSendHistory Local;
	for (int32 Index = 0; Index < AcFeedback::MaximumSendsPerDay; ++Index)
	{
		AcFeedback::RecordSend(Local, Noon + Index * 60, East);
	}
	const int64 LocalMidnight = (Day + 1) * 86400 - East;
	TestEqual(TEXT("until the player's midnight"), AcFeedback::SecondsUntilAllowed(Local, Noon + 3600, East, bDaily), LocalMidnight - (Noon + 3600));
	TestTrue(TEXT("still spent a second before it"), AcFeedback::SecondsUntilAllowed(Local, LocalMidnight - 1, East, bDaily) > 0 && bDaily);
	TestEqual(TEXT("the player's next day they go again"), AcFeedback::SecondsUntilAllowed(Local, LocalMidnight, East, bDaily), int64{0});
	TestEqual(TEXT("a day west of UTC"), AcFeedback::LocalDayIndex(Day * 86400, -3600), Day - 1);

	TestFalse(TEXT("a short message is refused"), AcFeedback::ValidateMessage(TEXT(" short ")).IsEmpty());
	TestFalse(TEXT("a long message is refused"), AcFeedback::ValidateMessage(FString::ChrN(AcFeedback::MaximumMessageLength + 1, TEXT('a'))).IsEmpty());
	TestTrue(TEXT("a plain message goes"), AcFeedback::ValidateMessage(TEXT("The bank door does not open.")).IsEmpty());
	return true;
}

#endif
