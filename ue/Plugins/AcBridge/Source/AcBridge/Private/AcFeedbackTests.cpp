#include "AcFeedback.h"
#include "AcNativeDecalSidecar.h"
#include "AcTestScratch.h"
#include "MattekarRenditionSubsystem.h"

#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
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
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcNativeDecal: A Decal plugin handled a chat line (13 characters)\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: Warning: This install has no Decal plugin host, so Decal plugins won't load.\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: Started the Decal plugin host (pid 4242) for endpoint Mattekar-Sir Bob.\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: Decal host could not bind assembly Decal.Interop.Core 2.9.8.3\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: Decal host could not bind assembly Decal.Interop.Core 2.9.8.3 Friend\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: Decal host missing bundled assembly MattekarPluginsManaged.dll\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: plugin VirindiTank: Initialize\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: service Virindi View Service {DBAC9286-B38D-4570-961F-D4D9349AE3D4}: failed to start (0x80070002); skipped, the others still start. System.IO.FileNotFoundException: Could not load file or assembly 'Microsoft.DirectX.Direct3D, Version=1.0.2902.0, Culture=neutral, PublicKeyToken=31bf3856ad364e35' or one of its dependencies. Friend, meet at noon\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: service {AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE} {AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}: failed to start (0x80004002); skipped, the others still start. System.InvalidCastException: Friend\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: plugin Chat Echo {11111111-2222-3333-4444-555555555555}: failed to start (0x80004005); skipped, the others still start. System.InvalidOperationException: Could not load file or assembly 'Friend.Noon, Version=1.0.0.0, Culture=neutral, PublicKeyToken=null' or one of its dependencies.\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost:    at VirindiViewService.Bootstrap.Initialize()\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost:    at Decal.Adapter.CoreManager.Init(Int32 flags, String name) in C:\\src\\Core.cs:line 42\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost:  ---> System.Runtime.InteropServices.COMException (0x80040154): Friend left\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost:    at noon by the Holtburg well, bring the pie\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost:    --- End of inner exception stack trace ---\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: Warning: plugin timer exception: System.NullReferenceException: tell Friend hi\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: [VTank] Hello Sir Bob, meet at the bank\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost:    at the Holtburg bank tomorrow, say hi\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: plugin window shown in front of the game: [Form] 'Chat with Friend' 0x1\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: plugin dialog watch failed: Friend said hi\n")
	TEXT("[2026.12.06-10.11.14:001][  2]LogAcDecalHost: Could not reach Friend\n")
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

	TestEqual(TEXT("the command line, a plugin's own output, the console command, the Say result and the password line are dropped"),
		Lines.Num(), 19);
	TestTrue(TEXT("the native Decal line, which never carries chat text, stays"),
		Text.Contains(TEXT("LogAcNativeDecal: A Decal plugin handled a chat line (13 characters)")));
	// Decal host lines are rebuilt from what a report uses; nothing else the host's pipe carried is kept.
	TestTrue(TEXT("a missing plugin host stays"),
		Text.Contains(TEXT("LogAcDecalHost: Warning: This install has no Decal plugin host")));
	TestTrue(TEXT("the host's start keeps its pid, not its endpoint"),
		Text.Contains(TEXT("LogAcDecalHost: Started the Decal plugin host (pid 4242)\n")));
	TestFalse(TEXT("no endpoint"), Text.Contains(TEXT("endpoint")));
	TestTrue(TEXT("a startup bind failure keeps the full Decal assembly version"),
		Text.Contains(TEXT("LogAcDecalHost: Decal host could not bind assembly Decal.Interop.Core 2.9.8.3\n")));
	TestTrue(TEXT("a missing bundled assembly keeps its filename"),
		Text.Contains(TEXT("LogAcDecalHost: Decal host missing bundled assembly MattekarPluginsManaged.dll\n")));
	TestTrue(TEXT("a plugin's start stays, by name"), Text.Contains(TEXT("LogAcDecalHost: plugin VirindiTank: Initialize")));
	TestTrue(TEXT("a failed service keeps its name, CLSID, HRESULT, exception type and missing assembly"),
		Text.Contains(TEXT("LogAcDecalHost: service Virindi View Service {DBAC9286-B38D-4570-961F-D4D9349AE3D4}: failed to start ")
			TEXT("(0x80070002) System.IO.FileNotFoundException, missing Microsoft.DirectX.Direct3D 1.0.2902.0\n")));
	TestTrue(TEXT("a service with no display name, logged by its CLSID, stays"),
		Text.Contains(TEXT("service {AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE} {AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}: failed to start ")
			TEXT("(0x80004002) System.InvalidCastException\n")));
	TestTrue(TEXT("a message that only mentions an assembly names none: the type is not a load failure"),
		Text.Contains(TEXT("plugin Chat Echo {11111111-2222-3333-4444-555555555555}: failed to start (0x80004005) ")
			TEXT("System.InvalidOperationException\n")));
	TestTrue(TEXT("an inner exception keeps its type and HRESULT"),
		Text.Contains(TEXT("LogAcDecalHost:  ---> System.Runtime.InteropServices.COMException (0x80040154)\n")));
	TestTrue(TEXT("a plugin's timer exception keeps its type"),
		Text.Contains(TEXT("LogAcDecalHost: Warning: plugin timer exception: System.NullReferenceException\n")));
	for (const TCHAR* Gone : {TEXT("Friend"), TEXT("noon"), TEXT("Holtburg well"), TEXT("Holtburg bank"), TEXT("VirindiViewService."),
		TEXT("Core.cs"), TEXT("End of inner exception"), TEXT("[VTank]"), TEXT("Culture="), TEXT("won't load")})
	{
		TestFalse(FString::Printf(TEXT("no %s: stack frames, messages and plugin output go"), Gone), Text.Contains(Gone));
	}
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
	Report.Gpu.Name = TEXT("Test GPU");
	Report.Gpu.DriverVersion = TEXT("591.44");
	Report.Gpu.InternalDriverVersion = TEXT("32.0.15.9144");
	Report.Gpu.VendorId = 0x10DE;
	Report.Gpu.DeviceId = 0x2F04;
	Report.Gpu.Api = TEXT("D3D12");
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
	const TSharedPtr<FJsonObject> Gpu = Contexts->GetObjectField(TEXT("gpu"));
	TestEqual(TEXT("the GPU"), Gpu->GetStringField(TEXT("name")), FString(TEXT("Test GPU")));
	TestEqual(TEXT("its driver is the gpu context's version"), Gpu->GetStringField(TEXT("version")), FString(TEXT("591.44")));
	TestEqual(TEXT("and a tag"), Tags->GetStringField(TEXT("gpu.driver")), FString(TEXT("591.44")));
	TestEqual(TEXT("the internal driver version"), Gpu->GetStringField(TEXT("internal_driver_version")), FString(TEXT("32.0.15.9144")));
	TestEqual(TEXT("the vendor id"), Gpu->GetStringField(TEXT("vendor_id")), FString(TEXT("0x10de")));
	TestEqual(TEXT("the device id"), Gpu->GetStringField(TEXT("id")), FString(TEXT("0x2f04")));
	TestEqual(TEXT("the RHI"), Gpu->GetStringField(TEXT("api_type")), FString(TEXT("D3D12")));
	TestEqual(TEXT("the screenshot item"), Items[1].Key->GetStringField(TEXT("filename")), FString(TEXT("screenshot.jpg")));
	TestTrue(TEXT("the screenshot bytes, newlines and all"), Items[1].Value == Report.Attachments[0].Bytes);
	TestEqual(TEXT("the log item type"), Items[2].Key->GetStringField(TEXT("type")), FString(TEXT("attachment")));
	TestTrue(TEXT("the log bytes"), Items[2].Value == Report.Attachments[1].Bytes);
	return true;
}

