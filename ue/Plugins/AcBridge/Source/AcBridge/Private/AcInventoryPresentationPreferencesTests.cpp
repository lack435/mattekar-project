#include "AcInventoryDomain.h"
#include "AcFrameContext.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcUiWindowManager.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "HAL/PlatformMisc.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPresentationPreferencesPersistenceTest,
	"Mattekar.Inventory.PresentationPreferences.PersistAcrossDomainInstances",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPresentationPreferencesPersistenceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Scope = TEXT("v2-9700000000000000");
	const FString OtherScope = TEXT("v2-9800000000000000");
	const FString Directory = FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("Inventory"), Scope);
	const FString OtherDirectory = FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("Inventory"), OtherScope);
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	IFileManager::Get().DeleteDirectory(*OtherDirectory, false, true);

	UAcInventoryDomain* FirstSession = NewObject<UAcInventoryDomain>();
	FirstSession->ConfigurePresentationScopeForTesting(Scope);
	FirstSession->SetViewPreferences(EAcInventoryView::PhysicalBags,
		EAcInventorySort::Name, EAcInventoryFilter::Usable, true, 32);
	FirstSession->SetSelectedView(EAcInventoryView::Equipment);

	UAcInventoryDomain* SecondSession = NewObject<UAcInventoryDomain>();
	SecondSession->ConfigurePresentationScopeForTesting(Scope);
	TestEqual(TEXT("sort survives a new domain instance"),
		SecondSession->GetViewSort(EAcInventoryView::PhysicalBags), EAcInventorySort::Name);
	TestEqual(TEXT("filter survives a new domain instance"),
		SecondSession->GetViewFilter(EAcInventoryView::PhysicalBags), EAcInventoryFilter::Usable);
	TestTrue(TEXT("list style survives a new domain instance"),
		SecondSession->GetViewListStyle(EAcInventoryView::PhysicalBags));
	TestEqual(TEXT("icon size survives a new domain instance"),
		SecondSession->GetViewIconSize(EAcInventoryView::PhysicalBags), 32);
	TestEqual(TEXT("selected view survives a new domain instance"),
		SecondSession->GetSelectedView(), EAcInventoryView::Equipment);
	SecondSession->ConfigurePresentationScopeForTesting(OtherScope);
	TestEqual(TEXT("a different character starts from safe defaults"),
		SecondSession->GetSelectedView(), EAcInventoryView::PhysicalBags);
	SecondSession->SetSelectedView(EAcInventoryView::OneBag);
	SecondSession->ConfigurePresentationScopeForTesting(Scope);
	TestEqual(TEXT("returning to the first character restores its preferences"),
		SecondSession->GetSelectedView(), EAcInventoryView::Equipment);
	SecondSession->ConfigurePresentationScopeForTesting(OtherScope);
	TestEqual(TEXT("returning to the second character restores its preferences"),
		SecondSession->GetSelectedView(), EAcInventoryView::OneBag);

	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	IFileManager::Get().DeleteDirectory(*OtherDirectory, false, true);
	UAcInventoryDomain* DisconnectedSession = NewObject<UAcInventoryDomain>();
	DisconnectedSession->ConfigurePresentationScopeForTesting(Scope, 4242u);
	DisconnectedSession->SetSelectedView(EAcInventoryView::OneBag);
	TestFalse(TEXT("a writer-pinned scope cannot save without its live reader"),
		IFileManager::Get().DirectoryExists(*Directory));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPresentationScopeRotationTest,
	"Mattekar.Inventory.PresentationPreferences.RotateOnAuthoritativePlayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPresentationScopeRotationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString PreviousAccountScope =
		FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_ACCOUNT_SCOPE"));
	const FString AccountScope = TEXT("v1-22e596130d7052c0");
	const uint32 FirstPlayerGuid = 0x50000016u;
	const uint32 SecondPlayerGuid = 0x50000027u;
	const FString FirstScope = AcLocalSettingsScope::DeriveInventoryCharacterScope(
		AccountScope, FirstPlayerGuid);
	const FString SecondScope = AcLocalSettingsScope::DeriveInventoryCharacterScope(
		AccountScope, SecondPlayerGuid);
	const FString FirstDirectory = FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("Inventory"), FirstScope);
	const FString SecondDirectory = FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("Inventory"), SecondScope);
	IFileManager::Get().DeleteDirectory(*FirstDirectory, false, true);
	IFileManager::Get().DeleteDirectory(*SecondDirectory, false, true);
	FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_ACCOUNT_SCOPE"), *AccountScope);

	UAcInventoryDomain* Domain = NewObject<UAcInventoryDomain>();
	FAcFrameContextV2 Context;
	Domain->TickDomain(Context, 0.0f);
	TestFalse(TEXT("pre-world preferences are not writable"),
		Domain->ArePresentationPreferencesWritableForTesting());
	TestTrue(TEXT("pre-world clears the active scope"),
		Domain->GetPresentationScopeForTesting().IsEmpty());

	Context.bInWorld = true;
	Context.PlayerGuid = FirstPlayerGuid;
	Domain->TickDomain(Context, 0.0f);
	TestTrue(TEXT("first authoritative character becomes writable"),
		Domain->ArePresentationPreferencesWritableForTesting());
	TestEqual(TEXT("first authoritative character selects its v2 scope"),
		Domain->GetPresentationScopeForTesting(), FirstScope);
	Domain->SetSelectedView(EAcInventoryView::Equipment);

	Context.bInWorld = false;
	Context.PlayerGuid = 0u;
	Domain->TickDomain(Context, 0.0f);
	TestFalse(TEXT("returning pre-world revokes writes"),
		Domain->ArePresentationPreferencesWritableForTesting());
	TestTrue(TEXT("returning pre-world drops the old scope"),
		Domain->GetPresentationScopeForTesting().IsEmpty());
	TestEqual(TEXT("returning pre-world drops the old in-memory preferences"),
		Domain->GetSelectedView(), EAcInventoryView::PhysicalBags);

	Context.bInWorld = true;
	Context.PlayerGuid = SecondPlayerGuid;
	Domain->TickDomain(Context, 0.0f);
	TestEqual(TEXT("second authoritative character selects a distinct scope"),
		Domain->GetPresentationScopeForTesting(), SecondScope);
	TestEqual(TEXT("second character starts from safe defaults"),
		Domain->GetSelectedView(), EAcInventoryView::PhysicalBags);
	Domain->SetSelectedView(EAcInventoryView::OneBag);

	Context.PlayerGuid = FirstPlayerGuid;
	Domain->TickDomain(Context, 0.0f);
	TestEqual(TEXT("a direct authoritative id change restores the first character"),
		Domain->GetSelectedView(), EAcInventoryView::Equipment);
	Context.PlayerGuid = SecondPlayerGuid;
	Domain->TickDomain(Context, 0.0f);
	TestEqual(TEXT("returning to the second character restores its preferences"),
		Domain->GetSelectedView(), EAcInventoryView::OneBag);

	FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_ACCOUNT_SCOPE"), *PreviousAccountScope);
	IFileManager::Get().DeleteDirectory(*FirstDirectory, false, true);
	IFileManager::Get().DeleteDirectory(*SecondDirectory, false, true);
	return true;
}

