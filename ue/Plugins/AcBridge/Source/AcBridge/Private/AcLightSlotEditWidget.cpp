#include "AcLightSlotEditSession.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	/** The slot editor's overlay: a side panel, slot labels over the view, fly camera and click-to-place. */
	class SAcLightSlotEdit final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAcLightSlotEdit) {}
		SLATE_END_ARGS()

		void Construct(const FArguments&, TSharedRef<FAcLightSlotEditSession> InSession)
		{
			Session = InSession;
			TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
			Rows->AddSlot().AutoHeight().Padding(0, 4)[SNew(STextBlock).Text(FText::FromString(TEXT("LIGHT SLOTS")))];
			Rows->AddSlot().AutoHeight().Padding(0, 4)[SNew(STextBlock).AutoWrapText(true)
				.Text_Lambda([InSession] { return FText::FromString(InSession->GetSummary()); })];
			TSharedRef<SWrapBox> ToolRow = SNew(SWrapBox).UseAllottedSize(true);
			const TConstArrayView<FAcLightSlotTool> Tools = FAcLightSlotEditSession::Tools();
			for (int32 Index = 0; Index < Tools.Num(); ++Index)
			{
				ToolRow->AddSlot()[SNew(SButton)
					.Text(FText::FromString(FString::Printf(TEXT("%d %s"), Index + 1, Tools[Index].Label)))
					.ButtonColorAndOpacity_Lambda([InSession, Index]
					{
						return InSession->GetTool() == Index ? FLinearColor(0.3f, 0.6f, 1.0f) : FLinearColor::White;
					})
					.OnClicked_Lambda([InSession, Index] { InSession->SetTool(Index); return FReply::Handled(); })];
			}
			Rows->AddSlot().AutoHeight().Padding(0, 4)[ToolRow];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("Priority -"), [InSession] { InSession->AdjustPriority(-1); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Priority +"), [InSession] { InSession->AdjustPriority(1); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Required"), [InSession] { InSession->ToggleRequired(); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Delete"), [InSession] { InSession->DeleteSelected(); })]];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("Minimum -"), [InSession] { InSession->AdjustMinimum(-1); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Minimum +"), [InSession] { InSession->AdjustMinimum(1); })]];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("New room"), [InSession] { InSession->NewRoom(FString()); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Add cell"), [InSession] { InSession->AddFocusedCell(); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Remove cell"), [InSession] { InSession->RemoveFocusedCell(); })]];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("Undo"), [InSession] { InSession->Undo(); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Save"), [InSession] { InSession->Save(); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Close"), [InSession] { InSession->Close(); })]];
			Rows->AddSlot().AutoHeight().Padding(0, 6)[SNew(STextBlock).AutoWrapText(true)
				.Text_Lambda([InSession] { return FText::FromString(InSession->GetMessage()); })];
			Rows->AddSlot().AutoHeight().Padding(0, 6)[SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(TEXT(
				"Right-drag to fly (WASD, Q/E, wheel for speed). Choose a numbered tool, then left-click to select or place.\n"
				"Left-drag the selected slot along the walls, into another room too (a wall kit turns to face out); blue ghosts are unlit slots.\n"
				"Arrows / PgUp / PgDn move the selection 10 cm (Shift: 1 cm), [ ] turn it 15 deg, +/- priority,\n"
				"R required, Del delete, Ctrl+Z undo, Ctrl+S save, Esc close (unsaved edits are dropped).\n"
				"Green lit, yellow covered by a light, red blocked by a prop (box), grey not needed; orange: lights already there.\n"
				"A room is a group of the building's cells (outlined, labelled room and cell): cyan the room being edited,\n"
				"grey its other rooms, pink cells in no room. Delete removes the selected slot; Remove cell only takes\n"
				"the clicked cell out of its room (the room keeps its slots).")))];
			ChildSlot[SNew(SOverlay)
				+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(8)
				[SAssignNew(Panel, SBox).WidthOverride(420)
					[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
						.BorderBackgroundColor(FLinearColor(0.025f, 0.03f, 0.04f, 0.94f)).Padding(12)[Rows]]]];
		}

		bool SupportsKeyboardFocus() const override { return true; }

		FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override
		{
			const auto S = Session.Pin();
			if (!S) { return FReply::Handled(); }
			const FKey Key = Event.GetKey();
			if (bFlying && !Event.IsControlDown() && !Event.IsAltDown())
			{
				FlightKeys.Add(Key);
				return FReply::Handled();
			}
			const double Step = Event.IsShiftDown() ? 1.0 : 10.0;
			if (Key == EKeys::Escape) { S->Close(); }
			else if (Event.IsControlDown() && Key == EKeys::Z) { S->Undo(); }
			else if (Event.IsControlDown() && Key == EKeys::S) { S->Save(); }
			else if (Key == EKeys::Left) { S->NudgeView(-Step, 0, 0, 0); }
			else if (Key == EKeys::Right) { S->NudgeView(Step, 0, 0, 0); }
			else if (Key == EKeys::Up) { S->NudgeView(0, Step, 0, 0); }
			else if (Key == EKeys::Down) { S->NudgeView(0, -Step, 0, 0); }
			else if (Key == EKeys::PageUp) { S->Nudge(FVector(0, 0, Step), 0); }
			else if (Key == EKeys::PageDown) { S->Nudge(FVector(0, 0, -Step), 0); }
			else if (Key == EKeys::LeftBracket) { S->Nudge(FVector::ZeroVector, -15); }
			else if (Key == EKeys::RightBracket) { S->Nudge(FVector::ZeroVector, 15); }
			else if (Key == EKeys::Equals || Key == EKeys::Add) { S->AdjustPriority(1); }
			else if (Key == EKeys::Hyphen || Key == EKeys::Subtract) { S->AdjustPriority(-1); }
			else if (Key == EKeys::R) { S->ToggleRequired(); }
			else if (Key == EKeys::Delete) { S->DeleteSelected(); }
			else
			{
				const FKey Digits[] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine};
				const int32 Count = FMath::Min<int32>(UE_ARRAY_COUNT(Digits), FAcLightSlotEditSession::Tools().Num());
				for (int32 Index = 0; Index < Count; ++Index)
				{
					if (Key == Digits[Index]) { S->SetTool(Index); }
				}
			}
			return FReply::Handled();
		}

		FReply OnKeyUp(const FGeometry&, const FKeyEvent& Event) override
		{
			FlightKeys.Remove(Event.GetKey());
			return FReply::Handled();
		}

		void OnFocusLost(const FFocusEvent& Event) override
		{
			StopFlying();
			StopDragging();
			if (HasMouseCapture()) { FSlateApplication::Get().ReleaseMouseCapture(); }
			SCompoundWidget::OnFocusLost(Event);
		}

		void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override
		{
			SCompoundWidget::Tick(Geometry, CurrentTime, DeltaTime);
			if (!bFlying) { return; }
			const auto S = Session.Pin();
			if (!S || !HasMouseCapture() || !FSlateApplication::Get().IsActive() ||
				!FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::RightMouseButton))
			{
				StopFlying();
				if (HasMouseCapture()) { FSlateApplication::Get().ReleaseMouseCapture(); }
				return;
			}
			const FVector Axes(static_cast<int32>(FlightKeys.Contains(EKeys::W)) - FlightKeys.Contains(EKeys::S),
				static_cast<int32>(FlightKeys.Contains(EKeys::D)) - FlightKeys.Contains(EKeys::A),
				static_cast<int32>(FlightKeys.Contains(EKeys::E)) - FlightKeys.Contains(EKeys::Q));
			S->FlyCamera(Axes, DeltaTime);
		}

		FCursorReply OnCursorQuery(const FGeometry&, const FPointerEvent&) const override
		{
			return bFlying ? FCursorReply::Cursor(EMouseCursor::None) : FCursorReply::Unhandled();
		}

		int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Clip,
			FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override
		{
			if (const auto S = Session.Pin())
			{
				TArray<FAcLightSlotMarker> Markers;
				S->GetMarkers(Markers);
				const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
				for (const FAcLightSlotMarker& Marker : Markers)
				{
					FVector2D Point;
					if (!(Marker.bSlot || Marker.bCell) || !Project(Geometry, Marker.World, Point)) { continue; }
					const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(Marker.bSelected ? TEXT("Bold") : TEXT("Regular"),
						Marker.bCell ? 9 : 11);
					// A label of several lines (the clicked cell's exposure tag) gets a dark backing to read over the walls.
					TArray<FString> Lines;
					Marker.Label.ParseIntoArrayLines(Lines);
					const FVector2D Origin = Point + FVector2D(12, -8);
					const double LineHeight = Measure->GetMaxCharacterHeight(Font) + 1.0;
					if (Lines.Num() > 1)
					{
						double Width = 0.0;
						for (const FString& Line : Lines) { Width = FMath::Max(Width, Measure->Measure(Line, Font).X); }
						FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(
							FVector2D(Width + 8.0, LineHeight * Lines.Num() + 4.0), FSlateLayoutTransform(Origin - FVector2D(4, 2))),
							FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, 0.7f));
					}
					for (int32 Index = 0; Index < Lines.Num(); ++Index)
					{
						FSlateDrawElement::MakeText(Elements, Layer + 1, Geometry.ToPaintGeometry(FVector2D(320, LineHeight),
							FSlateLayoutTransform(Origin + FVector2D(0, LineHeight * Index))), Lines[Index], Font,
							ESlateDrawEffect::None, Marker.Color);
					}
				}
			}
			return SCompoundWidget::OnPaint(Args, Geometry, Clip, Elements, Layer + 2, Style, bEnabled);
		}

		FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			const auto S = Session.Pin();
			if (!S || Panel->GetCachedGeometry().IsUnderLocation(Event.GetScreenSpacePosition())) { return FReply::Unhandled(); }
			if (Event.GetEffectingButton() == EKeys::RightMouseButton)
			{
				FlightKeys.Reset();
				bFlying = true;
				FlightMouseStart = Event.GetScreenSpacePosition().IntPoint();
				S->SetLooking(true);
				return FReply::Handled().UseHighPrecisionMouseMovement(AsShared()).SetUserFocus(AsShared());
			}
			if (bFlying || Event.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Handled(); }
			FVector Origin, Direction;
			if (!RayAt(Geometry, Event.GetScreenSpacePosition(), Origin, Direction)) { return FReply::Handled(); }
			S->Click(Origin, Direction);
			// A press on the selected slot's marker may become a drag once the mouse moves.
			if (S->BeginDrag(Origin, Direction))
			{
				DragPress = Event.GetScreenSpacePosition();
				bDragMoved = false;
				return FReply::Handled().CaptureMouse(AsShared()).SetUserFocus(AsShared());
			}
			return FReply::Handled().SetUserFocus(AsShared());
		}

		FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			const auto S = Session.Pin();
			if (bFlying)
			{
				if (S) { S->LookCamera(Event.GetCursorDelta()); }
				return FReply::Handled();
			}
			if (S && S->IsDragging())
			{
				// A few pixels of jitter in a click is not a drag.
				bDragMoved = bDragMoved || FVector2D::Distance(Event.GetScreenSpacePosition(), DragPress) > 4.0;
				FVector Origin, Direction;
				if (bDragMoved && RayAt(Geometry, Event.GetScreenSpacePosition(), Origin, Direction)) { S->DragTo(Origin, Direction); }
				return FReply::Handled();
			}
			return FReply::Unhandled();
		}

		FReply OnMouseWheel(const FGeometry&, const FPointerEvent& Event) override
		{
			if (const auto S = Session.Pin(); S && bFlying) { S->ScaleCameraSpeed(FMath::Pow(1.25, Event.GetWheelDelta())); }
			return FReply::Handled();
		}

		FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event) override
		{
			if (bFlying && Event.GetEffectingButton() == EKeys::RightMouseButton)
			{
				StopFlying();
				return FReply::Handled().ReleaseMouseCapture().SetMousePos(FlightMouseStart);
			}
			if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
			{
				const auto S = Session.Pin();
				if (S && S->IsDragging())
				{
					StopDragging();
					return FReply::Handled().ReleaseMouseCapture();
				}
			}
			return FReply::Handled();
		}

		void OnMouseCaptureLost(const FCaptureLostEvent&) override
		{
			StopFlying();
			StopDragging();
		}

	private:
		void StopDragging()
		{
			if (const auto S = Session.Pin()) { S->EndDrag(); }
			bDragMoved = false;
		}

		/** The world ray under a screen point of this widget. */
		bool RayAt(const FGeometry& Geometry, const FVector2D& ScreenPoint, FVector& OutOrigin, FVector& OutDirection) const
		{
			const auto S = Session.Pin();
			APlayerController* PC = S ? S->GetController() : nullptr;
			if (!PC) { return false; }
			int32 Width = 0, Height = 0;
			PC->GetViewportSize(Width, Height);
			const FVector2D Mouse = Geometry.AbsoluteToLocal(ScreenPoint);
			const FVector2D Size = Geometry.GetLocalSize();
			return Size.X > 0 && Size.Y > 0 &&
				PC->DeprojectScreenPositionToWorld(Mouse.X * Width / Size.X, Mouse.Y * Height / Size.Y, OutOrigin, OutDirection);
		}

		void StopFlying()
		{
			if (bFlying) { if (const auto S = Session.Pin()) { S->SetLooking(false); } }
			bFlying = false;
			FlightKeys.Reset();
		}

		TSharedRef<SWidget> Button(const TCHAR* Label, TFunction<void()> Action)
		{
			return SNew(SButton).Text(FText::FromString(Label)).OnClicked_Lambda([Action] { Action(); return FReply::Handled(); });
		}

		bool Project(const FGeometry& Geometry, const FVector& Point, FVector2D& Out) const
		{
			const auto S = Session.Pin();
			APlayerController* PC = S ? S->GetController() : nullptr;
			if (!PC) { return false; }
			int32 Width = 0, Height = 0;
			PC->GetViewportSize(Width, Height);
			if (Width <= 0 || Height <= 0 || !PC->ProjectWorldLocationToScreen(Point, Out)) { return false; }
			const FVector2D Size = Geometry.GetLocalSize();
			Out = FVector2D(Out.X * Size.X / Width, Out.Y * Size.Y / Height);
			return true;
		}

		TWeakPtr<FAcLightSlotEditSession> Session;
		TSharedPtr<SBox> Panel;
		TSet<FKey> FlightKeys;
		FIntPoint FlightMouseStart = FIntPoint::ZeroValue;
		bool bFlying = false;
		FVector2D DragPress = FVector2D::ZeroVector;
		bool bDragMoved = false;
	};
}

TSharedRef<SWidget> FAcLightSlotEditSession::BuildWidget()
{
	return SNew(SAcLightSlotEdit, AsShared());
}
