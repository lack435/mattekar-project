#include "AcRuntimeContentArchive.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeStaticMesh.h"
#include "AcRuntimeTexture.h"
#include "AcTestScratch.h"

#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Engine/Texture2D.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

#if WITH_DEV_AUTOMATION_TESTS

static void WriteTestLittle16(TArray<uint8>& Bytes, int32 Offset, uint16 Value)
{
	Bytes[Offset] = static_cast<uint8>(Value);
	Bytes[Offset + 1] = static_cast<uint8>(Value >> 8);
}

static void WriteTestLittle32(TArray<uint8>& Bytes, int32 Offset, uint32 Value)
{
	for (int32 Index = 0; Index < 4; ++Index)
	{
		Bytes[Offset + Index] = static_cast<uint8>(Value >> (Index * 8));
	}
}

static uint32 ReadTestLittle32(const TArray<uint8>& Bytes, int32 Offset)
{
	return static_cast<uint32>(Bytes[Offset]) |
		(static_cast<uint32>(Bytes[Offset + 1]) << 8) |
		(static_cast<uint32>(Bytes[Offset + 2]) << 16) |
		(static_cast<uint32>(Bytes[Offset + 3]) << 24);
}

static TArray<uint8> BuildTestActxV2()
{
	TArray<uint8> Bytes;
	Bytes.SetNumZeroed(168);
	FMemory::Memcpy(Bytes.GetData(), "ACTX", 4);
	WriteTestLittle16(Bytes, 4, 2);
	WriteTestLittle32(Bytes, 8, 64);
	WriteTestLittle32(Bytes, 12, 2);
	WriteTestLittle32(Bytes, 16, 8);
	WriteTestLittle32(Bytes, 20, 4);
	WriteTestLittle32(Bytes, 24, 1);
	WriteTestLittle32(Bytes, 28, 4);
	WriteTestLittle32(Bytes, 32, 16);
	WriteTestLittle32(Bytes, 36, 64);
	WriteTestLittle32(Bytes, 40, 128);
	WriteTestLittle32(Bytes, 44, 40);
	const uint32 Widths[] = { 8, 4, 2, 1 };
	const uint32 Heights[] = { 4, 2, 1, 1 };
	const uint32 Offsets[] = { 128, 144, 152, 160 };
	const uint32 Sizes[] = { 16, 8, 8, 8 };
	for (int32 MipIndex = 0; MipIndex < 4; ++MipIndex)
	{
		const int32 Entry = 64 + MipIndex * 16;
		WriteTestLittle32(Bytes, Entry, Widths[MipIndex]);
		WriteTestLittle32(Bytes, Entry + 4, Heights[MipIndex]);
		WriteTestLittle32(Bytes, Entry + 8, Offsets[MipIndex]);
		WriteTestLittle32(Bytes, Entry + 12, Sizes[MipIndex]);
	}
	return Bytes;
}

static TArray<uint8> BuildTestAcmbV1()
{
	TArray<uint8> Bytes;
	Bytes.SetNumZeroed(64);
	FMemory::Memcpy(Bytes.GetData(), "ACMB", 4);
	WriteTestLittle16(Bytes, 4, 1);
	WriteTestLittle32(Bytes, 8, 64);
	WriteTestLittle32(Bytes, 12, 0x08000001);
	WriteTestLittle32(Bytes, 16, 0x314);
	WriteTestLittle32(Bytes, 20, 0x05000002);
	WriteTestLittle32(Bytes, 24, 0x04000003);
	WriteTestLittle32(Bytes, 28, 0);
	const float Values[] = {0.25f, 0.5f, 0.75f};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		uint32 Bits = 0;
		FMemory::Memcpy(&Bits, &Values[Index], sizeof(Bits));
		WriteTestLittle32(Bytes, 32 + Index * 4, Bits);
	}
	WriteTestLittle32(
		Bytes, 44, static_cast<uint32>(EAcRuntimeMaterialBlendMode::Translucent));
	WriteTestLittle32(Bytes, 48, 1);
	return Bytes;
}

// A canonical ACMB v2 additive binding (Base1Image | Alpha | Additive) carrying the given policy word
// at offset 52. Used to exercise the linear-additive-transfer policy round-trip and its validation.
static TArray<uint8> BuildTestAcmbV2(uint32 Policy)
{
	TArray<uint8> Bytes;
	Bytes.SetNumZeroed(64);
	FMemory::Memcpy(Bytes.GetData(), "ACMB", 4);
	WriteTestLittle16(Bytes, 4, 2);
	WriteTestLittle32(Bytes, 8, 64);
	WriteTestLittle32(Bytes, 12, 0x08000001);
	WriteTestLittle32(Bytes, 16, 0x10102); // Base1Image | Alpha | Additive
	WriteTestLittle32(Bytes, 20, 0x06000002);
	WriteTestLittle32(Bytes, 24, 0);
	WriteTestLittle32(Bytes, 28, 0);
	const float Values[] = {0.0f, 0.0f, 1.0f};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		uint32 Bits = 0;
		FMemory::Memcpy(&Bits, &Values[Index], sizeof(Bits));
		WriteTestLittle32(Bytes, 32 + Index * 4, Bits);
	}
	WriteTestLittle32(Bytes, 44, static_cast<uint32>(EAcRuntimeMaterialBlendMode::Additive));
	WriteTestLittle32(Bytes, 48, 0); // TextureFlags: not inverted
	WriteTestLittle32(Bytes, 52, Policy);
	return Bytes;
}

static void TestDigest(const TArray<uint8>& Bytes, int32 Offset, int32 Count, uint8 Out[32])
{
	SHA256(Bytes.GetData() + Offset, static_cast<size_t>(Count), Out);
}