// P3-14: showing every pack as one became a setting of the window (the Items tab shows it), saved
// beside the view preferences as "one_bag". A file saved before it has no field: its saved one-bag
// view is the setting.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryOneBagSettingTest,
	"Mattekar.Inventory.PresentationPreferences.OneBagSetting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryOneBagSettingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Scope = TEXT("v2-9900000000000000");
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Inventory"), Scope);
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };

	UAcInventoryDomain* First = NewObject<UAcInventoryDomain>();
	First->ConfigurePresentationScopeForTesting(Scope);
	TestFalse(TEXT("packs show one at a time by default"), First->IsOneBag());
	First->SetOneBag(true);
	First->SetSelectedView(EAcInventoryView::Equipment);
	UAcInventoryDomain* Second = NewObject<UAcInventoryDomain>();
	Second->ConfigurePresentationScopeForTesting(Scope);
	TestTrue(TEXT("the setting survives a new session"), Second->IsOneBag());
	TestEqual(TEXT("whichever tab was open"), Second->GetSelectedView(), EAcInventoryView::Equipment);

	// A file from before the setting: one-bag view saved, no one_bag field.
	const FString Views = TEXT("[{\"sort\":0,\"filter\":0,\"list\":false,\"icon_size\":62},")
		TEXT("{\"sort\":1,\"filter\":0,\"list\":false,\"icon_size\":62},")
		TEXT("{\"sort\":0,\"filter\":0,\"list\":true,\"icon_size\":62}]");
	const FString Old = FString::Printf(TEXT("{\"schema\":\"mattekar.inventory.presentation.v1\",")
		TEXT("\"identity_policy\":\"authoritative_player_v2\",\"selected_view\":1,\"views\":%s}"), *Views);
	TestTrue(TEXT("an old file is written"), FFileHelper::SaveStringToFile(Old,
		*FPaths::Combine(Directory, TEXT("presentation-v1.json"))));
	UAcInventoryDomain* Upgraded = NewObject<UAcInventoryDomain>();
	Upgraded->ConfigurePresentationScopeForTesting(Scope);
	TestTrue(TEXT("its one-bag view reads as the setting"), Upgraded->IsOneBag());
	TestEqual(TEXT("and it opens on that view"), Upgraded->GetSelectedView(), EAcInventoryView::OneBag);
	TestEqual(TEXT("its Medium (62) is the new Medium"), Upgraded->GetViewIconSize(EAcInventoryView::OneBag), 48);
	return true;
}