// The player's contact rides in Sentry's feedback context: an address as contact_email, a handle as name; a tag says
// whether there is one, never what it is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackContactTest,
	"Mattekar.Feedback.CarriesTheContact",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackContactTest::RunTest(const FString& Parameters)
{
	const auto Build = [](const TCHAR* Contact, TSharedPtr<FJsonObject>& OutFeedback, TSharedPtr<FJsonObject>& OutTags)
	{
		AcFeedback::FReport Report;
		Report.Message = TEXT("The bank door does not open.");
		Report.Contact = Contact;
		TSharedPtr<FJsonObject> Header;
		TArray<TPair<TSharedPtr<FJsonObject>, TArray<uint8>>> Items;
		if (!ReadEnvelope(AcFeedback::BuildEnvelope(Report, AcFeedback::NewEventId(), 1796558400), Header, Items) || Items.IsEmpty())
		{
			return false;
		}
		const FUTF8ToTCHAR EventText(reinterpret_cast<const ANSICHAR*>(Items[0].Value.GetData()), Items[0].Value.Num());
		TSharedPtr<FJsonObject> Event;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(EventText.Length(), EventText.Get())), Event) ||
			!Event.IsValid())
		{
			return false;
		}
		OutFeedback = Event->GetObjectField(TEXT("contexts"))->GetObjectField(TEXT("feedback"));
		OutTags = Event->GetObjectField(TEXT("tags"));
		return OutFeedback.IsValid() && OutTags.IsValid();
	};
	TSharedPtr<FJsonObject> Feedback;
	TSharedPtr<FJsonObject> Tags;
	if (!TestTrue(TEXT("an address reads back"), Build(TEXT("  jane.doe@example.com "), Feedback, Tags)))
	{
		return false;
	}
	TestEqual(TEXT("an address is the contact e-mail, trimmed"), Feedback->GetStringField(TEXT("contact_email")),
		FString(TEXT("jane.doe@example.com")));
	TestFalse(TEXT("and not a name"), Feedback->HasField(TEXT("name")));
	TestEqual(TEXT("the tag says there is one"), Tags->GetStringField(TEXT("contact")), FString(TEXT("yes")));

	if (!TestTrue(TEXT("a handle reads back"), Build(TEXT("Discord: jane#1234\nor u/jane"), Feedback, Tags)))
	{
		return false;
	}
	TestEqual(TEXT("a handle is the name, on one line"), Feedback->GetStringField(TEXT("name")),
		FString(TEXT("Discord: jane#1234 or u/jane")));
	TestFalse(TEXT("and not an e-mail"), Feedback->HasField(TEXT("contact_email")));

	if (!TestTrue(TEXT("no contact reads back"), Build(TEXT("   "), Feedback, Tags)))
	{
		return false;
	}
	TestFalse(TEXT("none, no e-mail"), Feedback->HasField(TEXT("contact_email")));
	TestFalse(TEXT("none, no name"), Feedback->HasField(TEXT("name")));
	TestEqual(TEXT("the tag says there is none"), Tags->GetStringField(TEXT("contact")), FString(TEXT("no")));

	TestEqual(TEXT("a long contact is cut"), AcFeedback::NormalizeContact(FString::ChrN(300, TEXT('a'))).Len(),
		AcFeedback::MaximumContactLength);
	TestFalse(TEXT("an address with text around it is a name"), AcFeedback::IsEmailAddress(TEXT("mail jane@example.com")));
	TestFalse(TEXT("an at-sign handle is a name"), AcFeedback::IsEmailAddress(TEXT("@jane")));
	return true;
}

