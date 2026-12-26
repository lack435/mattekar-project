#include "AcGamepadControls.h"

#include "AcGamepad.h"
#include "AcInputActionCatalog.h"
#include "AcUiZBands.h"
#include "Engine/GameViewportClient.h"
#include "HAL/PlatformTime.h"
#include "Kit/SAcGamepadControls.h"

struct FAcOpenGamepadControls
{
	TWeakObjectPtr<UGameViewportClient> Viewport;
	TSharedPtr<SAcGamepadControls> Panel;
	double OpenedAt = 0.0;
	bool bOverMenu = false;
};

static TUniquePtr<FAcOpenGamepadControls> GControls;
static bool bGControlsSeen = false;

FText AcGamepadControls::Describe(const FAcInputBindingSet& Live, const FKey& Button)
{
	TArray<FText> Names;
	for (const FAcInputBindingEntry& Entry : Live.Entries)
	{
		if (Entry.Device != EAcInputBindingDevice::Gamepad || !Entry.Chord.IsValid() ||
			AcGamepad::PhysicalControl(Entry.Chord.Key) != Button)
		{
			continue;
		}
		if (const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(Entry.ActionId);
			Definition && AcInputActionCatalog::IsMapped(*Definition, false))
		{
			// Settings' "Attack Medium" and "Cast Selected Spell" say less to someone learning the pad.
			static const FName Attack(TEXT("combat.attack_medium"));
			static const FName Cast(TEXT("spell.cast_selected"));
			static const FName Inspect(TEXT("selected.examine"));
			if (Entry.ActionId == Attack)
			{
				Names.Insert(NSLOCTEXT("MattekarGamepad", "ControlsAttack", "Attack"), 0);
			}
			else
			{
				Names.Add(Entry.ActionId == Cast ? NSLOCTEXT("MattekarGamepad", "ControlsCast", "Cast Spell")
					: Entry.ActionId == Inspect ? NSLOCTEXT("MattekarGamepad", "ControlsInspect", "Inspect") : Definition->DisplayName);
			}
		}
	}
	return FText::Join(NSLOCTEXT("MattekarGamepad", "ControlsOr", " / "), Names);
}

void AcGamepadControls::Open(UGameViewportClient* Viewport, const FAcInputBindingSet& PlayerBindings, bool bOverMenu)
{
	Close();
	if (!AcGamepad::IsEnabled())
	{
		return;
	}
	FAcInputBindingSet Live = PlayerBindings;
	AcGamepad::LayDefaultButtons(Live);
	GControls = MakeUnique<FAcOpenGamepadControls>();
	GControls->Viewport = Viewport;
	GControls->bOverMenu = bOverMenu;
	GControls->OpenedAt = FPlatformTime::Seconds();
	GControls->Panel = SNew(SAcGamepadControls).Bindings(&Live).OverMenu(bOverMenu);
	if (Viewport)
	{
		Viewport->AddViewportWidgetContent(GControls->Panel.ToSharedRef(), AcUiZBands::GamepadControls);
	}
}

void AcGamepadControls::Close()
{
	if (GControls)
	{
		if (UGameViewportClient* const Viewport = GControls->Viewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(GControls->Panel.ToSharedRef());
		}
		GControls.Reset();
	}
}

bool AcGamepadControls::IsOpen()
{
	return GControls.IsValid();
}

bool AcGamepadControls::IsOverMenu()
{
	return GControls && GControls->bOverMenu;
}

bool AcGamepadControls::IsSeen()
{
	return bGControlsSeen;
}

void AcGamepadControls::EndSession(const UGameViewportClient* Viewport)
{
	if (GControls && (GControls->Viewport.IsStale() || GControls->Viewport == Viewport))
	{
		Close();
	}
	bGControlsSeen = false;
}

bool AcGamepadControls::HandlePress(const FKey& Key, bool bRepeat)
{
	/** It came up by itself in play: a press already on its way is the game's, not an answer to it. */
	static constexpr double UnreadSeconds = 0.6;
	if (!GControls)
	{
		return false;
	}
	const bool bOverMenu = GControls->bOverMenu;
	// A held key, and a stick's push, which goes on moving the character.
	if (bRepeat || AcGamepad::IsWholeStick(AcGamepad::PhysicalControl(Key)))
	{
		return bOverMenu;
	}
	if (!bOverMenu && FPlatformTime::Seconds() - GControls->OpenedAt < UnreadSeconds)
	{
		return false;
	}
	Close();
	bGControlsSeen = true;
	// Over play, the keyboard and mouse do what they always do as well.
	return bOverMenu || Key.IsGamepadKey();
}
