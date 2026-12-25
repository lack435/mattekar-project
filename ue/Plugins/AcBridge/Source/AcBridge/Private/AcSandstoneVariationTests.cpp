#if WITH_DEV_AUTOMATION_TESTS
#include "AcPrimitiveDataSlots.h"
#include "AcSandstoneVariation.h"
#include "Components/StaticMeshComponent.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSandstoneVariationTest,
	"Mattekar.WorldArt.Sandstone.PlacementVariation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSandstoneVariationTest::RunTest(const FString&)
{
	// Expected seeds are independent hashlib.blake2s(digest_size=4) vectors
	// from the accepted Python preview, including ties and negative coordinates.
	const FVector Absolute(2429404.00009155, -1899017.199707, 1200);
	TestEqual(TEXT("accepted medium placement"),
		AcSandstoneVariation::PlacementSeed(0x020006D1, Absolute), uint16(46744));
	TestEqual(TEXT("direct-model identity has its own variation"),
		AcSandstoneVariation::PlacementSeed(0x01000FA0, Absolute), uint16(22140));
	TestEqual(TEXT("positive half-centimetre ties round to even"),
		AcSandstoneVariation::PlacementSeed(0x020005CE, FVector(.5, 1.5, -2.5)), uint16(16191));
	TestEqual(TEXT("negative half-centimetre ties round to even"),
		AcSandstoneVariation::PlacementSeed(0x020005CE, FVector(-.5, -1.5, 2.5)), uint16(1915));
	// The accepted placement as the client and the streamer carry it: landblock 0x7E62
	// plus float landblock-local metres.
	constexpr uint32 Landblock = 0x7E62;
	const FVector Local(102.04f, 174.172f, 12.f);
	TestEqual(TEXT("native placement reconstructs the accepted seed"),
		AcSandstoneVariation::PlacementSeed(0x020006D1,
			AcSandstoneVariation::NativeAbsoluteCentimetres(Landblock, Local)), uint16(46744));
	// 24192 + 102.00498 m is 2429400.498 cm, but a float sum lands on 2429400.586 and
	// rounds a centimetre away, giving a mirrored rock another seed than its streamed copy.
	TestEqual(TEXT("landblock and local metres sum in double"),
		AcSandstoneVariation::NativeAbsoluteCentimetres(Landblock, FVector(102.00498f, 0.f, 0.f)).X,
		2429400.498, .01);
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>();
	Component->SetCustomPrimitiveDataFloat(0, .25f);
	Component->SetCustomPrimitiveDataFloat(6, .75f);
	AcSandstoneVariation::BindStatic(*Component, 0x020006D1, Landblock, Local);
	const TArray<float>& Data = Component->GetCustomPrimitiveData().Data;
	TestEqual(TEXT("native primitive value retained"), Data[0], .25f);
	TestEqual(TEXT("neighbouring primitive value retained"), Data[6], .75f);
	TestEqual(TEXT("static placement binds the native placement's seed"), Data[AcPrimitiveDataSlots::SandstoneSeed], 46744.f);
	TestFalse(TEXT("unrelated gray cave rock excluded"), AcSandstoneVariation::IsSupported(0x020005C9));
	return true;
}
#endif
