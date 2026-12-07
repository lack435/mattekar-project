#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcPresentationFrame.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "AcVendorWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/WidgetTree.h"
#include "Components/SizeBox.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"

// ADR 0046 section 5: the layout profile format, store and migration. Every test works under
// its own directory in the automation transient folder; none touches Saved/Mattekar/Accounts.

namespace
{
	constexpr uint32 GidA = 0x50000001u;
	constexpr uint32 GidB = 0x50000002u;
	constexpr uint32 GidC = 0x50000003u;

	struct FLayoutTestRoot
	{
		FString Path = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("LayoutProfiles"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		~FLayoutTestRoot() { IFileManager::Get().DeleteDirectory(*Path, false, true); }
	};

	FAcLocalAccountScope WritableScope()
	{
		FAcLocalAccountScope Scope;
		Scope.Token = TEXT("v1-00000000000000aa");
		Scope.bWritable = true;
		return Scope;
	}

	FAcLocalAccountScope ReadOnlyScope()
	{
		FAcLocalAccountScope Scope;
		Scope.Diagnostic = TEXT("test read-only scope");
		return Scope;
	}

	FString AccountDirectory(const FString& Root)
	{
		return FPaths::Combine(Root, TEXT("Accounts"), TEXT("v1-00000000000000aa"), TEXT("Layout"));
	}

	FString CharacterFile(const FString& Root, uint32 Gid)
	{
		return FPaths::Combine(AccountDirectory(Root), FString::Printf(TEXT("%08X.json"), Gid));
	}

	FString DefaultFile(const FString& Root)
	{
		return FPaths::Combine(AccountDirectory(Root), TEXT("default.json"));
	}

	void WriteText(const FString& Path, const FString& Text)
	{
		FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	FString ReadText(const FString& Path)
	{
		FString Text;
		FFileHelper::LoadFileToString(Text, *Path);
		return Text;
	}

	bool ParseText(const FString& Text, FAcLayoutDocument& OutDocument, FString& OutError)
	{
		const FTCHARToUTF8 Utf8(*Text);
		return AcLayoutProfileFormat::Parse(TArrayView<const uint8>(
			reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()), OutDocument, OutError);
	}

	bool ParseFile(const FString& Path, FAcLayoutDocument& OutDocument)
	{
		FString Error;
		return ParseText(ReadText(Path), OutDocument, Error);
	}

	/** A v1 document with the given panels JSON (the body of "panels"). */
	FString Doc(const FString& Panels, bool bInherits = true)
	{
		return FString::Printf(TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"inherits\":%s,\"panels\":{%s}}"),
			bInherits ? TEXT("true") : TEXT("false"), *Panels);
	}

	FVector2D AnchorOf(const FAcLayoutProfileStore& Store, const TCHAR* Id)
	{
		const FAcLayoutEntry* Entry = Store.Find(Id);
		return Entry != nullptr && Entry->bHasAnchor ? Entry->Anchor : FVector2D(-1.0, -1.0);
	}

