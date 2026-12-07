#include "AcEditHudDomain.h"

#include "AcBridgeLog.h"
#include "AcEditHudWidget.h"
#include "AcHudPanel.h"
#include "AcLayoutProfileStore.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiContextMenu.h"

#include "Engine/World.h"
#include "HAL/PlatformTime.h"

// ADR 0046 P5-3 (#2304): Edit HUD's per-element controls -- show or hide, size, opacity, the element's own options
// (#2402: the vitals' Layout first) and Reset element -- and the element menu that offers them. Each change is the session's, like a drag: held in memory, written
// by Done, undone by Cancel.

UAcHudPanel* UAcEditHudDomain::FindLivePanel(FName Id) const
{
	UWorld* World = GetEditWorld();
	UAcHudPanel* Found = nullptr;
	if (World && !Id.IsNone())
	{
		AcUiPanels::ForEachLivePanel(*World, [Id, &Found](UAcHudPanel& Panel)
		{
			if (!Found && Panel.GetHudPanelId() == Id && Panel.TakesElementAppearance())
			{
				Found = &Panel;
			}
		});
	}
	return Found;
}

void UAcEditHudDomain::ApplyElementChange(FName Id, bool bPlacement)
{
	// A recorded change wins over this session's unrecorded ones (a later tooling op starts from the store again).
	UnrecordedLooks.Remove(Id);
	if (UWorld* World = GetEditWorld(); World && WindowManager)
	{
		const FAcLayoutEntry* Entry = WindowManager->GetLayoutProfiles().Find(Id);
		AcUiPanels::ForEachLivePanel(*World, [Id, Entry, bPlacement](UAcHudPanel& Panel)
		{
			if (Panel.GetHudPanelId() != Id)
			{
				return;
			}
			// A look change leaves the frame where it is (a drag this session included); a reset places it again.
			if (bPlacement)
			{
				Panel.ApplyLayoutEntry(Entry);
			}
			else
			{
				Panel.ApplyElementLook(Entry);
			}
		});
	}
	RefreshElementMenu();
}

void UAcEditHudDomain::RefreshElementMenu()
{
	if (!Widget || MenuElementId.IsNone() || !WindowManager)
	{
		return;
	}
	const UAcHudPanel* Panel = FindLivePanel(MenuElementId);
	if (!Panel)
	{
		Widget->CloseElementMenu();
		MenuElementId = NAME_None;
		return;
	}
	const FAcLayoutProfileStore& Store = WindowManager->GetLayoutProfiles();
	FAcEditHudElementMenuState State;
	State.Name = AcUiPanels::GetDisplayName(MenuElementId);
	State.bCanHide = Panel->CanHideElement();
	State.bHidden = Panel->IsElementHidden();
	State.bCanScale = Panel->CanScaleElement();
	State.Scale = Panel->GetElementScale();
	State.Opacity = Panel->GetElementOpacity();
	// #2402: the element's own options, a choice stepper each.
	TArray<FAcHudElementOption> Options;
	Panel->GetElementOptions(Options);
	for (const FAcHudElementOption& Option : Options)
	{
		if (Option.Choices.IsEmpty())
		{
			continue;
		}
		const int32 Choice = FMath::Clamp(Panel->GetElementOptionChoice(Option.Key), 0, Option.Choices.Num() - 1);
		FAcEditHudElementMenuOption& Shown = State.Options.AddDefaulted_GetRef();
		Shown.Caption = Option.Caption;
		Shown.ChoiceLabel = Option.Choices[Choice].Label;
		Shown.bHasPrevious = Choice > 0;
		Shown.bHasNext = Choice < Option.Choices.Num() - 1;
	}
	State.bCanReset = Store.CanResetPanelElement(MenuElementId);
	State.bResetsToAccount = Store.FindResetSource(MenuElementId) == EAcLayoutSource::Account;
	Widget->ShowElementMenuState(State);
}

bool UAcEditHudDomain::OpenElementMenu(const UAcHudPanel& Panel, const FVector2D& ScreenPosition)
{
	if (!bEditing || !Widget || !Panel.TakesElementAppearance())
	{
		return false;
	}
	MenuElementId = Panel.GetHudPanelId();
	// The state first, so the menu opens at the size it shows.
	RefreshElementMenu();
	if (MenuElementId.IsNone())
	{
		return false;
	}
	// Under the element's frame, so the element stays in view while its size and opacity change (the kit menu
	// moves itself to stay on the viewport); at the press when the frame has no geometry yet.
	const FAcHudPanelDiagnostics Diagnostics = Panel.GetHudPanelDiagnostics();
	const bool bHasFrame = Diagnostics.bHasFrame && Diagnostics.FrameAbsoluteSize.X > 1.0 && Diagnostics.FrameAbsoluteSize.Y > 1.0;
	Widget->GetElementMenu()->OpenAt(bHasFrame
		? Diagnostics.FrameAbsolutePosition + FVector2D(0.0, Diagnostics.FrameAbsoluteSize.Y + 4.0) : ScreenPosition);
	UE_LOG(LogAcUi, Log, TEXT("Edit HUD element menu opened for %s"), *MenuElementId.ToString());
	return true;
}

