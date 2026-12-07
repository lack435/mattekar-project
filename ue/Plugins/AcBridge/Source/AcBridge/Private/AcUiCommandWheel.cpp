#include "AcUiCommand.h"

#if !UE_BUILD_SHIPPING

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcHudPanel.h"
#include "AcUiCommandPointer.h"
#include "AcUiPanelRegistry.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/WidgetPath.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Layout/SScrollBox.h"

// #2430: `ac_ui wheel x=<units> y=<units> [notches=-1]`. The player's mouse wheel at a point, through
// FSlateApplication::ProcessMouseWheelOrGestureEvent (the input preprocessors, then the widgets under the point,
// then the game viewport and Enhanced Input), one event per notch. A wheel event carries its own position and
// moves nothing: the OS cursor, its clip, the mouse capture and Slate's cursor position are left as they were,
// which the result proves as click does (os_cursor_unchanged, os_settled_unchanged). What it reports: whether
// the point is UI (as hit's over_hud), the scroll box under it and its offset, and the camera's arm length
// before and once the frames settle (Enhanced Input applies a wheel zoom on the player's next tick).

/** The nearest scroll box above the leaf of the widgets under ScreenPoint, or null. */
static TSharedPtr<SScrollBox> FindUiWheelScrollBox(const FVector2D& ScreenPoint, uint32 UserIndex)
{
	FSlateApplication& Slate = FSlateApplication::Get();
	const FWidgetPath Path = Slate.LocateWindowUnderMouse(ScreenPoint, Slate.GetInteractiveTopLevelWindows(), false,
		UserIndex);
	for (int32 Index = Path.Widgets.Num() - 1; Index >= 0; --Index)
	{
		const TSharedRef<SWidget>& Widget = Path.Widgets[Index].Widget;
		if (Widget->GetType() == TEXT("SScrollBox"))
		{
			return StaticCastSharedRef<SScrollBox>(Widget);
		}
	}
	return nullptr;
}

static double UiWheelTenths(double Value)
{
	return FMath::RoundToDouble(Value * 10.0) / 10.0;
}

