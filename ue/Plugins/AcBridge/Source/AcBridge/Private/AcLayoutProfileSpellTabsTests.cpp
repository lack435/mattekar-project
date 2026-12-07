#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"

// #2590 PR2: the spell bar's mode and spell tabs in the layout profile (docs/ui/layout-profile-format.md "Spell bar
// mode and tabs"): additive in v1, read leniently, per character, and the split windows' panel ids.

namespace AcLayoutProfileSpellTabsTests
{
	constexpr uint32 GidA = 0x50000021u;
	constexpr uint32 GidB = 0x50000022u;

	struct FRoot
	{
		FString Path = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("LayoutSpellTabs"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		~FRoot() { IFileManager::Get().DeleteDirectory(*Path, false, true); }
	};

	static FAcLocalAccountScope WritableScope()
	{
		FAcLocalAccountScope Scope;
		Scope.Token = TEXT("v1-00000000000000dd");
		Scope.bWritable = true;
		return Scope;
	}

	static FString CharacterFile(const FString& Root, uint32 Gid)
	{
		return FPaths::Combine(Root, TEXT("Accounts"), TEXT("v1-00000000000000dd"), TEXT("Layout"),
			FString::Printf(TEXT("%08X.json"), Gid));
	}

	static bool ParseText(const FString& Text, FAcLayoutDocument& OutDocument, FString& OutError)
	{
		const FTCHARToUTF8 Utf8(*Text);
		return AcLayoutProfileFormat::Parse(TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()),
			Utf8.Length()), OutDocument, OutError);
	}

	static bool ParseFile(const FString& Path, FAcLayoutDocument& OutDocument)
	{
		FString Text;
		FString Error;
		return FFileHelper::LoadFileToString(Text, *Path) && ParseText(Text, OutDocument, Error);
	}

	/** Write Document and read it back, as the store's next write and read would. */
	static bool RoundTrip(const FAcLayoutDocument& Document, FAcLayoutDocument& OutDocument, FString& OutError)
	{
		TArray<uint8> Bytes;
		return AcLayoutProfileFormat::Serialize(Document, TSet<FString>(), Bytes, OutError) &&
			AcLayoutProfileFormat::Parse(Bytes, OutDocument, OutError);
	}

	/** A JSON value as compact text, to compare what was read with what is written back. */
	static FString JsonText(const TSharedPtr<FJsonValue>& Value)
	{
		if (!Value.IsValid())
		{
			return FString();
		}
		// Inside an array: the writer takes a container at the root, and a bare string or number is one value of it.
		FString Text;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
		FJsonSerializer::Serialize(TArray<TSharedPtr<FJsonValue>>{Value}, Writer);
		return Text;
	}

	static FString Doc(const FString& Panels)
	{
		return FString::Printf(TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"panels\":{%s}}"), *Panels);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileSpellTabsRoundTripTest,
	"Mattekar.UI.LayoutProfile.SpellTabs.RoundTripKeepsUnknowns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileSpellTabsRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcLayoutProfileSpellTabsTests;
	const FString Source = Doc(TEXT(R"("ActionBar":{"anchor":[0.5,0.9],"size":[648,54],"options":{"scroll":"vertical"},
		"spellBarMode":"split","spellTabs":[{"tab":1,"cells":[1330,0,42],"hue":"gold"},{"tab":3,"keys":[1]},
		{"tab":2,"window":3},{"tab":4}]},
		"ActionBar.3":{"detached":true,"anchor":[0.2,0.4],"size":[324,108],"options":{"scroll":"horizontal"},"later":1},
		"Radar":{"spellTabs":"not the spell bar"})"));
	FAcLayoutDocument First;
	FString Error;
	if (!TestTrue(TEXT("the document parses"), ParseText(Source, First, Error)))
	{
		AddError(Error);
		return false;
	}
	FAcLayoutDocument Second;
	if (!TestTrue(TEXT("it writes and reads back"), RoundTrip(First, Second, Error)))
	{
		AddError(Error);
		return false;
	}
	const FAcLayoutEntry* Bar = Second.Panels.Find(TEXT("ActionBar"));
	if (!TestNotNull(TEXT("the spell bar's entry survives"), Bar))
	{
		return false;
	}
	TestTrue(TEXT("its mode reads Split"), Bar->GetSpellBarMode() == EAcSpellBarMode::Split);
	TestTrue(TEXT("its place, size and options are as written"), Bar->bHasAnchor && Bar->bHasSize &&
		Bar->FindOption(TEXT("scroll")) == TEXT("vertical"));
	TArray<FAcLayoutSpellTab> Tabs;
	if (!TestTrue(TEXT("its spell tabs read"), Bar->FindSpellTabs(Tabs)) || !TestEqual(TEXT("all four, in order"), Tabs.Num(), 4))
	{
		return false;
	}
	TestTrue(TEXT("list order is strip order"), Tabs[0].Tab == 1 && Tabs[1].Tab == 3 && Tabs[2].Tab == 2 && Tabs[3].Tab == 4);
	TestTrue(TEXT("cells keep their spells and gaps"), Tabs[0].bHasCells && Tabs[0].Cells == TArray<int32>({1330, 0, 42}));
	TestTrue(TEXT("a tab without cells has none"), !Tabs[1].bHasCells && Tabs[1].Cells.IsEmpty());
	TestTrue(TEXT("a docked tab names its window's main tab"), Tabs[2].Window == 3 && Tabs[1].Window == 0);
	TestTrue(TEXT("a tab's unknown fields are kept"), Tabs[0].Extra->HasField(TEXT("hue")) &&
		Tabs[1].Extra->HasField(TEXT("keys")));
	const FAcLayoutEntry* Window = Second.Panels.Find(TEXT("ActionBar.3"));
	TestTrue(TEXT("the split window keeps detached, anchor, size and options"), Window != nullptr && Window->bHasDetached &&
		Window->bDetached && Window->bHasAnchor && Window->Size.Equals(FVector2D(324.0, 108.0)) &&
		Window->FindOption(TEXT("scroll")) == TEXT("horizontal") && Window->Extra->HasField(TEXT("later")));
	const FAcLayoutEntry* Radar = Second.Panels.Find(TEXT("Radar"));
	TestTrue(TEXT("spellTabs elsewhere is an unknown field, kept"), Radar != nullptr &&
		JsonText(Radar->Extra->TryGetField(TEXT("spellTabs"))) == TEXT("[\"not the spell bar\"]"));

	// The writer's form: what SpellTabsToJson writes reads back as the same list.
	TArray<FAcLayoutSpellTab> Again;
	TestTrue(TEXT("the written list reads back the same"), AcLayoutProfileFormat::ParseSpellTabs(
		AcLayoutProfileFormat::SpellTabsToJson(Tabs), Again, Error) && Again.Num() == 4 && Again[2].Window == 3 &&
		Again[0].Cells == Tabs[0].Cells && Again[0].Extra->HasField(TEXT("hue")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileSpellTabsLenientTest,
	"Mattekar.UI.LayoutProfile.SpellTabs.MalformedReadLeniently",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileSpellTabsLenientTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcLayoutProfileSpellTabsTests;
	// Each malformed value keeps the file (never Chat's reject rule), reads as the default, and is written back as read.
	const TCHAR* const Malformed[] = {
		TEXT(R"("spellTabs":"three")"),
		TEXT(R"("spellTabs":[])"),
		TEXT(R"("spellTabs":[{"tab":9}])"),
		TEXT(R"("spellTabs":[{"tab":1},{"tab":1}])"),
		TEXT(R"("spellTabs":[{"tab":1,"window":"Main"}])"),
		TEXT(R"("spellTabs":[{"tab":2,"cells":[1,-4]}])"),
		TEXT(R"("spellTabs":[{"tab":2.5}])"),
		TEXT(R"("spellTabs":[{"tab":1},{"tab":2},{"tab":3},{"tab":4},{"tab":5},{"tab":6},{"tab":7},{"tab":8},{"tab":8}])"),
		TEXT(R"("spellBarMode":42)"),
		TEXT(R"("spellBarMode":"columns")"),
	};
	for (const TCHAR* Field : Malformed)
	{
		const FString Source = Doc(FString::Printf(TEXT("\"ActionBar\":{\"anchor\":[0.5,0.9],%s}"), Field));
		FAcLayoutDocument First;
		FString Error;
		if (!TestTrue(FString::Printf(TEXT("%s: the file is kept (%s)"), Field, *Error), ParseText(Source, First, Error)))
		{
			continue;
		}
		const FAcLayoutEntry* Bar = First.Panels.Find(TEXT("ActionBar"));
		TArray<FAcLayoutSpellTab> Tabs;
		TestTrue(FString::Printf(TEXT("%s: reads as Single and the default tabs"), Field), Bar != nullptr &&
			Bar->GetSpellBarMode() == EAcSpellBarMode::Single && !Bar->FindSpellTabs(Tabs) && Tabs.IsEmpty());
		FAcLayoutDocument Second;
		const FString Key = FString(Field).Contains(TEXT("spellTabs")) ? TEXT("spellTabs") : TEXT("spellBarMode");
		const FAcLayoutEntry* Written = RoundTrip(First, Second, Error) ? Second.Panels.Find(TEXT("ActionBar")) : nullptr;
		const FString Read = Bar != nullptr ? JsonText(Bar->Extra->TryGetField(Key)) : FString();
		TestTrue(FString::Printf(TEXT("%s: written back exactly as read (%s)"), Field, *Read), Written != nullptr &&
			Read.Len() > 2 && JsonText(Written->Extra->TryGetField(Key)) == Read && Written->bHasAnchor);
	}
	// A mode read ignoring case, as an element option is.
	FAcLayoutDocument Upper;
	FString Error;
	TestTrue(TEXT("\"Split\" reads as Split"), ParseText(Doc(TEXT(R"("ActionBar":{"spellBarMode":"Split"})")), Upper, Error) &&
		Upper.Panels.FindChecked(TEXT("ActionBar")).GetSpellBarMode() == EAcSpellBarMode::Split);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileSpellBarModePerCharacterTest,
	"Mattekar.UI.LayoutProfile.SpellTabs.ModeIsPerCharacter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileSpellBarModePerCharacterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcLayoutProfileSpellTabsTests;
	FRoot Root;
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	ON_SCOPE_EXIT { Store.Deactivate(); };

	Store.Activate(WritableScope(), GidA);
	TestTrue(TEXT("a new character starts in Single"), !Store.Find(TEXT("ActionBar")) ||
		Store.Find(TEXT("ActionBar"))->GetSpellBarMode() == EAcSpellBarMode::Single);
	FAcLayoutSpellTab First;
	First.Tab = 1;
	First.bHasCells = true;
	First.Cells = {1330, 0, 42};
	FAcLayoutSpellTab Second;
	Second.Tab = 2;
	Second.Window = 1;
	TestTrue(TEXT("A's spell tabs are recorded"), Store.SetSpellTabs({First, Second}, 0.0));
	TestTrue(TEXT("A switches to Split"), Store.SetSpellBarMode(EAcSpellBarMode::Split, 0.0));
	TestTrue(TEXT("A's change is written"), Store.Flush());

	Store.Activate(WritableScope(), GidB);
	const FAcLayoutEntry* BarB = Store.Find(TEXT("ActionBar"));
	TestTrue(TEXT("B, on the same account, is still Single"), !BarB || BarB->GetSpellBarMode() == EAcSpellBarMode::Single);
	TestTrue(TEXT("B writes Single as no field (nothing to write)"), Store.SetSpellBarMode(EAcSpellBarMode::Single, 0.0) &&
		!Store.HasPendingWrite());

	Store.Activate(WritableScope(), GidA);
	const FAcLayoutEntry* BarA = Store.Find(TEXT("ActionBar"));
	TestTrue(TEXT("A reads Split again"), BarA && BarA->GetSpellBarMode() == EAcSpellBarMode::Split);
	FAcLayoutDocument FileA;
	TestTrue(TEXT("A's file holds the mode on its ActionBar entry"), ParseFile(CharacterFile(Root.Path, GidA), FileA) &&
		FileA.Panels.Contains(TEXT("ActionBar")) &&
		FileA.Panels.FindChecked(TEXT("ActionBar")).GetSpellBarMode() == EAcSpellBarMode::Split);
	TestFalse(TEXT("B has no file of its own"), FPaths::FileExists(CharacterFile(Root.Path, GidB)));

	// Back to Single keeps the arrangement, unused, for later; Edit HUD's Reset keeps both (they are not place or look).
	TestTrue(TEXT("A goes back to Single"), Store.SetSpellBarMode(EAcSpellBarMode::Single, 0.0));
	TArray<FAcLayoutSpellTab> Kept;
	BarA = Store.Find(TEXT("ActionBar"));
	TestTrue(TEXT("Single keeps the spell tabs"), BarA && BarA->GetSpellBarMode() == EAcSpellBarMode::Single &&
		BarA->FindSpellTabs(Kept) && Kept.Num() == 2 && Kept[0].Cells == First.Cells);
	TestTrue(TEXT("A splits again"), Store.SetSpellBarMode(EAcSpellBarMode::Split, 0.0));
	TestTrue(TEXT("A moves its spell bar"), Store.SetPanelPlacement(TEXT("ActionBar"), FVector2D(0.4, 0.8), nullptr, 0.0));
	TestTrue(TEXT("Edit HUD's Reset changes the entry"), Store.ResetPlacements({FName(TEXT("ActionBar"))}, 0.0));
	BarA = Store.Find(TEXT("ActionBar"));
	TestTrue(TEXT("it drops the place"), BarA && !BarA->bHasAnchor);
	TestTrue(TEXT("and keeps the mode and the tabs"), BarA && BarA->GetSpellBarMode() == EAcSpellBarMode::Split &&
		BarA->FindSpellTabs(Kept) && Kept.Num() == 2);
	AddExpectedMessage(TEXT("Spell tabs not recorded"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TestFalse(TEXT("an invalid list is refused"), Store.SetSpellTabs({First, First}, 0.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileSpellBarWindowIdsTest,
	"Mattekar.UI.LayoutProfile.SpellTabs.WindowPanelIds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileSpellBarWindowIdsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcLayoutProfileSpellTabsTests;
	for (const TCHAR* Id : {TEXT("ActionBar.1"), TEXT("ActionBar.8"), TEXT("actionbar.3")})
	{
		TestTrue(FString::Printf(TEXT("%s is a split spell bar window"), Id), AcUiPanels::IsSpellBarWindowPanelId(Id));
	}
	for (const TCHAR* Id : {TEXT("ActionBar"), TEXT("ActionBar.0"), TEXT("ActionBar.9"), TEXT("ActionBar.12"),
		TEXT("ActionBar.01"), TEXT("ActionBar.x"), TEXT("Chat.Combat")})
	{
		TestFalse(FString::Printf(TEXT("%s is not"), Id), AcUiPanels::IsSpellBarWindowPanelId(Id));
	}
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("ActionBar.4"));
	TestTrue(TEXT("its descriptor: a HUD element in the combat cluster that only a drag makes"), Descriptor &&
		Descriptor->Tier == EAcUiTier::Hud && Descriptor->DefaultZone == EAcUiZone::CombatCluster &&
		Descriptor->bRequiresPlayerDetach);
	TestFalse(TEXT("it is not a listed row"), AcUiPanels::IsListedPanelId(TEXT("ActionBar.4")));
	TestEqual(TEXT("the player reads its tab's number"), AcUiPanels::GetDisplayName(TEXT("ActionBar.4")).ToString(),
		FString(TEXT("Spell bar 4")));

	// The window manager names them only in Split mode: each tab with no window whose entry is detached.
	FRoot Root;
	FFileHelper::SaveStringToFile(Doc(TEXT(R"("ActionBar":{"spellBarMode":"single","spellTabs":[{"tab":1},{"tab":3},
		{"tab":5,"window":3},{"tab":2}]},"ActionBar.3":{"detached":true},"ActionBar.2":{"detached":false})")),
		*CharacterFile(Root.Path, GidA), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
	WindowManager->ActivateLayoutProfile(WritableScope(), GidA);
	ON_SCOPE_EXIT { WindowManager->OnBridgeLost(); };
	TestEqual(TEXT("Single: the windows wait, unused"), WindowManager->GetSpellBarWindowIds().Num(), 0);
	TestTrue(TEXT("the player switches to Split"), WindowManager->RecordSpellBarMode(EAcSpellBarMode::Split));
	TestTrue(TEXT("it reads back Split"), WindowManager->GetSpellBarMode() == EAcSpellBarMode::Split);
	const TArray<FName> Ids = WindowManager->GetSpellBarWindowIds();
	TestTrue(TEXT("Split: the one detached main tab's window"), Ids.Num() == 1 && Ids[0] == FName(TEXT("ActionBar.3")));
	TestTrue(TEXT("back in Single"), WindowManager->RecordSpellBarMode(EAcSpellBarMode::Single) &&
		WindowManager->GetSpellBarWindowIds().IsEmpty());
	WindowManager->OnBridgeLost();
	TestFalse(TEXT("out of the world nothing is recorded"), WindowManager->RecordSpellBarMode(EAcSpellBarMode::Split));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
