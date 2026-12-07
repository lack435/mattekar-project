#include "AcCreatureReviewSession.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	class SAcCreatureReview final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAcCreatureReview) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&, TSharedRef<FAcCreatureReviewSession> InSession)
		{
			Session = InSession;
			TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
			Rows->AddSlot().AutoHeight().Padding(0, 4)[SNew(STextBlock).Text(FText::FromString(TEXT("CREATURE REVIEW")))];
			Rows->AddSlot().AutoHeight().Padding(0, 4)[SNew(STextBlock).Text_Lambda([InSession] { return FText::FromString(InSession->GetLabel()); })];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("Capture 5 views"), [InSession] { InSession->StartCapture(false); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Neutral 5 views"), [InSession] { InSession->StartCapture(true); })]];
			Rows->AddSlot().AutoHeight()[Button(TEXT("Cancel capture"), [InSession] { InSession->CancelCapture(); })];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("Play"), [InSession] { InSession->Playback(TEXT("play")); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Pause"), [InSession] { InSession->Playback(TEXT("pause")); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Live"), [InSession] { InSession->Playback(TEXT("live")); })]];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("Previous frame"), [InSession] { InSession->Playback(TEXT("step"), -1); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Next frame"), [InSession] { InSession->Playback(TEXT("step"), 1); })]];
			Rows->AddSlot().AutoHeight()[SNew(SSlider)
				.IsEnabled_Lambda([InSession] { return !InSession->IsCapturing() && InSession->FrameCount() > 0; })
				.Value_Lambda([InSession] { return InSession->FrameIndex() < 0 ? 1.0f : float(InSession->FrameIndex()) / FMath::Max(1, InSession->FrameCount() - 1); })
				.OnValueChanged_Lambda([InSession](float Value) { InSession->Playback(TEXT("seek"), FMath::RoundToInt(Value * FMath::Max(0, InSession->FrameCount() - 1))); })];
			Rows->AddSlot().AutoHeight()[SNew(STextBlock).Text_Lambda([InSession]
			{
				return FText::FromString(InSession->FrameIndex() < 0
					? FString::Printf(TEXT("Live | %d samples in memory"), InSession->FrameCount())
					: FString::Printf(TEXT("Frame %d / %d | samples in memory"), InSession->FrameIndex(), InSession->FrameCount()));
			})];
			// Forced retail clips: the creature's own Local clips, scrubbed at the baked 30 fps.
			Rows->AddSlot().AutoHeight().Padding(0, 4)[SNew(STextBlock).Text(FText::FromString(TEXT("RETAIL CLIP")))];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("Previous clip"), [InSession] { InSession->ClipControl(TEXT("clip"), TEXT("previous"), 0); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Next clip"), [InSession] { InSession->ClipControl(TEXT("clip"), TEXT("next"), 0); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Live clip"), [InSession] { InSession->ClipControl(TEXT("clip_off"), FString(), 0); })]];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("Play"), [InSession] { InSession->ClipControl(TEXT("clip_play"), FString(), 0); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Pause"), [InSession] { InSession->ClipControl(TEXT("clip_pause"), FString(), 0); })]
				+ SHorizontalBox::Slot()[Button(TEXT("-1"), [InSession] { InSession->ClipControl(TEXT("clip_step"), FString(), -1); })]
				+ SHorizontalBox::Slot()[Button(TEXT("+1"), [InSession] { InSession->ClipControl(TEXT("clip_step"), FString(), 1); })]];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("0.25x"), [InSession] { InSession->ClipControl(TEXT("clip_speed"), FString(), 0.25); })]
				+ SHorizontalBox::Slot()[Button(TEXT("0.5x"), [InSession] { InSession->ClipControl(TEXT("clip_speed"), FString(), 0.5); })]
				+ SHorizontalBox::Slot()[Button(TEXT("1x"), [InSession] { InSession->ClipControl(TEXT("clip_speed"), FString(), 1); })]];
			Rows->AddSlot().AutoHeight()[SNew(SSlider)
				.IsEnabled_Lambda([InSession] { return !InSession->IsCapturing() && InSession->GetClipFrameCount() > 0; })
				.Value_Lambda([InSession] { return float(InSession->GetClipFrame() / FMath::Max(1.0, InSession->GetClipFrameCount())); })
				.OnValueChanged_Lambda([InSession](float Value) { InSession->ClipControl(TEXT("clip_seek"), FString(), Value * InSession->GetClipFrameCount()); })];
			Rows->AddSlot().AutoHeight()[SNew(STextBlock).Text_Lambda([InSession]
			{
				const TArray<uint32>& Clips = InSession->GetClips();
				if (!InSession->GetClipId())
				{
					return FText::FromString(FString::Printf(TEXT("Live playback | %d clips"), Clips.Num()));
				}
				const double Frames = InSession->GetClipFrameCount();
				return FText::FromString(FString::Printf(TEXT("0x%08X (%d/%d) | %s | %.1fx"), InSession->GetClipId(),
					Clips.IndexOfByKey(InSession->GetClipId()) + 1, Clips.Num(),
					Frames > 0 ? *FString::Printf(TEXT("frame %.1f / %.0f"), InSession->GetClipFrame(), Frames) : TEXT("loading"),
					InSession->IsClipPlaying() ? InSession->GetClipSpeed() : 0.0));
			})];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("Materials"), [InSession] { InSession->SetContrast(TEXT("normal")); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Objects"), [InSession] { InSession->SetContrast(TEXT("objects")); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Slot colors"), [InSession] { InSession->SetContrast(TEXT("slots")); })]];
			Rows->AddSlot().AutoHeight()[Button(TEXT("Region colors"), [InSession] { InSession->SetContrast(TEXT("regions")); })];
			Rows->AddSlot().AutoHeight().Padding(0, 4)[SNew(STextBlock).AutoWrapText(true)
				.Text_Lambda([InSession] { return FText::FromString(InSession->GetContrastLegend()); })];
			// A rigid (non-humanoid) creature has no fitted hands: grip and arm controls do not apply.
			const bool bHands = InSession->HasHands();
			if (bHands)
			{
				Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()[Button(TEXT("Right hand"), [InSession] { InSession->SetSide(1); })]
					+ SHorizontalBox::Slot()[Button(TEXT("Left hand"), [InSession] { InSession->SetSide(0); })]];
			}
			Rows->AddSlot().AutoHeight().Padding(0, 4)[SNew(SCheckBox)
				.IsChecked_Lambda([InSession] { return InSession->IsFrozen() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([InSession](ECheckBoxState State) { InSession->SetFrozen(State == ECheckBoxState::Checked); })
				[SNew(STextBlock).Text(FText::FromString(TEXT("Freeze this pose (game keeps running)")))]];
			Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()[Button(TEXT("Undo"), [InSession] { InSession->Undo(); })]
				+ SHorizontalBox::Slot()[Button(TEXT("Reset"), [InSession] { InSession->Reset(); })]
				+ SHorizontalBox::Slot()[Button(TEXT("A / B"), [InSession] { InSession->SetBaseline(!InSession->IsBaseline()); })]];
			Rows->AddSlot().AutoHeight()[SNew(STextBlock).Text_Lambda([InSession]
			{
				return FText::FromString(InSession->IsBaseline() ? TEXT("Showing A: starting values") : TEXT("Showing B: your edits"));
			})];
			if (bHands)
			{
				Rows->AddSlot().AutoHeight().Padding(0, 5)[SNew(SCheckBox)
					.IsChecked_Lambda([InSession] { return InSession->IsMovingHand() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([InSession](ECheckBoxState State) { InSession->SetMoveHand(State == ECheckBoxState::Checked); })
					[SNew(STextBlock).Text(FText::FromString(TEXT("Gizmo moves hand + weapon together")))]];
				Rows->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(
					TEXT("Drag colored axes: X red, Y green, Z blue. Unchecked: weapon in fist (item axes). Checked: hand target (creature axes).")))];
			}
			Rows->AddSlot().AutoHeight()[Button(TEXT("Mark target point"), [InSession] { InSession->SetPointing(true); })];
			Rows->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text_Lambda([InSession]
			{
				return FText::FromString(InSession->IsPointing()
					? TEXT("Click the creature to mark the nearest surface. The marker follows that spot as the pose changes.")
					: InSession->GetMessage());
			})];
			if (bHands)
			{
				AddHeading(Rows, TEXT("Weapon in fist - item axes, cm / degrees"));
				AddRow(Rows, TEXT("X"), TEXT("grip_x"), -50, 50, 0.1);
				AddRow(Rows, TEXT("Y"), TEXT("grip_y"), -50, 50, 0.1);
				AddRow(Rows, TEXT("Z"), TEXT("grip_z"), -50, 50, 0.1);
				AddRow(Rows, TEXT("Pitch"), TEXT("grip_pitch"), -89.9, 89.9, 0.5);
				AddRow(Rows, TEXT("Yaw"), TEXT("grip_yaw"), -180, 180, 0.5);
				AddRow(Rows, TEXT("Roll"), TEXT("grip_roll"), -180, 180, 0.5);
				AddHeading(Rows, TEXT("Hand target - creature axes, cm"));
				AddRow(Rows, TEXT("X"), TEXT("hand_x"), -50, 50, 0.1);
				AddRow(Rows, TEXT("Y"), TEXT("hand_y"), -50, 50, 0.1);
				AddRow(Rows, TEXT("Z"), TEXT("hand_z"), -50, 50, 0.1);
				AddRow(Rows, TEXT("Elbow swivel (deg)"), TEXT("elbow"), -180, 180, 0.5);
				AddRow(Rows, TEXT("Left wrist tilt (deg)"), TEXT("wrist_tilt"), -180, 180, 0.5, 0);
			}
			AddHeading(Rows, TEXT("Camera and lighting"));
			Rows->AddSlot().AutoHeight()[Button(TEXT("Free camera"), [InSession] { InSession->SetCamera(TEXT("free")); })];
			Rows->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(
				TEXT("Hold RMB over the view: mouse to look, WASD to fly, Q/E down/up, wheel for speed. Release RMB to edit. Presets return to orbit.")))];
			for (const TArray<FString>& Views : {TArray<FString>{TEXT("front"), TEXT("right"), TEXT("left")},
				TArray<FString>{TEXT("back"), TEXT("above"), TEXT("body")}, TArray<FString>{TEXT("close"), TEXT("normal")}})
			{
				auto Buttons = SNew(SHorizontalBox);
				for (const FString& View : Views)
				{
					Buttons->AddSlot()[Button(*View, [InSession, View] { InSession->SetCamera(View); })];
				}
				Rows->AddSlot().AutoHeight()[Buttons];
			}
			AddRow(Rows, TEXT("Camera yaw"), TEXT("camera_yaw"), -180, 180, 1);
			AddRow(Rows, TEXT("Camera pitch"), TEXT("camera_pitch"), -85, 85, 1);
			AddRow(Rows, TEXT("Distance (cm)"), TEXT("camera_distance"), 30, 600, 1);
			AddRow(Rows, TEXT("Fly speed (cm/s)"), TEXT("camera_speed"), 1, 2000, 1);
			AddRow(Rows, TEXT("Exposure EV"), TEXT("exposure"), -12, 12, 0.1);
			Rows->AddSlot().AutoHeight().Padding(0, 6)[Button(TEXT("Copy authored edits"), [InSession] { InSession->CopyEdits(); })];
			Rows->AddSlot().AutoHeight()[Button(TEXT("Close and restore"), [InSession] { InSession->Close(); })];
			Rows->AddSlot().AutoHeight()[Button(TEXT("Apply to live creature and close"), [InSession] { InSession->ApplyAndClose(); })];
			ChildSlot[SNew(SOverlay)
				+ SOverlay::Slot().HAlign(HAlign_Right).Padding(8)
				[SAssignNew(Panel, SBox).WidthOverride(340)
					[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"))).BorderBackgroundColor(FLinearColor(0.025f, 0.03f, 0.04f, 0.96f)).Padding(12)
						[SNew(SScrollBox) + SScrollBox::Slot()[Rows]]]]];
		}

		bool SupportsKeyboardFocus() const override { return true; }
		FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override
		{
			if (auto S = Session.Pin())
			{
				if (Event.GetKey() == EKeys::Escape) { S->Close(); return FReply::Handled(); }
				if (Event.IsControlDown() && Event.GetKey() == EKeys::Z) { S->Undo(); return FReply::Handled(); }
				if (bFlying && !Event.IsControlDown() && !Event.IsAltDown()) { FlightKeys.Add(Event.GetKey()); }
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
			if (HasMouseCapture()) { FSlateApplication::Get().ReleaseMouseCapture(); }
			SCompoundWidget::OnFocusLost(Event);
		}
		void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override
		{
			SCompoundWidget::Tick(Geometry, CurrentTime, DeltaTime);
			if (!bFlying) { return; }
			const auto S = Session.Pin();
			if (!S || !S->IsFreeCamera() || !HasMouseCapture() || !HasKeyboardFocus() ||
				!FSlateApplication::Get().IsActive() || !FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::RightMouseButton))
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
			const auto S = Session.Pin();
			if (S)
			{
				FTransform Frame;
				FVector2D Origin;
				if (S->GetHandle(Frame) && Project(Geometry, Frame.GetLocation(), Origin))
				{
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						FVector2D End;
						if (!Project(Geometry, Frame.GetLocation() + Frame.GetUnitAxis(static_cast<EAxis::Type>(Axis + 1)) * 20, End)) { continue; }
						const FLinearColor Color = Axis == 0 ? FLinearColor(1, 0.15f, 0.15f) : Axis == 1 ? FLinearColor(0.2f, 1, 0.2f) : FLinearColor(0.25f, 0.5f, 1);
						FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), {Origin, End}, ESlateDrawEffect::None, Color, true, 3);
						FSlateDrawElement::MakeText(Elements, Layer, Geometry.ToPaintGeometry(FVector2D(25, 20), FSlateLayoutTransform(End)),
							Axis == 0 ? TEXT("X") : Axis == 1 ? TEXT("Y") : TEXT("Z"), FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 12), ESlateDrawEffect::None, Color);
					}
				}
				FVector Marker;
				if (S->GetMarker(Marker) && Project(Geometry, Marker, Origin))
				{
					FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(),
						{Origin + FVector2D(-8, 0), Origin + FVector2D(8, 0)}, ESlateDrawEffect::None, FLinearColor::Yellow, true, 2);
					FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(),
						{Origin + FVector2D(0, -8), Origin + FVector2D(0, 8)}, ESlateDrawEffect::None, FLinearColor::Yellow, true, 2);
				}
			}
			return SCompoundWidget::OnPaint(Args, Geometry, Clip, Elements, Layer + 1, Style, bEnabled);
		}
		FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			const auto S = Session.Pin();
			if (!S) { return FReply::Handled(); }
			if (Event.GetEffectingButton() == EKeys::RightMouseButton && !bDragging &&
				!Panel->GetCachedGeometry().IsUnderLocation(Event.GetScreenSpacePosition()))
			{
				S->SetCamera(TEXT("free"));
				if (!S->IsFreeCamera()) { return FReply::Handled(); }
				FlightKeys.Reset();
				bFlying = true;
				FlightMouseStart = Event.GetScreenSpacePosition().IntPoint();
				S->SetCameraLooking(true);
				return FReply::Handled().UseHighPrecisionMouseMovement(AsShared()).SetUserFocus(AsShared());
			}
			if (bFlying || Event.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Handled(); }
			FTransform Frame;
			const FVector2D Mouse = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
			if (S->IsPointing())
			{
				APlayerController* PC = S->GetController();
				if (!PC) { return FReply::Handled(); }
				int32 Width = 0, Height = 0;
				PC->GetViewportSize(Width, Height);
				FVector Ray, Direction;
				const FVector2D Size = Geometry.GetLocalSize();
				if (Size.X > 0 && Size.Y > 0 && PC->DeprojectScreenPositionToWorld(Mouse.X * Width / Size.X, Mouse.Y * Height / Size.Y, Ray, Direction))
				{
					S->PickMarker(Ray, Direction);
				}
				return FReply::Handled();
			}
			if (!S->GetHandle(Frame)) { return FReply::Handled(); }
			FVector2D Origin;
			if (!Project(Geometry, Frame.GetLocation(), Origin)) { return FReply::Handled(); }
			double Best = 10;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const FVector Direction = Frame.GetUnitAxis(static_cast<EAxis::Type>(Axis + 1));
				FVector2D End;
				if (!Project(Geometry, Frame.GetLocation() + Direction * 20, End)) { continue; }
				const FVector2D Segment = End - Origin;
				const double LengthSq = Segment.SizeSquared();
				if (LengthSq < 100) { continue; }
				const double Alpha = FMath::Clamp(FVector2D::DotProduct(Mouse - Origin, Segment) / LengthSq, 0.0, 1.0);
				const double Distance = (Mouse - (Origin + Segment * Alpha)).Size();
				if (Distance < Best)
				{
					Best = Distance; DragAxis = Direction; DragScreen = Segment / 20; bDragging = true;
				}
			}
			if (bDragging)
			{
				S->BeginEdit(); LastMouse = Mouse;
				return FReply::Handled().CaptureMouse(AsShared()).SetUserFocus(AsShared());
			}
			return FReply::Handled();
		}
		FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			if (bFlying)
			{
				if (auto S = Session.Pin()) { S->LookCamera(Event.GetCursorDelta()); }
				return FReply::Handled();
			}
			if (bDragging)
			{
				const FVector2D Mouse = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
				const double Cm = FVector2D::DotProduct(Mouse - LastMouse, DragScreen) / DragScreen.SizeSquared();
				if (auto S = Session.Pin()) { S->MoveHandle(DragAxis * Cm); }
				LastMouse = Mouse;
			}
			return FReply::Handled();
		}
		FReply OnMouseWheel(const FGeometry&, const FPointerEvent& Event) override
		{
			if (bFlying)
			{
				if (auto S = Session.Pin())
				{
					S->SetValue(TEXT("camera_speed"), S->GetValue(TEXT("camera_speed")) * FMath::Pow(1.25, Event.GetWheelDelta()));
				}
			}
			return FReply::Handled();
		}
		FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event) override
		{
			if (bFlying && Event.GetEffectingButton() != EKeys::RightMouseButton) { return FReply::Handled(); }
			if (bFlying)
			{
				StopFlying();
				return FReply::Handled().ReleaseMouseCapture().SetMousePos(FlightMouseStart);
			}
			bDragging = false;
			return FReply::Handled().ReleaseMouseCapture();
		}
		void OnMouseCaptureLost(const FCaptureLostEvent&) override { bDragging = false; StopFlying(); }

	private:
		void StopFlying()
		{
			if (bFlying) { if (auto S = Session.Pin()) { S->SetCameraLooking(false); } }
			bFlying = false;
			FlightKeys.Reset();
		}
		TSharedRef<SWidget> Button(const TCHAR* Label, TFunction<void()> Action)
		{
			return SNew(SButton).Text(FText::FromString(Label)).OnClicked_Lambda([Action] { Action(); return FReply::Handled(); });
		}
		void AddHeading(TSharedRef<SVerticalBox> Rows, const TCHAR* Label)
		{
			Rows->AddSlot().AutoHeight().Padding(0, 10, 0, 3)[SNew(STextBlock).Text(FText::FromString(Label))];
		}
		void AddRow(TSharedRef<SVerticalBox> Rows, const TCHAR* Label, const TCHAR* Name, double Min, double Max, double Step, int32 OnlySide = INDEX_NONE)
		{
			const auto S = Session.Pin().ToSharedRef();
			const FString Property(Name);
			const bool bPoseEdit = Property != TEXT("exposure") && !Property.StartsWith(TEXT("camera_"));
			const auto Dragging = MakeShared<bool>(false);
			Rows->AddSlot().AutoHeight().Padding(0, 2)[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.6f).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(Label))]
				+ SHorizontalBox::Slot().FillWidth(0.4f)[SNew(SSpinBox<double>)
					.IsEnabled_Lambda([S, OnlySide, Property]
					{
						return (OnlySide == INDEX_NONE || S->GetSide() == OnlySide) && (Property != TEXT("camera_distance") || !S->IsFreeCamera());
					})
					.MinValue(Min).MaxValue(Max).Delta(Step).MinFractionalDigits(2).MaxFractionalDigits(2)
					.Value_Lambda([S, Property] { return S->GetValue(Property); })
					.OnBeginSliderMovement_Lambda([S, Dragging, bPoseEdit] { if (bPoseEdit) { S->BeginEdit(); } *Dragging = true; })
					.OnEndSliderMovement_Lambda([Dragging](double) { *Dragging = false; })
					.OnValueChanged_Lambda([S, Property, Dragging](double Value) { if (*Dragging) { S->SetValue(Property, Value); } })
					.OnValueCommitted_Lambda([S, Property, Dragging, bPoseEdit](double Value, ETextCommit::Type)
					{
						if (Value != S->GetValue(Property)) { if (!*Dragging && bPoseEdit) { S->BeginEdit(); } S->SetValue(Property, Value); }
					})]];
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
		TWeakPtr<FAcCreatureReviewSession> Session;
		TSharedPtr<SBox> Panel;
		TSet<FKey> FlightKeys;
		FIntPoint FlightMouseStart = FIntPoint::ZeroValue;
		bool bFlying = false;
		bool bDragging = false;
		FVector DragAxis = FVector::ZeroVector;
		FVector2D DragScreen = FVector2D::ZeroVector;
		FVector2D LastMouse = FVector2D::ZeroVector;
	};
}

TSharedRef<SWidget> FAcCreatureReviewSession::BuildWidget()
{
	return SNew(SAcCreatureReview, AsShared());
}
