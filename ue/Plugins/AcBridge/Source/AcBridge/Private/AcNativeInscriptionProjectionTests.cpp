#include "AcNativeInscriptionProjection.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeInscriptionProjectionTest,
	"Mattekar.UI.Inventory.Inscription.NativeProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeInscriptionProjectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcCore::FInscriptionAppraisal Source;
	Source.ItemId = 0x80000001;
	Source.Generation = 7;
	Source.bSuccessful = true;
	Source.bInscribable = true;
	Source.bScribeIsPlayer = true;
	Source.Text = "Caf\xE9\nwords ";
	Source.ScribeName = "Player";
	const FAcItemDetailRecordState Detail = AcProjectNativeInscription(Source, 3);
	TestEqual(TEXT("Text is decoded from the retail code page without trimming"), Detail.Text, FString(TEXT("Caf\u00E9\nwords ")));
	TestEqual(TEXT("Original scribe is projected"), Detail.Extras.Inscription.ScribeName, FString(TEXT("Player")));
	TestEqual(TEXT("Fresh source generation"), Detail.DetailGeneration, 7u);
	TestEqual(TEXT("Player epoch"), Detail.PlayerEpoch, 3u);
	TestTrue(TEXT("Owned scribe flag reaches the menu"), Detail.Extras.Inscription.Has(AC_ITEM_INSCRIPTION_SCRIBE_IS_PLAYER));
	Source.bTruncated = true;
	TestTrue(TEXT("Truncated appraisal blocks editing"),
		(AcProjectNativeInscription(Source, 3).Flags & AC_ITEM_DETAIL_FLAG_TEXT_TRUNCATED) != 0);
	Source.bTruncated = false;
	Source.ScribeName.assign(32, '\xE9');
	TestTrue(TEXT("Scribe capacity is measured in projected UTF-8 bytes"),
		(AcProjectNativeInscription(Source, 3).Flags & AC_ITEM_DETAIL_FLAG_TEXT_TRUNCATED) != 0);
	Source.bSuccessful = false;
	TestFalse(TEXT("Failure cannot authorize a write using old inscription data"),
		AcProjectNativeInscription(Source, 3).Extras.Inscription.Has(AC_ITEM_INSCRIPTION_READ));
	return true;
}

#endif