// The plugin host's failure lines name what failed (tools/decal_plugin_host PluginLifecycle.cs AnnounceFailure).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackDecalFailureLineTest,
	"Mattekar.Feedback.ReadsDecalFailures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackDecalFailureLineTest::RunTest(const FString& Parameters)
{
	FString Name;
	TestTrue(TEXT("a service"), FAcNativeDecalSidecar::ParseFailedComponent(TEXT("service Virindi View Service "
		"{DBAC9286-B38D-4570-961F-D4D9349AE3D4}: failed to start (0x80070002); skipped, the others still start. "
		"System.IO.FileNotFoundException: {x}: failed to start (0x1)"), Name));
	TestEqual(TEXT("named"), Name, FString(TEXT("Virindi View Service")));
	TestTrue(TEXT("a plugin with braces in its name"), FAcNativeDecalSidecar::ParseFailedComponent(TEXT("plugin Tank {v2} "
		"{642F1F48-16BE-48BF-B1D4-286652C4533E}: failed to start (0x80004005); skipped."), Name));
	TestEqual(TEXT("named whole"), Name, FString(TEXT("Tank {v2}")));
	// #7500: a network filter the host skips when it fails on a message (HostServices.h NetService::Report).
	TestTrue(TEXT("a filter that failed on a message"), FAcNativeDecalSidecar::ParseFailedComponent(TEXT("filter ACManager "
		"{5C813DB6-6D2A-45B9-B379-D56A68C5ED96}: failed on a message (0x80004003) of type 0xF7E1; skipped, the others still see it. "
		"ACManager: Object reference not set to an instance of an object."), Name));
	TestEqual(TEXT("the filter named"), Name, FString(TEXT("ACManager")));
	// A filter registered with no display name goes by its braced CLSID; its line still reaches the report.
	FString Summary;
	TestTrue(TEXT("a filter known by its CLSID is kept in the report"), AcFeedback::FRedactor::SummarizeDecalHostLine(
		TEXT("[t]LogAcDecalHost: filter {5C813DB6-6D2A-45B9-B379-D56A68C5ED96} {5C813DB6-6D2A-45B9-B379-D56A68C5ED96}: ")
		TEXT("failed on a message (0x80004003) of type 0xF7E1; skipped, the others still see it. X: Friend"), Summary));
	TestTrue(TEXT("with its CLSID name"), Summary.Contains(TEXT("filter {5C813DB6-6D2A-45B9-B379-D56A68C5ED96} {")));
	TestFalse(TEXT("but not its own text"), Summary.Contains(TEXT("Friend")));
	// #7814: the cause Decal's surrogate swallowed, and its top frames, reach the report; its message does not.
	TestTrue(TEXT("a start cause is kept"), AcFeedback::FRedactor::SummarizeDecalHostLine(
		TEXT("[t]LogAcDecalHost: start cause: System.NotSupportedException (0x80131515): C:\\Users\\Friend\\x.dll"), Summary));
	TestEqual(TEXT("as its type and HRESULT"), Summary,
		FString(TEXT("[t]LogAcDecalHost: start cause: System.NotSupportedException (0x80131515)")));
	TestTrue(TEXT("a start frame is kept"), AcFeedback::FRedactor::SummarizeDecalHostLine(
		TEXT("[t]LogAcDecalHost: start frame: at MagTools.PluginCore..ctor(String, Int32&, List`1)"), Summary));
	for (const TCHAR* Leaky : {TEXT("[t]LogAcDecalHost: start frame: at X.Y(String) in C:\\Users\\Friend\\x.cs:line 4"),
		TEXT("[t]LogAcDecalHost: start frame: at X.Y(Friend at noon)")})
	{
		TestFalse(FString::Printf(TEXT("a frame with more than code names is dropped: '%s'"), Leaky),
			AcFeedback::FRedactor::SummarizeDecalHostLine(Leaky, Summary));
	}
	// #7702: the VVS storage probe's status reaches the report; its explanation and path do not.
	TestTrue(TEXT("a VVS storage line is kept"), AcFeedback::FRedactor::SummarizeDecalHostLine(
		TEXT("[t]LogAcDecalHost: VVS storage [sqlite-beside-x64]: advisory: sqlite3.dll beside the provider is x64: ")
		TEXT("C:\\Users\\Friend\\VVS\\sqlite3.dll"), Summary));
	TestEqual(TEXT("as its status alone"), Summary, FString(TEXT("[t]LogAcDecalHost: VVS storage [sqlite-beside-x64]")));
	for (const TCHAR* Leaky : {TEXT("[t]LogAcDecalHost: VVS storage: Player chat: ignored"),
		TEXT("[t]LogAcDecalHost: VVS storage [Friend]: x"), TEXT("[t]LogAcDecalHost: VVS storage [database-found] Friend: x")})
	{
		TestFalse(FString::Printf(TEXT("a VVS storage line with no known status is dropped: '%s'"), Leaky),
			AcFeedback::FRedactor::SummarizeDecalHostLine(Leaky, Summary));
	}
	// #8961: the host's crash line reaches the report; the line with the dump's full path does not.
	const FString Crashed(TEXT("[t]LogAcDecalHost: Decal plugin host crashed: exception 0xC0000005 at VirindiViewService.dll")
		TEXT("+0x1A2B3; crash dump DecalHost-20261220-183210-13500.dmp"));
	TestTrue(TEXT("a crash line is kept"), AcFeedback::FRedactor::SummarizeDecalHostLine(Crashed, Summary));
	TestEqual(TEXT("whole"), Summary, Crashed);
	TestTrue(TEXT("a crash with no dump is kept"), AcFeedback::FRedactor::SummarizeDecalHostLine(TEXT("[t]LogAcDecalHost: ")
		TEXT("Decal plugin host crashed: exception 0xC00000FD at unknown+0x77001234; crash dump not written (error 5)"), Summary));
	TestTrue(TEXT("a recovery from that crash is kept"), AcFeedback::FRedactor::SummarizeDecalHostLine(TEXT("[t]LogAcDecalHost: ")
		TEXT("Decal plugin host recovered from exception 0xC0000005; crash dump deleted"), Summary));
	TestTrue(TEXT("a recovery whose dump stayed is kept"), AcFeedback::FRedactor::SummarizeDecalHostLine(TEXT("[t]LogAcDecalHost: ")
		TEXT("Decal plugin host recovered from exception 0xC0000005; crash dump not deleted (error 5)"), Summary));
	for (const TCHAR* Leaky : {TEXT("[t]LogAcDecalHost: crash dump path: C:\\Users\\Friend\\DecalHost-20261220-183210-13500.dmp"),
		TEXT("[t]LogAcDecalHost: Decal plugin host crashed: exception 0xC0000005 at Friend's.dll+0x1; crash dump x.dmp")})
	{
		TestFalse(FString::Printf(TEXT("a crash line with more than the host wrote is dropped: '%s'"), Leaky),
			AcFeedback::FRedactor::SummarizeDecalHostLine(Leaky, Summary));
	}
	for (const TCHAR* Other : {TEXT("plugin Virindi Tank: Initialize"), TEXT("plugin stop failed; dropped: x"),
		TEXT("audit service {DBAC9286-B38D-4570-961F-D4D9349AE3D4}: Initialize"), TEXT("[VTank] plugin x {y}: failed to start ("),
		TEXT("filter x {y}: failed to start (0x80004005)"), TEXT("audit filter ACManager: Initialize")})
	{
		TestFalse(FString::Printf(TEXT("not a failure: '%s'"), Other), FAcNativeDecalSidecar::ParseFailedComponent(Other, Name));
	}
	return true;
}

struct FAcNativeDecalReportTestAccess
{
	static void Line(FAcNativeDecalSidecar& Host, const FString& Text) { Host.LogLine(Text); }
	static void Output(FAcNativeDecalSidecar& Host, const FString& Text, const double Now) { Host.ConsumeOutput(Text, Now); }
	static int32 PartialLength(const FAcNativeDecalSidecar& Host) { return Host.PartialLine.Len(); }
	static int32 LeftOut(const FAcNativeDecalSidecar& Host) { return Host.LinesLeftOut; }
	static void Exited(FAcNativeDecalSidecar& Host, const int32 Code)
	{
		Host.Exit = FAcNativeDecalSidecar::EExit::Exited;
		Host.ExitCode = Code;
	}
	static void Terminated(FAcNativeDecalSidecar& Host) { Host.Exit = FAcNativeDecalSidecar::EExit::Terminated; }
	// As BeginLogin leaves it while the earlier login's host is still exiting (a live process this test has none of).
	static void EarlierLoginHostExiting(FAcNativeDecalSidecar& Host) { Host.bEarlierLoginHost = true; }
};

