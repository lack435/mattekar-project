#include "AcPayloadTextureBakeCommandlet.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DDSFile.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

THIRD_PARTY_INCLUDES_START
#define BCDEC_STATIC
#define BCDEC_IMPLEMENTATION
#include "../../AcBridge/Private/third_party/bcdec/bcdec.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPayloadTextureBakeValuesTest,
	"AcBridge.PayloadTextureBake.KeepsStoredValues", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An 8x8 PNG of one colour.
static bool AcWriteFlatPng(const FString& Path, const FColor Color)
{
	FImage Image(8, 8, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	for (FColor& Pixel : Image.AsBGRA8())
	{
		Pixel = Color;
	}
	return FImageUtils::SaveImageByExtension(*Path, Image);
}

// The first texel of mip 0 of a baked map, decoded (BC4 as grey).
static bool AcFirstBakedTexel(const FString& Path, FColor& OutColor)
{
	TArray64<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		return false;
	}
	const TUniquePtr<UE::DDS::FDDSFile> Dds(UE::DDS::FDDSFile::CreateFromDDSInMemory(Bytes.GetData(), Bytes.Num()));
	if (!Dds || Dds->MipCount == 0)
	{
		return false;
	}
	uint8 Decoded[4 * 4 * 4] = {};
	if (Dds->DXGIFormat == UE::DDS::EDXGIFormat::BC4_UNORM)
	{
		bcdec_bc4(Dds->Mips[0].Data, Decoded, 4);
		OutColor = FColor(Decoded[0], Decoded[0], Decoded[0], 255);
		return true;
	}
	bcdec_bc7(Dds->Mips[0].Data, Decoded, 4 * 4);
	OutColor = FColor(Decoded[0], Decoded[1], Decoded[2], Decoded[3]);
	return true;
}

static bool AcNear(const FColor A, const FColor B)
{
	return FMath::Abs(A.R - B.R) <= 2 && FMath::Abs(A.G - B.G) <= 2 && FMath::Abs(A.B - B.B) <= 2;
}

// #4394: the bake keeps every map's stored values, colour and data alike, so the DDS draws (and item recolour reads)
// what the PNG did. A data map is not converted from sRGB to linear: mid-grey stays 128, not 55.
bool FAcPayloadTextureBakeValuesTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("PayloadTextureBake"), FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	const FColor BaseColor(145, 138, 122, 255);
	const FColor Normal(128, 64, 200, 255);
	const FColor Roughness(90, 90, 90, 255);
	if (!TestTrue(TEXT("fixture written"),
		AcWriteFlatPng(FPaths::Combine(Root, TEXT("base-color.png")), BaseColor) &&
		AcWriteFlatPng(FPaths::Combine(Root, TEXT("normal.png")), Normal) &&
		AcWriteFlatPng(FPaths::Combine(Root, TEXT("roughness.png")), Roughness)))
	{
		return false;
	}
	UAcPayloadTextureBakeCommandlet* Commandlet = NewObject<UAcPayloadTextureBakeCommandlet>();
	if (!TestEqual(TEXT("bake succeeds"), Commandlet->Main(FString::Printf(TEXT("-Directory=\"%s\""), *Root)), 0))
	{
		return false;
	}
	struct FExpected { const TCHAR* File; FColor Color; };
	for (const FExpected& Map : {FExpected{TEXT("base-color.dds"), BaseColor}, FExpected{TEXT("normal.dds"), Normal},
		FExpected{TEXT("roughness.dds"), Roughness}})
	{
		FColor Texel;
		if (TestTrue(FString::Printf(TEXT("%s decodes"), Map.File), AcFirstBakedTexel(FPaths::Combine(Root, Map.File), Texel)))
		{
			TestTrue(FString::Printf(TEXT("%s keeps its stored value (%s, baked %s)"), Map.File, *Map.Color.ToString(),
				*Texel.ToString()), AcNear(Texel, Map.Color));
		}
	}
	return true;
}

#endif
