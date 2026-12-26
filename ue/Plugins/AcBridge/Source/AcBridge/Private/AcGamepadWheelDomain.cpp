#include "AcGamepadWheelDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcChatDomain.h"
#include "AcFrameContext.h"
#include "AcGamepad.h"
#include "AcHudPanel.h"
#include "AcMenuBarDomain.h"
#include "AcMenuBarWidget.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiDropdown.h"
#include "MattekarPlayerSettings.h"
#include "SAcGamepadWheel.h"

#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"

void UAcGamepadWheelDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	MenuBar = Owner.GetDomain<UAcMenuBarDomain>();
}

void UAcGamepadWheelDomain::Deinitialize()
{
	Close();
	MenuBar = nullptr;
	Subsystem = nullptr;
}

void UAcGamepadWheelDomain::OnBridgeLost()
{
	Close();
}

void UAcGamepadWheelDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (!Input || !MenuBar || !AcGamepad::IsEnabled() || !Ctx.bInWorld)
	{
		bCursorForHud = false;
		Close();
		return;
	}
	FAcGamepadWheel& Wheel = Input->GetGamepadWheel();
	SendTap(*Input);
	EndHudCursor(*Input);
	if ((Wheel.IsOpen() || Wheel.IsHeld()) &&
		(!Input->CanUseGamepadCursor() || Input->GetLastInputDevice() != EAcInputDevice::Gamepad))
	{
		Wheel.Close();
	}
	const float DeltaSeconds = static_cast<float>(FApp::GetDeltaTime());
	Wheel.Tick(UAcMenuBarDomain::GetEntries().Num(), Input->GetStickDeadZone(), DeltaSeconds);
	if (const int32 Chosen = Wheel.TakeChosen(); Chosen != INDEX_NONE)
	{
		Choose(*Input, Chosen);
	}
	if (UAcChatDomain* const Chat = Wheel.TakeChat() ? Subsystem->GetDomain<UAcChatDomain>() : nullptr)
	{
		Chat->OpenEntryForGamepad();
	}
	const bool bOpen = Wheel.IsOpen();
	if (bOpen && !bWasOpen)
	{
		TakePad(*Input);
		MenuBar->Refresh();
	}
	bWasOpen = bOpen;
	if (bOpen)
	{
		Show(*Input);
	}
	// Only the picture takes its time: what was chosen has already opened.
	if (Overlay && !Overlay->Fade(bOpen, UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion(), DeltaSeconds))
	{
		Hide();
	}
}

void UAcGamepadWheelDomain::SendTap(UAcBridgeInput& Input)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	FAcGamepadWheel& Wheel = Input.GetGamepadWheel();
	const TOptional<FKeyEvent> Lift = Sent;
	Sent = Lift ? TOptional<FKeyEvent>() : Wheel.TakeTap();
	const FAcGamepadQuestion* const Question = Input.GetGamepadFocus().GetQuestion();
	if (Sent && Question && !Question->bNotice && !Input.GetGamepadCursor().IsOn() && Input.CanUseGamepadSpells())
	{
		// The button that goes to a question is the spell bar's in the magic stance, so this one does.
		Sent.Reset();
		Input.GetGamepadCursor().Toggle();
		return;
	}
	Wheel.SetSending(true);
	if (Lift)
	{
		FSlateApplication::Get().ProcessKeyUpEvent(*Lift);
	}
	else if (Sent)
	{
		// A copy: what it does may end this session.
		const FKeyEvent Press = *Sent;
		FSlateApplication::Get().ProcessKeyDownEvent(Press);
	}
	Wheel.SetSending(false);
}

void UAcGamepadWheelDomain::TakePad(UAcBridgeInput& Input) const
{
	FAcGamepadCrosses& Crosses = Input.GetGamepadCrosses();
	if (Crosses.IsAsking())
	{
		Crosses.StopAsking();
	}
	Crosses.LetGo();
	Input.GetGamepadTabWheel().Close();
	Input.GetGamepadSpellWalk().LetGo();
	UAcUiContextMenu::CloseOpenMenu();
	if (UAcUiDropdown::IsAnyListOpen())
	{
		FSlateApplication::Get().DismissAllMenus();
	}
	// They hear nothing of the sticks from now on, so they are told that both are at rest.
	for (const FKey& Axis : {EKeys::Gamepad_LeftX, EKeys::Gamepad_LeftY, EKeys::Gamepad_RightX, EKeys::Gamepad_RightY})
	{
		Input.GetGamepadCursor().NoteStick(Axis, 0.0f);
		Input.GetGamepadFocus().NoteStick(Axis, 0.0f);
	}
}

