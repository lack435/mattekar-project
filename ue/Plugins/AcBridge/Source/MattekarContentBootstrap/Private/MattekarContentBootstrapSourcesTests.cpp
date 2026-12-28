#include "MattekarContentBootstrapSources.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "MattekarContentBootstrapFiles.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarLocalDatSourceSelectionTest,
	"Mattekar.ContentBootstrap.LocalDatSourceSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarLocalDatSourceSelectionTest::RunTest(const FString& Parameters)
{
	using MattekarContentBootstrapPrivate::ReadLocalSourceKey;
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
		FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	const FString Retail = Root / TEXT("Turbine/Asheron's Call");
	const FString Custom = Root / TEXT("custom");
	const FString ServerOverlay = Root / TEXT("overlay");
	const FString RetailKey = TEXT("2072-982-994-") + FString::ChrN(64, TEXT('a'));
	const FString CustomKey = TEXT("2072-982-994-") + FString::ChrN(64, TEXT('b'));
	const FString PatchedKey = TEXT("2073-982-994-") + FString::ChrN(64, TEXT('c'));
	const auto Stamp = [](const FString& Path, const FString& Data)
	{
		FFileHelper::SaveStringToFile(Data, *Path, FFileHelper::EEncodingOptions::ForceAnsi);
		WIN32_FILE_ATTRIBUTE_DATA Attributes{};
		if (!GetFileAttributesExW(*MattekarContentBootstrapPrivate::ToWin32Path(Path), GetFileExInfoStandard, &Attributes))
		{
			return FString();
		}
		const uint64 Ticks = (static_cast<uint64>(Attributes.ftLastWriteTime.dwHighDateTime) << 32) |
			Attributes.ftLastWriteTime.dwLowDateTime;
		return FString::Printf(TEXT("{\"bytes\":%u,\"mtime_ns\":\"%llu\"}"), static_cast<uint32>(Attributes.nFileSizeLow),
			static_cast<unsigned long long>((Ticks - 116444736000000000ull) * 100));
	};
	const auto DatStamps = [&Stamp](const FString& Directory, const FString& Data)
	{
		IFileManager::Get().MakeDirectory(*Directory, true);
		TArray<FString> Stamps;
		for (const TCHAR* Name : {TEXT("client_portal.dat"), TEXT("client_cell_1.dat"),
			TEXT("client_highres.dat"), TEXT("client_local_English.dat")})
		{
			Stamps.Add(FString::Printf(TEXT("\"%s\":%s"), Name, *Stamp(Directory / Name, Data)));
		}
		return FString::Join(Stamps, TEXT(","));
	};
	const FString RetailStamps = DatStamps(Retail, TEXT("retail"));
	const FString CustomStamps = DatStamps(Custom, TEXT("custom"));
	IFileManager::Get().MakeDirectory(*ServerOverlay, true);
	const FString OverlayPath = ServerOverlay / TEXT("client_portal.ovl");
	const FString OverlayStamp = Stamp(OverlayPath, TEXT("patched data"));
	const FString Index = FString::Printf(TEXT(
		"{\"default\":\"%s\",\"slots\":["
		"{\"key\":\"%s\",\"dat\":\"%s\",\"overlay\":null,\"dat_files\":{%s},\"overlay_files\":{}},"
		"{\"key\":\"%s\",\"dat\":\"%s\",\"overlay\":null,\"dat_files\":{%s},\"overlay_files\":{}},"
		"{\"key\":\"%s\",\"dat\":\"%s\",\"overlay\":\"%s\",\"dat_files\":{%s},"
		"\"overlay_files\":{\"client_portal.ovl\":%s}}]}"), *RetailKey,
		*RetailKey, *Retail, *RetailStamps, *CustomKey, *Custom, *CustomStamps,
		*PatchedKey, *Custom, *ServerOverlay, *CustomStamps, *OverlayStamp);
	TestTrue(TEXT("write source index"), FFileHelper::SaveStringToFile(Index,
		*(Root / TEXT("sources.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	FString Key;
	FString Error;
	TestTrue(TEXT("read lobby default"), ReadLocalSourceKey(Root, {}, {}, Key, Error));
	TestEqual(TEXT("the lobby starts with retail"), Key, RetailKey);
	FString RetailAlias = Retail;
	RetailAlias.ReplaceInline(TEXT("/"), TEXT("\\"));
	RetailAlias = TEXT("\\\\?\\") + RetailAlias;
	TestTrue(TEXT("read retail slot through a Windows path alias"),
		ReadLocalSourceKey(Root, RetailAlias, {}, Key, Error));
	TestEqual(TEXT("the alias uses the prepared retail slot"), Key, RetailKey);
	TestTrue(TEXT("read custom slot"), ReadLocalSourceKey(Root, Custom, {}, Key, Error));
	TestEqual(TEXT("same iterations still select a different slot"), Key, CustomKey);
	TestTrue(TEXT("read current server overlay slot"), ReadLocalSourceKey(Root, Custom, ServerOverlay, Key, Error));
	TestEqual(TEXT("the matching server overlay wins"), Key, PatchedKey);
	Stamp(OverlayPath, TEXT("a later patch"));
	TestTrue(TEXT("read custom slot after another patch"), ReadLocalSourceKey(Root, Custom, ServerOverlay, Key, Error));
	TestEqual(TEXT("a changed overlay uses the base slot"), Key, CustomKey);
	FString Asked;
	TestTrue(TEXT("offer the earlier slot"), ReadLocalSourceKey(Root, Custom, ServerOverlay, Key, Error,
		[&Asked](const FString& SlotRoot) { Asked = SlotRoot; return true; }));
	TestEqual(TEXT("the caller is asked about the slot's folder"), Asked, Root / PatchedKey);
	TestEqual(TEXT("one that still serves the session wins over the base slot"), Key, PatchedKey);
	TestTrue(TEXT("refuse the earlier slot"), ReadLocalSourceKey(Root, Custom, ServerOverlay, Key, Error,
		[](const FString&) { return false; }));
	TestEqual(TEXT("one that does not gives way to it"), Key, CustomKey);
	Stamp(Custom / TEXT("client_cell_1.dat"), TEXT("changed custom base"));
	TestTrue(TEXT("read index after base replacement"), ReadLocalSourceKey(Root, Custom, ServerOverlay, Key, Error));
	TestTrue(TEXT("the replaced folder has no matching slot"), Key.IsEmpty());
	IFileManager::Get().SetTimeStamp(*(Retail / TEXT("client_portal.dat")), FDateTime(2024, 1, 1));
	TestTrue(TEXT("read index through the alias after a DAT timestamp change"),
		ReadLocalSourceKey(Root, RetailAlias, {}, Key, Error));
	TestTrue(TEXT("the alias still requires current DAT stamps"), Key.IsEmpty());
	return true;
}

#endif
