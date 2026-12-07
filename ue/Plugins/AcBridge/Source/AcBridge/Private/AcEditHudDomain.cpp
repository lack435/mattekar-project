#include "AcEditHudDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcEditHudWidget.h"
#include "AcHudPanel.h"
#include "AcLayoutProfileStore.h"
#include "AcLegacyViewDomain.h"
#include "AcPresentationFrame.h"
#include "AcUiHudSnap.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/ConfigCacheIni.h"

/** A world in Edit HUD mode now, and the domain editing it (PIE has one; a test world may join it). */
struct FAcEditHudWorld
{
	TWeakObjectPtr<const UWorld> World;
	TWeakObjectPtr<UAcEditHudDomain> Domain;
};
static TArray<FAcEditHudWorld> GAcEditHudWorlds;

static const FName GAcEditHudAction(TEXT("ui.edit_hud"));
/** #2316: the snap grid's machine setting in MattekarUser.ini. */
static const TCHAR* const GAcEditHudConfigSection = TEXT("Mattekar.EditHud");
static const TCHAR* const GAcEditHudVersionKey = TEXT("Version");
static const TCHAR* const GAcEditHudGridSizeKey = TEXT("GridSize");
static constexpr int32 GAcEditHudConfigVersion = 1;

bool UAcEditHudDomain::IsEditingIn(const UWorld* World)
{
	if (World == nullptr)
	{
		return false;
	}
	for (const FAcEditHudWorld& Entry : GAcEditHudWorlds)
	{
		if (Entry.World.Get() == World)
		{
			return true;
		}
	}
	return false;
}

UAcEditHudDomain* UAcEditHudDomain::FindEditing(const UWorld* World)
{
	for (const FAcEditHudWorld& Entry : GAcEditHudWorlds)
	{
		if (World && Entry.World.Get() == World)
		{
			return Entry.Domain.Get();
		}
	}
	return nullptr;
}

FAcOnEditHudChanged& UAcEditHudDomain::OnEditHudChanged()
{
	static FAcOnEditHudChanged Event;
	return Event;
}

void UAcEditHudDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Registered right after the window manager, whose layout profile the session edits.
	WindowManager = Owner.GetDomain<UAcUiWindowManager>();
	if (UGameInstance* GameInstance = Owner.GetWorld() != nullptr ? Owner.GetWorld()->GetGameInstance() : nullptr)
	{
		SettingsSubsystem = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>();
	}
	bGridConfigBound = true;
	LoadGridSize();
	RegisterWindowHooks();
}

FConfigFile* UAcEditHudDomain::GetGridConfig() const
{
	if (bUseTestGridConfig)
	{
		return TestGridConfig;
	}
	// Not Initialized (a test's domain without its own file): nothing is read or saved.
	return bGridConfigBound && GConfig ? GConfig->Find(UMattekarPlayerSettings::GetUserConfigFilename()) : nullptr;
}

void UAcEditHudDomain::SetGridConfigForTesting(FConfigFile* File)
{
	bUseTestGridConfig = true;
	TestGridConfig = File;
	LoadGridSize();
}

void UAcEditHudDomain::LoadGridSize()
{
	GridSize = static_cast<int32>(AcUiHudSnap::GDefaultGrid);
	const FConfigFile* File = GetGridConfig();
	FString Value;
	if (!File || !File->GetString(GAcEditHudConfigSection, GAcEditHudGridSizeKey, Value))
	{
		return;
	}
	const int32 Size = FCString::Atoi(*Value);
	if (Value.TrimStartAndEnd().IsNumeric() && AcUiHudSnap::IsGridSize(Size))
	{
		GridSize = Size;
	}
	else
	{
		UE_LOG(LogAcUi, Warning, TEXT("Edit HUD grid size '%s' in [%s] is not one of Off, 4, 8, 16 or 32: using 8"), *Value,
			GAcEditHudConfigSection);
	}
}

