#include "AcRetailCombatPanelDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCombatPanelRetailLayout.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcUiModel.h"
#include "Algo/Transform.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewFavoriteShortcutsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.FavoriteShortcuts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewFavoriteShortcutsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcRetailCombatPanelDomain* Panel = NewObject<UAcRetailCombatPanelDomain>();
	FAcUiActionBarState Bar;
	Bar.bValid = true;
	Bar.bSpellsValid = true;
	Bar.Presentation = EAcUiActionBarPresentation::Spell;
	Bar.Tabs.SetNum(2);
	TArray<FAcUiActionBarSpell>& Favorites = Bar.Tabs[0].Spells;
	Favorites.SetNum(3);
	for (int32 Index = 0; Index < Favorites.Num(); ++Index)
	{
		Favorites[Index].SpellId = Index + 1;
		Favorites[Index].IconId = Index + 1;
	}
	const auto ReadNumbers = [&Panel, &Bar]()
	{
		Panel->ObserveSpellShortcuts(Bar);
		const TArray<FAcOriginalViewItemSlot> Slots = AcCombatPanelRetail::BuildFavoriteSlots(Bar,
			Panel->bNumberEmptyFavoritePlaces);
		TArray<int32> Numbers;
		Algo::Transform(Slots, Numbers, &FAcOriginalViewItemSlot::ShortcutNumber);
		return Numbers;
	};
	const TArray<int32> SavedNumbers = {0, 1, 2};
	const TArray<int32> RefreshedNumbers = {0, 1, 2, 3, 4, 5, 6, 7, 8};
	TestTrue(TEXT("Loading three saved favorites numbers only their places"), ReadNumbers() == SavedNumbers);
	Bar.Tabs[0].SelectedSpellId = Favorites[1].SpellId;
	TestTrue(TEXT("Selecting a favorite leaves the empty places plain"), ReadNumbers() == SavedNumbers);
	Favorites.Swap(0, 1);
	TestTrue(TEXT("Reordering the favorites refreshes numbers on all nine places"), ReadNumbers() == RefreshedNumbers);
	Panel->OnBridgeLost();
	TestTrue(TEXT("A new login starts with only saved favorites numbered"), ReadNumbers() == SavedNumbers);
	Bar.ActiveTab = 1;
	TestTrue(TEXT("Changing to an empty tab refreshes all nine badges"), ReadNumbers() == RefreshedNumbers);
	Bar.ActiveTab = 0;
	Favorites.SetNum(12);
	const TArray<int32> LongTabNumbers = {0, 1, 2, 3, 4, 5, 6, 7, 8, -1, -1, -1};
	TestTrue(TEXT("All favorites are kept, with badges only through the ninth place"), ReadNumbers() == LongTabNumbers);
	return true;
}

#endif