/**
 * A tooling op (ac_ui without persist) never writes the player's layout (ADR 0046 P2): its change is applied to
 * Id's live panels for this session only (their look; the frame stays where the op put it), from a copy of the
 * resolved entry, or of what an earlier tooling op this session left (Unrecorded, #2401: so a second op keeps the
 * first), and the store is left as it was.
 */
static bool AcEditHudApplyUnrecorded(UWorld* World, const FAcLayoutProfileStore& Store,
	TMap<FName, FAcLayoutEntry>& Unrecorded, FName Id, TFunctionRef<void(FAcLayoutEntry&)> Change)
{
	if (!FAcUiToolingLayoutScope::IsActive())
	{
		return false;
	}
	const FAcLayoutEntry* Earlier = Unrecorded.Find(Id);
	const FAcLayoutEntry* Resolved = Earlier ? Earlier : Store.Find(Id);
	FAcLayoutEntry Entry = Resolved ? Resolved->Clone() : FAcLayoutEntry();
	Change(Entry);
	Unrecorded.Add(Id, Entry.Clone());
	if (World)
	{
		AcUiPanels::ForEachLivePanel(*World, [Id, &Entry](UAcHudPanel& Panel)
		{
			if (Panel.GetHudPanelId() == Id)
			{
				Panel.ApplyElementLook(&Entry);
			}
		});
	}
	UE_LOG(LogAcUi, Log, TEXT("Edit HUD %s look not recorded: a tooling op changed it for this session only"), *Id.ToString());
	return true;
}

bool UAcEditHudDomain::SetElementVisible(FName Id, bool bVisible)
{
	const UAcHudPanel* Panel = bEditing && WindowManager ? FindLivePanel(Id) : nullptr;
	if (!Panel || (!bVisible && !Panel->CanHideElement()))
	{
		return false;
	}
	FAcLayoutProfileStore& Store = WindowManager->GetLayoutProfiles();
	if (AcEditHudApplyUnrecorded(GetEditWorld(), Store, UnrecordedLooks, Id, [bVisible](FAcLayoutEntry& Entry)
		{
			Entry.bHasVisible = !bVisible;
			Entry.bVisible = bVisible;
		}))
	{
		RefreshElementMenu();
		return true;
	}
	if (!Store.SetPanelVisible(Id, bVisible, FPlatformTime::Seconds()))
	{
		return false;
	}
	ApplyElementChange(Id);
	return true;
}

bool UAcEditHudDomain::SetElementScale(FName Id, double Scale)
{
	const UAcHudPanel* Panel = bEditing && WindowManager ? FindLivePanel(Id) : nullptr;
	if (!Panel || !Panel->CanScaleElement())
	{
		return false;
	}
	FAcLayoutProfileStore& Store = WindowManager->GetLayoutProfiles();
	const double Clamped = AcLayoutProfileFormat::ClampElementScale(Scale);
	if (AcEditHudApplyUnrecorded(GetEditWorld(), Store, UnrecordedLooks, Id, [Clamped](FAcLayoutEntry& Entry)
		{
			Entry.bHasScale = true;
			Entry.Scale = Clamped;
		}))
	{
		RefreshElementMenu();
		return true;
	}
	if (!Store.SetPanelScale(Id, Scale, FPlatformTime::Seconds()))
	{
		return false;
	}
	ApplyElementChange(Id);
	return true;
}

bool UAcEditHudDomain::SetElementOpacity(FName Id, double Opacity)
{
	const UAcHudPanel* Panel = bEditing && WindowManager ? FindLivePanel(Id) : nullptr;
	if (!Panel)
	{
		return false;
	}
	FAcLayoutProfileStore& Store = WindowManager->GetLayoutProfiles();
	const double Clamped = AcLayoutProfileFormat::ClampElementOpacity(Opacity);
	if (AcEditHudApplyUnrecorded(GetEditWorld(), Store, UnrecordedLooks, Id, [Clamped](FAcLayoutEntry& Entry)
		{
			Entry.bHasOpacity = true;
			Entry.Opacity = Clamped;
		}))
	{
		RefreshElementMenu();
		return true;
	}
	if (!Store.SetPanelOpacity(Id, Opacity, FPlatformTime::Seconds()))
	{
		return false;
	}
	ApplyElementChange(Id);
	return true;
}