// P3-20c: the paper-doll band above the grid is open or collapsed per character, saved beside the view
// preferences as "equipment_open"; a file saved before it has no field, and the band is open.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryEquipmentOpenPersistsTest,
	"Mattekar.Inventory.PresentationPreferences.EquipmentOpenPersists",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryEquipmentOpenPersistsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Scope = TEXT("v2-9500000000000000");
	const FString OtherScope = TEXT("v2-9510000000000000");
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Inventory"), Scope);
	const FString OtherDirectory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Inventory"), OtherScope);
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	IFileManager::Get().DeleteDirectory(*OtherDirectory, false, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
		IFileManager::Get().DeleteDirectory(*OtherDirectory, false, true);
	};
	UAcInventoryDomain* First = NewObject<UAcInventoryDomain>();
	First->ConfigurePresentationScopeForTesting(Scope);
	TestTrue(TEXT("the band is open by default"), First->IsEquipmentOpen());
	First->SetEquipmentOpen(false);
	UAcInventoryDomain* Second = NewObject<UAcInventoryDomain>();
	Second->ConfigurePresentationScopeForTesting(Scope);
	TestFalse(TEXT("collapsed survives a new session"), Second->IsEquipmentOpen());
	Second->ConfigurePresentationScopeForTesting(OtherScope);
	TestTrue(TEXT("another character's band is its own (open)"), Second->IsEquipmentOpen());
	Second->ConfigurePresentationScopeForTesting(Scope);
	TestFalse(TEXT("and the first character's comes back collapsed"), Second->IsEquipmentOpen());

	// A file from before the band: no equipment_open field (and its Equipment tab was open).
	const FString Views = TEXT("[{\"sort\":0,\"filter\":0,\"list\":false,\"icon_size\":48},")
		TEXT("{\"sort\":1,\"filter\":0,\"list\":false,\"icon_size\":48},")
		TEXT("{\"sort\":0,\"filter\":0,\"list\":true,\"icon_size\":48}]");
	TestTrue(TEXT("an old file is written"), FFileHelper::SaveStringToFile(FString::Printf(
		TEXT("{\"schema\":\"mattekar.inventory.presentation.v1\",\"identity_policy\":\"authoritative_player_v2\",")
		TEXT("\"selected_view\":2,\"one_bag\":false,\"icon_scale\":2,\"views\":%s}"), *Views),
		*FPaths::Combine(Directory, TEXT("presentation-v1.json"))));
	UAcInventoryDomain* Upgraded = NewObject<UAcInventoryDomain>();
	Upgraded->ConfigurePresentationScopeForTesting(Scope);
	TestTrue(TEXT("it reads as open"), Upgraded->IsEquipmentOpen());
	TestTrue(TEXT("and stays writable"), Upgraded->ArePresentationPreferencesWritableForTesting());
	Upgraded->SetEquipmentOpen(false);
	FString Saved;
	TSharedPtr<FJsonObject> Root;
	bool bOpen = true;
	int32 SelectedView = -1;
	TestTrue(TEXT("a saved file carries the field, and keeps the three views' selected view"),
		FFileHelper::LoadFileToString(Saved, *FPaths::Combine(Directory, TEXT("presentation-v1.json"))) &&
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Saved), Root) && Root.IsValid() &&
		Root->TryGetBoolField(TEXT("equipment_open"), bOpen) && !bOpen &&
		Root->TryGetNumberField(TEXT("selected_view"), SelectedView) && SelectedView == 2);
	return true;
}

