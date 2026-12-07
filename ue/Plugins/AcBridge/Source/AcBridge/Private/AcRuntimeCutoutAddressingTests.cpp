#include "AcRuntimeContentCachePrepare.h"
#include "AcRuntimeTexture.h"
#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeCutoutAddressingTest,
	"Mattekar.Assets.RuntimeTexture.CutoutAddressing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static void AddCutoutTestSection(AcRuntimeContentCachePrivate::FPreparedBoundMesh& Prepared,
	EAcRuntimeMaterialBlendMode BlendMode, int32 TextureIndex, float MaximumUv)
{
	const uint32 FirstIndex = static_cast<uint32>(Prepared.Mesh.Indices.Num());
	Prepared.Mesh.Sections.Add({ 0x08000001u + static_cast<uint32>(Prepared.Mesh.Sections.Num()), FirstIndex, 3 });
	const FVector2f Uvs[] = { FVector2f(0.0f, 0.0f), FVector2f(MaximumUv, 0.0f), FVector2f(MaximumUv, 1.0f) };
	for (const FVector2f& Uv : Uvs)
	{
		Prepared.Mesh.Indices.Add(static_cast<uint32>(Prepared.Mesh.Vertices.Num()));
		Prepared.Mesh.Vertices.Add({ FVector3f::ZeroVector, FVector3f::UnitZ(), Uv });
	}
	AcRuntimeContentCachePrivate::FPreparedMaterial& Material = Prepared.Materials.AddDefaulted_GetRef();
	Material.Binding.BlendMode = BlendMode;
	Material.TextureIndex = TextureIndex;
}

bool FAcRuntimeCutoutAddressingTest::RunTest(const FString&)
{
	AcRuntimeContentCachePrivate::FPreparedBoundMesh Prepared{};
	Prepared.Textures.SetNum(4);
	// 0: a cut-out card; 1: a tiled grille; 2: a card texture also drawn opaque; 3: an opaque card.
	AddCutoutTestSection(Prepared, EAcRuntimeMaterialBlendMode::Masked, 0, 1.0f);
	AddCutoutTestSection(Prepared, EAcRuntimeMaterialBlendMode::Masked, 0, 1.01f);
	AddCutoutTestSection(Prepared, EAcRuntimeMaterialBlendMode::Masked, 1, 3.0f);
	AddCutoutTestSection(Prepared, EAcRuntimeMaterialBlendMode::Masked, 2, 1.0f);
	AddCutoutTestSection(Prepared, EAcRuntimeMaterialBlendMode::Opaque, 2, 1.0f);
	AddCutoutTestSection(Prepared, EAcRuntimeMaterialBlendMode::Opaque, 3, 1.0f);
	AddCutoutTestSection(Prepared, EAcRuntimeMaterialBlendMode::Opaque, INDEX_NONE, 1.0f);
	AcRuntimeContentCachePrivate::ApplyCutoutTextureAddressing(Prepared);
	TestTrue(TEXT("a cut-out card inside the unit square clamps"), Prepared.Textures[0].bClampAddress);
	TestFalse(TEXT("a tiled cut-out keeps wrapping"), Prepared.Textures[1].bClampAddress);
	TestFalse(TEXT("a texture with any non-masked use keeps wrapping"), Prepared.Textures[2].bClampAddress);
	TestFalse(TEXT("an opaque texture keeps wrapping"), Prepared.Textures[3].bClampAddress);

	FAcRuntimeTextureData Data;
	Data.Width = 1;
	Data.Height = 1;
	Data.Mips.Add({ 1, 1, TArray<uint8>({ 0, 0, 0, 255 }) });
	for (const bool bClamp : { false, true })
	{
		Data.bClampAddress = bClamp;
		FString Error;
		TStrongObjectPtr<UTexture2D> Texture(FAcRuntimeTexture::CreateTransient(Data, Error));
		if (TestNotNull(TEXT("world texture builds"), Texture.Get()))
		{
			TestEqual(TEXT("world texture address follows the preparer"),
				Texture->AddressX.GetValue(), bClamp ? TA_Clamp : TA_Wrap);
		}
	}
	return true;
}

#endif
