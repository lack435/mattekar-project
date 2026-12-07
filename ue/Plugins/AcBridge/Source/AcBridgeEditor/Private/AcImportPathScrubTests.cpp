#include "AcImportPathScrub.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EditorFramework/AssetImportData.h"
#include "Engine/Texture2D.h"
#include "InterchangeAssetImportData.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

namespace
{
	/**
	 * An in-memory, never-saved package holding one texture imported the way Interchange does it:
	 * the texture creates an empty import data of its own, and the import assigns a new one in its
	 * place. The replaced one stays an inner of the texture, as it does until a garbage collection.
	 * An empty Source leaves the assigned import data with no source file.
	 */
	struct FAcScrubProbe
	{
		UPackage* Package = nullptr;
		UTexture2D* Asset = nullptr;
		UAssetImportData* Replaced = nullptr;

		FAcScrubProbe(const FString& Root, UClass* ImportDataClass, const FString& Source)
		{
			Package = CreatePackage(*(Root / TEXT("AcScrubProbe_") + FGuid::NewGuid().ToString()));
			// Neither package nor texture is RF_Transient: a transient one is not an asset, so the
			// package scrub's FindAssetInPackage would skip it. The destructor discards both unsaved.
			Asset = NewObject<UTexture2D>(Package, TEXT("Probe"), RF_Public | RF_Standalone);
			Replaced = Asset->AssetImportData;
			UAssetImportData* Data = NewObject<UAssetImportData>(Asset, ImportDataClass);
			if (!Source.IsEmpty())
			{
				Data->UpdateFilenameOnly(Source);
			}
			Asset->AssetImportData = Data;
		}

		~FAcScrubProbe()
		{
			Asset->ClearFlags(RF_Standalone);
			Package->SetDirtyFlag(false);
			Package->MarkAsGarbage();
		}

		UAssetImportData* Data() const
		{
			return Asset->AssetImportData;
		}
	};

	FString ProjectPath(const FString& Relative)
	{
		FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		FPaths::NormalizeDirectoryName(ProjectDir);
		return ProjectDir / Relative;
	}

	/**
	 * The one source as stored in the asset (what the .uasset serializes), resolved against the
	 * package's own folder the way Reimport does. Resolving through ExtractFilenames would fall
	 * back to the process directory for a source file that does not exist on this machine.
	 */
	FString StoredSource(const UAssetImportData* Data, FString& OutStored)
	{
		const TArray<FAssetImportInfo::FSourceFile>& Files = Data->SourceData.SourceFiles;
		OutStored = Files.Num() == 1 ? Files[0].RelativeFilename : FString();
		if (OutStored.IsEmpty() || !FPaths::IsRelative(OutStored))
		{
			return OutStored;
		}
		const FString PackageFile = FPackageName::LongPackageNameToFilename(Data->GetOutermost()->GetName());
		return FPaths::ConvertRelativePathToFull(FPaths::GetPath(PackageFile) / OutStored);
	}