// #9033: a plugin that floods the host's output costs the game thread a bounded number of lines and characters.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackDecalHostFloodTest,
	"Mattekar.Feedback.BoundsDecalHostOutput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackDecalHostFloodTest::RunTest(const FString& Parameters)
{
	using FAccess = FAcNativeDecalReportTestAccess;
	FAcNativeDecalSidecar Host;
	FAccess::Output(Host, TEXT("plugin Mag-T"), 10.0);
	FAccess::Output(Host, TEXT("ools: Initialize\r\nplugin GoArrow: Initialize\n"), 10.1);
	TestEqual(TEXT("a line split across reads is whole"), Host.GetReportLines().Num(), 2);

	FAccess::Output(Host, FString::ChrN(2 * 1024 * 1024, TEXT('x')), 10.2);
	FAccess::Output(Host, FString::ChrN(1024, TEXT('x')), 10.3);
	TestEqual(TEXT("output with no line break is cut"), FAccess::PartialLength(Host), FAcNativeDecalSidecar::MaximumLineCharacters);

	FString Flood = TEXT("\n");
	for (int32 Index = 0; Index < 50000; ++Index)
	{
		Flood += TEXT("plugin spam\n");
	}
	Flood += TEXT("plugin Late {AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}: failed to start (0x80131534); skipped\n")
		TEXT("Decal plugin host crashed: exception 0xC0000005 at a.dll+0x10; crash dump DecalHost-20261221-101112-7.dmp\n");
	FAccess::Output(Host, Flood, 10.4);
	TestEqual(TEXT("the lines past the limit are left out"), FAccess::LeftOut(Host),
		50005 - FAcNativeDecalSidecar::MaximumLinesPerSecond - 1); // The crash line is one more.
	TestEqual(TEXT("a failed component is still noticed"), Host.GetFailedComponents(), TArray<FString>{TEXT("Late")});
	TestTrue(TEXT("the crash line is still kept"), Host.GetReportLines().Last().Contains(TEXT("Decal plugin host crashed")));
	for (int32 Index = 0; Index < 50; ++Index)
	{
		FAccess::Output(Host, TEXT("Decal plugin host says a plugin\n"), 10.5);
	}
	TestEqual(TEXT("a plugin that copies the host's words is held to the reserve"), FAccess::LeftOut(Host),
		50005 + 50 - FAcNativeDecalSidecar::MaximumLinesPerSecond - FAcNativeDecalSidecar::ReservedLinesPerSecond);
	FAccess::Output(Host, TEXT("plugin Next: Initialize\n"), 11.5);
	TestEqual(TEXT("the next second starts over"), FAccess::LeftOut(Host), 0);
	TestTrue(TEXT("and logs again"), Host.GetReportLines().Last().Contains(TEXT("plugin Next: Initialize")));
	return true;
}

