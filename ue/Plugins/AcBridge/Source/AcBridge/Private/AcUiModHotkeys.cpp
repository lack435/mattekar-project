#include "AcUiModHotkeys.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcInputActionCatalog.h"
#include "AcUiModActions.h"
#include "AcUiModOwner.h"
#include "AcUiThemeOverlays.h"

void UAcUiModHotkeys::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcUiModHotkeys::Deinitialize()
{
	Bindings.Reset();
	Subsystem = nullptr;
}

void UAcUiModHotkeys::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	Dispatch(Subsystem ? Subsystem->GetInputSource() : nullptr, Ctx.bInWorld);
}

void UAcUiModHotkeys::OnBridgeLost()
{
	Dispatch(nullptr, false);
}

const UAcBridgeInput* UAcUiModHotkeys::GetInput() const
{
	return InputForTesting ? InputForTesting.Get() : Subsystem ? Subsystem->GetInputSource() : nullptr;
}

void UAcUiModHotkeys::Dispatch(UAcBridgeInput* Input, bool bInWorld)
{
	Bindings.RemoveAll([](const FBinding& Binding) { return !Binding.Owner.IsValid() || !Binding.Handler.IsBound(); });
	const bool bLive = Input && bInWorld && AcUiThemeOverlays::AreModsEnabled();
	struct FCall
	{
		uint32 Serial = 0;
		bool bPressed = false;
	};
	TArray<FCall> Calls;
	// Two objects of one mod may bind the same hotkey, and a press can be taken once.
	TMap<FName, bool> Pressed;
	for (FBinding& Binding : Bindings)
	{
		if (bLive)
		{
			const bool* Known = Pressed.Find(Binding.ActionId);
			if ((Known ? *Known : Pressed.Add(Binding.ActionId, Input->ConsumeActionPressed(Binding.ActionId))) && !Binding.bHeld)
			{
				Binding.bHeld = true;
				Calls.Add({Binding.Serial, true});
			}
		}
		if (Binding.bHeld && (!bLive || !Input->IsActionHeld(Binding.ActionId)))
		{
			Binding.bHeld = false;
			Calls.Add({Binding.Serial, false});
		}
	}
	// Called last: a handler may bind, unbind or switch mods off, so each binding is looked up again. A press that mods
	// were switched off before is not delivered, nor its release.
	TSet<uint32> Withheld;
	for (const FCall& Call : Calls)
	{
		FBinding* Binding = Bindings.FindByPredicate([&Call](const FBinding& Existing) { return Existing.Serial == Call.Serial; });
		if (!Binding || Withheld.Contains(Call.Serial))
		{
			continue;
		}
		if (Call.bPressed && !AcUiThemeOverlays::AreModsEnabled())
		{
			Binding->bHeld = false;
			Withheld.Add(Call.Serial);
			continue;
		}
		const FAcUiModHotkeyDelegate Handler = Binding->Handler;
		const FString Hotkey = Binding->Hotkey;
		Handler.ExecuteIfBound(Hotkey, Call.bPressed);
	}
}

FString UAcUiModHotkeys::FindModName(const UObject* Owner) const
{
	return ModNameForTesting.IsEmpty() ? AcUiModOwner::FindModName(Owner) : ModNameForTesting;
}

FName UAcUiModHotkeys::FindAction(const UObject* Owner, const FString& Hotkey) const
{
	const FName ActionId = AcUiModActions::MakeActionId(FindModName(Owner), Hotkey);
	const FAcInputActionDefinition* Definition = ActionId.IsNone() ? nullptr : AcInputActionCatalog::Find(ActionId);
	return Definition && Definition->bModAction ? Definition->Id : NAME_None;
}

bool UAcUiModHotkeys::BindHotkey(UObject* Owner, const FString& Hotkey, const FAcUiModHotkeyDelegate& Handler)
{
	const FName ActionId = IsValid(Owner) && Handler.IsBound() ? FindAction(Owner, Hotkey) : NAME_None;
	if (ActionId.IsNone())
	{
		UE_LOG(LogAcUi, Warning, TEXT("UI mod %s: hotkey \"%s\" is not bound; its ini declares no such hotkey, or it has no handler"),
			*FindModName(Owner), *Hotkey);
		return false;
	}
	FBinding* Binding = Bindings.FindByPredicate([Owner, ActionId](const FBinding& Existing)
	{
		return Existing.Owner == Owner && Existing.ActionId == ActionId;
	});
	if (!Binding)
	{
		Binding = &Bindings.AddDefaulted_GetRef();
		Binding->Owner = Owner;
		Binding->ActionId = ActionId;
	}
	// Binding again starts over: a release owed to the old handler never reaches the new one.
	Binding->Serial = ++LastSerial;
	Binding->bHeld = false;
	Binding->Hotkey = Hotkey;
	Binding->Handler = Handler;
	return true;
}

bool UAcUiModHotkeys::UnbindHotkey(UObject* Owner, const FString& Hotkey)
{
	const FName ActionId = FindAction(Owner, Hotkey);
	return Bindings.RemoveAll([Owner, ActionId](const FBinding& Binding)
	{
		return Binding.Owner == Owner && Binding.ActionId == ActionId;
	}) > 0;
}

void UAcUiModHotkeys::UnbindObject(const UObject* Owner)
{
	Bindings.RemoveAll([Owner](const FBinding& Binding) { return Binding.Owner == Owner; });
}

FString UAcUiModHotkeys::GetHotkeyText(UObject* Owner, const FString& Hotkey) const
{
	const UAcBridgeInput* Input = GetInput();
	const FName ActionId = FindAction(Owner, Hotkey);
	return Input && !ActionId.IsNone() ? Input->GetCommittedActionDisplayString(ActionId) : FString();
}

TArray<FAcUiModHotkeyInfo> UAcUiModHotkeys::GetHotkeys(UObject* Owner) const
{
	TArray<FAcUiModHotkeyInfo> Hotkeys;
	const FString Prefix = FString::Printf(TEXT("%s%s."), AcInputActionCatalog::ModActionPrefix, *FindModName(Owner));
	for (const FAcInputActionDefinition& Definition : AcInputActionCatalog::Definitions())
	{
		FString Id = Definition.Id.ToString();
		if (Definition.bModAction && Id.RemoveFromStart(Prefix))
		{
			FAcUiModHotkeyInfo& Info = Hotkeys.AddDefaulted_GetRef();
			Info.KeyText = GetHotkeyText(Owner, Id);
			Info.Hotkey = MoveTemp(Id);
			Info.DisplayName = Definition.DisplayName.ToString();
		}
	}
	return Hotkeys;
}
