#include "AcGamepadPlayerDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcGamepad.h"
#include "AcMenuBarWidget.h"
#include "AcPlayerActions.h"
#include "AcUiModel.h"
#include "AcUiZBands.h"
#include "MattekarPlayerSettings.h"
#include "SAcGamepadWheel.h"

#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/App.h"

/** In EAcPlayerAction's order. */
static const TCHAR* const PlayerActionIcons[] = {
	TEXT("Trade"), TEXT("Examine"), TEXT("Tell"), TEXT("AddFriend"), TEXT("Swear"), TEXT("Recruit")};
static_assert(UE_ARRAY_COUNT(PlayerActionIcons) == static_cast<int32>(EAcPlayerAction::Count));

void UAcGamepadPlayerDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcGamepadPlayerDomain::Deinitialize()
{
	Close();
	Subsystem = nullptr;
}

void UAcGamepadPlayerDomain::OnBridgeLost()
{
	Close();
}

void UAcGamepadPlayerDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (!Input || !AcGamepad::IsEnabled() || !Ctx.bInWorld)
	{
		Close();
		return;
	}
	FAcGamepadWheel& Wheel = Input->GetGamepadPlayerWheel();
	const uint32 Held = Input->GetGamepadPlayerHeld();
	const bool bStillThere = Held != 0u && Input->FindGamepadPlayer() == Held;
	if ((Wheel.IsOpen() || Wheel.IsHeld()) && !bStillThere)
	{
		Wheel.Close();
	}
	const float DeltaSeconds = static_cast<float>(FApp::GetDeltaTime());
	Wheel.Tick(static_cast<int32>(EAcPlayerAction::Count), Input->GetStickDeadZone(), DeltaSeconds);
	const bool bOpen = Wheel.IsOpen();
	if (bOpen && !bWasOpen)
	{
		Input->GiveGamepadToWheel(Wheel);
		// The last one's may still be fading, with another name in its middle.
		Hide();
	}
	bWasOpen = bOpen;
	if (const int32 Chosen = Wheel.TakeChosen(); Chosen != INDEX_NONE && bStillThere)
	{
		AcPlayerActions::Do(*Subsystem, Held, static_cast<EAcPlayerAction>(Chosen));
	}
	if (bOpen)
	{
		Show(*Input);
	}
	if (Overlay && !Overlay->Fade(bOpen, UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion(), DeltaSeconds))
	{
		Hide();
	}
}

void UAcGamepadPlayerDomain::Show(const UAcBridgeInput& Input)
{
	UWorld* const World = Subsystem->GetWorld();
	UGameViewportClient* const Viewport = World ? World->GetGameViewport() : nullptr;
	const UAcUiModel* const Model = Subsystem->GetUiModel();
	if (!Viewport || !Model)
	{
		return;
	}
	if (Glyphs.IsEmpty())
	{
		for (const TCHAR* const Icon : PlayerActionIcons)
		{
			FAcMenuBarEntry Entry;
			Entry.Icon = Icon;
			Glyphs.Add(UAcMenuBarWidget::LoadGlyph(Entry));
		}
	}
	if (!Overlay || OverlayViewport.Get() != Viewport)
	{
		Hide();
		Overlay = SNew(SAcGamepadWheel)
			.Title(FText::FromString(Model->GetSelection().Name))
			.LetGo(NSLOCTEXT("MattekarGamepadWheel", "LetGoToDo", "Let Go to Do It"))
			.Chat(false);
		OverlayViewport = Viewport;
		Viewport->AddViewportWidgetContent(Overlay.ToSharedRef(), AcUiZBands::GamepadWheel);
	}
	TArray<SAcGamepadWheel::FPlace> Places;
	for (const FAcPlayerAction& Action : AcPlayerActions::Describe(*Subsystem, Input.GetGamepadPlayerHeld()))
	{
		SAcGamepadWheel::FPlace& Place = Places.AddDefaulted_GetRef();
		Place.Label = Action.Label;
		Place.State = Action.WhyNot;
		Place.bEnabled = Action.WhyNot.IsEmpty();
		Place.Glyph.SetResourceObject(Glyphs[static_cast<int32>(Action.Action)]);
	}
	Overlay->Show(MoveTemp(Places), Input.GetGamepadPlayerWheel().GetMarked(), Input.GetGamepadPlayerWheel().GetHeldKey());
}

void UAcGamepadPlayerDomain::Hide()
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

void UAcGamepadPlayerDomain::Close()
{
	if (UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		FAcGamepadWheel& Wheel = Input->GetGamepadPlayerWheel();
		Wheel.Close();
		Wheel.TakeTap();
		Wheel.TakeChosen();
	}
	bWasOpen = false;
	Hide();
}