// #7498: a report carries the plugin host's lines from the whole login and how the host ended, not only the log's tail.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackDecalHostReportTest,
	"Mattekar.Feedback.KeepsDecalHostLines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackDecalHostReportTest::RunTest(const FString& Parameters)
{
	FAcNativeDecalSidecar Host;
	TestTrue(TEXT("no host: no exit tag"), Host.GetExitReport().IsEmpty());
	TestTrue(TEXT("no host: no lines"), Host.GetReportLines().IsEmpty());

	FAcNativeDecalReportTestAccess::Line(Host, TEXT("audit service {AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}: Initialize"));
	FAcNativeDecalReportTestAccess::Line(Host, TEXT("service UtilityBelt.Service {AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}: failed ")
		TEXT("to start (0x80131534); skipped, the others still start. System.TypeInitializationException: Friend, meet at noon"));
	FAcNativeDecalReportTestAccess::Line(Host, TEXT("[UB] Friend says hello at noon"));
	FAcNativeDecalReportTestAccess::Line(Host, TEXT("plugin Mag-Tools: Initialize"));
	FAcNativeDecalReportTestAccess::Line(Host, TEXT("filter ACManager {5C813DB6-6D2A-45B9-B379-D56A68C5ED96}: failed on a ")
		TEXT("message (0x80004003) of type 0xF7E1; skipped, the others still see it. Its later failures are not reported. ACManager: Friend"));
	TArray<FString> Lines = Host.GetReportLines();
	TestEqual(TEXT("a plugin's own output is left out"), Lines.Num(), 4);
	const FString Joined = FString::Join(Lines, TEXT("\n"));
	TestTrue(TEXT("names the failed service and its HRESULT"), Joined.Contains(
		TEXT("service UtilityBelt.Service {AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}: failed to start (0x80131534)")));
	TestTrue(TEXT("with the exception's type"), Joined.Contains(TEXT("System.TypeInitializationException")));
	TestTrue(TEXT("names a filter that failed on a message"), Joined.Contains(
		TEXT("filter ACManager {5C813DB6-6D2A-45B9-B379-D56A68C5ED96}: failed on a message (0x80004003) of type 0xF7E1")));
	TestEqual(TEXT("the failing filter is in decal_failed"), Host.GetFailedComponents(),
		TArray<FString>{TEXT("UtilityBelt.Service"), TEXT("ACManager")});
	TestFalse(TEXT("never the exception's message"), Joined.Contains(TEXT("Friend")));
	TestTrue(TEXT("stamped as the log is"), Lines[0].StartsWith(TEXT("[")) && Lines[0].Contains(TEXT("]LogAcDecalHost: ")));

	// A long login keeps its start and its end, and says how much between them is gone.
	const int32 Extra = FAcNativeDecalSidecar::ReportHeadLines + FAcNativeDecalSidecar::ReportTailLines + 7;
	for (int32 Index = 0; Index < Extra; ++Index)
	{
		FAcNativeDecalReportTestAccess::Line(Host, FString::Printf(TEXT("plugin Plugin%d: Initialize"), Index));
	}
	Lines = Host.GetReportLines();
	TestEqual(TEXT("bounded"), Lines.Num(), FAcNativeDecalSidecar::ReportHeadLines + 1 + FAcNativeDecalSidecar::ReportTailLines);
	TestTrue(TEXT("the start is kept"), Lines[1].Contains(TEXT("UtilityBelt.Service")));
	TestTrue(TEXT("the gap is counted"), Lines[FAcNativeDecalSidecar::ReportHeadLines].Contains(TEXT("... 11 Decal plugin host lines left out")));
	TestTrue(TEXT("the end is kept"), Lines.Last().Contains(FString::Printf(TEXT("plugin Plugin%d: Initialize"), Extra - 1)));

	FAcNativeDecalReportTestAccess::Exited(Host, -532462766);
	TestEqual(TEXT("a CLR crash's exit code"), Host.GetExitReport(), FString(TEXT("0xE0434352")));
	FAcNativeDecalReportTestAccess::Exited(Host, 0);
	TestEqual(TEXT("a clean exit"), Host.GetExitReport(), FString(TEXT("0x00000000")));
	FAcNativeDecalReportTestAccess::Terminated(Host);
	TestEqual(TEXT("stopped by the game"), Host.GetExitReport(), FString(TEXT("stopped")));
	TestTrue(TEXT("a host that ran has started"), Host.HasStarted());

	// The next login's report names nothing of this one.
	Host.BeginLogin();
	TestFalse(TEXT("a new login has started no host"), Host.HasStarted());
	TestTrue(TEXT("a new login: no exit tag"), Host.GetExitReport().IsEmpty());
	TestTrue(TEXT("a new login: no lines"), Host.GetReportLines().IsEmpty());
	TestTrue(TEXT("a new login: no failures"), Host.GetFailedComponents().IsEmpty());

	// The earlier login's host, still exiting, adds nothing to this login's report.
	FAcNativeDecalReportTestAccess::EarlierLoginHostExiting(Host);
	FAcNativeDecalReportTestAccess::Line(Host, TEXT("service UtilityBelt.Service {AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}: failed ")
		TEXT("to start (0x80131534); skipped, the others still start."));
	TestTrue(TEXT("an earlier host's lines stay out"), Host.GetReportLines().IsEmpty());
	TestTrue(TEXT("an earlier host's failures stay out"), Host.GetFailedComponents().IsEmpty());
	TestFalse(TEXT("an earlier host is not this login's"), Host.HasStarted());

	FAcNativeDecalSidecar WineHost;
	FAcNativeDecalReportTestAccess::Line(WineHost, TEXT("Decal sidecar startup blocked by Wine address layout"));
	FAcNativeDecalReportTestAccess::Line(WineHost,
		TEXT("Decal sidecar address conflict: base=0x00400000 size=0x30000 type=0x20000 state=0x1000 allocation=0x00330000"));
	TestTrue(TEXT("the sidecar's Wine address failure is recorded"), WineHost.HasWineAddressConflict());
	TestTrue(TEXT("the region's identifying fields survive the feedback summary"),
		FString::Join(WineHost.GetReportLines(), TEXT("\n")).Contains(
			TEXT("base=0x00400000 size=0x30000 type=0x20000 state=0x1000 allocation=0x00330000")));
	WineHost.BeginLogin();
	TestFalse(TEXT("the Wine address failure resets on the next login"), WineHost.HasWineAddressConflict());
	FAcNativeDecalReportTestAccess::EarlierLoginHostExiting(WineHost);
	FAcNativeDecalReportTestAccess::Line(WineHost, TEXT("Decal sidecar startup blocked by Wine address layout"));
	TestFalse(TEXT("an earlier host's Wine address failure stays out"), WineHost.HasWineAddressConflict());

	// #10095: a host built for another version of the game finds no session.
	FAcNativeDecalSidecar OutdatedHost;
	const FString NoRing(TEXT("System.InvalidOperationException: No message ring matched the live writer and session."));
	FAcNativeDecalReportTestAccess::Line(OutdatedHost, NoRing);
	TestTrue(TEXT("a host from another version is recognized"), OutdatedHost.HasVersionMismatch());
	OutdatedHost.BeginLogin();
	TestFalse(TEXT("the next login starts afresh"), OutdatedHost.HasVersionMismatch());
	FAcNativeDecalSidecar ClosingHost;
	FAcNativeDecalReportTestAccess::EarlierLoginHostExiting(ClosingHost);
	FAcNativeDecalReportTestAccess::Line(ClosingHost, NoRing);
	TestFalse(TEXT("an earlier login's host, whose session is gone, is no mismatch"), ClosingHost.HasVersionMismatch());

	// The attachment redacts as the log does.
	AcFeedback::FRedactor Redactor;
	Redactor.Add(TEXT("Sir Bob"), TEXT("<character>"));
	const TArray<uint8> Bytes = AcFeedback::BuildLineExcerpt(Redactor,
		{TEXT("[x]LogAcDecalHost: plugin Sir Bob: Initialize"), TEXT("[x]LogAcDecalHost: plugin Other: Initialize")});
	const FString Text(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num()));
	TestEqual(TEXT("redacted, one line each"), Text,
		FString(TEXT("[x]LogAcDecalHost: plugin <character>: Initialize\n[x]LogAcDecalHost: plugin Other: Initialize\n")));
	FAcNativeDecalSidecar StartupHost;
	FAcNativeDecalReportTestAccess::Line(StartupHost, TEXT("Decal host could not bind assembly Decal.Adapter 2.9.8.3"));
	const TArray<uint8> StartupBytes = AcFeedback::BuildLineExcerpt(Redactor, StartupHost.GetReportLines());
	const FString StartupText(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(StartupBytes.GetData()), StartupBytes.Num()));
	TestTrue(TEXT("the attachment keeps the missing assembly version"),
		StartupText.EndsWith(TEXT("LogAcDecalHost: Decal host could not bind assembly Decal.Adapter 2.9.8.3\n")));

	// #7652: a report can distinguish attaching, a reset failure and eventual publication.
	FAcNativeDecalSidecar OverlayHost;
	FAcNativeDecalReportTestAccess::Line(OverlayHost, TEXT("Decal overlay attached as generation 1"));
	FAcNativeDecalReportTestAccess::Line(OverlayHost, TEXT("Decal overlay frame failed: 0x8876086C"));
	FAcNativeDecalReportTestAccess::Line(OverlayHost, TEXT("Decal overlay device reset to 3440x1440 failed: 0x8876086C"));
	FAcNativeDecalReportTestAccess::Line(OverlayHost, TEXT("Decal overlay device recovered at 3440x1440"));
	FAcNativeDecalReportTestAccess::Line(OverlayHost, TEXT("Decal overlay published first frame at 3440x1440 Friend at noon"));
	FAcNativeDecalReportTestAccess::Line(OverlayHost, TEXT("Decal overlay attached as generation 2025550142"));
	FAcNativeDecalReportTestAccess::Line(OverlayHost, TEXT("Decal overlay frame failed: 2025550142"));
	const FString OverlayExcerpt = FString::Join(OverlayHost.GetReportLines(), TEXT("\n"));
	TestEqual(TEXT("only lines with the expected fields are kept"), OverlayHost.GetReportLines().Num(), 5);
	TestTrue(TEXT("the attachment keeps the overlay generation"), OverlayExcerpt.Contains(TEXT("attached as generation 1")));
	TestTrue(TEXT("the attachment keeps the frame error"), OverlayExcerpt.Contains(TEXT("frame failed: 0x8876086C")));
	TestTrue(TEXT("the attachment keeps the reset size and error"), OverlayExcerpt.Contains(
		TEXT("device reset to 3440x1440 failed: 0x8876086C")));
	TestTrue(TEXT("the attachment keeps device recovery and publication"), OverlayExcerpt.Contains(
		TEXT("device recovered at 3440x1440")) && OverlayExcerpt.EndsWith(TEXT("published first frame at 3440x1440")));
	TestFalse(TEXT("arbitrary suffixes stay out"), OverlayExcerpt.Contains(TEXT("Friend")));

	FAcNativeDecalSidecar PumpHost;
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal overlay progress: readbacks=40 published=2 mouse=0"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal overlay progress: readbacks=40 published=2 mouse=1 ")
		TEXT("frames=600 draws=43 fencePending=1 lockBusy=90 queueFull=40 failed=0 lockPath=nonblocking"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal overlay progress: readbacks=40 published=2 mouse=2 ")
		TEXT("frames=900 draws=43 fencePending=1 lockBusy=290 queueFull=100 failed=0 lockPath=Friend"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal overlay D3D9 adapter: vendor=0x10DE device=0x2208 driver=32.0.15.9144"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal overlay readback stalled: elapsed=10015 ms stage=surface-lock"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal overlay readback stalled: elapsed=10015 ms stage=Friend"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal overlay received mouse message 0x0201"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal window-message drain reached its budget: elapsed=12 ms"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal pump stalled in ring records: elapsed=5005 ms"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal pump stalled in overlay readback: elapsed=5005 ms"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal pump waiting for filter ACManager"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal filter ACManager exceeded callback budget: elapsed=320 ms"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal overlay received mouse message 0x0201 x=20 y=42"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("plugin event sink failed: IWorldEvents event 1 sink 15 (0x80131509) x1; ")
		TEXT("skipped, the others still hear it. MyPlugin: Friend"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal pump waiting for IWorldEvents event 1 sink 2"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal pump waiting for native action 12"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("plugin limit reached: HUD surface memory x10"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal pump resumed: elapsed=12500 ms"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal plugin host hung: a plugin did not return; ending the host"));
	FAcNativeDecalReportTestAccess::Line(PumpHost, TEXT("Decal host step failed: UtilityBelt frame (0x80004005) x10; skipped"));
	const TArray<FString> PumpLines = PumpHost.GetReportLines();
	TestEqual(TEXT("keep only the typed pump lines"), PumpLines.Num(), 17);
	const TArray<uint8> PumpBytes = AcFeedback::BuildLineExcerpt(Redactor, PumpLines);
	const FString PumpExcerpt(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(PumpBytes.GetData()), PumpBytes.Num()));
	TestTrue(TEXT("distinguish completed readbacks from published changes and input"), PumpExcerpt.Contains(
		TEXT("readbacks=40 published=2 mouse=0")));
	TestTrue(TEXT("keep each new progress counter and the selected lock path"), PumpExcerpt.Contains(
		TEXT("frames=600 draws=43 fencePending=1 lockBusy=90 queueFull=40 failed=0 lockPath=nonblocking")));
	TestTrue(TEXT("keep adapter IDs and the stalled stage"), PumpExcerpt.Contains(TEXT("vendor=0x10DE device=0x2208 driver=32.0.15.9144"))
		&& PumpExcerpt.Contains(TEXT("elapsed=10015 ms stage=surface-lock")));
	TestTrue(TEXT("keep the readback pump watchdog"), PumpExcerpt.Contains(TEXT("stalled in overlay readback")));
	TestTrue(TEXT("capture the filter active at a stall"), PumpExcerpt.Contains(TEXT("waiting for filter ACManager")));
	TestFalse(TEXT("arbitrary input suffix and stage stay out"), PumpExcerpt.Contains(TEXT("x=20"))
		|| PumpExcerpt.Contains(TEXT("Friend")));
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

// A query value read back as a browser would: %XX bytes, then UTF-8.
static FString DecodeQueryValue(const FString& Encoded)
{
	TArray<uint8> Bytes;
	for (int32 Index = 0; Index < Encoded.Len(); ++Index)
	{
		if (Encoded[Index] == TEXT('%') && Index + 2 < Encoded.Len())
		{
			Bytes.Add(static_cast<uint8>(FParse::HexNumber(*Encoded.Mid(Index + 1, 2))));
			Index += 2;
		}
		else
		{
			Bytes.Add(static_cast<uint8>(Encoded[Index]));
		}
	}
	const FUTF8ToTCHAR Text(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num());
	return FString(Text.Length(), Text.Get());
}

static FString QueryValue(const FString& Url, const FString& Name)
{
	FString Query;
	Url.Split(TEXT("?"), nullptr, &Query);
	TArray<FString> Pairs;
	Query.ParseIntoArray(Pairs, TEXT("&"));
	for (const FString& Pair : Pairs)
	{
		FString Key;
		FString Value;
		if (Pair.Split(TEXT("="), &Key, &Value) && Key == Name)
		{
			return DecodeQueryValue(Value);
		}
	}
	return FString();
}

// #7489: a report that could not reach Sentry, as the player keeps it and as a public GitHub issue: the issue carries
// the message and the machine, never the contact or the attachments, and always fits in a link.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackUnsentReportTest,
	"Mattekar.Feedback.UnsentReport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackUnsentReportTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString NewIssue = TEXT("https://github.com/example/game/issues/new");
	AcFeedback::FReport Report;
	Report.Kind = EAcFeedbackKind::Bug;
	Report.Message = TEXT("  The bank door does not open.\nIt did yesterday & today it's 100% stuck.  ");
	Report.Contact = TEXT("jane@example.com");
	Report.Release = TEXT("mattekar@1.4.2");
	Report.Environment = TEXT("beta");
	Report.OsVersion = TEXT("10.0.26100");
	Report.Gpu.Name = TEXT("Example GPU 4080");
	Report.Gpu.DriverVersion = TEXT("591.44");
	Report.Tags.Emplace(TEXT("landblock"), TEXT("0xA9B4"));
	Report.Tags.Emplace(TEXT("screenshot"), TEXT("attached"));
	Report.Tags.Emplace(TEXT("log"), TEXT("attached"));
	Report.Attachments.Add({TEXT("screenshot.jpg"), TEXT("image/jpeg"), {0xFF, 0xD8}});

	const FString Text = AcFeedback::FormatReportText(Report, TEXT("0123456789abcdef0123456789abcdef"));
	TestTrue(TEXT("the saved report names its kind"), Text.StartsWith(TEXT("Mattekar Bug report")));
	TestTrue(TEXT("its id"), Text.Contains(TEXT("0123456789abcdef0123456789abcdef")));
	TestTrue(TEXT("the version"), Text.Contains(TEXT("mattekar@1.4.2 (beta)")));
	TestTrue(TEXT("the message, trimmed"), Text.Contains(TEXT("\nThe bank door does not open.\nIt did yesterday")));
	TestTrue(TEXT("the contact, which stays on this computer"), Text.Contains(TEXT("Contact: jane@example.com")));
	TestTrue(TEXT("every tag"), Text.Contains(TEXT("landblock: 0xA9B4")));
	TestTrue(TEXT("what was saved beside it"), Text.Contains(TEXT("Attached: screenshot.jpg")));

	const FString Url = AcFeedback::BuildIssueUrl(NewIssue, Report);
	TestTrue(TEXT("the issue link opens the new-issue page"), Url.StartsWith(NewIssue + TEXT("?title=")));
	TestTrue(TEXT("and fits"), Url.Len() <= AcFeedback::MaximumIssueUrlLength);
	TestFalse(TEXT("nothing unescaped breaks the query"), Url.Mid(NewIssue.Len() + 1).Contains(TEXT(" ")) ||
		Url.Mid(NewIssue.Len() + 1).Contains(TEXT("\n")));
	TestEqual(TEXT("the title is the kind and the first line"), QueryValue(Url, TEXT("title")),
		FString(TEXT("Bug report: The bank door does not open.")));
	const FString Body = QueryValue(Url, TEXT("body"));
	TestTrue(TEXT("the body has the whole message, & and % intact"),
		Body.StartsWith(TEXT("The bank door does not open.\nIt did yesterday & today it's 100% stuck.")));
	TestTrue(TEXT("and the machine"), Body.Contains(TEXT("Graphics card: Example GPU 4080 (driver 591.44)")) && Body.Contains(TEXT("landblock: 0xA9B4")));
	TestFalse(TEXT("never the contact"), Body.Contains(TEXT("jane@example.com")));
	TestFalse(TEXT("nor a claim of attachments it does not carry"), Body.Contains(TEXT("screenshot: attached")));

	// The longest message, in a script that encodes to nine bytes a letter, is cut to fit and says so.
	Report.Message = FString::ChrN(AcFeedback::MaximumMessageLength, TEXT('\x6587'));
	const FString Long = AcFeedback::BuildIssueUrl(NewIssue, Report);
	TestTrue(FString::Printf(TEXT("a long message still fits (%d)"), Long.Len()), Long.Len() <= AcFeedback::MaximumIssueUrlLength);
	const FString LongBody = QueryValue(Long, TEXT("body"));
	TestTrue(TEXT("it says it was cut"), LongBody.Contains(TEXT("cut short")));
	TestTrue(TEXT("and keeps what it can"), LongBody.StartsWith(FString::ChrN(100, TEXT('\x6587'))));
	TestTrue(TEXT("the title is cut to a line"), QueryValue(Long, TEXT("title")).EndsWith(TEXT("...")));
	// A surrogate pair (an emoji) is never split, so the link decodes to valid text.
	Report.Message = FString::ChrN(5, TEXT('a'));
	while (Report.Message.Len() + 2 <= AcFeedback::MaximumMessageLength)
	{
		Report.Message += TEXT("\xD83D\xDE00");
	}
	const FString Emoji = AcFeedback::BuildIssueUrl(NewIssue, Report);
	TestTrue(TEXT("an emoji message fits"), Emoji.Len() <= AcFeedback::MaximumIssueUrlLength);
	TestFalse(TEXT("and has no broken character"), Emoji.Contains(TEXT("%EF%BF%BD")) || Emoji.Contains(TEXT("%3F")));

	TestEqual(TEXT("only an https page"), AcFeedback::BuildIssueUrl(TEXT("http://example.com/new"), Report), FString());
	TestEqual(TEXT("with no query of its own"), AcFeedback::BuildIssueUrl(NewIssue + TEXT("?x=1"), Report), FString());
	TestEqual(TEXT("and none configured"), AcFeedback::BuildIssueUrl(FString(), Report), FString());
	return true;
}