bool UAcEditHudDomain::SetGridSize(int32 Size)
{
	if (!AcUiHudSnap::IsGridSize(Size))
	{
		return false;
	}
	if (Size == GridSize)
	{
		return true;
	}
	GridSize = Size;
	const bool bReadOnly = WindowManager && WindowManager->GetLayoutProfiles().IsSessionReadOnly();
	FConfigFile* File = GetGridConfig();
	if (FAcUiToolingLayoutScope::IsActive() || bReadOnly || !File)
	{
		UE_LOG(LogAcUi, Log, TEXT("Edit HUD grid size %d for this run only (not saved)"), GridSize);
		return true;
	}
	File->SetString(GAcEditHudConfigSection, GAcEditHudVersionKey, *FString::FromInt(GAcEditHudConfigVersion));
	File->SetString(GAcEditHudConfigSection, GAcEditHudGridSizeKey, *FString::FromInt(GridSize));
	FString FlushError;
	if (!bUseTestGridConfig && !UMattekarPlayerSettings::FlushUserConfig(FlushError))
	{
		// It still applies this run; the next change tries the save again.
		UE_LOG(LogAcUi, Warning, TEXT("Edit HUD grid size was not saved: %s"), *FlushError);
	}
	UE_LOG(LogAcUi, Log, TEXT("Edit HUD grid size %d"), GridSize);
	return true;
}

void UAcEditHudDomain::ConnectForTesting(UAcUiWindowManager& InWindowManager, UWorld* InWorld,
	UMattekarSettingsSubsystem* InSettings, uint32 Gid, TFunction<bool()> KeyPressed)
{
	WindowManager = &InWindowManager;
	TestWorld = InWorld;
	SettingsSubsystem = InSettings;
	KeyPressedOverride = MoveTemp(KeyPressed);
	bInWorld = true;
	LastGid = Gid;
	RegisterWindowHooks();
}

void UAcEditHudDomain::RegisterWindowHooks()
{
	if (!WindowManager)
	{
		return;
	}
	// The registry's control (ac_ui, the menu bar) reaches the mode as a panel: opening it enters Edit HUD,
	// closing it is Done, and the toggle is the key's.
	FAcUiWindowHooks Hooks;
	Hooks.Open = [this](int32 Tab, FAcUiControlOutcome& Outcome)
	{
		(void)Tab;
		Outcome.Via = TEXT("UAcEditHudDomain::Begin");
		return Begin() || bEditing;
	};
	Hooks.Close = [this](FAcUiControlOutcome& Outcome)
	{
		Outcome.Via = TEXT("UAcEditHudDomain::Done");
		return Done();
	};
	Hooks.Toggle = [this](FAcUiControlOutcome& Outcome)
	{
		Outcome.Via = bEditing ? TEXT("UAcEditHudDomain::Done") : TEXT("UAcEditHudDomain::Begin");
		return Toggle();
	};
	WindowManager->RegisterWindowHooks(AcUiPanels::EditHudPanelId, MoveTemp(Hooks));
}

void UAcEditHudDomain::Deinitialize()
{
	End(EAcEditHudEnd::Interrupted);
	TeardownWidget();
	WindowManager = nullptr;
	SettingsSubsystem = nullptr;
	Subsystem = nullptr;
}

UWorld* UAcEditHudDomain::GetEditWorld() const
{
	return Subsystem ? Subsystem->GetWorld() : TestWorld.Get();
}

bool UAcEditHudDomain::IsSystemMenuOpen() const
{
	return SettingsSubsystem && SettingsSubsystem->IsSystemMenuOpen();
}

bool UAcEditHudDomain::IsRetailUiHosted() const
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	return Legacy && Legacy->IsRetailUiHosted();
}

void UAcEditHudDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	bInWorld = Ctx.bInWorld;
	LastGid = Ctx.PlayerGuid;
	const FAcLayoutProfileStore* Store = WindowManager ? &WindowManager->GetLayoutProfiles() : nullptr;
	// Q7(a): leaving the world or a GID change mid-session commits (the window manager, ticked first, has
	// already flushed the store on a GID change; a profile action from Settings ends the session too).
	// #5893: so does Original View hosting retail's UI, which collapses the HUD being edited.
	if (bEditing && (!Ctx.bInWorld || Ctx.PlayerGuid != SessionGid || !Store || !Store->IsEditSessionOpen() ||
		IsRetailUiHosted()))
	{
		End(EAcEditHudEnd::Interrupted);
	}
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	const bool bPressed = KeyPressedOverride ? KeyPressedOverride()
		: Input != nullptr && Input->ConsumeActionPressed(GAcEditHudAction);
	if (bPressed && Ctx.bInWorld)
	{
		Toggle();
	}
	if (bEditing)
	{
		UpdateOverlapWarnings(false);
		// The element menu closed (a choice outside it, Escape): it is for no element now.
		if (!MenuElementId.IsNone() && (!Widget || !Widget->IsElementMenuOpen()))
		{
			MenuElementId = NAME_None;
			if (Widget)
			{
				// Its Reset element question goes with it, unanswered (#2316).
				Widget->CloseElementMenu();
			}
		}
	}
}

