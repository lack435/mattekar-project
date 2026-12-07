#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeOriginalViewFrame.h"
#include "AcNativeRenderDegrades.h"
#include "AcOriginalViewScenery.h"
#include "Misc/AutomationTest.h"
#include "Util/AcParticleDegradeMath.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewSceneryDegradeCellTest,
	"Mattekar.OriginalView.Scenery.DegradeCell", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcOriginalViewSceneryDegradeCellTest::RunTest(const FString&)
{
	const FVector Placement(9000, -16200, 2000);
	const FVector Viewer(10212, -37520, 2365);
	const TOptional<FVector> CellOffset = AcOriginalView::FindFarSceneryCellViewerOffset(Placement, Viewer);
	if (!TestTrue(TEXT("distant scenery uses the landcell center"), CellOffset.IsSet()))
	{
		return false;
	}
	TestEqual(TEXT("shared viewer offset is planar and uses the reflected cell center"),
		CellOffset.GetValue(), FVector(1812, -21920, 0));

	const FAcParticleViewSettings Settings{true, false, -1, 50, 1, 2500};
	FAcParticleDrawPolicy Policy{};
	Policy.DegradeLevels = {{0x01000001, 1, 25, 50, 100}, {0x01000002, 1, 50, 100, 200}};
	TestEqual(TEXT("scaled shared distance selects the farther model"),
		AcUtil::ParticleDegradeLevel(Policy, static_cast<float>(CellOffset.GetValue().Size() / 100.0), 1.4309771f, Settings), 1);
	TestFalse(TEXT("a cell exactly 50 metres away uses the ordinary object route"),
		AcOriginalView::FindFarSceneryCellViewerOffset(Placement, FVector(13400, -15600, 10000)).IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewMapDegradesTest,
	"Mattekar.OriginalView.Scenery.MapDegrades", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcOriginalViewMapDegradesTest::RunTest(const FString&)
{
	const AcParticleRenderPolicy WorldPolicy{AC_PARTICLE_RENDER_POLICY_VALID, -1, 0.0f, 0.0f, 625.0f};
	FAcParticleDrawPolicy Models{};
	Models.DegradeLevels = {{0x01000001, 1, 25, 50, 100}, {0x01000002, 1, 50, 100, 200}};
	const auto SelectDistanceLevel = [&WorldPolicy, &Models](const FAcNativeOriginalViewFrame& Frame)
	{
		const AcParticleRenderPolicy Policy = AcNativeRenderDegrades::ApplyOriginalViewMode(WorldPolicy, &Frame);
		return AcUtil::ParticleDegradeLevel(Models, 80.0f, 1.0f, AcOriginalView::OrdinaryDegradeSettings(Policy));
	};
	FAcNativeOriginalViewFrame Frame;
	Frame.bIncludeOriginalView = true;
	TestEqual(TEXT("an unresolved Original View uses world detail"), SelectDistanceLevel(Frame), 1);
	Frame.Viewer = FAcNativeViewerPose{};
	TestEqual(TEXT("distant Follow scenery chooses the farther model"), SelectDistanceLevel(Frame), 1);
	Frame.Viewer->View = EAcCameraView::Map;
	TestEqual(TEXT("Map selects the first detail row at the same distance"), SelectDistanceLevel(Frame), 0);
	Frame.bIncludeOriginalView = false;
	TestEqual(TEXT("a retained Original View Map pose does not affect Remastered"), SelectDistanceLevel(Frame), 1);
	Frame.bIncludeOriginalView = true;
	Frame.Viewer->View = EAcCameraView::Follow;
	TestEqual(TEXT("leaving Map restores distance detail"), SelectDistanceLevel(Frame), 1);
	return true;
}

#endif
