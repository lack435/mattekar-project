#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcUiWindowManager.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

// ADR 0046 P5-4 (#2304, the user's Q9(a) and Q10(a)): each character file names its character (the additive
// top-level `character` field), and the store lists the account's other characters by that name. Every test
// works under its own directory in the automation transient folder.

namespace AcLayoutProfileCharactersTests
{
	constexpr uint32 GidA = 0x50000001u;
	constexpr uint32 GidB = 0x50000002u;
	constexpr uint32 GidC = 0x50000003u;
	constexpr uint32 GidD = 0x50000004u;
	constexpr uint32 GidE = 0x50000005u;
	constexpr uint32 GidF = 0x50000006u;

	struct FRoot
	{
		FString Path = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("LayoutProfileCharacters"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		~FRoot() { IFileManager::Get().DeleteDirectory(*Path, false, true); }
	};

	static FAcLocalAccountScope WritableScope()
	{
		FAcLocalAccountScope Scope;
		Scope.Token = TEXT("v1-00000000000000bb");
		Scope.bWritable = true;
		return Scope;
	}

	static FString LayoutDirectory(const FString& Root)
	{
		return FPaths::Combine(Root, TEXT("Accounts"), TEXT("v1-00000000000000bb"), TEXT("Layout"));
	}

	static FString CharacterFile(const FString& Root, uint32 Gid)
	{
		return FPaths::Combine(LayoutDirectory(Root), FString::Printf(TEXT("%08X.json"), Gid));
	}

	static void WriteText(const FString& Path, const FString& Text)
	{
		FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	static bool Parse(const FString& Text, FAcLayoutDocument& OutDocument)
	{
		const FTCHARToUTF8 Utf8(*Text);
		FString Error;
		return AcLayoutProfileFormat::Parse(TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()),
			Utf8.Length()), OutDocument, Error);
	}

	static bool ParseFile(const FString& Path, FAcLayoutDocument& OutDocument)
	{
		FString Text;
		return FFileHelper::LoadFileToString(Text, *Path) && Parse(Text, OutDocument);
	}

	/** A v1 character file with one Radar entry, named Name (none: no `character` field). */
	static FString Named(const TCHAR* Name, double RadarX = 0.2)
	{
		const FString Character = Name != nullptr ? FString::Printf(TEXT(",\"character\":\"%s\""), Name) : FString();
		return FString::Printf(TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"panels\":")
			TEXT("{\"Radar\":{\"anchor\":[%.2f,0.8]}}%s}"), RadarX, *Character);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileCharacterNameTest,
	"Mattekar.UI.LayoutProfile.CharacterNameWrittenOnActivation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileCharacterNameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcLayoutProfileCharactersTests;
	FRoot Root;
	WriteText(CharacterFile(Root.Path, GidB), Named(nullptr));
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(WritableScope(), GidB);
	TestTrue(TEXT("the active character's name is taken"), Store.SetCharacterName(TEXT("Ander"), 0.0));
	TestTrue(TEXT("and its file is changed like a placement"), Store.HasPendingWrite());
	Store.Tick(FAcLayoutProfileStore::WriteDebounceSeconds + 0.1);
	FAcLayoutDocument Written;
	TestTrue(TEXT("the file names its character"), ParseFile(CharacterFile(Root.Path, GidB), Written) &&
		Written.Character == TEXT("Ander"));
	TestTrue(TEXT("and keeps its layout"), Written.Panels.Contains(TEXT("Radar")));

	// The field survives a round trip through the writer, and an older file without it reads as unnamed.
	TArray<uint8> Bytes;
	FString Error;
	FAcLayoutDocument Again;
	TestTrue(TEXT("a named document round-trips"), AcLayoutProfileFormat::Serialize(Written, TSet<FString>(), Bytes, Error) &&
		AcLayoutProfileFormat::Parse(Bytes, Again, Error) && Again.Character == TEXT("Ander"));
	FAcLayoutDocument Older;
	TestTrue(TEXT("a file without it is unnamed"), Parse(Named(nullptr), Older) && Older.Character.IsEmpty());
	FAcLayoutDocument Bad;
	TestFalse(TEXT("a name that is not a string is malformed"),
		Parse(TEXT(R"({"schema":"mattekar.ui.layout","version":1,"character":5})"), Bad));
	TestFalse(TEXT("an empty name is malformed"),
		Parse(TEXT(R"({"schema":"mattekar.ui.layout","version":1,"character":""})"), Bad));
	TestTrue(TEXT("a newer version's odd name is left out, not fatal"),
		Parse(TEXT(R"({"schema":"mattekar.ui.layout","version":2,"character":5})"), Bad) && Bad.Character.IsEmpty());