bool UAcEditHudDomain::SetElementOption(FName Id, const FString& Key, int32 Choice)
{
	const UAcHudPanel* Panel = bEditing && WindowManager ? FindLivePanel(Id) : nullptr;
	if (!Panel)
	{
		return false;
	}
	TArray<FAcHudElementOption> Options;
	Panel->GetElementOptions(Options);
	const FAcHudElementOption* Option = Options.FindByPredicate(
		[&Key](const FAcHudElementOption& Candidate) { return Candidate.Key == Key; });
	if (!Option || !Option->Choices.IsValidIndex(Choice))
	{
		return false;
	}
	// The default is no member: the profile says only what differs.
	const FString Value = Choice == 0 ? FString() : Option->Choices[Choice].Value;
	FAcLayoutProfileStore& Store = WindowManager->GetLayoutProfiles();
	if (AcEditHudApplyUnrecorded(GetEditWorld(), Store, UnrecordedLooks, Id, [&Key, &Value](FAcLayoutEntry& Entry)
		{
			if (Value.IsEmpty())
			{
				Entry.Options->RemoveField(Key);
			}
			else
			{
				Entry.Options->SetStringField(Key, Value);
			}
		}))
	{
		RefreshElementMenu();
		return true;
	}
	if (!Store.SetPanelOption(Id, Key, Value, FPlatformTime::Seconds()))
	{
		return false;
	}
	ApplyElementChange(Id);
	return true;
}

bool UAcEditHudDomain::ResetElement(FName Id)
{
	if (!bEditing || !WindowManager || !FindLivePanel(Id))
	{
		return false;
	}
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Edit HUD reset of %s refused: a tooling op never changes the player's layout"),
			*Id.ToString());
		return false;
	}
	UAcHudPanel::CancelAllLayoutInteractions(GetEditWorld());
	if (!WindowManager->GetLayoutProfiles().ResetPanelElement(Id, FPlatformTime::Seconds()))
	{
		return false;
	}
	ApplyElementChange(Id, true);
	UE_LOG(LogAcUi, Log, TEXT("Edit HUD reset %s: it follows the %s default"), *Id.ToString(),
		WindowManager->GetLayoutProfiles().FindResetSource(Id) == EAcLayoutSource::Account ? TEXT("account") : TEXT("game"));
	return true;
}

bool UAcEditHudDomain::SetMenuElementVisible(bool bVisible)
{
	const bool bChanged = SetElementVisible(MenuElementId, bVisible);
	// A refused change (an element that can't be hidden) shows the element as it is.
	RefreshElementMenu();
	return bChanged;
}

bool UAcEditHudDomain::StepMenuElementScale(int32 Direction)
{
	const UAcHudPanel* Panel = FindLivePanel(MenuElementId);
	return Panel && Direction != 0 &&
		SetElementScale(MenuElementId, Panel->GetElementScale() + FMath::Sign(Direction) * AcLayoutProfileFormat::ElementStep);
}

bool UAcEditHudDomain::StepMenuElementOpacity(int32 Direction)
{
	const UAcHudPanel* Panel = FindLivePanel(MenuElementId);
	return Panel && Direction != 0 &&
		SetElementOpacity(MenuElementId, Panel->GetElementOpacity() + FMath::Sign(Direction) * AcLayoutProfileFormat::ElementStep);
}

bool UAcEditHudDomain::StepMenuElementOption(int32 OptionIndex, int32 Direction)
{
	const UAcHudPanel* Panel = FindLivePanel(MenuElementId);
	if (!Panel || Direction == 0)
	{
		return false;
	}
	TArray<FAcHudElementOption> Options;
	Panel->GetElementOptions(Options);
	Options.RemoveAll([](const FAcHudElementOption& Option) { return Option.Choices.IsEmpty(); });
	if (!Options.IsValidIndex(OptionIndex))
	{
		return false;
	}
	const FAcHudElementOption& Option = Options[OptionIndex];
	const int32 Choice = FMath::Max(0, Panel->GetElementOptionChoice(Option.Key)) + FMath::Sign(Direction);
	const bool bChanged = Option.Choices.IsValidIndex(Choice) && SetElementOption(MenuElementId, Option.Key, Choice);
	RefreshElementMenu();
	return bChanged;
}

bool UAcEditHudDomain::ResetMenuElement()
{
	return ResetElement(MenuElementId);
}
