#include "AcRuntimeSkeletalAssembly.h"
#include "AcTextureBorderClamp.h"
#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTextureBorderClampTest,
	"Mattekar.Assets.RuntimeTexture.BorderClamp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTextureBorderClampTest::RunTest(const FString&)
{
	// A flat strip of a face: U and V run border to border and never meet.
	TArray<FAcTextureCorner> Strip;
	for (const FVector2f& Uv : { FVector2f(0.0f, 0.0f), FVector2f(1.0f, 0.0f), FVector2f(1.0f, 1.0f), FVector2f(0.0f, 1.0f) })
	{
		Strip.Add({ FVector3f(10.0f * Uv.X, 0.0f, 10.0f * Uv.Y), Uv });
	}
	const FAcTextureBorderClamp Face = FAcTextureBorderClamp::Find(Strip);
	TestTrue(TEXT("a face strip clamps across"), Face.bU);
	TestTrue(TEXT("a face strip clamps along"), Face.bV);

	// A three-sided sleeve: U goes once around and its last edge is its first.
	TArray<FAcTextureCorner> Sleeve;
	for (int32 Side = 0; Side <= 3; ++Side)
	{
		const float Angle = UE_TWO_PI * static_cast<float>(Side % 3) / 3.0f;
		for (const float V : { 0.0f, 1.0f })
		{
			Sleeve.Add({ FVector3f(5.0f * FMath::Cos(Angle), 5.0f * FMath::Sin(Angle), 20.0f * V),
				FVector2f(static_cast<float>(Side) / 3.0f, V) });
		}
	}
	const FAcTextureBorderClamp Around = FAcTextureBorderClamp::Find(Sleeve);
	TestFalse(TEXT("a sleeve keeps wrapping around the arm"), Around.bU);
	TestTrue(TEXT("a sleeve clamps along the arm"), Around.bV);

	Strip[1].Uv.X = 3.0f;
	TestFalse(TEXT("a tiled part keeps wrapping"), FAcTextureBorderClamp::Find(Strip).bU);
	TestFalse(TEXT("no geometry keeps wrapping"), FAcTextureBorderClamp::Find(TConstArrayView<FAcTextureCorner>()).bU);

	// Parts that share a surface on a Restored outfit: the foot tiles what the head and shin do not.
	TArray<FAcRuntimeSkeletalMaterialSlot> Slots;
	Slots.SetNum(3);
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		Slots[Index].PartIndex = Index;
		Slots[Index].Binding.SurfaceId = 0x08000001u;
	}
	Slots[0].BorderClamp = { true, true };
	Slots[1].BorderClamp = { false, true };
	const auto FindShared = [&Slots](int32 Part) { return FAcRuntimeSkeletalMaterialSlot::FindSharedBorderClamp(Slots, 0x08000001u, Part); };
	TestTrue(TEXT("one part answers for itself"), FindShared(0).bU);
	TestFalse(TEXT("an axis any part wraps, wraps for all"), Slots[0].BorderClamp.Combine(FindShared(1)).bU);
	TestTrue(TEXT("an axis both parts end on clamps"), Slots[0].BorderClamp.Combine(FindShared(1)).bV);
	TestFalse(TEXT("every slot of a mesh counts"), FindShared(INDEX_NONE).bV);
	TestFalse(TEXT("a part without the surface wraps"), FindShared(7).bU);

	FAcRuntimePaletteIndexMap Map;
	Map.Width = 2;
	Map.Height = 1;
	Map.Indices = { 0, 1 };
	const uint32 Colors[] = { 0xFF102030u, 0xFF405060u };
	const UTexture2D* Texture = BuildRuntimeRecolorTexturePixels(Map, Colors, 2, false, false, false, Around);
	if (TestNotNull(TEXT("the recoloured texture builds"), Texture))
	{
		TestEqual(TEXT("a joined axis wraps"), Texture->AddressX.GetValue(), TA_Wrap);
		TestEqual(TEXT("an open axis clamps"), Texture->AddressY.GetValue(), TA_Clamp);
	}
	return true;
}

#endif
