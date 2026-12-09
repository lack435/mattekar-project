#include "AcOriginalViewRetailArt.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCore/AcDatOverlay.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "../../AcClientCoreTests/DatTestFile.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewHudDatTest, "Mattekar.OriginalView.HudDatSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewHudDatTest::RunTest(const FString&)
{
	using namespace AcOriginalView;
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString();
	const FString Retail = Root / TEXT("Retail");
	const FString Native = Root / TEXT("Native");
	IFileManager& Files = IFileManager::Get();
	ON_SCOPE_EXIT { Files.DeleteDirectory(*Root, false, true); };
	if (!TestTrue(TEXT("create both fixture directories"), Files.MakeDirectory(*Retail, true) &&
		Files.MakeDirectory(*Native, true)))
	{
		return false;
	}

	constexpr uint32 PropertiesId = 0x39000001;
	constexpr uint32 MasterMapId = 0x25000000;
	constexpr uint32 ImageMapId = 0x25000007;
	constexpr uint32 ImageId = 0x06000001;
	constexpr uint32 LayoutId = 0x21000001;
	constexpr uint32 RetailPixel = 0xFF0000FF;
	constexpr uint32 NativePixel = 0xFF00FF00;
	constexpr uint32 PatchedPixel = 0xFFFF0000;
	const auto MakeImage = [ImageId](uint32 Pixel)
	{
		std::vector<uint8> Bytes;
		AcCoreTest::AppendWords(Bytes, {ImageId, 0, 1, 1, 21, 4, Pixel});
		return Bytes;
	};
	const auto MakeLayout = [LayoutId](uint32 Width)
	{
		std::vector<uint8> Bytes;
		AcCoreTest::AppendWords(Bytes, {LayoutId, Width, 600});
		Bytes.insert(Bytes.end(), {0, 0}); // Empty element table.
		return Bytes;
	};
	const auto MakeMap = [](uint32 Id, uint32 Key, uint32 Value)
	{
		std::vector<uint8> Bytes;
		AcCoreTest::AppendWords(Bytes, {Id});
		Bytes.insert(Bytes.end(), {0, 1}); // One client ID mapping.
		AcCoreTest::AppendWords(Bytes, {Key, Value});
		Bytes.insert(Bytes.end(), {0, 0, 0, 0, 0, 0}); // Empty client names and internal tables.
		return Bytes;
	};
	const auto WriteHud = [&](const FString& Directory, uint32 Pixel, uint32 Width)
	{
		std::vector<uint8> Properties;
		AcCoreTest::AppendWords(Properties, {PropertiesId, 0, 0, 0}); // Empty name and property tables.
		return AcCoreTest::WriteMovementDat(*(Directory / TEXT("client_portal.dat")),
			{{PropertiesId, Properties}, {MasterMapId, MakeMap(MasterMapId, 7, ImageMapId)},
			 {ImageMapId, MakeMap(ImageMapId, 1, ImageId)}, {ImageId, MakeImage(Pixel)}}) &&
			AcCoreTest::WriteMovementDat(*(Directory / TEXT("client_local_English.dat")), {{LayoutId, MakeLayout(Width)}});
	};
	if (!TestTrue(TEXT("write portal images and language layouts"), WriteHud(Retail, RetailPixel, 800) &&
		WriteHud(Native, NativePixel, 900)) ||
		!TestFalse(TEXT("fixture starts without a live session overlay"), AcCore::IsDatOverlayActive()))
	{
		return false;
	}
	ON_SCOPE_EXIT { AcCore::DeactivateDatOverlay(); };
	const std::filesystem::path OverlayRoot(*(Root / TEXT("Overlay")));
	// Put the overlay on the installed directory too, so OpenInstalled is what protects the retail HUD.
	const auto Activate = [&](const char* Server, const FString& Directory)
	{
		return AcCore::ActivateDatOverlay(OverlayRoot, Server, std::filesystem::path(*Directory));
	};
	const auto Patch = [&]()
	{
		const std::vector<uint8> Image = MakeImage(PatchedPixel);
		const std::vector<uint8> Layout = MakeLayout(1000);
		return AcCore::StoreDatOverlayRecord(AcCore::EDatOverlayFile::Portal, ImageId, 10, false, Image.data(), Image.size()) &&
			AcCore::StoreDatOverlayRecord(AcCore::EDatOverlayFile::Language, LayoutId, 10, false, Layout.data(), Layout.size());
	};
	if (!TestTrue(TEXT("activate overlay over installed DATs"), Activate("same-directory", Retail) && Patch()))
	{
		return false;
	}

	const auto ReadPixel = [](const IAcOriginalViewUiAppearance& Appearance)
	{
		const AcCore::FUiSurface* Image = Appearance.FindRetailEnumImage(7, 1);
		return Image && Image->Pixels.size() == 1 ? Image->Pixels[0] : 0u;
	};
	const auto ReadWidth = [LayoutId](const IAcOriginalViewUiAppearance& Appearance)
	{
		const AcCore::FUiLayoutDat* Layout = Appearance.FindRetailLayout(LayoutId);
		return Layout ? Layout->DisplayWidth : 0u;
	};
	FUiAppearanceCache Cache;
	const TSharedRef<const IAcOriginalViewUiAppearance> Installed = Cache.Resolve(FDatSource::Select(false, &Native, Retail));
	TestEqual(TEXT("retail reads installed portal art despite an active overlay"), ReadPixel(*Installed), RetailPixel);
	TestEqual(TEXT("retail reads installed English layout despite an active overlay"), ReadWidth(*Installed), 800u);

	if (!TestTrue(TEXT("activate the native server's overlay"), Activate("native", Native) && Patch()))
	{
		return false;
	}
	const FDatSource NativeSource = FDatSource::Select(true, &Native, Retail);
	const TSharedRef<const IAcOriginalViewUiAppearance> Patched = Cache.Resolve(NativeSource);
	TestEqual(TEXT("native HUD decodes patched portal art"), ReadPixel(*Patched), PatchedPixel);
	TestEqual(TEXT("native HUD decodes patched English layout"), ReadWidth(*Patched), 1000u);
	const uint8 Cell = 1;
	TestTrue(TEXT("stream a cell in the same session"), AcCore::StoreDatOverlayRecord(
		AcCore::EDatOverlayFile::Cell, 0xa9b40100u, 10, false, &Cell, sizeof(Cell)));
	TestTrue(TEXT("streaming a cell keeps the HUD templates"), Patched == Cache.Resolve(NativeSource));
	const std::vector<uint8> UpdatedImage = MakeImage(NativePixel);
	TestTrue(TEXT("store another portal record without a reset"), AcCore::StoreDatOverlayRecord(
		AcCore::EDatOverlayFile::Portal, ImageId, 11, false, UpdatedImage.data(), UpdatedImage.size()));
	TestTrue(TEXT("an ordinary portal generation change keeps HUD templates"), Patched == Cache.Resolve(NativeSource));

	if (!TestTrue(TEXT("switch servers on the same native DAT directory"), Activate("clean", Native)))
	{
		return false;
	}
	const TSharedRef<const IAcOriginalViewUiAppearance> Clean = Cache.Resolve(NativeSource);
	TestEqual(TEXT("overlay reset discards decoded portal art"), ReadPixel(*Clean), NativePixel);
	TestEqual(TEXT("overlay reset discards decoded English layouts"), ReadWidth(*Clean), 900u);
	const TSharedRef<const IAcOriginalViewUiAppearance> Changed = Cache.Resolve(FDatSource::Select(true, &Retail, Retail));
	TestEqual(TEXT("a new directory discards decoded portal art"), ReadPixel(*Changed), RetailPixel);
	TestEqual(TEXT("a new directory discards decoded English layouts"), ReadWidth(*Changed), 800u);
	return true;
}
#endif