static void RehashTestIndexAndHeader(TArray<uint8>& Bytes)
{
	// Load hashes the whole index (RecordCount * EntryBytes bytes at offset 256, compared to the
	// digest at offset 136). Derive that length from the header's record count (offset 64) rather
	// than a fixed literal: a stale length recomputes a wrong index digest, so a mutated fixture then
	// fails Load on the hash instead of on the mutation under test.
	uint64 RecordCount = 0;
	for (int32 ByteIndex = 0; ByteIndex < 8; ++ByteIndex)
	{
		RecordCount |= static_cast<uint64>(Bytes[64 + ByteIndex]) << (ByteIndex * 8);
	}
	const int32 IndexBytes = static_cast<int32>(RecordCount * 96);
	uint8 Digest[32]{};
	TestDigest(Bytes, 256, IndexBytes, Digest);
	FMemory::Memcpy(Bytes.GetData() + 136, Digest, 32);
	TestDigest(Bytes, 0, 200, Digest);
	FMemory::Memcpy(Bytes.GetData() + 200, Digest, 32);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeContentArchiveTest,
	"Mattekar.Distribution.EditorlessArchive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeContentArchiveTest::RunTest(const FString&)
{
	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("runtime_content"),
		TEXT("fixtures"), TEXT("synthetic.accontent")));
	FString Error;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
		FAcRuntimeContentArchive::Load(Fixture, Error);
	TestTrue(TEXT("datpipe archive fixture loads"), Archive.IsValid());
	TestEqual(TEXT("load diagnostic"), Error, FString());
	if (!Archive)
	{
		return false;
	}
	TestEqual(TEXT("record count"), Archive->GetRecordCount(), 5);
	TArray<uint8> Unsupported;
	TestTrue(TEXT("explicit unsupported source reads"), Archive->Read(
		EAcRuntimeContentKind::Unsupported, 0x01001646, 0, Unsupported, Error));
	TestEqual(TEXT("explicit unsupported payload bytes"), Unsupported.Num(), 32);
	if (Unsupported.Num() == 32)
	{
		TestTrue(TEXT("explicit unsupported ACUR magic"),
			FMemory::Memcmp(Unsupported.GetData(), "ACUR", 4) == 0);
		TestEqual(TEXT("explicit unsupported no-triangle reason"),
			ReadTestLittle32(Unsupported, 16), 1u);
	}

	TArray<uint8> Texture;
	TestTrue(TEXT("texture fixture reads"), Archive->Read(
		EAcRuntimeContentKind::Texture2D, 0x06000001, 0, Texture, Error));
	FAcRuntimeTextureData TextureData;
	TestTrue(TEXT("texture payload decodes"),
		FAcRuntimeTexture::Decode(Texture, TextureData, Error));
	TestEqual(TEXT("texture width"), TextureData.Width, 2);
	TestEqual(TEXT("texture height"), TextureData.Height, 2);
	TestEqual(TEXT("texture mip count"), TextureData.Mips.Num(), 1);
	TestEqual(TEXT("texture BGRA byte count"), TextureData.Mips[0].Bytes.Num(), 16);
	TArray<uint8> PaletteTexture;
	TArray<uint8> InvertedPaletteTexture;
	TestTrue(TEXT("palette variant texture reads"), Archive->Read(
		EAcRuntimeContentKind::Texture2D, 0x06000001, 0x04000003,
		PaletteTexture, Error));
	TestTrue(TEXT("high-bit inverted palette variant texture reads"), Archive->Read(
		EAcRuntimeContentKind::Texture2D, 0x06000001, 0x84000003,
		InvertedPaletteTexture, Error));
	TestTrue(TEXT("high-bit texture variant preserves exact payload"),
		PaletteTexture == InvertedPaletteTexture && PaletteTexture == Texture);
	TArray<uint8> TextureV2 = BuildTestActxV2();
	TestTrue(TEXT("ACTX v2 payload decodes"),
		FAcRuntimeTexture::Decode(TextureV2, TextureData, Error));
	TestEqual(TEXT("ACTX v2 mip count"), TextureData.Mips.Num(), 4);
	TestEqual(TEXT("ACTX v2 base encoded bytes"), TextureData.Mips[0].Bytes.Num(), 16);
	TestEqual(TEXT("ACTX v2 pixel format"), TextureData.PixelFormat,
		EAcRuntimeTexturePixelFormat::Bc1);
	TStrongObjectPtr<UTexture2D> FirstTexture(
		FAcRuntimeTexture::CreateTransient(TextureData, Error));
	TStrongObjectPtr<UTexture2D> SecondTexture(
		FAcRuntimeTexture::CreateTransient(TextureData, Error));
	TestNotNull(TEXT("first runtime texture creates"), FirstTexture.Get());
	TestNotNull(TEXT("second runtime texture creates"), SecondTexture.Get());
	if (FirstTexture.IsValid() && SecondTexture.IsValid())
	{
		TestNotEqual(TEXT("runtime textures have unique object names"),
			FirstTexture->GetFName(), SecondTexture->GetFName());
		// #4807: the upload takes the mips, so a world texture costs video memory alone. The null RHI (-nullrhi)
		// creates no texture, so it keeps them.
		TestEqual(TEXT("runtime texture keeps its mip chain"), FirstTexture->GetNumMips(), 4);
		FlushRenderingCommands();
		bool bAnyMipInRam = false;
		for (const FTexture2DMipMap& Mip : FirstTexture->GetPlatformData()->Mips)
		{
			bAnyMipInRam |= Mip.BulkData.IsBulkDataLoaded();
		}
		TestFalse(TEXT("and no copy left in RAM"), bAnyMipInRam && FApp::CanEverRender());
	}
	// #9328: the mips are copied on a worker, which frees the decoded bytes; the texture is the one CreateTransient makes.
	TArray<FAcRuntimeTextureData> Prepared;
	Prepared.Add(TextureData);
	Prepared.AddDefaulted();
	TArray<FAcRuntimeTextureUpload> Uploads;
	FString UploadError;
	FAcRuntimeTexture::PrepareUploads(Prepared, false, Uploads, UploadError);
	TestEqual(TEXT("one upload for each texture"), Uploads.Num(), 2);
	TestTrue(TEXT("the decoded bytes are freed"), Prepared[0].Mips.IsEmpty());
	TestFalse(TEXT("a malformed texture says why"), UploadError.IsEmpty());
	TStrongObjectPtr<UTexture2D> Uploaded(FAcRuntimeTexture::Create(MoveTemp(Uploads[0]), Error));
	TestNull(TEXT("and creates nothing"), FAcRuntimeTexture::Create(MoveTemp(Uploads[1]), Error));
	if (TestNotNull(TEXT("a prepared upload creates its texture"), Uploaded.Get()) && FirstTexture.IsValid())
	{
		TestEqual(TEXT("with the same mips"), Uploaded->GetNumMips(), FirstTexture->GetNumMips());
		TestEqual(TEXT("the same format"), Uploaded->GetPixelFormat(), FirstTexture->GetPixelFormat());
		TestEqual(TEXT("the same width"), Uploaded->GetSizeX(), FirstTexture->GetSizeX());
		TestEqual(TEXT("the same colour space"), Uploaded->SRGB != 0, FirstTexture->SRGB != 0);
		TestEqual(TEXT("and the same addressing"), Uploaded->AddressX.GetValue(), FirstTexture->AddressX.GetValue());
	}
	TextureV2[72] = 1;
	TestFalse(TEXT("ACTX v2 non-canonical mip offset rejects"),
		FAcRuntimeTexture::Decode(TextureV2, TextureData, Error));
	FAcRuntimeTextureData IncompleteTexture;
	IncompleteTexture.Width = 4;
	IncompleteTexture.Height = 4;
	IncompleteTexture.PixelFormat = EAcRuntimeTexturePixelFormat::Bc1;
	FAcRuntimeTextureMipData& IncompleteBase = IncompleteTexture.Mips.AddDefaulted_GetRef();
	IncompleteBase.Width = 4;
	IncompleteBase.Height = 4;
	IncompleteBase.Bytes.SetNumZeroed(8);
	FAcRuntimeTextureMipData& IncompleteSecond = IncompleteTexture.Mips.AddDefaulted_GetRef();
	IncompleteSecond.Width = 2;
	IncompleteSecond.Height = 2;
	IncompleteSecond.Bytes.SetNumZeroed(8);
	TestNull(TEXT("incomplete runtime mip chain rejects"),
		FAcRuntimeTexture::CreateTransient(IncompleteTexture, Error));
	TArray<uint8> BindingPayload = BuildTestAcmbV1();
	FAcRuntimeMaterialBindingData BindingData;
	TestTrue(TEXT("ACMB v1 payload decodes"),
		FAcRuntimeMaterialBinding::Decode(BindingPayload, BindingData, Error));
	TestEqual(TEXT("ACMB surface id"), BindingData.SurfaceId, 0x08000001u);
	TestEqual(TEXT("ACMB texture source"), BindingData.TextureSourceId, 0x05000002u);
	TestEqual(TEXT("ACMB palette source"), BindingData.PaletteId, 0x04000003u);
	TestEqual(TEXT("ACMB blend mode"), BindingData.BlendMode,
		EAcRuntimeMaterialBlendMode::Translucent);
	FAcRuntimeMaterialBindingData LuminousBinding = BindingData;
	LuminousBinding.SurfaceType = 0x41;
	LuminousBinding.TextureSourceId = 0;
	LuminousBinding.PaletteId = 0;
	LuminousBinding.TextureFlags = 0;
	LuminousBinding.TextureVariant = 0;
	LuminousBinding.Luminosity = 0.0f;
	LuminousBinding.BlendMode = EAcRuntimeMaterialBlendMode::Opaque;
	FAcRuntimeMaterialInstance LuminousInstance;
	TestTrue(TEXT("luminous solid material creates"),
		FAcRuntimeMaterialBinding::CreateTransient(
			Archive.ToSharedRef(), LuminousBinding, LuminousInstance, Error));
	if (LuminousInstance.Material != nullptr)
	{
		TestEqual(TEXT("luminous flag supplies minimum emissive scale"),
			LuminousInstance.Material->K2_GetScalarParameterValue(TEXT("EmissiveScale")), 1.0f);
	}
	TArray<uint8> InvalidBinding = BindingPayload;
	InvalidBinding[52] = 1;
	TestFalse(TEXT("ACMB reserved byte rejects"),
		FAcRuntimeMaterialBinding::Decode(InvalidBinding, BindingData, Error));
	InvalidBinding = BindingPayload;
	WriteTestLittle32(InvalidBinding, 44,
		static_cast<uint32>(EAcRuntimeMaterialBlendMode::Opaque));
	TestFalse(TEXT("ACMB non-canonical blend rejects"),
		FAcRuntimeMaterialBinding::Decode(InvalidBinding, BindingData, Error));
	InvalidBinding = BindingPayload;
	WriteTestLittle32(InvalidBinding, 16, 0x08000314);
	TestFalse(TEXT("ACMB unknown SurfaceType flag rejects"),
		FAcRuntimeMaterialBinding::Decode(InvalidBinding, BindingData, Error));
	InvalidBinding = BindingPayload;
	WriteTestLittle32(InvalidBinding, 16, 0x310);
	TestFalse(TEXT("ACMB missing base representation rejects"),
		FAcRuntimeMaterialBinding::Decode(InvalidBinding, BindingData, Error));
	InvalidBinding = BindingPayload;
	WriteTestLittle32(InvalidBinding, 20, 0x07000002);
	TestFalse(TEXT("ACMB invalid texture identity rejects"),
		FAcRuntimeMaterialBinding::Decode(InvalidBinding, BindingData, Error));
	InvalidBinding = BindingPayload;
	WriteTestLittle32(InvalidBinding, 48, 0);
	TestFalse(TEXT("ACMB non-canonical texture flags reject"),
		FAcRuntimeMaterialBinding::Decode(InvalidBinding, BindingData, Error));
	InvalidBinding = BindingPayload;
	WriteTestLittle32(InvalidBinding, 44, 4);
	TestFalse(TEXT("ACMB out-of-range blend rejects"),
		FAcRuntimeMaterialBinding::Decode(InvalidBinding, BindingData, Error));
	// ACMB v2 policy word. Bit 0 (the #1226 linear additive transfer) is retired by #4097, but
	// Local sets written before then still carry it, so it must keep decoding.
	FAcRuntimeMaterialBindingData V1Binding;
	TestTrue(TEXT("ACMB v1 payload decodes"),
		FAcRuntimeMaterialBinding::Decode(BuildTestAcmbV1(), V1Binding, Error));
	FAcRuntimeMaterialBindingData V2Binding;
	TestTrue(TEXT("ACMB v2 policy-clear decodes"),
		FAcRuntimeMaterialBinding::Decode(BuildTestAcmbV2(0), V2Binding, Error));
	FAcRuntimeMaterialBindingData RetiredPolicyBinding;
	TestTrue(TEXT("ACMB v2 retired linear-additive bit still decodes"),
		FAcRuntimeMaterialBinding::Decode(BuildTestAcmbV2(1), RetiredPolicyBinding, Error));
	TestTrue(TEXT("ACMB v2 retired bit leaves the additive blend unchanged"),
		RetiredPolicyBinding.BlendMode == V2Binding.BlendMode);
	TestFalse(TEXT("ACMB v2 unknown policy bit rejects"),
		FAcRuntimeMaterialBinding::Decode(BuildTestAcmbV2(2), V2Binding, Error));
	TArray<uint8> V2ReservedTail = BuildTestAcmbV2(1);
	V2ReservedTail[56] = 1;
	TestFalse(TEXT("ACMB v2 nonzero reserved tail rejects"),
		FAcRuntimeMaterialBinding::Decode(V2ReservedTail, V2Binding, Error));
	TArray<uint8> Mesh;
	TestTrue(TEXT("mesh fixture reads"), Archive->Read(
		EAcRuntimeContentKind::StaticMesh, 0x01000002, 7, Mesh, Error));
	FAcRuntimeStaticMeshData MeshData;
	TestTrue(TEXT("mesh payload decodes"),
		FAcRuntimeStaticMesh::Decode(Mesh, MeshData, Error));
	TestEqual(TEXT("mesh vertex count"), MeshData.Vertices.Num(), 3);
	TestEqual(TEXT("mesh index count"), MeshData.Indices.Num(), 3);
	TestEqual(TEXT("mesh section count"), MeshData.Sections.Num(), 1);
	TArray<uint8> InvalidTexture = Texture;
	InvalidTexture[0] ^= 1;
	TestFalse(TEXT("ACTX bad magic rejects"),
		FAcRuntimeTexture::Decode(InvalidTexture, TextureData, Error));
	TArray<uint8> InvalidMesh = Mesh;
	InvalidMesh[44] = 1;
	TestFalse(TEXT("ACSM reserved byte rejects"),
		FAcRuntimeStaticMesh::Decode(InvalidMesh, MeshData, Error));

	TArray<uint8> Missing;
	TestFalse(TEXT("missing key fails closed"), Archive->Read(
		EAcRuntimeContentKind::Texture2D, 0x06000002, 0, Missing, Error));
	TestFalse(TEXT("missing key has a diagnostic"), Error.IsEmpty());

	TArray<uint8> Corrupt;
	TestTrue(TEXT("fixture bytes load"), FFileHelper::LoadFileToArray(Corrupt, *Fixture));
	Corrupt.Last() ^= 1;
	const FString TempDir = FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("RuntimeContentArchiveTests"));
	IFileManager::Get().MakeDirectory(*TempDir, true);
	const FString CorruptPath = FPaths::Combine(TempDir, TEXT("corrupt.accontent"));
	TestTrue(TEXT("corrupt fixture writes"), FFileHelper::SaveArrayToFile(Corrupt, *CorruptPath));
	// Load reads only the header and index (issue #1930), so a flipped payload byte opens; the
	// record that owns it (the last one: Unsupported sorts after every other kind) fails closed on
	// Read, and its neighbours still read.
	Error.Reset();
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> CorruptArchive =
		FAcRuntimeContentArchive::Load(CorruptPath, Error);
	TestTrue(TEXT("corrupt payload still opens"), CorruptArchive.IsValid());
	if (CorruptArchive)
	{
		TArray<uint8> CorruptPayload;
		TestFalse(TEXT("corrupt record fails closed on read"), CorruptArchive->Read(
			EAcRuntimeContentKind::Unsupported, 0x01001646, 0, CorruptPayload, Error));
		TestTrue(TEXT("corrupt record reports SHA-256"), Error.Contains(TEXT("SHA-256")));
		TestTrue(TEXT("corrupt record leaves no payload"), CorruptPayload.IsEmpty());
		TestTrue(TEXT("intact record beside the corrupt one reads"), CorruptArchive->Read(
			EAcRuntimeContentKind::StaticMesh, 0x01000002, 7, CorruptPayload, Error));
	}
	CorruptArchive.Reset();
	Corrupt.Last() ^= 1;

	auto RejectArchive = [this, &CorruptPath, &Error](
		const TCHAR* Label, const TArray<uint8>& Bytes, const TCHAR* Diagnostic)
	{
		TestTrue(*FString::Printf(TEXT("%s writes"), Label),
			FFileHelper::SaveArrayToFile(Bytes, *CorruptPath));
		Error.Reset();
		TestFalse(Label, FAcRuntimeContentArchive::Load(CorruptPath, Error).IsValid());
		TestTrue(*FString::Printf(TEXT("%s diagnostic"), Label),
			Error.Contains(Diagnostic));
	};
	TArray<uint8> HeaderIdentity = Corrupt;
	HeaderIdentity[72] ^= 1;
	RejectArchive(TEXT("header identity mutation rejects"), HeaderIdentity, TEXT("header SHA-256"));
	TArray<uint8> IndexDigest = Corrupt;
	// A record digest byte in index entry 0 (entry offset 48), left un-rehashed: Load must still
	// reject a tampered index, since Read trusts the index digests.
	IndexDigest[256 + 48] ^= 1;
	RejectArchive(TEXT("index mutation rejects"), IndexDigest, TEXT("index SHA-256"));
	TArray<uint8> Generator = Corrupt;
	Generator[104] ^= 1;
	RejectArchive(TEXT("generator mutation rejects"), Generator, TEXT("generator"));
	TArray<uint8> Reserved = Corrupt;
	Reserved[232] = 1;
	RejectArchive(TEXT("header reserved mutation rejects"), Reserved, TEXT("reserved"));
	TArray<uint8> UnknownKind = Corrupt;
	// One past the highest known kind (OriginalViewEntitySphere = 15). IsKnownKind is checked before the
	// ordering check, so this exercises the unknown-kind rejection specifically; bump it if a new kind is added.
	UnknownKind[256] = 16;
	UnknownKind[257] = 0;
	RehashTestIndexAndHeader(UnknownKind);
	RejectArchive(TEXT("unknown kind rejects"), UnknownKind, TEXT("unsupported"));
	TArray<uint8> Duplicate = Corrupt;
	FMemory::Memcpy(Duplicate.GetData() + 352, Duplicate.GetData() + 256, 12);
	RehashTestIndexAndHeader(Duplicate);
	RejectArchive(TEXT("duplicate key rejects"), Duplicate, TEXT("duplicated"));
	// An archive already open shares its index with the next reader (#9400).
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Second = FAcRuntimeContentArchive::Load(Fixture, Error);
	if (TestTrue(TEXT("second open loads"), Second.IsValid()))
	{
		TestTrue(TEXT("second open shares the index"), Second->SharesIndexWith(*Archive));
		Archive.Reset();
		TArray<uint8> Read;
		TestTrue(TEXT("a reader outlives the one that parsed the index"), Second->Read(
			EAcRuntimeContentKind::StaticMesh, 0x01000002, 7, Read, Error));
	}
	IFileManager::Get().Delete(*CorruptPath, false, true, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeDefaultPaletteDecodeTest,
	"Mattekar.Distribution.DefaultPaletteDecode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeDefaultPaletteDecodeTest::RunTest(const FString&)
{
	// A well-formed ACPL round-trips to the exact ARGB colours the datpipe encoder wrote (the runtime
	// rebuilds a clipmap/inverted-alpha override's alpha against these). Locks the cross-language format.
	const uint32 Colors[] = { 0xFF102030u, 0x8040A0C0u, 0x00FFFFFFu };
	const int32 ColorCount = UE_ARRAY_COUNT(Colors);
	TArray<uint8> Payload;
	Payload.SetNumZeroed(12 + ColorCount * 4);
	FMemory::Memcpy(Payload.GetData(), "ACPL", 4);
	WriteTestLittle16(Payload, 4, 1);
	WriteTestLittle32(Payload, 8, static_cast<uint32>(ColorCount));
	for (int32 Index = 0; Index < ColorCount; ++Index)
	{
		WriteTestLittle32(Payload, 12 + Index * 4, Colors[Index]);
	}
	FAcRuntimeDefaultPalette Palette;
	FString Error;
	TestTrue(TEXT("well-formed ACPL decodes"),
		FAcRuntimeDefaultPalette::Decode(Payload, 0x04000007u, Palette, Error));
	TestEqual(TEXT("base palette id carried"), Palette.BasePaletteId, 0x04000007u);
	TestEqual(TEXT("colour count"), Palette.Colors.Num(), ColorCount);
	for (int32 Index = 0; Index < ColorCount; ++Index)
	{
		TestEqual(*FString::Printf(TEXT("colour %d"), Index), Palette.Colors[Index], Colors[Index]);
	}

	auto Reject = [this](const TCHAR* Label, TArray<uint8> Bytes)
	{
		FAcRuntimeDefaultPalette Out;
		FString Err;
		TestFalse(Label, FAcRuntimeDefaultPalette::Decode(Bytes, 0x04000007u, Out, Err));
		TestFalse(*FString::Printf(TEXT("%s diagnostic"), Label), Err.IsEmpty());
	};
	TArray<uint8> BadMagic = Payload;
	BadMagic[0] = static_cast<uint8>('X');
	Reject(TEXT("bad magic rejects"), BadMagic);
	TArray<uint8> BadVersion = Payload;
	WriteTestLittle16(BadVersion, 4, 2);
	Reject(TEXT("bad version rejects"), BadVersion);
	TArray<uint8> ShortPayload = Payload;
	ShortPayload.SetNum(12 + (ColorCount - 1) * 4);
	Reject(TEXT("length mismatch rejects"), ShortPayload);
	TArray<uint8> ZeroCount = Payload;
	WriteTestLittle32(ZeroCount, 8, 0);
	Reject(TEXT("zero count rejects"), ZeroCount);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeSurfaceMaterialTest,
	"Mattekar.Rendition.RuntimeSurfaceMaterial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeSurfaceMaterialTest::RunTest(const FString&)
{
	// A3 in-world surface textures: FindRuntimeSurfaceMaterial is the zero-cook fallback ResolveSurfaceMIC
	// uses to texture an envcell slot from the envcell corpus's ACMB + ACTX. Prove its plumbing, cache, and
	// graceful degradation; the positive MID materialization (CreateTransient over an archive) is proven by
	// the EditorlessArchive test above (luminous solid material) and end-to-end by the live watched run.
	TStrongObjectPtr<UAcRuntimeContentCacheDomain> Domain(NewObject<UAcRuntimeContentCacheDomain>());
	Domain->InitializeStandalone();

	// No archive configured yet: a surface request degrades to null without dereferencing a null archive.
	TestNull(TEXT("surface material is null before an archive is configured"),
		Domain->FindRuntimeSurfaceMaterial(0x08000001));

	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("runtime_content"),
		TEXT("fixtures"), TEXT("synthetic.accontent")));
	FString Error;
	TestTrue(TEXT("surface cache configures the fixture archive"),
		Domain->ConfigureArchive(Fixture, 64ull * 1024ull * 1024ull, Error));

	// The synthetic fixture carries no ACMB, so every surface resolves absent: the record read fails closed
	// and the domain caches the miss so a second lookup neither re-reads the archive nor crashes.
	TestNull(TEXT("a surface absent from the corpus resolves null"),
		Domain->FindRuntimeSurfaceMaterial(0x08000042));
	TestNull(TEXT("a cached-absent surface stays null"),
		Domain->FindRuntimeSurfaceMaterial(0x08000042));

	// Reconfiguration clears the surface memo (ResetState); a fresh lookup on the reopened archive is safe.
	TestTrue(TEXT("surface cache reconfigures"),
		Domain->ConfigureArchive(Fixture, 64ull * 1024ull * 1024ull, Error));
	TestNull(TEXT("absent surface remains null after reconfiguration"),
		Domain->FindRuntimeSurfaceMaterial(0x08000042));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeEmptyByDesignStaticMeshTest,
	"Mattekar.Rendition.EmptyByDesignStaticMesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeEmptyByDesignStaticMeshTest::RunTest(const FString&)
{
	// Issue #1532: only a source the corpus explicitly records as having no drawable triangles is empty by
	// design (the mirror draws nothing). A real mesh or a source the corpus does not carry is not -- the
	// latter is genuinely missing art, which keeps the visible placeholder cube.
	TStrongObjectPtr<UAcRuntimeContentCacheDomain> Domain(NewObject<UAcRuntimeContentCacheDomain>());
	Domain->InitializeStandalone();
	TestFalse(TEXT("nothing is empty by design without an archive"),
		Domain->IsStaticMeshEmptyByDesign(0x01001646, 0));

	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("runtime_content"),
		TEXT("fixtures"), TEXT("synthetic.accontent")));
	FString Error;
	TestTrue(TEXT("cache configures the fixture archive"),
		Domain->ConfigureArchive(Fixture, 64ull * 1024ull * 1024ull, Error));
	TestTrue(TEXT("NoDrawableTriangles record is empty by design"),
		Domain->IsStaticMeshEmptyByDesign(0x01001646, 0));
	TestFalse(TEXT("a real static mesh is not empty by design"),
		Domain->IsStaticMeshEmptyByDesign(0x01000002, 7));
	TestFalse(TEXT("a source absent from the corpus is missing, not empty"),
		Domain->IsStaticMeshEmptyByDesign(0x01009999, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimePreparePaletteRecordsTest,
	"Mattekar.Rendition.PreparePaletteRecords",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimePreparePaletteRecordsTest::RunTest(const FString&)
{
	// A character's palette records are read by a worker before it is composed (#9434), with each map's own palette.
	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("runtime_content"),
		TEXT("fixtures"), TEXT("synthetic.accontent")));
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("fixture reads"), FFileHelper::LoadFileToArray(Bytes, *Fixture)))
	{
		return false;
	}
	// Turn the fixture's last two records into an 82 x 1 index map and the 5 colour palette it names.
	constexpr uint32 Texture = 0x05000001;
	constexpr uint32 UnpalettedTexture = 0x05000002;
	constexpr uint32 Palette = 0x04000001;
	const auto Rewrite = [&Bytes](int32 Record, EAcRuntimeContentKind Kind, uint32 SourceId, const TArray<uint32>& Header,
		const char* RecordMagic)
	{
		const int32 Entry = 256 + Record * 96;
		const int32 Payload = static_cast<int32>(ReadTestLittle32(Bytes, Entry + 16));
		const int32 Size = static_cast<int32>(ReadTestLittle32(Bytes, Entry + 24));
		WriteTestLittle32(Bytes, Entry, static_cast<uint32>(Kind));
		WriteTestLittle32(Bytes, Entry + 4, SourceId);
		WriteTestLittle32(Bytes, Entry + 8, 0);
		FMemory::Memzero(Bytes.GetData() + Payload, Size);
		FMemory::Memcpy(Bytes.GetData() + Payload, RecordMagic, 4);
		WriteTestLittle16(Bytes, Payload + 4, 1);
		for (int32 Index = 0; Index < Header.Num(); ++Index)
		{
			WriteTestLittle32(Bytes, Payload + 8 + Index * 4, Header[Index]);
		}
		uint8 Digest[32]{};
		TestDigest(Bytes, Payload, Size, Digest);
		FMemory::Memcpy(Bytes.GetData() + Entry + 48, Digest, 32);
	};
	Rewrite(3, EAcRuntimeContentKind::PaletteIndex, Texture, {82, 1, Palette, 82}, "ACPI");
	Rewrite(4, EAcRuntimeContentKind::DefaultPalette, Palette, {5, 0xFF112233}, "ACPL");
	RehashTestIndexAndHeader(Bytes);
	const FString Path = FPaths::CreateTempFilename(*AcTestScratch::Dir(), TEXT("palettes"), TEXT(".accontent"));
	if (!TestTrue(TEXT("archive writes"), FFileHelper::SaveArrayToFile(Bytes, *Path)))
	{
		return false;
	}
	{
		TStrongObjectPtr<UAcRuntimeContentCacheDomain> Domain(NewObject<UAcRuntimeContentCacheDomain>());
		Domain->InitializeStandalone();
		TestTrue(TEXT("nothing to wait for without an archive"), Domain->PreparePaletteRecords({Texture}));
		FString Error;
		TestTrue(TEXT("archive configures"), Domain->ConfigureArchive(Path, 64ull * 1024ull * 1024ull, Error));
		TestTrue(TEXT("no wait for no id or a texture without a map"),
			Domain->PreparePaletteRecords({0u, UnpalettedTexture}, {0u}));
		TestFalse(TEXT("the first ask starts the read"), Domain->PreparePaletteRecords({Texture}));
		const double End = FPlatformTime::Seconds() + 10.0;
		bool bReady = false;
		while (!bReady && FPlatformTime::Seconds() < End)
		{
			FPlatformProcess::Sleep(0.001f);
			bReady = Domain->PreparePaletteRecords({Texture});
		}
		TestTrue(TEXT("the read finishes"), bReady);
		TestTrue(TEXT("the map's own palette came with it"), Domain->PreparePaletteRecords({}, {Palette}));
		const FAcRuntimePaletteIndexMap* Map = Domain->FindRuntimePaletteIndexMap(Texture);
		TestTrue(TEXT("the find answers with the map"), Map && Map->Width == 82 && Map->BasePaletteId == Palette);
		const FAcRuntimeDefaultPalette* Default = Domain->FindRuntimeDefaultPalette(Palette);
		TestTrue(TEXT("and with the palette"), Default && Default->Colors.Num() == 5 && Default->Colors[0] == 0xFF112233);
		TestNull(TEXT("a texture without a map has none"), Domain->FindRuntimePaletteIndexMap(UnpalettedTexture));
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	IFileManager::Get().Delete(*Path);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeContentPackedArchiveTest,
	"Mattekar.Distribution.PackedArchive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeContentPackedArchiveTest::RunTest(const FString&)
{
	// The exporter writes both fixtures from the same records: one as format 1.0 did, one with LZ4 blocks (#10448).
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("runtime_content"), TEXT("fixtures")));
	const FString PackedPath = Folder / TEXT("synthetic-packed.accontent");
	FString Error;
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Plain =
		FAcRuntimeContentArchive::Load(Folder / TEXT("synthetic.accontent"), Error);
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Packed = FAcRuntimeContentArchive::Load(PackedPath, Error);
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("both formats load"), Plain.IsValid() && Packed.IsValid()) ||
		!TestTrue(TEXT("packed fixture reads"), FFileHelper::LoadFileToArray(Bytes, *PackedPath)))
	{
		return false;
	}
	const int32 RecordCount = Packed->GetRecordCount();
	TestEqual(TEXT("both formats hold the same records"), RecordCount, Plain->GetRecordCount());
	int32 PackedEntry = INDEX_NONE;
	for (int32 Entry = 256; Entry < 256 + RecordCount * 96; Entry += 96)
	{
		const EAcRuntimeContentKind Kind = static_cast<EAcRuntimeContentKind>(ReadTestLittle32(Bytes, Entry));
		const uint32 SourceId = ReadTestLittle32(Bytes, Entry + 4);
		const uint32 Variant = ReadTestLittle32(Bytes, Entry + 8);
		TArray<uint8> FromPlain;
		TArray<uint8> FromPacked;
		uint64 PayloadBytes = 0;
		TestTrue(TEXT("plain record reads"), Plain->Read(Kind, SourceId, Variant, FromPlain, Error));
		TestTrue(TEXT("packed record reads"), Packed->Read(Kind, SourceId, Variant, FromPacked, Error));
		TestTrue(TEXT("a packed record reads as the plain one"), FromPacked == FromPlain);
		TestTrue(TEXT("payload size reads"), Packed->GetPayloadBytes(Kind, SourceId, Variant, PayloadBytes, Error));
		TestEqual(TEXT("payload size is the unpacked size"), PayloadBytes, static_cast<uint64>(FromPlain.Num()));
		if (ReadTestLittle32(Bytes, Entry + 12) == 1)
		{
			PackedEntry = Entry;
		}
	}
	if (!TestTrue(TEXT("the fixture holds a packed record"), PackedEntry != INDEX_NONE))
	{
		return false;
	}
	AddExpectedErrorPlain(TEXT("Failed to uncompress memory"), EAutomationExpectedErrorFlags::Contains, 1);
	// A block the exporter hashed but wrote wrong: the digest passes, and unpacking must fail without reading outside it.
	const int32 Payload = static_cast<int32>(ReadTestLittle32(Bytes, PackedEntry + 16));
	const int32 StoredBytes = static_cast<int32>(ReadTestLittle32(Bytes, PackedEntry + 24));
	FMemory::Memset(Bytes.GetData() + Payload, 0xff, StoredBytes);
	uint8 Digest[32]{};
	TestDigest(Bytes, Payload, StoredBytes, Digest);
	FMemory::Memcpy(Bytes.GetData() + PackedEntry + 48, Digest, 32);
	RehashTestIndexAndHeader(Bytes);
	const FString BrokenPath =
		FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("packed"), TEXT(".accontent"));
	if (!TestTrue(TEXT("broken archive writes"), FFileHelper::SaveArrayToFile(Bytes, *BrokenPath)))
	{
		return false;
	}
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Broken = FAcRuntimeContentArchive::Load(BrokenPath, Error);
	if (TestTrue(TEXT("the index alone cannot tell"), Broken.IsValid()))
	{
		TArray<uint8> Unread;
		TestFalse(TEXT("a broken block does not read"), Broken->Read(
			static_cast<EAcRuntimeContentKind>(ReadTestLittle32(Bytes, PackedEntry)),
			ReadTestLittle32(Bytes, PackedEntry + 4), ReadTestLittle32(Bytes, PackedEntry + 8), Unread, Error));
		TestEqual(TEXT("nothing is handed out"), Unread.Num(), 0);
	}
	Broken.Reset();
	IFileManager::Get().Delete(*BrokenPath);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeContentSharedArchiveTest,
	"AcBridge.RuntimeContent.SharedArchive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** #10448: a further game data folder's archive reads the records it lacks from the default folder's, and does not open without
 *  it. The fixture is synthetic-packed.accontent as tools/rendition/shared_archives_v1.py rewrites it, all but one record shared. */