	TArray<FString> FilesUnder(const FString& Root)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), true, false);
		return Files;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileRoundTripTest,
	"Mattekar.UI.LayoutProfile.RoundTripKeepsUnknowns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Source = TEXT(R"({"schema":"mattekar.ui.layout","version":1,"inherits":false,"note":{"by":"a mod"},
		"panels":{"Radar":{"anchor":[0.91,0.12],"visible":false,"scale":1.25,"opacity":0.5,"glow":"amber"},
		"Map":{"anchor":[0.5,0.5],"size":[900,640]},"Chat.Combat":{"detached":true},
		"Chat":{"anchor":[0.14,0.86],"tabs":[{"id":"Main","name":"Chat","filters":["chat","mod.whisper"],"countUnread":"often"},
			{"id":"t3f9a0c21","name":"Tells","filters":["chat.tell","chat.tell"],"colour":"violet","window":"Main",
			"countUnread":false}]},
		"Radar.Mini":{"tabs":"not a chat entry"},
		"Mod.Compass":{"anchor":[0.1,0.9],"tint":[1,2,3]}}})");
	FAcLayoutDocument First;
	FString Error;
	if (!TestTrue(TEXT("the document parses"), ParseText(Source, First, Error)))
	{
		AddError(Error);
		return false;
	}
	TArray<uint8> Bytes;
	TestTrue(TEXT("it serializes"), AcLayoutProfileFormat::Serialize(First, TSet<FString>(), Bytes, Error));
	FAcLayoutDocument Second;
	TestTrue(TEXT("the written file parses"), AcLayoutProfileFormat::Parse(Bytes, Second, Error));
	TestFalse(TEXT("inherits is kept"), Second.bInherits);
	TestTrue(TEXT("the unknown top-level field is kept"), Second.Extra->HasField(TEXT("note")));
	TestEqual(TEXT("every panel id is kept, the unknown mod id included"), Second.Panels.Num(), 6);
	const FAcLayoutEntry* Radar = Second.Panels.Find(TEXT("Radar"));
	if (!TestNotNull(TEXT("Radar survives"), Radar))
	{
		return false;
	}
	TestTrue(TEXT("Radar's anchor survives"), Radar->Anchor.Equals(FVector2D(0.91, 0.12), 1e-6));
	// ADR 0046 P5-3: the look is typed now, and kept as written.
	TestTrue(TEXT("visible false is read"), Radar->bHasVisible && !Radar->bVisible);
	TestTrue(TEXT("the scale keeps its value"), Radar->bHasScale && FMath::IsNearlyEqual(Radar->Scale, 1.25));
	TestTrue(TEXT("the opacity keeps its value"), Radar->bHasOpacity && FMath::IsNearlyEqual(Radar->Opacity, 0.5));
	TestFalse(TEXT("none of them is an unknown field"), Radar->Extra->HasField(TEXT("visible")) ||
		Radar->Extra->HasField(TEXT("scale")) || Radar->Extra->HasField(TEXT("opacity")));
	TestTrue(TEXT("the unknown glow field is kept"), Radar->Extra->HasField(TEXT("glow")));
	const FAcLayoutEntry* Map = Second.Panels.Find(TEXT("Map"));
	TestTrue(TEXT("Map's size survives"), Map != nullptr && Map->bHasSize && Map->Size.Equals(FVector2D(900.0, 640.0)));
	const FAcLayoutEntry* Combat = Second.Panels.Find(TEXT("Chat.Combat"));
	TestTrue(TEXT("Chat.Combat stays detached"), Combat != nullptr && Combat->bHasDetached && Combat->bDetached);
	const FAcLayoutEntry* Mod = Second.Panels.Find(TEXT("Mod.Compass"));
	TestTrue(TEXT("the mod panel's unknown field is kept"), Mod != nullptr && Mod->Extra->HasField(TEXT("tint")));

	// Chat's tab list: read on the Chat entry only, every key and unknown field kept as written.
	const FAcLayoutEntry* Chat = Second.Panels.Find(TEXT("Chat"));
	if (!TestTrue(TEXT("Chat's tabs survive"), Chat != nullptr && Chat->bHasChatTabs && Chat->ChatTabs.Num() == 2))
	{
		return false;
	}
	TestTrue(TEXT("with its anchor"), Chat->bHasAnchor && Chat->Anchor.Equals(FVector2D(0.14, 0.86), 1e-6));
	TestFalse(TEXT("tabs is not an unknown field on Chat"), Chat->Extra->HasField(TEXT("tabs")));
	const FAcLayoutChatTab& Tells = Chat->ChatTabs[1];
	TestTrue(TEXT("a tab keeps its id and name"), Tells.Id == TEXT("t3f9a0c21") && Tells.Name == TEXT("Tells"));
	TestEqual(TEXT("a repeated filter key is kept as written"), Tells.Filters,
		TArray<FString>{TEXT("chat.tell"), TEXT("chat.tell")});
	TestEqual(TEXT("an unknown filter key is kept"), Chat->ChatTabs[0].Filters,
		TArray<FString>{TEXT("chat"), TEXT("mod.whisper")});
	TestTrue(TEXT("a tab's unknown field is kept"), Tells.Extra->HasField(TEXT("colour")));
	TestTrue(TEXT("a tab's window is read and written back (P3-27c), not as an unknown field"),
		Tells.Window == TEXT("Main") && !Tells.Extra->HasField(TEXT("window")));
	TestTrue(TEXT("a tab with no window writes none"), Chat->ChatTabs[0].Window.IsEmpty());
	TestTrue(TEXT("a tab's countUnread is read and written back (#2621), not as an unknown field"),
		Tells.CountUnread == TOptional<bool>(false) && !Tells.Extra->HasField(TEXT("countUnread")));
	TestTrue(TEXT("one that is not a bool is unset, and kept as an unknown field"),
		!Chat->ChatTabs[0].CountUnread.IsSet() && Chat->ChatTabs[0].Extra->HasField(TEXT("countUnread")));
	const FAcLayoutEntry* Other = Second.Panels.Find(TEXT("Radar.Mini"));
	TestTrue(TEXT("tabs on another panel is an unknown field"), Other != nullptr && !Other->bHasChatTabs &&
		Other->Extra->HasField(TEXT("tabs")));
	const FAcLayoutEntry Copy = Chat->Clone();
	TestTrue(TEXT("a clone copies the tabs, not their unknown fields' map"), Copy.ChatTabs.Num() == 2 &&
		Copy.ChatTabs[1].Extra != Tells.Extra && Copy.ChatTabs[1].Extra->HasField(TEXT("colour")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileRejectionTest,
	"Mattekar.UI.LayoutProfile.RejectionMatrix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileRejectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TPair<const TCHAR*, FString> Rejected[] = {
		{TEXT("not JSON"), TEXT("{\"schema\":")},
		{TEXT("an array"), TEXT("[1,2]")},
		{TEXT("another schema"), TEXT("{\"schema\":\"mattekar.ui.theme\",\"version\":1}")},
		{TEXT("no version"), TEXT("{\"schema\":\"mattekar.ui.layout\"}")},
		{TEXT("version 0"), TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":0}")},
		{TEXT("a fractional version"), TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1.5}")},
		{TEXT("a string version"), TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":\"1\"}")},
		{TEXT("a string inherits"), TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"inherits\":\"yes\"}")},
		{TEXT("panels as an array"), TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"panels\":[]}")},
		{TEXT("a key starting with a digit"), Doc(TEXT("\"1Radar\":{}"))},
		{TEXT("a key with a space"), Doc(TEXT("\"Ra dar\":{}"))},
		{TEXT("an entry that is not an object"), Doc(TEXT("\"Radar\":[0.5,0.5]"))},
		{TEXT("a three-number anchor"), Doc(TEXT("\"Radar\":{\"anchor\":[0.5,0.5,0.5]}"))},
		{TEXT("an anchor above 1"), Doc(TEXT("\"Radar\":{\"anchor\":[1.5,0.5]}"))},
		{TEXT("a non-finite anchor"), Doc(TEXT("\"Radar\":{\"anchor\":[1e999,0.5]}"))},
		{TEXT("a string anchor"), Doc(TEXT("\"Radar\":{\"anchor\":[\"0.5\",0.5]}"))},
		{TEXT("a zero size"), Doc(TEXT("\"Map\":{\"size\":[0,640]}"))},
		{TEXT("a negative size"), Doc(TEXT("\"Map\":{\"size\":[-900,640]}"))},
		{TEXT("a non-finite size"), Doc(TEXT("\"Map\":{\"size\":[900,-1e999]}"))},
		{TEXT("a string detached"), Doc(TEXT("\"Chat.Combat\":{\"detached\":\"true\"}"))},
		{TEXT("a numeric visible"), Doc(TEXT("\"Radar\":{\"visible\":1}"))},
		{TEXT("an opacity above 1"), Doc(TEXT("\"Radar\":{\"opacity\":2}"))},
		{TEXT("a non-finite unknown number"), Doc(TEXT("\"Radar\":{\"glow\":1e999}"))},
		{TEXT("chat tabs that are not an array"), Doc(TEXT(R"("Chat":{"tabs":{}})"))},
		{TEXT("an empty tab list"), Doc(TEXT(R"("Chat":{"tabs":[]})"))},
		{TEXT("a tab that is not an object"), Doc(TEXT(R"("Chat":{"tabs":["Main"]})"))},
		{TEXT("a tab with no id"), Doc(TEXT(R"("Chat":{"tabs":[{"name":"Chat","filters":[]}]})"))},
		{TEXT("a tab id starting with a digit"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"1a","name":"Chat","filters":[]}]})"))},
		{TEXT("a tab id with a dot"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"a.b","name":"Chat","filters":[]}]})"))},
		{TEXT("a 25-character tab id"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"aaaaaaaaaaaaaaaaaaaaaaaaa","name":"Chat","filters":[]}]})"))},
		{TEXT("a tab id repeated ignoring case"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"A","filters":[]},{"id":"MAIN","name":"B","filters":[]}]})"))},
		{TEXT("a numeric tab id"), Doc(TEXT(R"("Chat":{"tabs":[{"id":7,"name":"Chat","filters":[]}]})"))},
		{TEXT("a tab with no name"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"Main","filters":[]}]})"))},
		{TEXT("an empty tab name"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"","filters":[]}]})"))},
		{TEXT("a 25-character tab name"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"nnnnnnnnnnnnnnnnnnnnnnnnn","filters":[]}]})"))},
		{TEXT("a tab with no filters"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat"}]})"))},
		{TEXT("filters that are a string"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":"chat"}]})"))},
		{TEXT("a filter that is not a string"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":["chat",1]}]})"))},
		{TEXT("a window that is not a string"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":[],"window":7}]})"))},
		{TEXT("a null window"), Doc(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":[],"window":null}]})"))},
		{TEXT("nine tabs"), Doc(TEXT(R"("Chat":{"tabs":[)")
			TEXT(R"({"id":"t0","name":"T","filters":[]},{"id":"t1","name":"T","filters":[]},{"id":"t2","name":"T","filters":[]},)")
			TEXT(R"({"id":"t3","name":"T","filters":[]},{"id":"t4","name":"T","filters":[]},{"id":"t5","name":"T","filters":[]},)")
			TEXT(R"({"id":"t6","name":"T","filters":[]},{"id":"t7","name":"T","filters":[]},{"id":"t8","name":"T","filters":[]}]})"))},
	};
	for (const TPair<const TCHAR*, FString>& Case : Rejected)
	{
		FAcLayoutDocument Document;
		FString Error;
		TestFalse(FString::Printf(TEXT("%s is rejected"), Case.Key), ParseText(Case.Value, Document, Error));
		TestFalse(FString::Printf(TEXT("%s names a reason"), Case.Key), Error.IsEmpty());
	}

	FString TooMany;
	for (int32 Index = 0; Index <= AcLayoutProfileFormat::MaxPanels; ++Index)
	{
		TooMany += FString::Printf(TEXT("%s\"P%d\":{}"), Index > 0 ? TEXT(",") : TEXT(""), Index);
	}
	FAcLayoutDocument Document;
	FString Error;
	TestFalse(TEXT("257 panels are rejected"), ParseText(Doc(TooMany), Document, Error));
	const FString Padding = FString::ChrN(AcLayoutProfileFormat::MaxBytes, TEXT('x'));
	TestFalse(TEXT("a file over 256 KiB is rejected"),
		ParseText(Doc(FString::Printf(TEXT("\"Radar\":{\"note\":\"%s\"}"), *Padding)), Document, Error));

	// A later version loads read-only and leniently: the malformed entry is skipped, not fatal.
	const FString Later = TEXT(R"({"schema":"mattekar.ui.layout","version":2,"inherits":"sometimes",
		"panels":{"Radar":{"anchor":[0.2,0.3]},"Map":{"anchor":"centre"}},"zones":{}})");
	TestTrue(TEXT("a version-2 file loads"), ParseText(Later, Document, Error));
	TestTrue(TEXT("a version-2 file is read-only"), Document.IsReadOnly());
	TestTrue(TEXT("its readable entry is kept"), Document.Panels.Contains(TEXT("Radar")));
	TestFalse(TEXT("its malformed entry is skipped"), Document.Panels.Contains(TEXT("Map")));

	// A later version's tabs this build cannot read keep the Chat entry; the tabs read as the defaults.
	const FString LaterTabs = TEXT(R"({"schema":"mattekar.ui.layout","version":2,
		"panels":{"Chat":{"anchor":[0.2,0.8],"tabs":{"by":"channel"}}}})");
	TestTrue(TEXT("a version-2 file with unreadable tabs loads"), ParseText(LaterTabs, Document, Error));
	const FAcLayoutEntry* LaterChat = Document.Panels.Find(TEXT("Chat"));
	TestTrue(TEXT("its Chat entry keeps its anchor, and its tabs unread"), LaterChat != nullptr &&
		LaterChat->bHasAnchor && !LaterChat->bHasChatTabs && LaterChat->Extra->HasField(TEXT("tabs")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfilePrecedenceTest,
	"Mattekar.UI.LayoutProfile.PrecedenceAndInherits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfilePrecedenceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	WriteText(DefaultFile(Root.Path), Doc(TEXT("\"Radar\":{\"anchor\":[0.9,0.1]},\"Map\":{\"anchor\":[0.5,0.4]}")));
	WriteText(CharacterFile(Root.Path, GidA), Doc(TEXT("\"Radar\":{\"anchor\":[0.2,0.2]}")));
	WriteText(CharacterFile(Root.Path, GidB), Doc(TEXT("\"Radar\":{\"anchor\":[0.3,0.3]}"), false));
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);

	Store.Activate(WritableScope(), GidA);
	TestTrue(TEXT("the character's own entry wins"), AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.2, 0.2)));
	TestTrue(TEXT("its source is the character"), Store.FindSource(TEXT("Radar")) == EAcLayoutSource::Character);
	TestTrue(TEXT("an unmoved panel follows the account default"),
		AnchorOf(Store, TEXT("Map")).Equals(FVector2D(0.5, 0.4)));
	TestTrue(TEXT("its source is the account"), Store.FindSource(TEXT("Map")) == EAcLayoutSource::Account);
	TestNull(TEXT("a panel in neither file has no entry"), Store.Find(TEXT("Vitals")));
	TestTrue(TEXT("its source is the game default"), Store.FindSource(TEXT("Vitals")) == EAcLayoutSource::Game);

	Store.Activate(WritableScope(), GidB);
	TestTrue(TEXT("a character that does not inherit keeps its own entry"),
		AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.3, 0.3)));
	TestNull(TEXT("and does not follow the account default"), Store.Find(TEXT("Map")));

	Store.Activate(WritableScope(), GidC);
	TestTrue(TEXT("a character with no file follows the account default"), Store.GetProfileSource() == EAcLayoutSource::Account);
	TestTrue(TEXT("for every panel"), AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.9, 0.1)));
	Store.Deactivate();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileCopyOnWriteTest,
	"Mattekar.UI.LayoutProfile.CopyOnWrite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileCopyOnWriteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	WriteText(DefaultFile(Root.Path), Doc(TEXT("\"Radar\":{\"anchor\":[0.9,0.1]},")
		TEXT("\"Map\":{\"anchor\":[0.5,0.5],\"size\":[900,640],\"opacity\":0.8,\"glow\":\"amber\"}")));
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(WritableScope(), GidA);
	TestTrue(TEXT("moving the Map is recorded"),
		Store.SetPanelPlacement(TEXT("Map"), FVector2D(0.25, 0.75), nullptr, 0.0));
	TestTrue(TEXT("the write waits for the debounce"), Store.HasPendingWrite());
	Store.Tick(0.5);
	TestFalse(TEXT("no file before a second has passed"), FPaths::FileExists(CharacterFile(Root.Path, GidA)));
	Store.Tick(FAcLayoutProfileStore::WriteDebounceSeconds);
	FAcLayoutDocument Written;
	TestTrue(TEXT("the character file is written after the debounce"), ParseFile(CharacterFile(Root.Path, GidA), Written));
	TestEqual(TEXT("it holds only the moved panel"), Written.Panels.Num(), 1);
	const FAcLayoutEntry* Map = Written.Panels.Find(TEXT("Map"));
	if (TestNotNull(TEXT("the Map entry is the character's"), Map))
	{
		TestTrue(TEXT("with the new anchor"), Map->Anchor.Equals(FVector2D(0.25, 0.75)));
		TestTrue(TEXT("and the size it followed"), Map->bHasSize && Map->Size.Equals(FVector2D(900.0, 640.0)));
		TestTrue(TEXT("and the look and unknown fields it followed"),
			Map->bHasOpacity && FMath::IsNearlyEqual(Map->Opacity, 0.8) && Map->Extra->HasField(TEXT("glow")));
	}
	FAcLayoutDocument Default;
	ParseFile(DefaultFile(Root.Path), Default);
	TestTrue(TEXT("the account default is untouched"),
		Default.Panels.FindChecked(TEXT("Map")).Anchor.Equals(FVector2D(0.5, 0.5)));
	Store.Deactivate();

	// A new account default reaches the unmoved panel and never the moved one.
	WriteText(DefaultFile(Root.Path), Doc(TEXT("\"Radar\":{\"anchor\":[0.7,0.2]},\"Map\":{\"anchor\":[0.6,0.6]}")));
	Store.Activate(WritableScope(), GidA);
	TestTrue(TEXT("the unmoved Radar follows the new default"), AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.7, 0.2)));
	TestTrue(TEXT("the moved Map keeps the character's placement"),
		AnchorOf(Store, TEXT("Map")).Equals(FVector2D(0.25, 0.75)));
	Store.Deactivate();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileResetRevertTest,
	"Mattekar.UI.LayoutProfile.ResetVersusRevert",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileResetRevertTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	WriteText(DefaultFile(Root.Path), Doc(TEXT("\"Radar\":{\"anchor\":[0.9,0.1]}")));
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(WritableScope(), GidA);
	Store.SetPanelPlacement(TEXT("Map"), FVector2D(0.3, 0.3), nullptr, 0.0);
	FString Error;
	const int32 Before = Store.GetGeneration();
	TestTrue(TEXT("reset succeeds"), Store.ResetToGameDefault(Error));
	TestTrue(TEXT("reset bumps the generation"), Store.GetGeneration() > Before);
	TestNull(TEXT("after a reset the account default no longer applies"), Store.Find(TEXT("Radar")));
	TestNull(TEXT("and the moved panel is at its game default"), Store.Find(TEXT("Map")));
	FAcLayoutDocument Written;
	TestTrue(TEXT("the reset is written at once"), ParseFile(CharacterFile(Root.Path, GidA), Written));
	TestTrue(TEXT("as an empty profile that does not inherit"), !Written.bInherits && Written.Panels.IsEmpty());
	TestFalse(TEXT("a pending drag write is dropped"), Store.HasPendingWrite());

	const int32 AfterReset = Store.GetGeneration();
	TestTrue(TEXT("revert succeeds"), Store.RevertToAccountDefault(Error));
	TestTrue(TEXT("revert bumps the generation"), Store.GetGeneration() > AfterReset);
	TestFalse(TEXT("revert deletes the character file"), FPaths::FileExists(CharacterFile(Root.Path, GidA)));
	TestFalse(TEXT("and its .lkg"), FPaths::FileExists(CharacterFile(Root.Path, GidA) + TEXT(".lkg")));
	TestTrue(TEXT("the character follows the account default again"),
		AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.9, 0.1)));
	Store.Deactivate();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileCopyPromoteTest,
	"Mattekar.UI.LayoutProfile.CopyAndPromote",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileCopyPromoteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	WriteText(DefaultFile(Root.Path), TEXT(R"({"schema":"mattekar.ui.layout","version":1,"note":{"by":"a mod"},)")
		TEXT(R"("panels":{"Vitals":{"anchor":[0.1,0.1]},"Map":{"anchor":[0.5,0.5]}}})"));
	WriteText(CharacterFile(Root.Path, GidA), Doc(TEXT("\"Radar\":{\"anchor\":[0.2,0.8]}")));
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(WritableScope(), GidB);
	FString Error;
	TestFalse(TEXT("copying a character with no profile fails"), Store.CopyFromCharacter(GidC, Error));
	TestTrue(TEXT("copy from A succeeds"), Store.CopyFromCharacter(GidA, Error));
	TestTrue(TEXT("B now has A's Radar"), AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.2, 0.8)));
	FAcLayoutDocument Copied;
	TestTrue(TEXT("B's file is written"), ParseFile(CharacterFile(Root.Path, GidB), Copied));
	TestTrue(TEXT("with A's entry"), Copied.Panels.Contains(TEXT("Radar")));

	Store.SetPanelPlacement(TEXT("Map"), FVector2D(0.4, 0.6), nullptr, 0.0);
	TestTrue(TEXT("save as account default succeeds"), Store.SaveAsAccountDefault(Error));
	FAcLayoutDocument Promoted;
	TestTrue(TEXT("the account default is written"), ParseFile(DefaultFile(Root.Path), Promoted));
	TestTrue(TEXT("it holds B's own Radar"), Promoted.Panels.Contains(TEXT("Radar")));
	TestTrue(TEXT("B's moved Map"), Promoted.Panels.FindChecked(TEXT("Map")).Anchor.Equals(FVector2D(0.4, 0.6)));
	TestTrue(TEXT("and the Vitals B was following"), Promoted.Panels.Contains(TEXT("Vitals")));
	TestTrue(TEXT("the default's unknown top-level field is kept"), Promoted.Extra->HasField(TEXT("note")));

	Store.Activate(WritableScope(), GidC);
	TestTrue(TEXT("a character with no file now gets the promoted layout"),
		AnchorOf(Store, TEXT("Map")).Equals(FVector2D(0.4, 0.6)));
	Store.Activate(WritableScope(), GidA);
	TestTrue(TEXT("A keeps its own Radar"), AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.2, 0.8)));
	Store.Deactivate();

	// Every character follows the account default: a newer build's default is not downgraded.
	const FString Newer = TEXT(R"({"schema":"mattekar.ui.layout","version":2,"panels":{"Map":{"anchor":[0.5,0.5]}}})");
	WriteText(DefaultFile(Root.Path), Newer);
	Store.Activate(WritableScope(), GidA);
	TestFalse(TEXT("save as default is refused over a newer-version default"), Store.SaveAsAccountDefault(Error));
	TestFalse(TEXT("with a reason"), Error.IsEmpty());
	TestEqual(TEXT("the newer default is untouched"), ReadText(DefaultFile(Root.Path)), Newer);
	Store.Deactivate();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileRecoveryTest,
	"Mattekar.UI.LayoutProfile.LkgRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileRecoveryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(WritableScope(), GidA);
	Store.SetPanelPlacement(TEXT("Radar"), FVector2D(0.33, 0.66), nullptr, 0.0);
	TestTrue(TEXT("the flush writes"), Store.Flush());
	Store.Deactivate();
	const FString Path = CharacterFile(Root.Path, GidA);
	TestTrue(TEXT("the store writes a .lkg companion"), FPaths::FileExists(Path + TEXT(".lkg")));

	WriteText(Path, TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"panels\":{\"Radar\":{\"anchor\":[NaN"));
	Store.Activate(WritableScope(), GidA);
	TestTrue(TEXT("a corrupt file is recovered from its .lkg"),
		AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.33, 0.66)));
	Store.Deactivate();

	WriteText(Path + TEXT(".lkg"), TEXT("garbage"));
	Store.Activate(WritableScope(), GidA);
	TestNull(TEXT("with both files corrupt the character starts from the account default"),
		Store.Find(TEXT("Radar")));
	Store.Deactivate();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileReadOnlyScopeTest,
	"Mattekar.UI.LayoutProfile.ReadOnlyScopeUsesSeed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileReadOnlyScopeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	WriteText(FAcLayoutProfileStore::SeedPath(Root.Path), Doc(TEXT("\"Radar\":{\"anchor\":[0.8,0.2]}")));
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(ReadOnlyScope(), GidA);
	TestTrue(TEXT("a read-only scope is active"), Store.IsActive());
	TestFalse(TEXT("but not writable"), Store.IsWritable());
	TestTrue(TEXT("the seed is its account default"), AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.8, 0.2)));
	Store.SetPanelPlacement(TEXT("Map"), FVector2D(0.4, 0.4), nullptr, 0.0);
	TestTrue(TEXT("a move applies in memory"), AnchorOf(Store, TEXT("Map")).Equals(FVector2D(0.4, 0.4)));
	Store.Tick(10.0);
	Store.Flush();
	FString Error;
	Store.SaveAsAccountDefault(Error);
	Store.ResetToGameDefault(Error);
	Store.Deactivate();
	const TArray<FString> Files = FilesUnder(Root.Path);
	TestEqual(TEXT("nothing but the seed exists"), Files.Num(), 1);
	TestTrue(TEXT("the seed is that file"), Files.Num() == 1 && Files[0].EndsWith(TEXT("legacy_hud_layout.json")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileSeedingTest,
	"Mattekar.UI.LayoutProfile.SeedOncePerAccount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileSeedingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	WriteText(FAcLayoutProfileStore::SeedPath(Root.Path),
		Doc(TEXT("\"Radar\":{\"anchor\":[0.8,0.2]},\"Map\":{\"anchor\":[0.45,0.55]}")));
	// A character file written before the account was seeded: its unmoved panels inherit.
	WriteText(CharacterFile(Root.Path, GidA), Doc(TEXT("\"Radar\":{\"anchor\":[0.1,0.9]}")));
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(WritableScope(), GidA);
	TestTrue(TEXT("the first activation writes default.json from the seed"), FPaths::FileExists(DefaultFile(Root.Path)));
	TestTrue(TEXT("and the marker"), FPaths::FileExists(Store.GetSeedMarkerPath()));
	TestTrue(TEXT("the character's own entry wins"), AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.1, 0.9)));
	TestTrue(TEXT("its unmoved panel inherits the seeded default"),
		AnchorOf(Store, TEXT("Map")).Equals(FVector2D(0.45, 0.55)));
	Store.Deactivate();

	IFileManager::Get().Delete(*DefaultFile(Root.Path));
	IFileManager::Get().Delete(*(DefaultFile(Root.Path) + TEXT(".lkg")));
	Store.Activate(WritableScope(), GidB);
	TestFalse(TEXT("with the marker present a deleted default is not seeded again"),
		FPaths::FileExists(DefaultFile(Root.Path)));
	TestNull(TEXT("so a new character follows nothing"), Store.Find(TEXT("Map")));
	Store.Deactivate();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileGidSwitchTest,
	"Mattekar.UI.LayoutProfile.GidSwitchFlushesToOldFile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileGidSwitchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(WritableScope(), GidA);
	const int32 GenerationA = Store.GetGeneration();
	Store.SetPanelPlacement(TEXT("Radar"), FVector2D(0.15, 0.25), nullptr, 100.0);
	TestFalse(TEXT("the debounced change is not yet on disk"), FPaths::FileExists(CharacterFile(Root.Path, GidA)));
	Store.Activate(WritableScope(), GidB);
	TestTrue(TEXT("the switch bumps the generation"), Store.GetGeneration() > GenerationA);
	FAcLayoutDocument OldFile;
	TestTrue(TEXT("the switch flushed A's change to A's file"), ParseFile(CharacterFile(Root.Path, GidA), OldFile));
	TestTrue(TEXT("with A's move"), OldFile.Panels.Contains(TEXT("Radar")));
	TestFalse(TEXT("nothing was written for B"), FPaths::FileExists(CharacterFile(Root.Path, GidB)));
	TestNull(TEXT("B does not see A's move"), Store.Find(TEXT("Radar")));
	Store.Deactivate();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileMigrationTest,
	"Mattekar.UI.LayoutProfile.MigrationRunsOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileMigrationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	const FString SeedPath = FAcLayoutProfileStore::SeedPath(Root.Path);
	const TCHAR* Section = AcLayoutProfileMigration::HudLayoutSection;
	FConfigFile Config;
	Config.SetString(Section, TEXT("V2.Radar.Anchor"), TEXT("X=0.910 Y=0.120"));
	Config.SetString(Section, TEXT("V2.Map.Anchor"), TEXT("X=0.500 Y=0.450"));
	Config.SetString(Section, TEXT("V2.Map.Size"), TEXT("X=900.000 Y=640.000"));
	Config.SetString(Section, TEXT("V2.Chat.Combat.Detached"), TEXT("True"));
	Config.SetString(Section, TEXT("Vitals.Position"), TEXT("X=0.100 Y=0.100"));
	Config.SetString(Section, TEXT("V2.Journal.Anchor"), TEXT("garbage"));
	Config.SetString(TEXT("Mattekar.CharacterSheet"), TEXT("LastTab"), TEXT("2"));

	FString Log;
	TestTrue(TEXT("the first run changes the config"), AcLayoutProfileMigration::MigrateUserConfig(Config, SeedPath, Log));
	TestNull(TEXT("the section is gone"), Config.FindSection(Section));
	TestNotNull(TEXT("other sections are untouched"), Config.FindSection(TEXT("Mattekar.CharacterSheet")));
	TestTrue(TEXT("the V1 key drop is logged"), Log.Contains(TEXT(".Position")));
	FAcLayoutDocument Seed;
	if (!TestTrue(TEXT("the seed is a valid v1 profile"), ParseFile(SeedPath, Seed)))
	{
		return false;
	}
	TestEqual(TEXT("three panels are seeded"), Seed.Panels.Num(), 3);
	TestTrue(TEXT("Radar's anchor"), Seed.Panels.FindChecked(TEXT("Radar")).Anchor.Equals(FVector2D(0.91, 0.12), 1e-4));
	const FAcLayoutEntry& Map = Seed.Panels.FindChecked(TEXT("Map"));
	TestTrue(TEXT("Map's anchor and size"), Map.Anchor.Equals(FVector2D(0.5, 0.45), 1e-4) &&
		Map.bHasSize && Map.Size.Equals(FVector2D(900.0, 640.0)));
	TestTrue(TEXT("Chat.Combat is detached"), Seed.Panels.FindChecked(TEXT("Chat.Combat")).bDetached);
	TestFalse(TEXT("the V1 position is not migrated"), Seed.Panels.Contains(TEXT("Vitals")));
	TestFalse(TEXT("an unreadable anchor is not migrated"), Seed.Panels.Contains(TEXT("Journal")));
	const FString FirstSeed = ReadText(SeedPath);

	// The section comes back (an older build ran): the rerun only empties it.
	Config.SetString(Section, TEXT("V2.Radar.Anchor"), TEXT("X=0.200 Y=0.200"));
	TestTrue(TEXT("the second run changes the config"), AcLayoutProfileMigration::MigrateUserConfig(Config, SeedPath, Log));
	TestNull(TEXT("the section is emptied again"), Config.FindSection(Section));
	TestEqual(TEXT("the seed is not rewritten"), ReadText(SeedPath), FirstSeed);
	TestFalse(TEXT("with no section there is nothing to do"),
		AcLayoutProfileMigration::MigrateUserConfig(Config, SeedPath, Log));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileWriterCapsTest,
	"Mattekar.UI.LayoutProfile.WriterWithinReaderCaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileWriterCapsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcLayoutDocument Crowded;
	TSet<FString> Presented;
	for (int32 Index = 0; Index < 300; ++Index)
	{
		const FString Id = FString::Printf(TEXT("Mod.Panel%03d"), Index);
		FAcLayoutEntry Entry;
		Entry.bHasAnchor = true;
		Entry.Anchor = FVector2D(0.5, 0.5);
		Crowded.Panels.Add(Id, MoveTemp(Entry));
		if (Index < 10)
		{
			Presented.Add(Id);
		}
	}
	FAcLayoutEntry Radar;
	Radar.bHasAnchor = true;
	Crowded.Panels.Add(TEXT("Radar"), MoveTemp(Radar));
	TArray<uint8> Bytes;
	FString Error;
	TestTrue(TEXT("an over-cap document is written after dropping unknown ids"),
		AcLayoutProfileFormat::Serialize(Crowded, Presented, Bytes, Error));
	FAcLayoutDocument Read;
	TestTrue(TEXT("the reader accepts what the writer wrote"), AcLayoutProfileFormat::Parse(Bytes, Read, Error));
	TestTrue(TEXT("within the panel cap"), Read.Panels.Num() <= AcLayoutProfileFormat::MaxPanels);
	TestTrue(TEXT("a registered id is kept"), Read.Panels.Contains(TEXT("Radar")));
	TestTrue(TEXT("a presented id is kept"), Read.Panels.Contains(TEXT("Mod.Panel009")));
	TestFalse(TEXT("an unknown, unpresented id is dropped"), Read.Panels.Contains(TEXT("Mod.Panel299")));

	// Nothing droppable is left over the cap: the writer refuses rather than emit a bad file.
	for (int32 Index = 0; Index < 300; ++Index)
	{
		Presented.Add(FString::Printf(TEXT("Mod.Panel%03d"), Index));
	}
	TestFalse(TEXT("an over-cap document of kept ids is refused"),
		AcLayoutProfileFormat::Serialize(Crowded, Presented, Bytes, Error));
	TestTrue(TEXT("and produces no bytes"), Bytes.IsEmpty());

	FAcLayoutDocument Heavy;
	FAcLayoutEntry Noted;
	Noted.Extra->SetStringField(TEXT("note"), FString::ChrN(AcLayoutProfileFormat::MaxBytes, TEXT('x')));
	Heavy.Panels.Add(TEXT("Radar"), MoveTemp(Noted));
	TestFalse(TEXT("a registered panel over the byte cap is refused"),
		AcLayoutProfileFormat::Serialize(Heavy, TSet<FString>(), Bytes, Error));

	// Sizes are written with two decimals: a tiny size must not round to a rejected 0.
	FAcLayoutDocument Tiny;
	FAcLayoutEntry Small;
	Small.bHasSize = true;
	Small.Size = FVector2D(0.001, 0.004);
	Tiny.Panels.Add(TEXT("Map"), MoveTemp(Small));
	TestTrue(TEXT("a tiny size serializes"), AcLayoutProfileFormat::Serialize(Tiny, TSet<FString>(), Bytes, Error));
	TestTrue(TEXT("and the reader accepts it"), AcLayoutProfileFormat::Parse(Bytes, Read, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileRegistryKeysTest,
	"Mattekar.UI.LayoutProfile.RegistryIdsAreValidKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileRegistryKeysTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	for (const FAcUiPanelDescriptor& Descriptor : AcUiPanels::GetDescriptors())
	{
		if (Descriptor.Tier == EAcUiTier::Shell)
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("%s is a valid profile key"), *Descriptor.Id.ToString()),
			AcLayoutProfileFormat::IsValidPanelKey(Descriptor.Id.ToString()));
	}
	return true;
}