	// The same name again changes nothing; a reset and a copy name this character, never the source.
	TestTrue(TEXT("naming it again is a no-op"), Store.SetCharacterName(TEXT("Ander"), 10.0) && !Store.HasPendingWrite());
	TestTrue(TEXT("the reset succeeds"), Store.ResetToGameDefault(Error));
	FAcLayoutDocument Reset;
	TestTrue(TEXT("the reset file still names the character"), ParseFile(CharacterFile(Root.Path, GidB), Reset) &&
		Reset.Character == TEXT("Ander") && !Reset.bInherits);
	WriteText(CharacterFile(Root.Path, GidA), Named(TEXT("Cora"), 0.3));
	TestTrue(TEXT("the copy succeeds"), Store.CopyFromCharacter(GidA, Error));
	FAcLayoutDocument Copied;
	TestTrue(TEXT("the copy names this character, not its source"), ParseFile(CharacterFile(Root.Path, GidB), Copied) &&
		Copied.Character == TEXT("Ander") && Copied.Panels.Contains(TEXT("Radar")));
	Store.Deactivate();
	TestTrue(TEXT("deactivation forgets the name"), Store.GetCharacterName().IsEmpty());

	// A character that follows the account default has no file, and gets none for its name.
	Store.Activate(WritableScope(), GidC);
	TestTrue(TEXT("the name is kept"), Store.SetCharacterName(TEXT("Bel"), 0.0) && Store.GetCharacterName() == TEXT("Bel"));
	TestFalse(TEXT("but no file is made for it"), Store.HasPendingWrite() || FPaths::FileExists(CharacterFile(Root.Path, GidC)));
	TestFalse(TEXT("an empty name is refused"), Store.SetCharacterName(FString(), 0.0));
	Store.SetPanelPlacement(TEXT("Map"), FVector2D(0.4, 0.4), nullptr, 0.0);
	Store.Flush();
	FAcLayoutDocument FirstMove;
	TestTrue(TEXT("its first move makes a file that names it"), ParseFile(CharacterFile(Root.Path, GidC), FirstMove) &&
		FirstMove.Character == TEXT("Bel") && FirstMove.Panels.Contains(TEXT("Map")));
	Store.Deactivate();

	// A name given inside an Edit HUD session that is cancelled is given again: the next naming writes it.
	WriteText(CharacterFile(Root.Path, GidE), Named(nullptr));
	Store.Activate(WritableScope(), GidE);
	TestTrue(TEXT("a session opens"), Store.BeginEditSession());
	Store.SetCharacterName(TEXT("Eve"), 0.0);
	Store.CancelEditSession();
	TestTrue(TEXT("the cancelled session leaves nothing to write"), !Store.HasPendingWrite());
	Store.SetCharacterName(TEXT("Eve"), 0.0);
	TestTrue(TEXT("naming again after the cancel queues the write"), Store.HasPendingWrite());
	Store.Flush();
	FAcLayoutDocument AfterCancel;
	TestTrue(TEXT("and the file names its character"), ParseFile(CharacterFile(Root.Path, GidE), AfterCancel) &&
		AfterCancel.Character == TEXT("Eve"));
	Store.Deactivate();