void UAcEditHudDomain::OnBridgeLost()
{
	End(EAcEditHudEnd::Interrupted);
	TeardownWidget();
	bInWorld = false;
}

bool UAcEditHudDomain::DismissForEscape()
{
	if (!bEditing)
	{
		return false;
	}
	// #2316: a question the toolbar asks is answered no first; then Cancel asks, unless nothing would be lost.
	if (Widget && Widget->DismissPrompts())
	{
		return true;
	}
	if (HasSessionChanges() && Widget && Widget->AskCancel())
	{
		return true;
	}
	return Cancel();
}

bool UAcEditHudDomain::HasSessionChanges() const
{
	return bEditing && WindowManager && WindowManager->GetLayoutProfiles().HasEditSessionChanges();
}

bool UAcEditHudDomain::Begin()
{
	// #5893: nothing to edit while Original View hosts retail's UI (the Ctrl+H key comes here ungated).
	if (bEditing || !bInWorld || IsSystemMenuOpen() || IsRetailUiHosted() || !WindowManager)
	{
		return false;
	}
	FAcLayoutProfileStore& Store = WindowManager->GetLayoutProfiles();
	if (!Store.IsActive() || Store.GetGid() != LastGid || !Store.BeginEditSession())
	{
		UE_LOG(LogAcUi, Log, TEXT("Edit HUD not entered: no active layout profile for the character in the world"));
		return false;
	}
	SessionGid = Store.GetGid();
	SetEditing(true);
	EnsureWidget();
	if (SettingsSubsystem)
	{
		// Escape is Cancel: the newest surface, so first in the Escape stack while editing.
		SettingsSubsystem->RegisterEscapeDismissable(this);
	}
	UE_LOG(LogAcUi, Log, TEXT("Edit HUD entered for %08X"), SessionGid);
	return true;
}

bool UAcEditHudDomain::Done()
{
	if (!bEditing)
	{
		return false;
	}
	End(EAcEditHudEnd::Done);
	return true;
}

bool UAcEditHudDomain::Cancel()
{
	if (!bEditing)
	{
		return false;
	}
	End(EAcEditHudEnd::Cancel);
	return true;
}

bool UAcEditHudDomain::Toggle()
{
	return bEditing ? Done() : Begin();
}

TArray<FName> UAcEditHudDomain::CollectHudIds() const
{
	TArray<FName> Ids;
	for (const FAcUiPanelDescriptor& Descriptor : AcUiPanels::GetDescriptors())
	{
		if (Descriptor.Tier == EAcUiTier::Hud && Descriptor.Id != AcUiPanels::EditHudPanelId)
		{
			Ids.Add(Descriptor.Id);
		}
	}
	// An unframed mod panel is a HUD element too (it edits in the mod band); a framed one is a window.
	if (UWorld* World = GetEditWorld())
	{
		AcUiPanels::ForEachLivePanel(*World, [&Ids](UAcHudPanel& Panel)
		{
			if (Panel.GetWindowFrame() == nullptr && AcUiPanels::FindDescriptor(Panel.GetHudPanelId()) == nullptr)
			{
				Ids.AddUnique(Panel.GetHudPanelId());
			}
		});
	}
	// Each chat tab's own window (`Chat.<tab id>`) is a HUD element too; its tab and `detached` stay.
	TArray<FAcLayoutChatTab> Tabs;
	if (WindowManager && WindowManager->GetChatTabs(Tabs))
	{
		for (const FAcLayoutChatTab& Tab : Tabs)
		{
			Ids.AddUnique(FName(*(FString(AcLayoutProfileFormat::ChatPanelKey) + TEXT(".") + Tab.Id)));
		}
	}
	// #2590: in Split mode each split spell bar window (`ActionBar.<n>`) is one too, as a chat tab's window is.
	if (WindowManager)
	{
		for (const FName Id : WindowManager->GetSpellBarWindowIds())
		{
			Ids.AddUnique(Id);
		}
	}
	return Ids;
}