bool FAcRuntimeContentSharedArchiveTest::RunTest(const FString&)
{
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../tests/runtime_content/fixtures"));
	const FString BasePath = Folder / TEXT("synthetic-packed.accontent");
	TArray<uint8> SharedBytes;
	TArray<uint8> BaseBytes;
	if (!TestTrue(TEXT("shared fixture reads"), FFileHelper::LoadFileToArray(SharedBytes, *(Folder / TEXT("synthetic-shared.accontent")))) ||
		!TestTrue(TEXT("base fixture reads"), FFileHelper::LoadFileToArray(BaseBytes, *BasePath)))
	{
		return false;
	}
	const FString Scratch = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("shared"), TEXT(""));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Scratch, false, true); };
	const FString Path = Scratch / TEXT("further.accontent");
	const FString Base = Scratch / TEXT("shared") / BytesToHexLower(BaseBytes.GetData() + 200, 8) + TEXT(".accontent");
	FString Error;
	TestTrue(TEXT("shared archive writes"), FFileHelper::SaveArrayToFile(SharedBytes, *Path));
	TestFalse(TEXT("without its base it does not open"), FAcRuntimeContentArchive::Load(Path, Error).IsValid());
	TestTrue(TEXT("the missing file is named"), Error.Contains(FPaths::GetCleanFilename(Base)));

	TestTrue(TEXT("base writes"), FFileHelper::SaveArrayToFile(BaseBytes, *Base));
	{
		const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Whole = FAcRuntimeContentArchive::Load(BasePath, Error);
		const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Shared = FAcRuntimeContentArchive::Load(Path, Error);
		if (!TestTrue(TEXT("both open"), Whole.IsValid() && Shared.IsValid()))
		{
			AddError(Error);
			return false;
		}
		TestEqual(TEXT("the index is complete"), Shared->GetRecordCount(), Whole->GetRecordCount());
		int32 InBase = 0;
		for (int32 Entry = 256; Entry < 256 + Shared->GetRecordCount() * 96; Entry += 96)
		{
			const EAcRuntimeContentKind Kind = static_cast<EAcRuntimeContentKind>(SharedBytes[Entry]);
			const uint32 SourceId = ReadTestLittle32(SharedBytes, Entry + 4);
			const uint32 Variant = ReadTestLittle32(SharedBytes, Entry + 8);
			TArray<uint8> FromWhole;
			TArray<uint8> FromShared;
			TestTrue(TEXT("whole record reads"), Whole->Read(Kind, SourceId, Variant, FromWhole, Error));
			TestTrue(TEXT("shared record reads"), Shared->Read(Kind, SourceId, Variant, FromShared, Error));
			TestTrue(TEXT("both give the same bytes"), FromShared == FromWhole);
			InBase += SharedBytes[Entry + 2];
		}
		TestEqual(TEXT("one record is the folder's own"), InBase, Shared->GetRecordCount() - 1);
	}

	BaseBytes[210] ^= 1;
	TestTrue(TEXT("damaged base writes"), FFileHelper::SaveArrayToFile(BaseBytes, *Base));
	TestFalse(TEXT("a damaged base does not open"), FAcRuntimeContentArchive::Load(Path, Error).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeContentLayeredArchiveTest,
	"Mattekar.Distribution.LayeredArchive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeContentLayeredArchiveTest::RunTest(const FString&)
{
	// A small archive layered over a shared corpus (#5680): the earliest archive that carries a key wins.
	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("runtime_content"),
		TEXT("fixtures"), TEXT("synthetic.accontent")));
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("fixture reads"), FFileHelper::LoadFileToArray(Bytes, *Fixture)))
	{
		return false;
	}
	// The variant changes the unsupported record's reason, then re-digests its entry and the index.
	constexpr uint32 UnsupportedSource = 0x01001646;
	bool bChanged = false;
	for (int32 Entry = 256; Entry + 96 <= 256 + 5 * 96; Entry += 96)
	{
		if (ReadTestLittle32(Bytes, Entry) == static_cast<uint32>(EAcRuntimeContentKind::Unsupported) &&
			ReadTestLittle32(Bytes, Entry + 4) == UnsupportedSource)
		{
			const int32 Payload = static_cast<int32>(ReadTestLittle32(Bytes, Entry + 16));
			WriteTestLittle32(Bytes, Payload + 16, 2);
			uint8 Digest[32]{};
			TestDigest(Bytes, Payload, 32, Digest);
			FMemory::Memcpy(Bytes.GetData() + Entry + 48, Digest, 32);
			bChanged = true;
		}
	}
	TestTrue(TEXT("fixture carries the unsupported record"), bChanged);
	RehashTestIndexAndHeader(Bytes);
	const FString VariantPath = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("layered"), TEXT(".accontent"));
	if (!TestTrue(TEXT("variant writes"), FFileHelper::SaveArrayToFile(Bytes, *VariantPath)))
	{
		return false;
	}
	FString Error;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Original = FAcRuntimeContentArchive::Load(Fixture, Error);
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Variant = FAcRuntimeContentArchive::Load(VariantPath, Error);
	TestTrue(TEXT("both layers load"), Original.IsValid() && Variant.IsValid());
	const auto ReasonFrom = [this, &Error](const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive) -> uint32
	{
		TArray<uint8> Payload;
		return Archive && Archive->Read(EAcRuntimeContentKind::Unsupported, UnsupportedSource, 0, Payload, Error) &&
			Payload.Num() == 32 ? ReadTestLittle32(Payload, 16) : 0u;
	};
	if (Original && Variant)
	{
		const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> VariantFirst =
			FAcRuntimeContentArchive::Layer({Variant, Original}, Error);
		const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> OriginalFirst =
			FAcRuntimeContentArchive::Layer({Original, Variant}, Error);
		TestEqual(TEXT("a shared key resolves to the first layer"), ReasonFrom(VariantFirst), 2u);
		TestEqual(TEXT("layer order decides"), ReasonFrom(OriginalFirst), 1u);
		const FString* FirstPath = VariantFirst
			? VariantFirst->FindRecordArchivePath(EAcRuntimeContentKind::Unsupported, UnsupportedSource, 0) : nullptr;
		TestTrue(TEXT("the archive source is the layer that supplied the record"), FirstPath && *FirstPath == VariantPath);
		const FString* SecondPath = OriginalFirst
			? OriginalFirst->FindRecordArchivePath(EAcRuntimeContentKind::Unsupported, UnsupportedSource, 0) : nullptr;
		TestTrue(TEXT("reversing the layers changes the observed source"), SecondPath && *SecondPath == Fixture);
		TestEqual(TEXT("duplicate keys collapse"), VariantFirst ? VariantFirst->GetRecordCount() : 0, 5);
		TArray<uint8> Texture;
		TestTrue(TEXT("other records read through their layer"), VariantFirst &&
			VariantFirst->Read(EAcRuntimeContentKind::Texture2D, 0x06000001, 0, Texture, Error));
		TestFalse(TEXT("a layered view of no archives is refused"),
			FAcRuntimeContentArchive::Layer({}, Error).IsValid());
	}
	// The archives hold their files open; release them before removing the variant.
	Original.Reset();
	Variant.Reset();
	IFileManager::Get().Delete(*VariantPath);
	return true;
}

#endif