// An account activated before the seed exists (a fresh install, or a migration that could not
// write the seed yet) is not marked: a seed written by a later launch still reaches it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileLateSeedTest,
	"Mattekar.UI.LayoutProfile.SeedWrittenLaterStillApplies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileLateSeedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(WritableScope(), GidA);
	TestFalse(TEXT("with no seed there is no default"), FPaths::FileExists(DefaultFile(Root.Path)));
	TestFalse(TEXT("and no marker"), FPaths::FileExists(Store.GetSeedMarkerPath()));
	Store.Deactivate();

	WriteText(FAcLayoutProfileStore::SeedPath(Root.Path), Doc(TEXT("\"Radar\":{\"anchor\":[0.8,0.2]}")));
	Store.Activate(WritableScope(), GidA);
	TestTrue(TEXT("the next activation seeds default.json"), FPaths::FileExists(DefaultFile(Root.Path)));
	TestTrue(TEXT("and writes the marker"), FPaths::FileExists(Store.GetSeedMarkerPath()));
	TestTrue(TEXT("the character follows the seeded default"), AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.8, 0.2)));
	Store.Deactivate();
	return true;
}

// A debounced write that fails (something holds the file) is retried, not dropped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileWriteRetryTest,
	"Mattekar.UI.LayoutProfile.FailedWriteIsRetried",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileWriteRetryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(WritableScope(), GidA);
	const FString Path = CharacterFile(Root.Path, GidA);
	// A directory in the file's place makes the atomic rename fail, as a held file would.
	IFileManager::Get().MakeDirectory(*Path, true);
	Store.SetPanelPlacement(TEXT("Radar"), FVector2D(0.15, 0.25), nullptr, 0.0);
	Store.Tick(1.0);
	TestTrue(TEXT("a failed write stays pending"), Store.HasPendingWrite());
	IFileManager::Get().DeleteDirectory(*Path, false, true);
	Store.Tick(1.5);
	TestFalse(TEXT("the retry waits for its backoff"), FPaths::FileExists(Path));
	Store.Tick(2.0);
	FAcLayoutDocument Written;
	TestTrue(TEXT("the retry writes the move"), ParseFile(Path, Written) && Written.Panels.Contains(TEXT("Radar")));
	TestFalse(TEXT("and nothing is pending"), Store.HasPendingWrite());

	IFileManager::Get().Delete(*Path);
	IFileManager::Get().MakeDirectory(*Path, true);
	Store.SetPanelPlacement(TEXT("Map"), FVector2D(0.5, 0.5), nullptr, 10.0);
	for (int32 Attempt = 1; Attempt <= FAcLayoutProfileStore::MaxWriteRetries + 1; ++Attempt)
	{
		Store.Tick(10.0 + 100.0 * Attempt);
	}
	TestFalse(TEXT("a write that keeps failing is given up after the retry cap"), Store.HasPendingWrite());
	IFileManager::Get().DeleteDirectory(*Path, false, true);
	Store.Deactivate();
	return true;
}

