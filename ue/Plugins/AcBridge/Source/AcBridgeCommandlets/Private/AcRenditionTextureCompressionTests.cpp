// Issue #9946: a saved Rendition texture must not slip in as TC_EditorIcon or silently fall back to
// uncompressed B8G8R8A8 when a block-compressed format was requested. The rule runs here on synthetic
// probe textures; the Rendition save guard (AcReducedLodSectionsSaveGuard) refuses a save it rejects.

#include "AcRenditionTextureCompression.h"

#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"
#include "PixelFormat.h"
#include "TextureResource.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRenditionTextureCompressionRuleTest,
	"Mattekar.Rendering.Presentation.RenditionTextureCompression",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static UTexture2D* MakeProbeTexture(EPixelFormat Format, TextureCompressionSettings Compression, TextureGroup Group)
{
	UTexture2D* Probe = UTexture2D::CreateTransient(8, 8, Format);
	if (Probe)
	{
		Probe->CompressionSettings = Compression;
		Probe->LODGroup = Group;
	}
	return Probe;
}

bool FAcRenditionTextureCompressionRuleTest::RunTest(const FString&)
{
	// 1. Properly compressed BC7 texture passes.
	UTexture2D* GoodBc7 = MakeProbeTexture(PF_BC7, TC_BC7, TEXTUREGROUP_World);
	if (!TestNotNull(TEXT("BC7 probe builds"), GoodBc7))
	{
		return false;
	}
	TestTrue(TEXT("BC7 world texture passes"), AcRenditionTextureCompression::Check(*GoodBc7).IsEmpty());

	// 2. TC_EditorIcon on a world texture is refused unless tagged or in TEXTUREGROUP_UI.
	UTexture2D* EditorIcon = MakeProbeTexture(PF_B8G8R8A8, TC_EditorIcon, TEXTUREGROUP_World);
	if (!TestNotNull(TEXT("TC_EditorIcon probe builds"), EditorIcon))
	{
		return false;
	}
	TestTrue(TEXT("TC_EditorIcon world texture is refused"),
		AcRenditionTextureCompression::Check(*EditorIcon).Contains(TEXT("TC_EditorIcon")));

	EditorIcon->LODGroup = TEXTUREGROUP_UI;
	TestTrue(TEXT("TC_EditorIcon UI texture is exempt"),
		AcRenditionTextureCompression::Check(*EditorIcon).IsEmpty());

	EditorIcon->LODGroup = TEXTUREGROUP_World;
	FMetaData& MetaData = EditorIcon->GetPackage()->GetMetaData();
	MetaData.SetValue(EditorIcon, AcRenditionTextureCompression::MetadataTag, TEXT(""));
	TestFalse(TEXT("empty opt-out reason does not pass"),
		AcRenditionTextureCompression::Check(*EditorIcon).IsEmpty());
	MetaData.SetValue(EditorIcon, AcRenditionTextureCompression::MetadataTag, TEXT("intentional raw test"));
	TestTrue(TEXT("stated opt-out reason passes"),
		AcRenditionTextureCompression::Check(*EditorIcon).IsEmpty());
	MetaData.RemoveValue(EditorIcon, AcRenditionTextureCompression::MetadataTag);

	// 3. Block-compressed setting that silently fell back to PF_B8G8R8A8 is refused.
	UTexture2D* FallbackRaw = MakeProbeTexture(PF_B8G8R8A8, TC_BC7, TEXTUREGROUP_World);
	if (!TestNotNull(TEXT("B8G8R8A8 fallback probe builds"), FallbackRaw))
	{
		return false;
	}
	TestTrue(TEXT("TC_BC7 falling back to PF_B8G8R8A8 is refused"),
		AcRenditionTextureCompression::Check(*FallbackRaw).Contains(TEXT("B8G8R8A8")));

	FallbackRaw->CompressionSettings = TC_Masks;
	TestTrue(TEXT("TC_Masks falling back to PF_B8G8R8A8 is refused"),
		AcRenditionTextureCompression::Check(*FallbackRaw).Contains(TEXT("B8G8R8A8")));

	// 4. Explicit raw displacement setting and the PR #9402 allowlist pass.
	UTexture2D* RawDisplacement = MakeProbeTexture(PF_B8G8R8A8, TC_VectorDisplacementmap, TEXTUREGROUP_World);
	if (!TestNotNull(TEXT("TC_VectorDisplacementmap probe builds"), RawDisplacement))
	{
		return false;
	}
	TestTrue(TEXT("TC_VectorDisplacementmap passes"),
		AcRenditionTextureCompression::Check(*RawDisplacement).IsEmpty());
	TestTrue(TEXT("PR #9402 raw stone normal is on exemption list"),
		AcRenditionTextureCompression::IsExemptPackage(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/T_Stone_normal")));
	TestFalse(TEXT("ordinary Rendition texture is not exempt"),
		AcRenditionTextureCompression::IsExemptPackage(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/T_MerchantPainting")));
	TestFalse(TEXT("converted canyon sprigs texture is not exempt"),
		AcRenditionTextureCompression::IsExemptPackage(TEXT("/Game/Mattekar/Rendition/WorldArt/NorthernDirelands/Textures/T_CanyonSprigs")));

	return true;
}

#endif
