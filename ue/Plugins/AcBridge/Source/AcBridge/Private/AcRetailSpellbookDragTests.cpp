#if WITH_DEV_AUTOMATION_TESTS

#include "AcRetailSpellbookDomain.h"
#include "AcSpellbookRetailLayout.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailSpellbookDragIdentityTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SpellbookDragIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailSpellbookDragIdentityTest::RunTest(const FString&)
{
	UAcRetailSpellbookDomain* Domain = NewObject<UAcRetailSpellbookDomain>();
	constexpr int64 ArmorOther = 23;
	constexpr int64 FlameBolt = 27;
	constexpr uint32 List = AcSpellbookRetail::SpellList;
	Domain->SetOpen(true);
	Domain->RowSpells = {ArmorOther, FlameBolt};
	Domain->HandleSlotPressed(List, 0);
	Domain->RowSpells.RemoveAt(0);
	TestEqual(TEXT("A row rebuilt between press and drag cannot substitute another spell"),
		Domain->TakePressedSpellForDrag(List, 0), int64{0});

	Domain->HandleSlotPressed(List, 0);
	TestEqual(TEXT("A fresh press can drag the now visible spell"),
		Domain->TakePressedSpellForDrag(List, 0), FlameBolt);
	TestEqual(TEXT("A press starts at most one drag"), Domain->TakePressedSpellForDrag(List, 0), int64{0});
	return true;
}

#endif