	// Read-only for the session: the name stays in memory, nothing is written.
	WriteText(CharacterFile(Root.Path, GidD), Named(nullptr));
	Store.Activate(WritableScope(), GidD);
	Store.SetSessionReadOnly(true);
	Store.SetCharacterName(TEXT("Dain"), 0.0);
	Store.Tick(100.0);
	Store.Flush();
	FAcLayoutDocument Held;
	TestTrue(TEXT("a read-only session writes no name"), ParseFile(CharacterFile(Root.Path, GidD), Held) &&
		Held.Character.IsEmpty());
	Store.SetSessionReadOnly(false);
	Store.Deactivate();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileListCharactersTest,
	"Mattekar.UI.LayoutProfile.ListCharacterProfilesByName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileListCharactersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcLayoutProfileCharactersTests;
	FRoot Root;
	WriteText(CharacterFile(Root.Path, GidA), Named(TEXT("ander")));
	WriteText(CharacterFile(Root.Path, GidB), Named(TEXT("Bel")));
	WriteText(CharacterFile(Root.Path, GidC), Named(nullptr));
	WriteText(CharacterFile(Root.Path, GidD), TEXT("{ not json"));
	WriteText(CharacterFile(Root.Path, GidE), Named(TEXT("Zed")));
	// Ander's character deleted and made again: the newer file is the one offered.
	WriteText(CharacterFile(Root.Path, GidF), Named(TEXT("Ander")));
	IFileManager::Get().SetTimeStamp(*CharacterFile(Root.Path, GidA), FDateTime(2026, 1, 1));
	IFileManager::Get().SetTimeStamp(*CharacterFile(Root.Path, GidF), FDateTime(2026, 6, 1));
	WriteText(FPaths::Combine(LayoutDirectory(Root.Path), TEXT("default.json")), Named(TEXT("Default")));
	WriteText(FPaths::Combine(LayoutDirectory(Root.Path), TEXT("notes.json")), Named(TEXT("Notes")));
	WriteText(FPaths::Combine(LayoutDirectory(Root.Path), TEXT("5000000G.json")), Named(TEXT("NotHex")));

	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	TestTrue(TEXT("inactive, nothing is listed"), Store.ListCharacterProfiles().IsEmpty());
	Store.Activate(WritableScope(), GidB);
	const TArray<FAcLayoutCharacterProfile> Listed = Store.ListCharacterProfiles();
	if (!TestEqual(TEXT("two other named characters"), Listed.Num(), 2))
	{
		Store.Deactivate();
		return false;
	}
	TestTrue(TEXT("by name: the newer Ander first"), Listed[0].Name == TEXT("Ander") && Listed[0].Gid == GidF);
	TestTrue(TEXT("then Zed"), Listed[1].Name == TEXT("Zed") && Listed[1].Gid == GidE);
	for (const FAcLayoutCharacterProfile& Profile : Listed)
	{
		TestFalse(TEXT("never itself"), Profile.Gid == GidB);
		TestFalse(TEXT("never an unnamed or malformed file"), Profile.Gid == GidC || Profile.Gid == GidD);
		TestFalse(TEXT("never a hex id for a name"), Profile.Name.Contains(TEXT("5000000")));
	}
	Store.Deactivate();

	FAcLocalAccountScope ReadOnly;
	ReadOnly.Diagnostic = TEXT("test read-only scope");
	Store.Activate(ReadOnly, GidB);
	TestTrue(TEXT("a read-only account scope lists nothing"), Store.ListCharacterProfiles().IsEmpty());
	Store.Deactivate();
	return true;
}

// Every action runs through the window manager, which refuses each out of the world and names a copy's source.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileActionsWindowManagerTest,
	"Mattekar.UI.LayoutProfile.ActionsThroughWindowManager",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileActionsWindowManagerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcLayoutProfileCharactersTests;
	FRoot Root;
	WriteText(CharacterFile(Root.Path, GidA), Named(TEXT("Ander"), 0.3));
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	const EAcLayoutProfileAction Actions[] = {EAcLayoutProfileAction::ResetToGameDefault,
		EAcLayoutProfileAction::RevertToAccountDefault, EAcLayoutProfileAction::SaveAsAccountDefault,
		EAcLayoutProfileAction::CopyFromCharacter};
	TestFalse(TEXT("out of the world no action can run"), WindowManager->CanRunLayoutProfileAction());
	for (const EAcLayoutProfileAction Action : Actions)
	{
		FString Message;
		TestFalse(TEXT("out of the world each action is refused"), WindowManager->RunLayoutProfileAction(Action, GidA, Message));
		TestTrue(TEXT("with the world refusal"), Message.StartsWith(TEXT("Enter the world")));
	}
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Root.Path, TEXT("*"), true, false);
	TestEqual(TEXT("and nothing was written"), Files.Num(), 1);

	WindowManager->ActivateLayoutProfile(WritableScope(), GidB);
	TestTrue(TEXT("in the world they can"), WindowManager->CanRunLayoutProfileAction());
	FString Message;
	TestTrue(TEXT("the copy runs"),
		WindowManager->RunLayoutProfileAction(EAcLayoutProfileAction::CopyFromCharacter, GidA, Message));
	TestEqual(TEXT("and names its source"), Message, FString(TEXT("This character's layout is copied from Ander.")));

	const FString Newer = TEXT(R"({"schema":"mattekar.ui.layout","version":2,"panels":{}})");
	WriteText(FPaths::Combine(LayoutDirectory(Root.Path), TEXT("default.json")), Newer);
	WindowManager->ActivateLayoutProfile(WritableScope(), GidC);
	TestTrue(TEXT("the store sees the newer default"), WindowManager->GetLayoutProfiles().IsAccountDefaultReadOnly());
	TestFalse(TEXT("save as account default is refused over it"),
		WindowManager->RunLayoutProfileAction(EAcLayoutProfileAction::SaveAsAccountDefault, 0u, Message));
	FString Kept;
	FFileHelper::LoadFileToString(Kept, *FPaths::Combine(LayoutDirectory(Root.Path), TEXT("default.json")));
	TestEqual(TEXT("and the newer default is untouched"), Kept, Newer);
	WindowManager->OnBridgeLost();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