// The window manager flushes a pending move on every way out of a profile: leaving the world,
// bridge loss and shutdown (the GID switch is GidSwitchFlushesToOldFile).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileWindowManagerFlushTest,
	"Mattekar.UI.LayoutProfile.WindowManagerFlushesOnExit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileWindowManagerFlushTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	const TCHAR* const ScopeVariable = TEXT("MATTEKAR_ACCOUNT_SCOPE");
	const FString PreviousScope = FPlatformMisc::GetEnvironmentVariable(ScopeVariable);
	FPlatformMisc::SetEnvironmentVar(ScopeVariable, *WritableScope().Token);
	ON_SCOPE_EXIT
	{
		FPlatformMisc::SetEnvironmentVar(ScopeVariable, *PreviousScope);
	};
	FAcFrameContextV2 InWorld;
	InWorld.bInWorld = true;
	InWorld.PlayerGuid = GidA;
	const FAcFrameContextV2 OutOfWorld;
	const FString Path = CharacterFile(Root.Path, GidA);
	for (const TCHAR* Exit : {TEXT("leaving the world"), TEXT("bridge loss"), TEXT("shutdown")})
	{
		IFileManager::Get().Delete(*Path);
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
		WindowManager->TickDomain(InWorld, 0.0f);
		if (!TestTrue(FString::Printf(TEXT("%s: the in-world frame activates A"), Exit),
			WindowManager->GetLayoutProfiles().IsActive() && WindowManager->GetLayoutProfiles().IsWritable()))
		{
			return false;
		}
		WindowManager->RecordPanelPlacement(TEXT("Radar"), FVector2D(0.4, 0.6), nullptr);
		TestFalse(FString::Printf(TEXT("%s: the move waits for its debounce"), Exit), FPaths::FileExists(Path));
		if (FCString::Strcmp(Exit, TEXT("leaving the world")) == 0)
		{
			WindowManager->TickDomain(OutOfWorld, 0.0f);
		}
		else if (FCString::Strcmp(Exit, TEXT("bridge loss")) == 0)
		{
			WindowManager->OnBridgeLost();
			TestFalse(TEXT("bridge loss deactivates the profile"), WindowManager->GetLayoutProfiles().IsActive());
		}
		else
		{
			WindowManager->Deinitialize();
		}
		FAcLayoutDocument Written;
		TestTrue(FString::Printf(TEXT("%s writes A's move to A's file"), Exit),
			ParseFile(Path, Written) && Written.Panels.Contains(TEXT("Radar")));
		WindowManager->GetLayoutProfiles().Deactivate();
	}

	// A profile action pushes, and tells its listeners (Chat) in the same call.
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	int32 Pushes = 0;
	WindowManager->OnLayoutProfilePushed().AddLambda([&Pushes]() { ++Pushes; });
	WindowManager->TickDomain(InWorld, 0.0f);
	TestEqual(TEXT("activation announces its push"), Pushes, 1);
	FString Message;
	TestTrue(TEXT("reset runs in the world"),
		WindowManager->RunLayoutProfileAction(EAcLayoutProfileAction::ResetToGameDefault, 0u, Message));
	TestEqual(TEXT("and announces its push synchronously"), Pushes, 2);
	WindowManager->OnBridgeLost();
	return true;
}

