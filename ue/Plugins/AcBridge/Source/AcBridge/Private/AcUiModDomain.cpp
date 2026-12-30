#include "AcUiModDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcFrameContext.h" // FAcFrameContextV2 -- Ctx.bInWorld; own the include (unity-blob independence)
#include "AcTargetHud.h" // UAcHudPanel -- the mod-API panel base every mod class must derive from
#include "AcUiModDeclarations.h"
#include "AcUiModel.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcUiMod, Log, All);

static TAutoConsoleVariable<int32> CVarUiMods(
	TEXT("ac.UiMods"), 1,
	TEXT("Load user-content UI mod widgets (ADR 0013). 0 disables the mod loader."),
	ECVF_Default);

void UAcUiModDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	ResolvedModClasses.Reset();
	bModClassesResolved = false;
}

void UAcUiModDomain::Deinitialize()
{
	TeardownMods();
	ResolvedModClasses.Reset();
	bModClassesResolved = false;
	Subsystem = nullptr;
}

void UAcUiModDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (CVarUiMods.GetValueOnGameThread() == 0)
	{
		TeardownMods();
		return;
	}
	// Same rule as the first-party panel domains: every out-of-world dispatch is immediately
	// followed by OnBridgeLost, so creating here would churn widgets at character select.
	if (!Ctx.bInWorld)
	{
		return;
	}
	EnsureMods();
}

void UAcUiModDomain::OnBridgeLost()
{
	TeardownMods();
}

TArray<FString> UAcUiModDomain::GetLoadedModClassPaths() const
{
	TArray<FString> Paths;
	Paths.Reserve(ResolvedModClasses.Num());
	for (const TSubclassOf<UAcHudPanel>& ModClass : ResolvedModClasses)
	{
		Paths.Add(ModClass ? ModClass->GetPathName() : FString());
	}
	return Paths;
}

FString UAcUiModDomain::GetModWidgetText() const
{
	TArray<FString> Runs;
	for (const TObjectPtr<UAcHudPanel>& Widget : ModWidgets)
	{
		if (Widget == nullptr || Widget->WidgetTree == nullptr)
		{
			continue;
		}
		Widget->WidgetTree->ForEachWidget([&Runs](UWidget* Child)
		{
			if (const UTextBlock* Text = Cast<UTextBlock>(Child))
			{
				const FString Run = Text->GetText().ToString();
				if (!Run.IsEmpty())
				{
					Runs.Add(Run);
				}
			}
		});
	}
	return FString::Join(Runs, TEXT("\n"));
}

void UAcUiModDomain::EnsureMods()
{
	if (ModWidgets.Num() > 0)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return; // no viewport yet (early load) -- try again next tick
	}
	ResolveModClasses();
	for (const TSubclassOf<UAcHudPanel>& ModClass : ResolvedModClasses)
	{
		UAcHudPanel* Widget = CreateWidget<UAcHudPanel>(World, ModClass);
		if (Widget == nullptr)
		{
			UE_LOG(LogAcUiMod, Warning, TEXT("failed to create mod widget %s"),
				*ModClass->GetPathName());
			continue;
		}
		// Mods share the band above the HUD and stay above it while editing, so an overlapping
		// mod can be moved aside before the panel below (AcUiZBands::ModHud).
		UAcUiWindowManager::PresentIn(Subsystem, Widget, EAcUiPresentSource::ModExtension);
		ModWidgets.Add(Widget);
	}
}

void UAcUiModDomain::ResolveModClasses()
{
	if (bModClassesResolved)
	{
		return;
	}
	bModClassesResolved = true;
	ResolvedModClasses.Reset();
	TArray<FString> Listed;
	for (const FSoftClassPath& ClassPath : ModWidgetClasses)
	{
		if (!ClassPath.IsNull())
		{
			Listed.Add(ClassPath.ToString());
		}
	}
	const TArray<FString> ClassPaths = AcUiModDeclarations::Merge(
		AcUiModDeclarations::FindInstalled(), &AcUiModDeclarations::FDeclaration::WidgetClasses,
		Listed, UAcUiModel::UiModelVersion, TEXT("widget classes"));
	ConfiguredModCount = ClassPaths.Num();
	for (const FString& Path : ClassPaths)
	{
		const FSoftClassPath ClassPath(Path);
		UClass* LoadedClass = ClassPath.TryLoadClass<UUserWidget>();
		if (LoadedClass == nullptr)
		{
			// Fail closed: an absent optional mod is a warning, never an error or a fallback.
			UE_LOG(LogAcUiMod, Warning, TEXT("mod class %s did not load; skipping"),
				*ClassPath.ToString());
			continue;
		}
		if (!LoadedClass->IsChildOf(UAcHudPanel::StaticClass()))
		{
			UE_LOG(LogAcUiMod, Warning,
				TEXT("mod class %s does not derive from AcHudPanel (the versioned mod API base); skipping"),
				*ClassPath.ToString());
			continue;
		}
		ResolvedModClasses.Add(LoadedClass);
	}
}

void UAcUiModDomain::TeardownMods()
{
	for (const TObjectPtr<UAcHudPanel>& Widget : ModWidgets)
	{
		if (Widget != nullptr)
		{
			Widget->RemoveFromParent();
		}
	}
	ModWidgets.Reset();
}