bool AcUiCommand::ExecuteWheel(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError)
{
	double X = 0.0;
	double Y = 0.0;
	if (!Params.TryGetNumberField(TEXT("x"), X) || !Params.TryGetNumberField(TEXT("y"), Y))
	{
		OutError = TEXT("wheel needs x and y, in the viewport's layout units (rect_units), as hit takes them");
		return false;
	}
	double Notches = -1.0;
	if (Params.HasField(TEXT("notches")) && (!Params.TryGetNumberField(TEXT("notches"), Notches) || Notches == 0.0 ||
		FMath::Abs(Notches) > 20.0 || Notches != FMath::FloorToDouble(Notches)))
	{
		OutError = TEXT("notches must be a whole number from -20 to 20 other than 0 (negative turns toward you: down, "
			"or zooms the camera out)");
		return false;
	}
	FAcUiSnapshot Snapshot;
	FVector2D Origin = FVector2D::ZeroVector;
	if (!AcUiPanels::Snapshot(World, Snapshot) || !AcUiPanels::GetViewportOriginAbsolute(World, Origin) ||
		Snapshot.ViewportUnits.X <= 0.0 || Snapshot.ViewportUnits.Y <= 0.0)
	{
		OutError = TEXT("the game viewport has no layout (is the editor minimized?)");
		return false;
	}
	if (X < 0.0 || Y < 0.0 || X > Snapshot.ViewportUnits.X || Y > Snapshot.ViewportUnits.Y)
	{
		OutError = FString::Printf(TEXT("the point (%g, %g) is outside the viewport's %.1f x %.1f layout units"),
			X, Y, Snapshot.ViewportUnits.X, Snapshot.ViewportUnits.Y);
		return false;
	}
	const FVector2D PointPx(X * Snapshot.ViewportPx.X / Snapshot.ViewportUnits.X,
		Y * Snapshot.ViewportPx.Y / Snapshot.ViewportUnits.Y);
	const FVector2D Screen = Origin + PointPx;
	FSlateApplication& Slate = FSlateApplication::Get();
	const uint32 UserIndex = Slate.GetUserIndexForMouse();
	UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
	const TSharedPtr<SScrollBox> Box = FindUiWheelScrollBox(Screen, UserIndex);

	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), TEXT("wheel"));
	Json->SetNumberField(TEXT("x"), X);
	Json->SetNumberField(TEXT("y"), Y);
	Json->SetNumberField(TEXT("notches"), Notches);
	TArray<TSharedPtr<FJsonValue>> PointPxJson;
	PointPxJson.Add(MakeShared<FJsonValueNumber>(FMath::RoundToInt(PointPx.X)));
	PointPxJson.Add(MakeShared<FJsonValueNumber>(FMath::RoundToInt(PointPx.Y)));
	Json->SetArrayField(TEXT("point_px"), PointPxJson);
	Json->SetBoolField(TEXT("over_hud"), UAcHudPanel::IsPointerOverHud(Screen));
	Json->SetBoolField(TEXT("in_scroll_box"), Box.IsValid());
	if (Box.IsValid())
	{
		Json->SetNumberField(TEXT("offset_before"), UiWheelTenths(Box->GetScrollOffset()));
	}
	if (Input != nullptr)
	{
		Json->SetNumberField(TEXT("camera_arm_before_cm"), UiWheelTenths(Input->GetCameraArmLengthCm()));
	}
	OutResult.Json = Json;

	const uint64 SerialBefore = Input != nullptr ? Input->GetWheelEventSerialForDiagnostics() : 0;
	const AcUiPointer::FOsPointerState OsBefore = AcUiPointer::ReadOsPointerState();
	{
		// As click does: while the editor is not the foreground app Slate would drop device input.
		const bool bPriorHandleInactive = Slate.GetHandleDeviceInputWhenApplicationNotActive();
		Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
		ON_SCOPE_EXIT { Slate.SetHandleDeviceInputWhenApplicationNotActive(bPriorHandleInactive); };
		const float Notch = Notches < 0.0 ? -1.0f : 1.0f;
		const int32 Count = FMath::Abs(static_cast<int32>(Notches));
		for (int32 Index = 0; Index < Count; ++Index)
		{
			// The constructor FSlateApplication::OnMouseWheel uses: no button, every modifier up.
			const FPointerEvent Event(UserIndex, FSlateApplication::CursorPointerIndex, Screen, Screen, TSet<FKey>(),
				EKeys::Invalid, Notch, FModifierKeysState());
			Slate.ProcessMouseWheelOrGestureEvent(Event, nullptr);
		}
	}
	// The game input's verdict on the last notch, only when that notch reached it: an earlier preprocessor (a
	// Decal window under the point) may take the wheel first, and then the world never sees it at all.
	const bool bReachedGameInput = Input != nullptr && Input->GetWheelEventSerialForDiagnostics() == SerialBefore +
		static_cast<uint64>(FMath::Abs(static_cast<int32>(Notches)));
	Json->SetBoolField(TEXT("reached_game_input"), bReachedGameInput);
	if (bReachedGameInput)
	{
		Json->SetBoolField(TEXT("wheel_over_hud"), Input->IsWheelOverHud());
	}
	Json->SetStringField(TEXT("result"), TEXT("wheeled"));
	AcUiPointer::ReportOsPointerState(OsBefore, OutResult);
	const TFunction<void(FJsonObject&)> OsSettled = MoveTemp(OutResult.OnSettled);
	OutResult.OnSettled = [OsSettled, WeakBox = TWeakPtr<SScrollBox>(Box), WeakInput = TWeakObjectPtr<UAcBridgeInput>(Input)](
		FJsonObject& Settled)
	{
		if (OsSettled)
		{
			OsSettled(Settled);
		}
		if (const TSharedPtr<SScrollBox> SettledBox = WeakBox.Pin())
		{
			const float End = SettledBox->GetScrollOffsetOfEnd();
			Settled.SetNumberField(TEXT("offset_after"), UiWheelTenths(FMath::Min(SettledBox->GetScrollOffset(), End)));
			Settled.SetNumberField(TEXT("offset_end"), UiWheelTenths(End));
		}
		if (const UAcBridgeInput* SettledInput = WeakInput.Get())
		{
			Settled.SetNumberField(TEXT("camera_arm_after_cm"), UiWheelTenths(SettledInput->GetCameraArmLengthCm()));
		}
	};
	return true;
}

#endif // !UE_BUILD_SHIPPING
