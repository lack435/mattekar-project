#if WITH_DEV_AUTOMATION_TESTS

#include "AcShadowCasterRefresh.h"
#include "Containers/Ticker.h"
#include "Misc/AutomationTest.h"
#include "Scalability.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShadowCasterRefreshTest,
	"Mattekar.Settings.Shadows.TurningShadowsOnReAddsExistingCasters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShadowCasterRefreshTest::RunTest(const FString&)
{
	// While the editor previews temporary levels, GetQualityLevels answers the backup, so restoring it
	// would overwrite the preview.
	if (Scalability::IsTemporaryQualityLevelActive())
	{
		AddInfo(TEXT("Skipped: temporary scalability levels are active"));
		return true;
	}
	const Scalability::FQualityLevels Original = Scalability::GetQualityLevels();
	Scalability::FQualityLevels Quality = Original;
	auto ApplyShadows = [&Quality](int32 Tier)
	{
		Quality.ShadowQuality = Tier;
		Scalability::SetQualityLevels(Quality, true);
	};
	// The refresh runs on the next core tick, as it does in play.
	ApplyShadows(3);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	const int32 Start = AcShadowCasterRefresh::GetRefreshCount();

	ApplyShadows(2);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	TestEqual(TEXT("Moving between two shadowed tiers re-adds nothing"), AcShadowCasterRefresh::GetRefreshCount(), Start);

	ApplyShadows(0);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	TestEqual(TEXT("Turning shadows off re-adds nothing"), AcShadowCasterRefresh::GetRefreshCount(), Start);

	ApplyShadows(3);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	TestEqual(TEXT("Turning shadows on from Low re-adds every primitive once"),
		AcShadowCasterRefresh::GetRefreshCount(), Start + 1);

	// Off and on twice before a tick still costs one refresh.
	ApplyShadows(0);
	ApplyShadows(1);
	ApplyShadows(0);
	ApplyShadows(3);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	TestEqual(TEXT("Several changes in one frame refresh once"), AcShadowCasterRefresh::GetRefreshCount(), Start + 2);

	Scalability::SetQualityLevels(Original, true);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	return true;
}

#endif