// #8237: a report says which render path each presentation family was on, and whether the creature replacements' gate
// was open, so a report of creatures drawn in the wrong look or pose says which path drew them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackPresentationTest,
	"Mattekar.Feedback.CarriesThePresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackPresentationTest::RunTest(const FString& Parameters)
{
	FMattekarRenditionStatusSnapshot Status;
	Status.State = EMattekarRenditionTransitionState::Preparing;
	Status.RequestedGeneration = 5;
	Status.CommittedGeneration = 4;
	FMattekarRenditionFamilyStatus Characters;
	Characters.Family = EMattekarRenditionFamily::Characters;
	Characters.Requested = EMattekarRenditionChoiceV1::Restored;
	Characters.Effective = EMattekarRenditionChoiceV1::Classic;
	Status.Families.Add(Characters);
	FMattekarRenditionFamilyStatus Animation;
	Animation.Family = EMattekarRenditionFamily::Animation;
	Animation.Requested = EMattekarRenditionChoiceV1::Remastered;
	Animation.Effective = EMattekarRenditionChoiceV1::Remastered;
	Animation.FallbackReason = NAME_None;
	Status.Families.Add(Animation);

	AcFeedback::FReport Report;
	AcFeedback::AddPresentation(Status, false, Report);
	const TArray<uint8> Bytes = AcFeedback::BuildEnvelope(Report, AcFeedback::NewEventId(), 1796558400);
	TSharedPtr<FJsonObject> Header;
	TArray<TPair<TSharedPtr<FJsonObject>, TArray<uint8>>> Items;
	if (!TestTrue(TEXT("the envelope reads back"), ReadEnvelope(Bytes, Header, Items)) || !TestEqual(TEXT("one item"), Items.Num(), 1))
	{
		return false;
	}
	const FUTF8ToTCHAR EventText(reinterpret_cast<const ANSICHAR*>(Items[0].Value.GetData()), Items[0].Value.Num());
	TSharedPtr<FJsonObject> Event;
	if (!TestTrue(TEXT("the feedback is JSON"), FJsonSerializer::Deserialize(
		TJsonReaderFactory<>::Create(FString(EventText.Length(), EventText.Get())), Event) && Event.IsValid()))
	{
		return false;
	}
	const TSharedPtr<FJsonObject> Tags = Event->GetObjectField(TEXT("tags"));
	TestEqual(TEXT("the requested Characters choice"), Tags->GetStringField(TEXT("pres.characters")), FString(TEXT("restored")));
	TestEqual(TEXT("the requested Animation choice"), Tags->GetStringField(TEXT("pres.animation")), FString(TEXT("remastered")));
	TestEqual(TEXT("a transition under way is named"), Tags->GetStringField(TEXT("pres.state")), FString(TEXT("preparing")));
	TestEqual(TEXT("the creature gate"), Tags->GetStringField(TEXT("pres.creatures")), FString(TEXT("local")));
	const TSharedPtr<FJsonObject> Presentation = Event->GetObjectField(TEXT("contexts"))->GetObjectField(TEXT("presentation"));
	TestEqual(TEXT("the effective Characters choice"), Presentation->GetStringField(TEXT("characters.effective")),
		FString(TEXT("classic")));
	TestEqual(TEXT("its fallback reason"), Presentation->GetStringField(TEXT("characters.fallback")),
		FString(TEXT("SyntheticClassicNoOp")));
	TestFalse(TEXT("no fallback where none applied"), Presentation->HasField(TEXT("animation.fallback")));
	TestEqual(TEXT("the requested generation"), Presentation->GetStringField(TEXT("requested_generation")), FString(TEXT("5")));
	TestEqual(TEXT("the committed generation"), Presentation->GetStringField(TEXT("committed_generation")), FString(TEXT("4")));

	// Settled, and no character domain to ask: the state says so and the gate is left out.
	Status.State = EMattekarRenditionTransitionState::Committed;
	Status.CommittedGeneration = 5;
	AcFeedback::FReport Settled;
	AcFeedback::AddPresentation(Status, {}, Settled);
	const TPair<FString, FString>* State = Settled.Tags.FindByPredicate(
		[](const TPair<FString, FString>& Tag) { return Tag.Key == TEXT("pres.state"); });
	TestTrue(TEXT("a settled rendition"), State && State->Value == TEXT("settled"));
	TestFalse(TEXT("no gate tag without the domain"), Settled.Tags.ContainsByPredicate(
		[](const TPair<FString, FString>& Tag) { return Tag.Key == TEXT("pres.creatures"); }));

	// A failure says only that it failed: its reason can name a local path.
	Status.FailureReason = TEXT("Rendition manifest unreadable: C:/Users/Someone/Mattekar/rendition.json");
	AcFeedback::FReport Failed;
	AcFeedback::AddPresentation(Status, {}, Failed);
	const TPair<FString, FString>* FailedField = Failed.Presentation.FindByPredicate(
		[](const TPair<FString, FString>& Field) { return Field.Key == TEXT("failed"); });
	TestTrue(TEXT("a failure is flagged"), FailedField && FailedField->Value == TEXT("true"));
	TestFalse(TEXT("its reason is not sent"), Failed.Presentation.ContainsByPredicate(
		[](const TPair<FString, FString>& Field) { return Field.Value.Contains(TEXT("Users")); }));
	return true;
}