// The generation push reaches a presented panel that is closed: a window closed across a
// character switch opens at the new character's placement, never the old one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfilePushTest,
	"Mattekar.UI.LayoutProfile.PushAppliesToCollapsedPanel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfilePushTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	WriteText(CharacterFile(Root.Path, GidA), Doc(TEXT("\"Vendor\":{\"anchor\":[0.2,0.3],\"size\":[700,540]}")));
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	UAcVendorWidget* Vendor = CreateWidget<UAcVendorWidget>(Viewport.World, UAcVendorWidget::StaticClass());
	if (!TestNotNull(TEXT("the vendor window is created"), Vendor) ||
		!TestTrue(TEXT("it is presented"), WindowManager->Present(Vendor)))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		WindowManager->GetLayoutProfiles().Deactivate();
		Vendor->RemoveFromParent();
	};
	TestFalse(TEXT("an unbound vendor window is collapsed"), Vendor->IsVisible());
	const USizeBox* Frame = Cast<USizeBox>(Vendor->WidgetTree->FindWidget(TEXT("VendorFrame")));
	if (!TestNotNull(TEXT("the vendor frame exists"), Frame))
	{
		return false;
	}
	const FVector2D Authored(Frame->GetWidthOverride(), Frame->GetHeightOverride());

	WindowManager->ActivateLayoutProfile(WritableScope(), GidA);
	FAcHudPanelLayoutFacts Facts = Vendor->MeasureLayoutFacts();
	TestTrue(TEXT("the closed window took the profile anchor"), Facts.bHasSavedAnchor &&
		Facts.SavedAnchor.Equals(FVector2D(0.2, 0.3), 1e-4));
	TestTrue(TEXT("and its size"), FVector2D(Frame->GetWidthOverride(), Frame->GetHeightOverride())
		.Equals(FVector2D(700.0, 540.0)));

	WindowManager->ActivateLayoutProfile(WritableScope(), GidB);
	Facts = Vendor->MeasureLayoutFacts();
	TestFalse(TEXT("switching to a character without an entry drops the anchor"), Facts.bHasSavedAnchor);
	TestTrue(TEXT("and restores the authored size"), FVector2D(Frame->GetWidthOverride(), Frame->GetHeightOverride())
		.Equals(Authored));
	return true;
}