	void TestSourceIs(FAutomationTestBase& Test, const TCHAR* What, const UAssetImportData* Data,
		const FString& Expected, bool bExpectRelative)
	{
		FString Stored;
		const FString Actual = StoredSource(Data, Stored);
		Test.TestTrue(FString::Printf(TEXT("%s (stored '%s', expected '%s')"), What, *Stored, *Expected),
			!Actual.IsEmpty() && FPaths::IsSamePath(Actual, Expected));
		Test.TestEqual(FString::Printf(TEXT("%s is stored %s"), What,
			bExpectRelative ? TEXT("package-relative, with no drive") : TEXT("as recorded")),
			FPaths::IsRelative(Stored) && !Stored.Contains(TEXT(":")), bExpectRelative);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcImportPathScrubImportedAssetTest,
	"Mattekar.Editor.ImportPathScrub.ImportedAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcImportPathScrubImportedAssetTest::RunTest(const FString&)
{
	// A path from some other checkout on another drive: exactly what a re-import records.
	const FString ForeignSourceArt = TEXT("Q:/elsewhere/checkout/ue/SourceArt/Probe/probe_albedo.png");
	const FString ForeignGenerated = TEXT("Q:/elsewhere/out/generated/probe_mesh.fbx");

	TestTrue(TEXT("Mattekar content is committed content"),
		UAcImportPathScrub::IsCommittedContentPackage(TEXT("/Game/Mattekar/Rendition/T_Probe")));
	TestFalse(TEXT("generated DAT content is not committed content"),
		UAcImportPathScrub::IsCommittedContentPackage(TEXT("/Game/AcAssets/T_Probe")));

	{
		FAcScrubProbe Probe(TEXT("/Game/Mattekar/Tests"), UAssetImportData::StaticClass(), ForeignSourceArt);
		TestTrue(TEXT("the probe texture still holds the import data the import replaced"),
			Probe.Replaced && Probe.Replaced != Probe.Data());
		FString Change;
		TestTrue(TEXT("a committed import is scrubbed"),
			UAcImportPathScrub::ScrubImportedAsset(Probe.Asset, Change));
		TestTrue(FString::Printf(TEXT("the change report names the recorded source ('%s')"), *Change),
			Change.Left(Change.Find(TEXT(" -> "))).Contains(TEXT("probe_albedo.png")));
		TestSourceIs(*this, TEXT("a SourceArt source is re-pointed into this checkout"), Probe.Data(),
			ProjectPath(TEXT("SourceArt/Probe/probe_albedo.png")), true);
		TestFalse(TEXT("the change report names no foreign drive after the arrow"),
			Change.Mid(Change.Find(TEXT(" -> "))).Contains(TEXT("Q:/")));
		TestFalse(TEXT("a second completion report for the same asset changes nothing"),
			UAcImportPathScrub::ScrubImportedAsset(Probe.Asset, Change));
	}

	{
		FAcScrubProbe Probe(TEXT("/Game/Mattekar/Tests"), UInterchangeAssetImportData::StaticClass(), ForeignGenerated);
		UInterchangeAssetImportData* Interchange = Cast<UInterchangeAssetImportData>(Probe.Data());
		Interchange->NodeUniqueID = TEXT("Factory_") + ForeignGenerated;
		FString Change;
		TestTrue(TEXT("a committed Interchange import is scrubbed"),
			UAcImportPathScrub::ScrubImportedAsset(Probe.Asset, Change));
		TestTrue(TEXT("the factory node id that embeds the path is cleared"),
			Interchange->NodeUniqueID.IsEmpty());
		TestEqual(TEXT("the saved pipelines are cleared"), Interchange->GetPipelines().Num(), 0);
		TestSourceIs(*this, TEXT("a source outside SourceArt is re-pointed at Saved/GeneratedImport"),
			Interchange, ProjectPath(TEXT("Saved/GeneratedImport/probe_mesh.fbx")), true);
		TestFalse(TEXT("a scrubbed Interchange import is left alone the second time"),
			UAcImportPathScrub::ScrubImportedAsset(Probe.Asset, Change));
	}

	{
		FAcScrubProbe Probe(TEXT("/Game/AcAssets/Tests"), UAssetImportData::StaticClass(), ForeignSourceArt);
		FString Change;
		TestFalse(TEXT("a generated import is left alone"),
			UAcImportPathScrub::ScrubImportedAsset(Probe.Asset, Change));
		TestSourceIs(*this, TEXT("its recorded source still resolves where it was imported from"),
			Probe.Data(), ForeignSourceArt, false);
	}

	TestFalse(TEXT("a null asset is ignored"),
		[] { FString Change; return UAcImportPathScrub::ScrubImportedAsset(nullptr, Change); }());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcImportPathScrubPackagesTest,
	"Mattekar.Editor.ImportPathScrub.Packages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcImportPathScrubPackagesTest::RunTest(const FString&)
{
	// Dry runs only: the probe packages are never saved.
	{
		FAcScrubProbe Probe(TEXT("/Game/Mattekar/Tests"), UInterchangeAssetImportData::StaticClass(),
			TEXT("Q:/elsewhere/checkout/ue/SourceArt/Probe/probe_glyph.png"));
		TArray<FString> Report;
		TestEqual(TEXT("a package whose texture holds a replaced import data scrubs"),
			UAcImportPathScrub::ScrubImportPaths({Probe.Package->GetName()}, /*bDryRun*/ true, Report), 0);
		const FString Line = Report.Num() == 1 ? Report[0] : FString();
		TestTrue(FString::Printf(TEXT("the report names the recorded source and its stand-in ('%s')"), *Line),
			Line.StartsWith(TEXT("WOULD ")) && Line.Contains(TEXT("probe_glyph.png -> "))
				&& Line.EndsWith(TEXT("/SourceArt/Probe/probe_glyph.png")));
	}

	{
		FAcScrubProbe Probe(TEXT("/Game/Mattekar/Tests"), UInterchangeAssetImportData::StaticClass(), FString());
		TArray<FString> Report;
		TestEqual(TEXT("import data that records no source fails rather than reporting a scrub"),
			UAcImportPathScrub::ScrubImportPaths({Probe.Package->GetName()}, /*bDryRun*/ true, Report), 1);
		TestTrue(TEXT("the failure says why"),
			Report.Num() == 1 && Report[0].StartsWith(TEXT("FAIL ")) && Report[0].Contains(TEXT("no source")));
	}
	return true;
}

#endif
