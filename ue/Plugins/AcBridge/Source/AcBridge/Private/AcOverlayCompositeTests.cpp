#include "AcBridgeReaderTypes.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOverlayUnpremultiplyTest,
	"Mattekar.Overlay.UnpremultiplyExact",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The reciprocal-table un-premultiply must reproduce the integer division it replaced for every
// (channel, alpha) pair, or the composited HUD colors drift from what the client drew.
bool FAcOverlayUnpremultiplyTest::RunTest(const FString&)
{
	int32 Mismatches = 0;
	for (uint32 A = 1; A < 256; ++A)
	{
		for (uint32 C = 0; C < 256; ++C)
		{
			const uint32 Expected = FMath::Min(255u, C * 255u / A);
			if (AcOverlayUnpremultiply(C, A) != Expected) { ++Mismatches; }
		}
	}
	TestEqual(TEXT("every channel/alpha pair matches the division"), Mismatches, 0);
	TestEqual(TEXT("full alpha is the identity"), static_cast<uint32>(AcOverlayUnpremultiply(137, 255)), 137u);
	TestEqual(TEXT("over-bright premultiplied color clamps"), static_cast<uint32>(AcOverlayUnpremultiply(200, 100)), 255u);
	// UpdateOverlay copies an all-zero pixel straight through, which holds only while it has no
	// coverage in either blend mode.
	TestEqual(TEXT("an empty premultiplied pixel has no coverage"),
		static_cast<uint32>(AcOverlayCoverageAlpha(0, 0, 0, 0, true)), 0u);
	TestEqual(TEXT("an empty straight pixel has no coverage"),
		static_cast<uint32>(AcOverlayCoverageAlpha(0, 0, 0, 0, false)), 0u);
	return true;
}
#endif