// ADR 0046 tooling (ac_ui profile op=readonly): with the session read-only scope on, a reset, a
// move, a new account default and a revert apply in memory and write or delete no file. Off again,
// the files are read again, so nothing the scope changed is written later, and writes resume. The
// window manager's shutdown (the end of play) ends the scope.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileSessionReadOnlyTest,
	"Mattekar.UI.LayoutProfile.SessionReadOnlyWritesNothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileSessionReadOnlyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	WriteText(CharacterFile(Root.Path, GidA), Doc(TEXT("\"Radar\":{\"anchor\":[0.2,0.8]}")));
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(WritableScope(), GidA);
	Store.SetPanelPlacement(TEXT("Map"), FVector2D(0.5, 0.5), nullptr, 0.0);
	TestTrue(TEXT("the player's move waits for its debounce"), Store.HasPendingWrite());
	Store.SetSessionReadOnly(true);
	FAcLayoutDocument Written;
	TestTrue(TEXT("turning the scope on writes the player's waiting move first"), !Store.HasPendingWrite() &&
		ParseFile(CharacterFile(Root.Path, GidA), Written) && Written.Panels.Contains(TEXT("Map")));
	TestFalse(TEXT("then the store is not writable"), Store.IsWritable());
	const FString Saved = ReadText(CharacterFile(Root.Path, GidA));
	const TArray<FString> SavedFiles = FilesUnder(Root.Path);

	FString Error;
	const int32 BeforeReset = Store.GetGeneration();
	TestTrue(TEXT("a reset succeeds"), Store.ResetToGameDefault(Error));
	TestTrue(TEXT("and applies in memory"), Store.GetGeneration() > BeforeReset && Store.Find(TEXT("Radar")) == nullptr);
	Store.SetPanelPlacement(TEXT("Radar"), FVector2D(0.4, 0.4), nullptr, 0.0);
	TestTrue(TEXT("a move applies in memory"), AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.4, 0.4)));
	TestFalse(TEXT("but queues no write"), Store.HasPendingWrite());
	Store.Tick(100.0);
	Store.Flush();
	TestTrue(TEXT("save as account default succeeds"), Store.SaveAsAccountDefault(Error));
	TestTrue(TEXT("and so does revert"), Store.RevertToAccountDefault(Error));
	TestEqual(TEXT("the character file is untouched"), ReadText(CharacterFile(Root.Path, GidA)), Saved);
	TestFalse(TEXT("no account default is written"), FPaths::FileExists(DefaultFile(Root.Path)));
	TestEqual(TEXT("no file is added or removed"), FilesUnder(Root.Path).Num(), SavedFiles.Num());

	const int32 BeforeOff = Store.GetGeneration();
	Store.SetSessionReadOnly(false);
	TestTrue(TEXT("off again, the store is writable"), Store.IsWritable());
	TestTrue(TEXT("its generation moves, so the panels follow the files"), Store.GetGeneration() > BeforeOff);
	TestTrue(TEXT("and it holds the files' layout, not the scope's"),
		AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.2, 0.8)) && AnchorOf(Store, TEXT("Map")).Equals(FVector2D(0.5, 0.5)));
	Store.SetPanelPlacement(TEXT("Vitals"), FVector2D(0.1, 0.1), nullptr, 0.0);
	TestTrue(TEXT("writes resume"), Store.HasPendingWrite() && Store.Flush());
	FAcLayoutDocument Resumed;
	TestTrue(TEXT("with the new move on the player's layout, and nothing of the scope's"),
		ParseFile(CharacterFile(Root.Path, GidA), Resumed) && Resumed.bInherits && Resumed.Panels.Contains(TEXT("Vitals")) &&
		Resumed.Panels.FindChecked(TEXT("Radar")).Anchor.Equals(FVector2D(0.2, 0.8)));
	Store.Deactivate();

	// The player's waiting change that cannot be written yet (a held file) keeps its retry: the
	// scope is refused rather than dropping it, and is taken once the change is written.
	FAcLayoutProfileStore Held;
	Held.SetRoot(Root.Path);
	Held.Activate(WritableScope(), GidA);
	const FString HeldPath = CharacterFile(Root.Path, GidA);
	IFileManager::Get().Delete(*HeldPath);
	IFileManager::Get().MakeDirectory(*HeldPath, true);
	Held.SetPanelPlacement(TEXT("Map"), FVector2D(0.3, 0.3), nullptr, 0.0);
	TestFalse(TEXT("read-only is refused while the player's change cannot be written"), Held.SetSessionReadOnly(true));
	TestTrue(TEXT("the store stays writable"), Held.IsWritable() && !Held.IsSessionReadOnly());
	TestTrue(TEXT("and the change stays queued for its retry"), Held.HasPendingWrite());
	IFileManager::Get().DeleteDirectory(*HeldPath, false, true);
	TestTrue(TEXT("once the file is free, read-only is taken"), Held.SetSessionReadOnly(true));
	FAcLayoutDocument Kept;
	TestTrue(TEXT("after writing the player's change"), !Held.HasPendingWrite() &&
		ParseFile(HeldPath, Kept) && Kept.Panels.Contains(TEXT("Map")));
	Held.SetSessionReadOnly(false);
	Held.Deactivate();

	// Ending the scope only reads: with a legacy seed and no account default yet, it seeds nothing.
	{
		FLayoutTestRoot SeedRoot;
		WriteText(FAcLayoutProfileStore::SeedPath(SeedRoot.Path), Doc(TEXT("\"Radar\":{\"anchor\":[0.8,0.2]}")));
		FAcLayoutProfileStore Seeded;
		Seeded.SetRoot(SeedRoot.Path);
		TestTrue(TEXT("the scope is taken before activation"), Seeded.SetSessionReadOnly(true));
		Seeded.Activate(WritableScope(), GidA);
		TestFalse(TEXT("a read-only activation seeds nothing"), FPaths::FileExists(DefaultFile(SeedRoot.Path)));
		Seeded.SetSessionReadOnly(false);
		TestFalse(TEXT("and ending the scope seeds nothing either"), FPaths::FileExists(DefaultFile(SeedRoot.Path)) ||
			FPaths::FileExists(Seeded.GetSeedMarkerPath()));
		Seeded.Deactivate();
	}

#if !UE_BUILD_SHIPPING
	// Armed before play: the first activation takes the scope, consumes the arm, and seeds and
	// writes nothing; the next session's activation is writable again.
	{
		FLayoutTestRoot ArmRoot;
		WriteText(FAcLayoutProfileStore::SeedPath(ArmRoot.Path), Doc(TEXT("\"Radar\":{\"anchor\":[0.8,0.2]}")));
		IConsoleVariable* Arm = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.LayoutProfileReadOnly"));
		if (TestNotNull(TEXT("the tooling arm exists"), Arm))
		{
			const EConsoleVariableFlags SetBy = static_cast<EConsoleVariableFlags>(Arm->GetFlags() & ECVF_SetByMask);
			Arm->Set(1, SetBy);
			UAcUiWindowManager* Armed = NewObject<UAcUiWindowManager>();
			Armed->GetLayoutProfiles().SetRoot(ArmRoot.Path);
			Armed->ActivateLayoutProfile(WritableScope(), GidA);
			TestTrue(TEXT("the armed activation is read-only"), Armed->GetLayoutProfiles().IsSessionReadOnly());
			TestEqual(TEXT("and consumed the arm"), Arm->GetInt(), 0);
			FString ArmMessage;
			Armed->RunLayoutProfileAction(EAcLayoutProfileAction::ResetToGameDefault, 0u, ArmMessage);
			TestTrue(TEXT("nothing was seeded or written"), FilesUnder(ArmRoot.Path).Num() == 1);
			Armed->Deinitialize();
			UAcUiWindowManager* Next = NewObject<UAcUiWindowManager>();
			Next->GetLayoutProfiles().SetRoot(ArmRoot.Path);
			Next->ActivateLayoutProfile(WritableScope(), GidA);
			TestFalse(TEXT("the next session is writable"), Next->GetLayoutProfiles().IsSessionReadOnly());
			Next->Deinitialize();
			Arm->Set(0, SetBy);
		}
	}
#endif

	// Through the window manager, as ac_ui profile runs it; the end of play ends the scope.
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	WindowManager->ActivateLayoutProfile(WritableScope(), GidB);
	WindowManager->SetLayoutSessionReadOnly(true);
	FString Message;
	TestTrue(TEXT("a profile reset runs under the scope"),
		WindowManager->RunLayoutProfileAction(EAcLayoutProfileAction::ResetToGameDefault, 0u, Message));
	TestFalse(TEXT("and writes no file for the character"), FPaths::FileExists(CharacterFile(Root.Path, GidB)));
	WindowManager->Deinitialize();
	TestFalse(TEXT("the end of play ends the scope"), WindowManager->GetLayoutProfiles().IsSessionReadOnly());
	return true;
}