// ADR 0017 section 10 (amended 2026-09-27): the icon sizes are 32, 48 and 64 px, and the file marks
// them with a root "icon_scale" of 2. An older build's file (no mark; its sizes were 48, 62 and 78)
// reads its Small and Medium as the new Medium and its Large as the new Large; any other size snaps
// to the nearest step. A size out of range, or a newer build's mark, keeps the file and the defaults.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryIconSizeSnapsTest,
	"Mattekar.Inventory.PresentationPreferences.IconSizeSnaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryIconSizeSnapsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Scope = TEXT("v2-9600000000000000");
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Inventory"), Scope);
	const FString Path = FPaths::Combine(Directory, TEXT("presentation-v1.json"));
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const auto Write = [&Path](const TCHAR* Mark, int32 Bags, int32 OneBag, int32 Equipment)
	{
		const FString Views = FString::Printf(TEXT("[{\"sort\":0,\"filter\":0,\"list\":false,\"icon_size\":%d},")
			TEXT("{\"sort\":1,\"filter\":0,\"list\":false,\"icon_size\":%d},")
			TEXT("{\"sort\":0,\"filter\":0,\"list\":true,\"icon_size\":%d}]"), Bags, OneBag, Equipment);
		return FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"schema\":\"mattekar.inventory.presentation.v1\",")
			TEXT("\"identity_policy\":\"authoritative_player_v2\",\"selected_view\":0,%s\"views\":%s}"), Mark, *Views),
			*Path);
	};
	const auto Load = [&Scope]()
	{
		UAcInventoryDomain* Domain = NewObject<UAcInventoryDomain>();
		Domain->ConfigurePresentationScopeForTesting(Scope);
		return Domain;
	};
	const auto Sizes = [](const UAcInventoryDomain* Domain)
	{
		return FString::Printf(TEXT("%d %d %d"), Domain->GetViewIconSize(EAcInventoryView::PhysicalBags),
			Domain->GetViewIconSize(EAcInventoryView::OneBag), Domain->GetViewIconSize(EAcInventoryView::Equipment));
	};
	TestEqual(TEXT("a new character starts at Medium"), Sizes(Load()), FString(TEXT("48 48 48")));
	Write(TEXT(""), 48, 62, 78);
	TestEqual(TEXT("an older build's Small, Medium and Large read as Medium, Medium and Large"), Sizes(Load()),
		FString(TEXT("48 48 64")));
	Write(TEXT(""), 40, 57, 96);
	TestEqual(TEXT("its other sizes snap to the nearest step"), Sizes(Load()), FString(TEXT("32 64 64")));
	Write(TEXT("\"icon_scale\":2,"), 32, 48, 64);
	const UAcInventoryDomain* Marked = Load();
	TestEqual(TEXT("a marked file's steps are kept"), Sizes(Marked), FString(TEXT("32 48 64")));
	TestTrue(TEXT("and it stays writable"), Marked->ArePresentationPreferencesWritableForTesting());
	Write(TEXT("\"icon_scale\":2,"), 62, 36, 88);
	TestEqual(TEXT("a marked size between steps snaps"), Sizes(Load()), FString(TEXT("64 32 64")));
	Write(TEXT(""), 20, 48, 48);
	const UAcInventoryDomain* TooSmall = Load();
	TestTrue(TEXT("a size out of range keeps the file and the defaults"),
		Sizes(TooSmall) == TEXT("48 48 48") && !TooSmall->ArePresentationPreferencesWritableForTesting());
	Write(TEXT("\"icon_scale\":3,"), 32, 48, 64);
	const UAcInventoryDomain* Newer = Load();
	TestTrue(TEXT("so does a newer build's mark"), Sizes(Newer) == TEXT("48 48 48") &&
		!Newer->ArePresentationPreferencesWritableForTesting());

	IFileManager::Get().Delete(*Path);
	UAcInventoryDomain* Saver = Load();
	Saver->SetViewPreferences(EAcInventoryView::PhysicalBags, EAcInventorySort::Physical, EAcInventoryFilter::All,
		false, 70);
	TestEqual(TEXT("a size between steps is saved as the nearest"), Saver->GetViewIconSize(EAcInventoryView::PhysicalBags), 64);
	FString Saved;
	TSharedPtr<FJsonObject> Root;
	int32 Scale = 0;
	TestTrue(TEXT("a saved file carries the mark"), FFileHelper::LoadFileToString(Saved, *Path) &&
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Saved), Root) && Root.IsValid() &&
		Root->TryGetNumberField(TEXT("icon_scale"), Scale) && Scale == 2);
	return true;
}

