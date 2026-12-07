#include "AcSurfaceTierSaveHook.h"
#include "AcRenditionCommandletLog.h"
#include "AcWorldMaterialWeather.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IPythonScriptPlugin.h"
#include "Materials/Material.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMisc.h"
#include "Misc/Paths.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "Widgets/Notifications/SNotificationList.h"

static TArray<FString> PendingMasters;
static FDelegateHandle SavedHandle;
static FDelegateHandle EndFrameHandle;
static bool bFlushing = false;

static FString ToolsDirectory()
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tools"));
}

static void OnPackageSaved(const FString&, UPackage* Package, FObjectPostSaveContext Context)
{
	// A cook or an autosave writes no new user content to the real package; a failed save wrote nothing.
	if (!Package || !Context.SaveSucceeded() || Context.IsProceduralSave() || Context.IsCooking() ||
		Context.IsFromAutoSave())
	{
		return;
	}
	const FString PackageName = Package->GetName();
	ForEachObjectWithPackage(Package, [&PackageName](UObject* Object)
	{
		UMaterial* Material = Cast<UMaterial>(Object);
		if (!Material || !AcWorldMaterialWeather::IsInScope(*Material, PackageName))
		{
			return true;
		}
		// PromoteHoltburgMaterial does the same: an importer may save a graph it never recompiled.
		Material->UpdateCachedExpressionData();
		if (!AcWorldMaterialWeather::HasTierGates(*Material))
		{
			return true;
		}
		if (IsRunningCommandlet())
		{
			UE_LOG(LogAcRenditionCommandlet, Warning, TEXT("[surface-tiers] PENDING: a commandlet cannot author "
				"%s's surface tier set. In a running editor, run: py \"%s/authored_surface_tiers.py\" %s"),
				*PackageName, *ToolsDirectory().Replace(TEXT("\\"), TEXT("/")), *PackageName);
		}
		else
		{
			PendingMasters.AddUnique(PackageName);
		}
		return true;
	}, false);
}

static void Notify(const FString& Message)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	FNotificationInfo Info(FText::FromString(Message));
	Info.ExpireDuration = 10.0f;
	if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(SNotificationItem::CS_Fail);
	}
}

bool AcSurfaceTierSaveHook::Flush(FString& OutLog)
{
	OutLog.Reset();
	// The script's own MIC saves land back in OnPackageSaved; they are instances, not masters.
	if (bFlushing || PendingMasters.IsEmpty())
	{
		return true;
	}
	IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
	if (!Python || !Python->IsPythonInitialized())
	{
		return true; // keep the masters queued until Python is up
	}
	TGuardValue<bool> FlushingGuard(bFlushing, true);
	TArray<FString> Masters = MoveTemp(PendingMasters);
	PendingMasters.Reset();
	TArray<FString> Quoted;
	for (const FString& Master : Masters)
	{
		Quoted.Add(TEXT("'") + Master + TEXT("'")); // long package names never hold a quote
	}
	FPythonCommandEx Command{};
	Command.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
	Command.FileExecutionScope = EPythonFileExecutionScope::Private;
	Command.Command = FString::Printf(TEXT("import sys\ntools = r'%s'\nif tools not in sys.path:\n"
		"    sys.path.insert(0, tools)\nimport authored_surface_tiers\nauthored_surface_tiers.refresh_saved([%s])\n"),
		*ToolsDirectory(), *FString::Join(Quoted, TEXT(", ")));
	const bool bSucceeded = Python->ExecPythonCommandEx(Command);
	TArray<FString> Lines;
	for (const FPythonLogOutputEntry& Entry : Command.LogOutput)
	{
		Lines.Add(Entry.Output);
	}
	if (!bSucceeded && !Command.CommandResult.IsEmpty())
	{
		Lines.Add(Command.CommandResult);
	}
	OutLog = FString::Join(Lines, TEXT("\n"));
	if (!bSucceeded)
	{
		const FString Joined = FString::Join(Masters, TEXT(", "));
		UE_LOG(LogAcRenditionCommandlet, Error, TEXT("[surface-tiers] FAILED to author the surface tier sets of %s; "
			"the WorldMaterialWeather sweep will reject them until py \"%s/authored_surface_tiers.py\" %s passes."),
			*Joined, *ToolsDirectory().Replace(TEXT("\\"), TEXT("/")), *FString::Join(Masters, TEXT(" ")));
		Notify(FString::Printf(TEXT("Surface tier sets failed for %s; see the Output Log."), *Joined));
	}
	return bSucceeded;
}

static void FlushAtEndOfFrame()
{
	FString Log;
	AcSurfaceTierSaveHook::Flush(Log);
}

void AcSurfaceTierSaveHook::Install()
{
	if (!SavedHandle.IsValid())
	{
		SavedHandle = UPackage::PackageSavedWithContextEvent.AddStatic(&OnPackageSaved);
	}
	if (!EndFrameHandle.IsValid() && GIsEditor && !IsRunningCommandlet())
	{
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddStatic(&FlushAtEndOfFrame);
	}
}

void AcSurfaceTierSaveHook::Uninstall()
{
	UPackage::PackageSavedWithContextEvent.Remove(SavedHandle);
	SavedHandle.Reset();
	FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
	EndFrameHandle.Reset();
	PendingMasters.Reset();
}