// #8961: a report attaches the plugin host's newest crash dump from the last day, not an older one or another file.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackDecalCrashDumpTest,
	"Mattekar.Feedback.FindsRecentDecalCrashDump",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackDecalCrashDumpTest::RunTest(const FString& Parameters)
{
	const FString Folder = FPaths::Combine(AcTestScratch::Dir(), TEXT("DecalCrashDump"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager& Files = IFileManager::Get();
	const FDateTime Now = FDateTime::UtcNow();
	TestEqual(TEXT("no folder, no dump"), FAcNativeDecalSidecar::FindRecentCrashDump(Folder, Now), FString());
	TestTrue(TEXT("the folder is made"), Files.MakeDirectory(*Folder, true));
	auto Write = [&](const TCHAR* Name, const FTimespan Age)
	{
		const FString Path = FPaths::Combine(Folder, Name);
		TestTrue(FString::Printf(TEXT("%s is written"), Name), FFileHelper::SaveStringToFile(TEXT("MDMP"), *Path));
		Files.SetTimeStamp(*Path, Now - Age);
		return Path;
	};
	Write(TEXT("DecalHost-20261219-000000-1.dmp"), FTimespan::FromDays(2.0));
	TestEqual(TEXT("one older than a day is left out"), FAcNativeDecalSidecar::FindRecentCrashDump(Folder, Now), FString());
	const FString Recent = Write(TEXT("DecalHost-20261220-100000-2.dmp"), FTimespan::FromHours(2.0));
	Write(TEXT("DecalHost-20261220-090000-3.dmp"), FTimespan::FromHours(3.0));
	Write(TEXT("Other-20261220-120000-4.dmp"), FTimespan::FromMinutes(1.0));
	// A clock set back leaves a dump dated ahead of now: its age is unknown, so it is left out.
	Write(TEXT("DecalHost-20261221-000000-5.dmp"), -FTimespan::FromHours(1.0));
	TestEqual(TEXT("the newest host dump"), FAcNativeDecalSidecar::FindRecentCrashDump(Folder, Now), Recent);
	Files.DeleteDirectory(*Folder, false, true);
	return true;
}

#if WITH_EDITOR
// #9569: a checkout's plugin host older than its sources is named in the log; build_editor does not rebuild it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalStaleHostTest,
	"Mattekar.NativeDecal.FindsSourceNewerThanHost",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalStaleHostTest::RunTest(const FString& Parameters)
{
	const FString Folder = FPaths::Combine(AcTestScratch::Dir(), TEXT("DecalStaleHost"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager& Files = IFileManager::Get();
	const FDateTime Now = FDateTime::UtcNow();
	auto Write = [&](const TCHAR* Name, const FTimespan Age)
	{
		const FString Path = FPaths::Combine(Folder, Name);
		TestTrue(FString::Printf(TEXT("%s is written"), Name), FFileHelper::SaveStringToFile(TEXT("x"), *Path));
		Files.SetTimeStamp(*Path, Now - Age);
		return Path;
	};
	const FString Host = Write(TEXT("Host.exe"), FTimespan::FromHours(2.0));
	Write(TEXT("Sources/Old.cpp"), FTimespan::FromHours(3.0));
	Write(TEXT("Sources/Notes.md"), FTimespan::FromHours(1.0));
	const FString Sources = FPaths::Combine(Folder, TEXT("Sources"));
	const FString Missing = FPaths::Combine(Folder, TEXT("Missing"));
	TestEqual(TEXT("a host built after its sources"), FAcNativeDecalSidecar::FindNewerSource(Host, {Sources, Missing}), FString());
	Write(TEXT("Sources/New.cpp"), FTimespan::FromHours(1.0));
	const FString Newest = Write(TEXT("Sources/Deeper/Newest.h"), FTimespan::FromMinutes(30.0));
	TestEqual(TEXT("the newest later source"), FPaths::GetCleanFilename(
		FAcNativeDecalSidecar::FindNewerSource(Host, {Sources, Missing})), FPaths::GetCleanFilename(Newest));
	Files.DeleteDirectory(*Folder, false, true);
	return true;
}
#endif

#endif