// #7752: the shared item icon size lives in the character's layout profile under panels.Inventory.options.icon_size
// (omitted when Medium), falls back to legacy presentation-v1.json until changed or reset, stays untouched under
// FAcUiToolingLayoutScope, and follows ResetToGameDefault and Edit HUD Cancel.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventorySharedIconSizeLayoutProfileTest,
	"Mattekar.Inventory.PresentationPreferences.SharedIconSizeLayoutProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventorySharedIconSizeLayoutProfileTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString LayoutRoot = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("InventoryIconSizeLayout"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const FString LegacyScope = TEXT("v2-9400000000000000");
	const FString LegacyDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Inventory"), LegacyScope);
	IFileManager::Get().DeleteDirectory(*LegacyDir, false, true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*LayoutRoot, false, true);
		IFileManager::Get().DeleteDirectory(*LegacyDir, false, true);
	};

	FAcLocalAccountScope AccountScope;
	AccountScope.Token = TEXT("v1-00000000000000dd");
	AccountScope.bWritable = true;
	constexpr uint32 CharGid = 0x50000077u;

	UAcUiWindowManager* FirstManager = NewObject<UAcUiWindowManager>();
	FirstManager->GetLayoutProfiles().SetRoot(LayoutRoot);
	FirstManager->ActivateLayoutProfile(AccountScope, CharGid);
	ON_SCOPE_EXIT { FirstManager->GetLayoutProfiles().Deactivate(); };

	UAcInventoryDomain* FirstDomain = NewObject<UAcInventoryDomain>();
	FirstDomain->BindLayoutWindowManagerForTesting(FirstManager);
	int32 Notifications = 0;
	FirstDomain->OnItemIconSizeChanged().AddLambda([&Notifications]() { ++Notifications; });
	TestEqual(TEXT("default shared icon size is Medium (48)"), FirstDomain->GetItemIconSize(), 48);

	// Tooling scope must never write to the player's layout profile.
	{
		FAcUiToolingLayoutScope ToolingScope;
		FirstDomain->SetItemIconSize(32);
	}
	FString OptionValue;
	TestFalse(TEXT("tooling scope writes no icon_size option"),
		FirstManager->GetPanelOption(TEXT("Inventory"), TEXT("icon_size"), OptionValue));
	TestFalse(TEXT("tooling scope queues no layout profile write"),
		FirstManager->GetLayoutProfiles().HasPendingWrite());

	// A real player choice writes panels.Inventory.options.icon_size and survives reload.
	FirstDomain->SetItemIconSize(64);
	TestTrue(TEXT("Large writes icon_size = large"),
		FirstManager->GetPanelOption(TEXT("Inventory"), TEXT("icon_size"), OptionValue) && OptionValue == TEXT("large"));
	TestTrue(TEXT("changing size notifies listeners"), Notifications >= 1);
	TestTrue(TEXT("flush persists the profile"), FirstManager->GetLayoutProfiles().Flush());

	UAcUiWindowManager* ReloadedManager = NewObject<UAcUiWindowManager>();
	ReloadedManager->GetLayoutProfiles().SetRoot(LayoutRoot);
	ReloadedManager->ActivateLayoutProfile(AccountScope, CharGid);
	ON_SCOPE_EXIT { ReloadedManager->GetLayoutProfiles().Deactivate(); };
	UAcInventoryDomain* ReloadedDomain = NewObject<UAcInventoryDomain>();
	ReloadedDomain->BindLayoutWindowManagerForTesting(ReloadedManager);
	TestEqual(TEXT("Large survives a fresh session reload"), ReloadedDomain->GetItemIconSize(), 64);

	// Tooling override changes live size without mutating the layout profile.
	TestEqual(TEXT("tooling override switches live size to Small (32)"), ReloadedDomain->SetToolingItemIconSize(0), 32);
	TestTrue(TEXT("layout profile option remains large"),
		ReloadedManager->GetPanelOption(TEXT("Inventory"), TEXT("icon_size"), OptionValue) && OptionValue == TEXT("large"));
	TestEqual(TEXT("clearing tooling override restores saved Large (64)"), ReloadedDomain->SetToolingItemIconSize(INDEX_NONE), 64);

	// Edit HUD Cancel reverts an icon size change made during the session.
	TestTrue(TEXT("begin Edit HUD session"), ReloadedManager->GetLayoutProfiles().BeginEditSession());
	ReloadedDomain->SetItemIconSize(32);
	TestEqual(TEXT("session preview updates size to Small (32)"), ReloadedDomain->GetItemIconSize(), 32);
	TestTrue(TEXT("cancel Edit HUD session"), ReloadedManager->GetLayoutProfiles().CancelEditSession());
	ReloadedManager->PushLayoutProfile();
	TestEqual(TEXT("Cancel restores Large (64)"), ReloadedDomain->GetItemIconSize(), 64);

	// Medium omits the option from the profile.
	ReloadedDomain->SetItemIconSize(48);
	TestFalse(TEXT("Medium omits icon_size from the layout profile"),
		ReloadedManager->GetPanelOption(TEXT("Inventory"), TEXT("icon_size"), OptionValue));
	TestEqual(TEXT("Medium is active"), ReloadedDomain->GetItemIconSize(), 48);

	// Legacy fallback from presentation-v1.json when the layout profile carries no icon_size,
	// and ResetToGameDefault brings it back to Medium (48).
	UAcInventoryDomain* LegacyWriter = NewObject<UAcInventoryDomain>();
	LegacyWriter->ConfigurePresentationScopeForTesting(LegacyScope);
	LegacyWriter->SetViewPreferences(EAcInventoryView::PhysicalBags, EAcInventorySort::Physical,
		EAcInventoryFilter::All, false, 64);

	UAcUiWindowManager* LegacyManager = NewObject<UAcUiWindowManager>();
	LegacyManager->GetLayoutProfiles().SetRoot(LayoutRoot);
	LegacyManager->ActivateLayoutProfile(AccountScope, 0x50000088u);
	ON_SCOPE_EXIT { LegacyManager->GetLayoutProfiles().Deactivate(); };
	UAcInventoryDomain* LegacyDomain = NewObject<UAcInventoryDomain>();
	LegacyDomain->ConfigurePresentationScopeForTesting(LegacyScope);
	LegacyDomain->BindLayoutWindowManagerForTesting(LegacyManager);
	TestEqual(TEXT("legacy presentation-v1.json icon size applies when profile has none"),
		LegacyDomain->GetItemIconSize(), 64);

	FString ResetError;
	TestTrue(TEXT("ResetToGameDefault succeeds"), LegacyManager->GetLayoutProfiles().ResetToGameDefault(ResetError));
	LegacyManager->PushLayoutProfile();
	TestEqual(TEXT("ResetToGameDefault resets shared icon size back to Medium (48)"),
		LegacyDomain->GetItemIconSize(), 48);
	return true;
}

#endif
