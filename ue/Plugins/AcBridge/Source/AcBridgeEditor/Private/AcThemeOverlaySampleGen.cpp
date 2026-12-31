#include "AcThemeOverlaySampleGen.h"
#include "AcBridgeEditorLog.h"

#include "AcUiTheme.h"
#include "AcUiThemeOverlay.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

int32 UAcThemeOverlaySampleGenCommandlet::Main(const FString& Params)
{
	(void)Params;
	const FString PackageName(TEXT("/AcSampleUiMod/UI/DA_AcSampleThemeOverlay"));
	const FName AssetName(TEXT("DA_AcSampleThemeOverlay"));
	UPackage* Package = CreatePackage(*PackageName);
	if (Package == nullptr)
	{
		UE_LOG(LogAcBridgeEditor, Error, TEXT("[theme-overlay-sample] could not create package"));
		return 1;
	}
	Package->FullyLoad();

	UAcUiThemeOverlay* Overlay = FindObject<UAcUiThemeOverlay>(Package, *AssetName.ToString());
	if (Overlay == nullptr)
	{
		Overlay = NewObject<UAcUiThemeOverlay>(Package, AssetName, RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(Overlay);
	}
	// A verdigris accent: the titles, rules and selection edge take it; everything else stays the
	// shipped theme's. Each value keeps the shipped rules (text 4.5:1, edges 3:1) in both variants.
	Overlay->SchemaVersion = AcUiTheme::SchemaVersion;
	Overlay->Colors.Reset();
	Overlay->Faces.Reset();
	const auto Set = [Overlay](const TCHAR* Token, const TCHAR* Normal, const TCHAR* HighContrast)
	{
		FAcUiThemeOverlayColor& Color = Overlay->Colors.Add(FName(Token));
		Color.Normal = Normal;
		Color.HighContrast = HighContrast;
	};
	Set(TEXT("color.accent"), TEXT("#7fc4b0"), TEXT("#9ff0da"));
	Set(TEXT("color.accentStrong"), TEXT("#a3dccb"), TEXT("#bff7e6"));
	Set(TEXT("color.selectionEdge"), TEXT("#7fc4b0"), TEXT("#9ff0da"));

	Package->MarkPackageDirty();
	const FString FileName = FPackageName::LongPackageNameToFilename(
		PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	if (!UPackage::SavePackage(Package, Overlay, *FileName, SaveArgs))
	{
		UE_LOG(LogAcBridgeEditor, Error, TEXT("[theme-overlay-sample] could not save %s"), *FileName);
		return 1;
	}
	UE_LOG(LogAcBridgeEditor, Display, TEXT("[theme-overlay-sample] saved %s (%d colour tokens)"),
		*PackageName, Overlay->Colors.Num());
	return 0;
}