void UAcEditHudDomain::UpdateOverlapWarnings(bool bClear)
{
	UWorld* World = GetEditWorld();
	if (!World)
	{
		return;
	}
	TArray<UAcHudPanel*> Panels;
	TArray<FAcUiHudSnapFrame> Frames;
	AcUiPanels::ForEachLivePanel(*World, [bClear, &Panels, &Frames](UAcHudPanel& Panel)
	{
		Panels.Add(&Panel);
		FAcUiHudSnapFrame Frame;
		Frame.Id = Panel.GetHudPanelId();
		if (!bClear && Panel.GetEditHudFrame(Frame.Rect))
		{
			Frames.Add(Frame);
		}
	});
	const TArray<FName> Overlapping = AcUiHudSnap::FindOverlapping(Frames);
	for (UAcHudPanel* Panel : Panels)
	{
		Panel->SetEditHudOverlap(Overlapping.Contains(Panel->GetHudPanelId()));
	}
}

bool UAcEditHudDomain::Reset()
{
	if (!bEditing || !WindowManager)
	{
		return false;
	}
	UAcHudPanel::CancelAllLayoutInteractions(GetEditWorld());
	// Within the session: held like a drag, written by Done, undone by Cancel.
	const bool bChanged = WindowManager->GetLayoutProfiles().ResetPlacements(CollectHudIds(), FPlatformTime::Seconds());
	WindowManager->PushLayoutProfile();
	RefreshElementMenu();
	UE_LOG(LogAcUi, Log, TEXT("Edit HUD reset: %s"), bChanged ? TEXT("the HUD elements are at their default places and look")
		: TEXT("every HUD element was already at its default place"));
	return true;
}

void UAcEditHudDomain::End(EAcEditHudEnd How)
{
	if (!bEditing)
	{
		return;
	}
	// A drag still held is given up, never half-saved.
	UAcHudPanel::CancelAllLayoutInteractions(GetEditWorld());
	if (WindowManager)
	{
		FAcLayoutProfileStore& Store = WindowManager->GetLayoutProfiles();
		if (How == EAcEditHudEnd::Cancel)
		{
			if (Store.CancelEditSession())
			{
				// The document is as Begin found it; the panels go back to it.
				WindowManager->PushLayoutProfile();
			}
		}
		else
		{
			Store.CommitEditSession();
		}
	}
	if (SettingsSubsystem)
	{
		SettingsSubsystem->UnregisterEscapeDismissable(this);
	}
	// The element menu (P5-3) closes with the toolbar that holds it, and a question it asks goes unanswered.
	MenuElementId = NAME_None;
	UnrecordedLooks.Reset();
	if (Widget)
	{
		Widget->DismissPrompts();
	}
	TeardownWidget();
	UpdateOverlapWarnings(true);
	SetEditing(false);
	UE_LOG(LogAcUi, Log, TEXT("Edit HUD left for %08X (%s)"), SessionGid, How == EAcEditHudEnd::Done ? TEXT("done")
		: How == EAcEditHudEnd::Cancel ? TEXT("cancelled") : TEXT("left the world, changed character or lost the bridge: kept"));
	SessionGid = 0u;
}

void UAcEditHudDomain::SetEditing(bool bInEditing)
{
	bEditing = bInEditing;
	const UWorld* World = GetEditWorld();
	GAcEditHudWorlds.RemoveAll([World](const FAcEditHudWorld& Entry)
	{
		return !Entry.World.IsValid() || Entry.World.Get() == World;
	});
	if (bEditing && World)
	{
		GAcEditHudWorlds.Add(FAcEditHudWorld{World, this});
	}
	OnEditHudChanged().Broadcast(World, bEditing);
}

void UAcEditHudDomain::EnsureWidget()
{
	UWorld* World = GetEditWorld();
	if (Widget || !World || !WindowManager)
	{
		return;
	}
	// A new toolbar each session: the window manager presents a panel once per lifetime.
	Widget = CreateWidget<UAcEditHudWidget>(World, UAcEditHudWidget::StaticClass());
	if (Widget)
	{
		Widget->SetEditHudDomain(this);
		WindowManager->Present(Widget);
	}
}

void UAcEditHudDomain::TeardownWidget()
{
	if (Widget)
	{
		Widget->SetEditHudDomain(nullptr);
		Widget->RemoveFromParent();
		Widget = nullptr;
	}
}