void UAcGamepadWheelDomain::Choose(UAcBridgeInput& Input, int32 Index)
{
	const FName PanelId = UAcMenuBarDomain::GetEntries()[Index].PanelId;
	MenuBar->Refresh();
	const FAcMenuBarButtonState* const State = MenuBar->GetButtons().FindByPredicate(
		[PanelId](const FAcMenuBarButtonState& Each) { return Each.PanelId == PanelId; });
	if (!State || !State->bEnabled)
	{
		return;
	}
	const bool bEditsHud = PanelId == AcUiPanels::EditHudPanelId;
	if (!State->bOpen)
	{
		MenuBar->ToggleFromBar(PanelId);
	}
	else if (UAcUiWindowManager* const Windows = bEditsHud ? nullptr : UAcUiWindowManager::Get(Subsystem->GetWorld()))
	{
		Windows->Activate(PanelId);
		for (const UAcHudPanel* Panel : Windows->GetStack())
		{
			if (Panel->GetHudPanelId() == PanelId)
			{
				// As if it had just opened, the pad goes to it, wherever the player had taken it.
				Input.GetGamepadCursor().Forget(Panel);
				Input.GetGamepadFocus().Forget(Panel);
			}
		}
	}
	if (bEditsHud && !Input.GetGamepadCursor().IsOn())
	{
		// No window opens for the pad to go to, and the HUD is edited with the pointer.
		Input.GetGamepadCursor().Toggle();
		bCursorForHud = true;
	}
}

void UAcGamepadWheelDomain::EndHudCursor(UAcBridgeInput& Input)
{
	if (!bCursorForHud)
	{
		return;
	}
	MenuBar->Refresh();
	if (MenuBar->GetButtons().ContainsByPredicate([](const FAcMenuBarButtonState& Each)
		{ return Each.PanelId == AcUiPanels::EditHudPanelId && Each.bOpen; }))
	{
		return;
	}
	bCursorForHud = false;
	const UAcUiWindowManager* const Windows = UAcUiWindowManager::Get(Subsystem->GetWorld());
	if (Input.GetGamepadCursor().IsOn() && Windows && Windows->GetStack().IsEmpty())
	{
		Input.GetGamepadCursor().Dismiss();
	}
}

void UAcGamepadWheelDomain::Show(const UAcBridgeInput& Input)
{
	UWorld* const World = Subsystem->GetWorld();
	UGameViewportClient* const Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Viewport)
	{
		return;
	}
	const TConstArrayView<FAcMenuBarEntry> Entries = UAcMenuBarDomain::GetEntries();
	if (Glyphs.IsEmpty())
	{
		for (const FAcMenuBarEntry& Entry : Entries)
		{
			Glyphs.Add(UAcMenuBarWidget::LoadGlyph(Entry));
		}
	}
	if (!Overlay || OverlayViewport.Get() != Viewport)
	{
		Hide();
		Overlay = SNew(SAcGamepadWheel)
			.Title(NSLOCTEXT("MattekarGamepadWheel", "Windows", "Windows"))
			.LetGo(NSLOCTEXT("MattekarGamepadWheel", "LetGo", "Let Go to Open"));
		OverlayViewport = Viewport;
		Viewport->AddViewportWidgetContent(Overlay.ToSharedRef(), AcUiZBands::GamepadWheel);
	}
	const TConstArrayView<FAcMenuBarButtonState> States = MenuBar->GetButtons();
	TArray<SAcGamepadWheel::FPlace> Places;
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		SAcGamepadWheel::FPlace& Place = Places.AddDefaulted_GetRef();
		Place.Label = Entries[Index].Label;
		Place.Glyph.SetResourceObject(Glyphs[Index]);
		Place.bEnabled = States.IsValidIndex(Index) && States[Index].bEnabled;
		Place.bOpen = States.IsValidIndex(Index) && States[Index].bOpen;
	}
	Overlay->Show(MoveTemp(Places), Input.GetGamepadWheel().GetMarked(), Input.GetGamepadWheel().GetHeldKey());
}

void UAcGamepadWheelDomain::Hide()
{
	if (Overlay)
	{
		if (UGameViewportClient* const Viewport = OverlayViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
		}
	}
	Overlay.Reset();
	OverlayViewport.Reset();
}

void UAcGamepadWheelDomain::Close()
{
	if (UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		FAcGamepadWheel& Wheel = Input->GetGamepadWheel();
		Wheel.Close();
		Wheel.TakeTap();
		Wheel.TakeChosen();
		Wheel.TakeChat();
		SendTap(*Input);
	}
	bWasOpen = false;
	Hide();
}