// ADR 0046 P3: a chat tab edit copies the Chat entry it follows (its anchor kept), a removed tab's
// entry leaves the character file only, the resolution actions carry the tabs, and tooling records
// nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileChatTabsCopyOnWriteTest,
	"Mattekar.UI.LayoutProfile.ChatTabsCopyOnWrite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileChatTabsCopyOnWriteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FLayoutTestRoot Root;
	WriteText(DefaultFile(Root.Path), Doc(TEXT(R"("Chat":{"anchor":[0.14,0.86],"glow":"amber"},)")
		TEXT(R"("Chat.t00000001":{"detached":true,"anchor":[0.3,0.7]})")));
	WriteText(CharacterFile(Root.Path, GidB), Doc(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":["chat"]},)")
		TEXT(R"({"id":"tAbCdEf01","name":"Tells","filters":["chat.tell"]}]})")));
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	FAcLayoutProfileStore& Store = WindowManager->GetLayoutProfiles();
	Store.SetRoot(Root.Path);
	WindowManager->ActivateLayoutProfile(WritableScope(), GidA);
	ON_SCOPE_EXIT { Store.Deactivate(); };

	TArray<FAcLayoutChatTab> Tabs;
	TestFalse(TEXT("a Chat entry with no tab list reads as the defaults"), WindowManager->GetChatTabs(Tabs));
	TestTrue(TEXT("an id the account default uses as Chat.<id> is taken, ignoring case"),
		Store.IsChatTabIdTaken(TEXT("T00000001")));
	TestFalse(TEXT("another is free"), Store.IsChatTabIdTaken(TEXT("t00000002")));

	FAcLayoutChatTab Main;
	Main.Id = TEXT("Main");
	Main.Name = TEXT("Chat");
	Main.Filters = {TEXT("chat")};
	FAcLayoutChatTab Tells;
	Tells.Id = TEXT("t00000002");
	Tells.Name = TEXT("Tells");
	Tells.Filters = {TEXT("chat.tell")};
	// Tooling records nothing: its edit lasts the session only.
	{
		const FAcUiToolingLayoutScope ToolingLayout;
		WindowManager->RecordChatTabs({Main, Tells});
		WindowManager->RecordPanelRemoved(TEXT("Chat.t00000001"));
	}
	TestFalse(TEXT("a tooling tab edit is not recorded"), WindowManager->GetChatTabs(Tabs));
	TestFalse(TEXT("and queues no write"), Store.HasPendingWrite());

	WindowManager->RecordChatTabs({Main, Tells});
	TestTrue(TEXT("the player's edit is recorded"), WindowManager->GetChatTabs(Tabs) && Tabs.Num() == 2 &&
		Tabs[1].Id == TEXT("t00000002") && Tabs[1].Filters == TArray<FString>{TEXT("chat.tell")});
	TestTrue(TEXT("the new id is now taken"), Store.IsChatTabIdTaken(TEXT("t00000002")));
	TestTrue(TEXT("and queues a write"), Store.HasPendingWrite());
	TestTrue(TEXT("its Chat entry is the character's"), Store.FindSource(TEXT("Chat")) == EAcLayoutSource::Character);
	TestFalse(TEXT("a repeated id is refused"), Store.SetChatTabs({Main, Main}, 0.0));
	TestFalse(TEXT("an empty list is refused"), Store.SetChatTabs({}, 0.0));
	Store.Flush();
	FAcLayoutDocument Written;
	TestTrue(TEXT("the character file is written"), ParseFile(CharacterFile(Root.Path, GidA), Written));
	const FAcLayoutEntry* Chat = Written.Panels.Find(TEXT("Chat"));
	TestTrue(TEXT("with the tabs, and the anchor and unknown field it followed"), Chat != nullptr &&
		Chat->bHasChatTabs && Chat->ChatTabs.Num() == 2 && Chat->bHasAnchor &&
		Chat->Anchor.Equals(FVector2D(0.14, 0.86), 1e-6) && Chat->Extra->HasField(TEXT("glow")));
	FAcLayoutDocument Default;
	ParseFile(DefaultFile(Root.Path), Default);
	TestFalse(TEXT("the account default is untouched"), Default.Panels.FindChecked(TEXT("Chat")).bHasChatTabs);

	// Removing a tab removes its entry from the character file; the account default's stays.
	WindowManager->RecordPanelPlacement(TEXT("Chat.t00000002"), FVector2D(0.5, 0.5), nullptr, true);
	TestTrue(TEXT("a detached tab's entry is the character's"), WindowManager->IsPanelDetached(TEXT("Chat.t00000002")));
	WindowManager->RecordChatTabs({Main});
	WindowManager->RecordPanelRemoved(TEXT("Chat.t00000002"));
	TestNull(TEXT("remove deletes the character's Chat.<id>"), Store.Find(TEXT("Chat.t00000002")));
	TestFalse(TEXT("removing an entry the character file lacks does nothing"),
		Store.RemovePanelEntry(TEXT("Chat.t00000001"), 0.0));
	TestNotNull(TEXT("the account default's entry still resolves"), Store.Find(TEXT("Chat.t00000001")));

	// Save as default carries the tabs; reset reads as the defaults; revert follows the account default.
	FString Error;
	TestTrue(TEXT("save as account default"), Store.SaveAsAccountDefault(Error));
	ParseFile(DefaultFile(Root.Path), Default);
	const FAcLayoutEntry* DefaultChat = Default.Panels.Find(TEXT("Chat"));
	TestTrue(TEXT("the account default now has the tab list"), DefaultChat != nullptr && DefaultChat->bHasChatTabs &&
		DefaultChat->ChatTabs.Num() == 1);
	TestTrue(TEXT("reset"), Store.ResetToGameDefault(Error));
	TestFalse(TEXT("after a reset the tabs are the defaults"), WindowManager->GetChatTabs(Tabs));
	TestTrue(TEXT("revert"), Store.RevertToAccountDefault(Error));
	TestTrue(TEXT("after a revert the account default's tabs apply"), WindowManager->GetChatTabs(Tabs) &&
		Tabs.Num() == 1);

	// Copy from another character brings its tabs.
	TestTrue(TEXT("copy from B"), Store.CopyFromCharacter(GidB, Error));
	TestTrue(TEXT("B's tabs are A's now"), WindowManager->GetChatTabs(Tabs) && Tabs.Num() == 2 &&
		Tabs[1].Id == TEXT("tAbCdEf01"));
	TestTrue(TEXT("and B's tab id is taken, ignoring case"), Store.IsChatTabIdTaken(TEXT("TABCDEF01")));
	return true;
}

