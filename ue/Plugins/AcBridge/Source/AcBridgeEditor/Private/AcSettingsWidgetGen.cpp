#include "AcSettingsWidgetGen.h"
#include "AcBridgeEditorLog.h"

#include "AcSettingsWidget.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "WidgetBlueprint.h"

int32 UAcSettingsWidgetGenCommandlet::Main(const FString& Params)
{
	(void)Params;
	const FString PackageName(TEXT("/AcBridge/UI/WBP_AcSettings"));
	const FName AssetName(TEXT("WBP_AcSettings"));
	UPackage* Package = CreatePackage(*PackageName);
	if (Package == nullptr)
	{
		UE_LOG(LogAcBridgeEditor, Error, TEXT("[settings-widget] could not create package"));
		return 1;
	}
	Package->FullyLoad();

	UWidgetBlueprint* Blueprint = FindObject<UWidgetBlueprint>(Package, *AssetName.ToString());
	if (Blueprint == nullptr)
	{
		Blueprint = Cast<UWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(
			UAcSettingsWidget::StaticClass(), Package, AssetName, BPTYPE_Normal,
			UWidgetBlueprint::StaticClass(), UWidgetBlueprintGeneratedClass::StaticClass(),
			TEXT("AcSettingsWidgetGen")));
		if (Blueprint == nullptr)
		{
			UE_LOG(LogAcBridgeEditor, Error, TEXT("[settings-widget] blueprint creation failed"));
			return 1;
		}
		FAssetRegistryModule::AssetCreated(Blueprint);
	}
	if (Blueprint->ParentClass != UAcSettingsWidget::StaticClass())
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("[settings-widget] existing asset has unexpected parent %s"),
			Blueprint->ParentClass != nullptr
				? *Blueprint->ParentClass->GetPathName() : TEXT("None"));
		return 1;
	}
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	Package->MarkPackageDirty();
	const FString FileName = FPackageName::LongPackageNameToFilename(
		PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	if (!UPackage::SavePackage(Package, Blueprint, *FileName, SaveArgs))
	{
		UE_LOG(LogAcBridgeEditor, Error, TEXT("[settings-widget] could not save %s"), *FileName);
		return 1;
	}
	UE_LOG(LogAcBridgeEditor, Display,
		TEXT("[settings-widget] saved %s with parent %s"),
		*PackageName, *Blueprint->ParentClass->GetPathName());
	return 0;
}
