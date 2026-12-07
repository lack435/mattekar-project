#include "AcSettingsModel.h"
#include "AcVideoMemoryEstimate.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVideoMemoryEstimateTest,
	"AcBridge.VideoMemory.Estimate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #4679: the meter shows the live use, less the modelled cost of the settings in force, plus the draft's; before the
// world, the model alone over its world baseline. It bands the result against the budget Windows gives the game.
bool FAcVideoMemoryEstimateTest::RunTest(const FString& Parameters)
{
	constexpr uint64 MB = 1024ull * 1024ull;
	FAcVideoMemoryModel Model;
	Model.GroupMegabytes.Add(TEXT("Shadow"), {0.0, 100.0, 250.0, 500.0});
	Model.GroupMegabytes.Add(TEXT("Landscape"), {0.0, 200.0, 400.0, 800.0});
	Model.InternalPixelBytes = 100.0;
	Model.OutputPixelBytes = 20.0;
	Model.WorldBaselineMegabytes = 3000.0;

	FMattekarEngineSettingsValues High;
	High.SetQualityLevel(2);
	High.Resolution = FIntPoint(1000, 1000);
	High.ResolutionScale = 50.0f;
	// 250 + 400, plus a quarter of a million internal pixels at 100 B and a million output pixels at 20 B.
	const double HighCost = 650.0 + (250000.0 * 100.0 + 1000000.0 * 20.0) / MB;
	TestTrue(TEXT("groups and pixels add up"), FMath::IsNearlyEqual(Model.CostMegabytes(High), HighCost, 1e-6));
	FMattekarEngineSettingsValues Ultra = High;
	Ultra.SetQualityLevel(3);

	FAcVideoMemoryReading Live;
	Live.BudgetBytes = 8000 * MB;
	Live.UsageBytes = 5000 * MB;
	const FAcVideoMemoryEstimate Same = AcVideoMemory::Estimate(Model, Live, true, High, High);
	TestEqual(TEXT("the settings in force read as the live use"), Same.Bytes, Live.UsageBytes);
	TestFalse(TEXT("measured, not approximate"), Same.bApproximate);
	const FAcVideoMemoryEstimate Raised = AcVideoMemory::Estimate(Model, Live, true, High, Ultra);
	TestEqual(TEXT("a draft adds its modelled difference"), Raised.Bytes, (5000ull + 650ull) * MB);
	const FAcVideoMemoryEstimate Before = AcVideoMemory::Estimate(Model, Live, false, High, Ultra);
	TestTrue(TEXT("before the world, the model over its baseline, approximate"), Before.bApproximate &&
		FMath::IsNearlyEqual(double(Before.Bytes) / MB, 3000.0 + Model.CostMegabytes(Ultra), 0.01));

	TestTrue(TEXT("below 80% fits"), AcVideoMemory::BandFor(79, 100) == EAcVideoMemoryBand::Comfortable);
	TestTrue(TEXT("80 to 90% is tight"), AcVideoMemory::BandFor(80, 100) == EAcVideoMemoryBand::Tight &&
		AcVideoMemory::BandFor(90, 100) == EAcVideoMemoryBand::Tight);
	TestTrue(TEXT("past 90% is over"), AcVideoMemory::BandFor(91, 100) == EAcVideoMemoryBand::Over);
	TestTrue(TEXT("no reading, no band"), AcVideoMemory::Estimate(Model, FAcVideoMemoryReading(), true, High, Ultra).Band ==
		EAcVideoMemoryBand::Unknown);

	// The ini rows: four levels a group; a malformed row is left out rather than guessed.
	const FString Section = TEXT("Mattekar.VideoMemoryTest");
	GConfig->SetString(*Section, TEXT("Shadow"), TEXT("0 64 128 512"), GScalabilityIni);
	GConfig->SetString(*Section, TEXT("Texture"), TEXT("0 1 2"), GScalabilityIni);
	GConfig->SetDouble(*Section, TEXT("InternalPixelBytes"), 90.0, GScalabilityIni);
	GConfig->SetDouble(*Section, TEXT("WorldBaselineMB"), 2500.0, GScalabilityIni);
	const FAcVideoMemoryModel Loaded = FAcVideoMemoryModel::Load(Section, GScalabilityIni);
	GConfig->EmptySection(*Section, GScalabilityIni);
	const TArray<double, TInlineAllocator<4>>* Shadow = Loaded.GroupMegabytes.Find(TEXT("Shadow"));
	TestTrue(TEXT("a group row reads"), Shadow && Shadow->Num() == 4 && (*Shadow)[3] == 512.0);
	TestFalse(TEXT("a row without four levels is left out"), Loaded.GroupMegabytes.Contains(TEXT("Texture")));
	TestTrue(TEXT("the pixel and baseline values read"), Loaded.InternalPixelBytes == 90.0 && Loaded.WorldBaselineMegabytes == 2500.0);
	return true;
}
#endif