// #2190 S1: the `EffectPins` entry's `pins` list, additive in v1 like Chat's tabs. It round-trips with its
// unknown fields, a malformed list rejects the file (to its .lkg), a pin edit copies the entry it follows,
// Edit HUD's Reset element keeps the pins while Reset to game default clears them, and tooling records nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileEffectPinsTest,
	"Mattekar.UI.LayoutProfile.EffectPins.RoundTripAndCopyOnWrite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileEffectPinsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Round trip: every pin field and unknown field kept; `pins` elsewhere is an unknown field.
	const FString Source = Doc(TEXT(R"("EffectPins":{"glow":"amber","pins":[)")
		TEXT(R"({"category":1,"spell":1330,"name":"Strength Self IV","icon":100676147,"flash":true},)")
		TEXT(R"({"category":0,"spell":1,"name":"","icon":0},{"spell":2,"category":0,"name":"Second"}]},)")
		TEXT(R"("Radar":{"pins":"not the pins entry"})"));
	FAcLayoutDocument First;
	FString Error;
	if (!TestTrue(TEXT("a pin list parses"), ParseText(Source, First, Error)))
	{
		AddError(Error);
		return false;
	}
	TArray<uint8> Bytes;
	TestTrue(TEXT("it serializes"), AcLayoutProfileFormat::Serialize(First, TSet<FString>(), Bytes, Error));
	FAcLayoutDocument Second;
	TestTrue(TEXT("the written file parses"), AcLayoutProfileFormat::Parse(Bytes, Second, Error));
	const FAcLayoutEntry* Pins = Second.Panels.Find(TEXT("EffectPins"));
	if (!TestTrue(TEXT("the pins survive, in order"), Pins != nullptr && Pins->bHasEffectPins &&
		Pins->EffectPins.Num() == 3 && Pins->EffectPins[2].SpellId == 2))
	{
		return false;
	}
	const FAcLayoutEffectPin& Strength = Pins->EffectPins[0];
	TestTrue(TEXT("a pin keeps its category, spell, name and icon"), Strength.Category == 1 &&
		Strength.SpellId == 1330 && Strength.Name == TEXT("Strength Self IV") && Strength.IconId == 100676147);
	TestTrue(TEXT("a pin's unknown field is kept"), Strength.Extra->HasField(TEXT("flash")));
	TestTrue(TEXT("a missing icon reads as 0"), Pins->EffectPins[2].Name == TEXT("Second") &&
		Pins->EffectPins[2].IconId == 0);
	TestTrue(TEXT("the entry's unknown field is kept, and pins is not one"), Pins->Extra->HasField(TEXT("glow")) &&
		!Pins->Extra->HasField(TEXT("pins")));
	const FAcLayoutEntry* Radar = Second.Panels.Find(TEXT("Radar"));
	TestTrue(TEXT("pins on another panel is an unknown field"), Radar != nullptr && !Radar->bHasEffectPins &&
		Radar->Extra->HasField(TEXT("pins")));
	const FAcLayoutEntry Copy = Pins->Clone();
	TestTrue(TEXT("a clone copies the pins, not their unknown fields' map"), Copy.EffectPins.Num() == 3 &&
		Copy.EffectPins[0].Extra != Strength.Extra && Copy.EffectPins[0].Extra->HasField(TEXT("flash")));
	FAcLayoutDocument Invalid = Second.Clone();
	Invalid.Panels.FindChecked(TEXT("EffectPins")).EffectPins[0].SpellId = 0;
	TArray<uint8> InvalidBytes;
	TestFalse(TEXT("the writer refuses a pin list the reader would reject"),
		AcLayoutProfileFormat::Serialize(Invalid, TSet<FString>(), InvalidBytes, Error));
	TestTrue(TEXT("and produces nothing"), InvalidBytes.IsEmpty());
	FAcLayoutDocument LowerCase;
	FAcLayoutEntry& LowerEntry = LowerCase.Panels.Add(TEXT("effectpins"));
	LowerEntry.bHasEffectPins = true;
	LowerEntry.EffectPins.AddDefaulted();
	TestFalse(TEXT("under a key that differs only in case too"),
		AcLayoutProfileFormat::Serialize(LowerCase, TSet<FString>(), InvalidBytes, Error));
	FAcLayoutDocument Empty;
	TestTrue(TEXT("an empty list is valid"), ParseText(Doc(TEXT(R"("EffectPins":{"pins":[]})")), Empty, Error) &&
		Empty.Panels.FindChecked(TEXT("EffectPins")).bHasEffectPins);

	// A malformed list rejects the file.
	const TPair<const TCHAR*, FString> Rejected[] = {
		{TEXT("pins that are not an array"), Doc(TEXT(R"("EffectPins":{"pins":{}})"))},
		{TEXT("a pin that is not an object"), Doc(TEXT(R"("EffectPins":{"pins":[1330]})"))},
		{TEXT("a pin with no spell"), Doc(TEXT(R"("EffectPins":{"pins":[{"category":1}]})"))},
		{TEXT("a pin with no category"), Doc(TEXT(R"("EffectPins":{"pins":[{"spell":1}]})"))},
		{TEXT("spell 0"), Doc(TEXT(R"("EffectPins":{"pins":[{"category":1,"spell":0}]})"))},
		{TEXT("spell 65536"), Doc(TEXT(R"("EffectPins":{"pins":[{"category":1,"spell":65536}]})"))},
		{TEXT("a fractional spell"), Doc(TEXT(R"("EffectPins":{"pins":[{"category":1,"spell":1.5}]})"))},
		{TEXT("a string spell"), Doc(TEXT(R"("EffectPins":{"pins":[{"category":1,"spell":"1"}]})"))},
		{TEXT("a negative category"), Doc(TEXT(R"("EffectPins":{"pins":[{"category":-1,"spell":1}]})"))},
		{TEXT("a negative icon"), Doc(TEXT(R"("EffectPins":{"pins":[{"category":1,"spell":1,"icon":-1}]})"))},
		{TEXT("a numeric name"), Doc(TEXT(R"("EffectPins":{"pins":[{"category":1,"spell":1,"name":7}]})"))},
		{TEXT("a 65-character name"), Doc(FString::Printf(TEXT(R"("EffectPins":{"pins":[{"category":1,"spell":1,"name":"%s"}]})"),
			*FString::ChrN(65, TEXT('n'))))},
		{TEXT("a repeated category"), Doc(TEXT(R"("EffectPins":{"pins":[{"category":1,"spell":1},{"category":1,"spell":2}]})"))},
		{TEXT("a repeated spell with no category"), Doc(TEXT(R"("EffectPins":{"pins":[{"category":0,"spell":5},{"category":0,"spell":5}]})"))},
		{TEXT("nine pins"), Doc(TEXT(R"("EffectPins":{"pins":[{"category":1,"spell":1},{"category":2,"spell":1},)")
			TEXT(R"({"category":3,"spell":1},{"category":4,"spell":1},{"category":5,"spell":1},{"category":6,"spell":1},)")
			TEXT(R"({"category":7,"spell":1},{"category":8,"spell":1},{"category":9,"spell":1}]})"))},
	};
	for (const TPair<const TCHAR*, FString>& Case : Rejected)
	{
		FAcLayoutDocument Document;
		TestFalse(FString::Printf(TEXT("%s is rejected"), Case.Key), ParseText(Case.Value, Document, Error));
	}
	FAcLayoutDocument Keys;
	TestTrue(TEXT("a category pin and a spell pin with the same number are different pins"), ParseText(
		Doc(TEXT(R"("EffectPins":{"pins":[{"category":5,"spell":9},{"category":0,"spell":5}]})")), Keys, Error));

	FLayoutTestRoot Root;
	// A character file with a malformed list is rejected: the store reads its .lkg instead.
	WriteText(CharacterFile(Root.Path, GidB), Doc(TEXT(R"("EffectPins":{"pins":[{"category":1,"spell":0}]})")));
	WriteText(CharacterFile(Root.Path, GidB) + TEXT(".lkg"),
		Doc(TEXT(R"("EffectPins":{"pins":[{"category":7,"spell":77,"name":"Kept"}]})")));
	WriteText(DefaultFile(Root.Path), Doc(TEXT(R"("EffectPins":{"anchor":[0.5,0.2],"glow":"amber"})")));
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	FAcLayoutProfileStore& Store = WindowManager->GetLayoutProfiles();
	Store.SetRoot(Root.Path);
	WindowManager->ActivateLayoutProfile(WritableScope(), GidB);
	ON_SCOPE_EXIT { Store.Deactivate(); };
	TArray<FAcLayoutEffectPin> Read;
	TestTrue(TEXT("the malformed file is recovered from its .lkg"), WindowManager->GetEffectPins(Read) &&
		Read.Num() == 1 && Read[0].SpellId == 77 && Read[0].Name == TEXT("Kept"));

	// Copy-on-write from the account default.
	WindowManager->ActivateLayoutProfile(WritableScope(), GidA);
	TestFalse(TEXT("an entry with no pins reads as none pinned"), WindowManager->GetEffectPins(Read));
	FAcLayoutEffectPin Strength2;
	Strength2.Category = 1;
	Strength2.SpellId = 1330;
	Strength2.Name = TEXT("Strength Self IV");
	FAcLayoutEffectPin ByIdOnly;
	ByIdOnly.SpellId = 42;
	{
		const FAcUiToolingLayoutScope ToolingLayout;
		WindowManager->RecordEffectPins({Strength2});
	}
	TestFalse(TEXT("a tooling pin edit is not recorded"), WindowManager->GetEffectPins(Read));
	TestFalse(TEXT("and queues no write"), Store.HasPendingWrite());
	TestFalse(TEXT("a repeated key is refused"), Store.SetEffectPins({Strength2, Strength2}, 0.0));
	WindowManager->RecordEffectPins({Strength2, ByIdOnly});
	TestTrue(TEXT("the player's pins are recorded"), WindowManager->GetEffectPins(Read) && Read.Num() == 2 &&
		Read[0].Category == 1 && Read[1].SpellId == 42);
	TestTrue(TEXT("and queue a write"), Store.HasPendingWrite());
	Store.Flush();
	FAcLayoutDocument Written;
	TestTrue(TEXT("the character file is written"), ParseFile(CharacterFile(Root.Path, GidA), Written));
	const FAcLayoutEntry* WrittenPins = Written.Panels.Find(TEXT("EffectPins"));
	TestTrue(TEXT("with the pins, and the anchor and unknown field it followed"), WrittenPins != nullptr &&
		WrittenPins->bHasEffectPins && WrittenPins->EffectPins.Num() == 2 && WrittenPins->bHasAnchor &&
		WrittenPins->Extra->HasField(TEXT("glow")));
	FAcLayoutDocument Default;
	ParseFile(DefaultFile(Root.Path), Default);
	TestFalse(TEXT("the account default is untouched"), Default.Panels.FindChecked(TEXT("EffectPins")).bHasEffectPins);

	// Edit HUD's Reset element keeps the pins and puts the place back to the account default's it follows (#2402: a
	// kept entry takes a copy of it); Reset to game default clears them.
	TestFalse(TEXT("at the account default's place there is nothing to reset"), Store.CanResetPanelElement(TEXT("EffectPins")));
	Store.SetPanelPlacement(TEXT("EffectPins"), FVector2D(0.2, 0.8), nullptr, 0.0);
	TestTrue(TEXT("moved, the pinned entry has a place to reset"), Store.CanResetPanelElement(TEXT("EffectPins")));
	TestTrue(TEXT("reset element"), Store.ResetPanelElement(TEXT("EffectPins"), 0.0));
	const FAcLayoutEntry* AfterReset = Store.Find(TEXT("EffectPins"));
	TestTrue(TEXT("reset element keeps the pins and puts the account default's anchor back"), AfterReset != nullptr &&
		AfterReset->bHasEffectPins && AfterReset->EffectPins.Num() == 2 && AfterReset->bHasAnchor &&
		AfterReset->Anchor.Equals(FVector2D(0.5, 0.2)));
	TestFalse(TEXT("an entry left holding only pins has nothing more to reset"),
		Store.CanResetPanelElement(TEXT("EffectPins")));
	TestTrue(TEXT("reset to game default"), Store.ResetToGameDefault(Error));
	TestFalse(TEXT("after it nothing is pinned"), WindowManager->GetEffectPins(Read));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
