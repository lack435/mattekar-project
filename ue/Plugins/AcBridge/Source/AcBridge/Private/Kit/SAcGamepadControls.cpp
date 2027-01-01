#include "Kit/SAcGamepadControls.h"

#include "AcGamepad.h"
#include "AcGamepadControls.h"
#include "AcInputActionCatalog.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/SAcGamepadHintBar.h"
#include "Kit/SAcUiButtonPrompt.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarGamepad"

using EPalette = AcTextStyle::EAcPaletteRole;

/** All in units at Text Scale 1, which scales the whole panel; a view too small for it scales it down. */
static constexpr float PadWidth = 500.0f;
static constexpr float ControlsRowHeight = 40.0f;
static constexpr float ControlsNameWidth = 340.0f;
static constexpr float ControlsPictureHeight = 26.0f;
static constexpr int32 ControlsRowCount = 9;
static constexpr float PadHeight = ControlsRowHeight * ControlsRowCount;

/** One button: which row names it, and the way from that row to it over the pad. */
struct FPadControl
{
	FKey Key;
	/** Its middle, from the pad's. */
	FVector2f Place;
	/** Its picture's height on the pad; 0 draws none (the picture is another control's, or part of the D-pad). */
	float Size = 0.0f;
	/** Where the line ends, from the pad's middle, after going straight in from the row to TurnX. */
	FVector2f End;
};

static constexpr float LeftStickX = -128.0f;
static constexpr float DPadX = -66.0f;
static constexpr float FaceX = 128.0f;
static constexpr float RightStickX = 66.0f;
static constexpr float UpperY = -34.0f;
static constexpr float LowerY = 36.0f;
static constexpr float FaceReach = 25.0f;
static constexpr float FaceSize = 24.0f;
static constexpr float DPadReach = 25.0f;

/** Top to bottom, so no two lines cross. */
static TConstArrayView<FPadControl> LeftControls()
{
	static const FPadControl Controls[ControlsRowCount] = {
		{EKeys::Gamepad_LeftTrigger, {-128.0f, -141.0f}, 32.0f, {-148.0f, -141.0f}},
		{EKeys::Gamepad_LeftShoulder, {-122.0f, -106.0f}, 34.0f, {-150.0f, -106.0f}},
		{EKeys::Gamepad_Special_Left, {-34.0f, UpperY}, 22.0f, {-34.0f, UpperY - 11.0f}},
		{EKeys::Gamepad_Left2D, {LeftStickX, UpperY}, 54.0f, {LeftStickX - 22.0f, UpperY - 14.0f}},
		{EKeys::Gamepad_LeftThumbstick, {LeftStickX, UpperY}, 0.0f, {LeftStickX - 24.0f, UpperY + 12.0f}},
		{EKeys::Gamepad_DPad_Up, {DPadX, LowerY}, 0.0f, {DPadX - 6.0f, LowerY - DPadReach + 4.0f}},
		{EKeys::Gamepad_DPad_Left, {DPadX, LowerY}, 0.0f, {DPadX - DPadReach, LowerY + 2.0f}},
		{EKeys::Gamepad_DPad_Down, {DPadX, LowerY}, 0.0f, {DPadX - 6.0f, LowerY + DPadReach - 4.0f}},
		{EKeys::Gamepad_DPad_Right, {DPadX, LowerY}, 0.0f, {DPadX + DPadReach - 5.0f, LowerY + 8.0f}},
	};
	return Controls;
}

static TConstArrayView<FPadControl> RightControls()
{
	static const FPadControl Controls[ControlsRowCount] = {
		{EKeys::Gamepad_RightTrigger, {128.0f, -141.0f}, 32.0f, {148.0f, -141.0f}},
		{EKeys::Gamepad_RightShoulder, {122.0f, -106.0f}, 34.0f, {150.0f, -106.0f}},
		{EKeys::Gamepad_Special_Right, {34.0f, UpperY}, 22.0f, {34.0f, UpperY - 11.0f}},
		{EKeys::Gamepad_FaceButton_Top, {FaceX, UpperY - FaceReach}, FaceSize, {FaceX + 11.0f, UpperY - FaceReach - 4.0f}},
		{EKeys::Gamepad_FaceButton_Right, {FaceX + FaceReach, UpperY}, FaceSize, {FaceX + FaceReach + 12.0f, UpperY}},
		{EKeys::Gamepad_FaceButton_Bottom, {FaceX, UpperY + FaceReach}, FaceSize, {FaceX + 12.0f, UpperY + FaceReach + 2.0f}},
		{EKeys::Gamepad_FaceButton_Left, {FaceX - FaceReach, UpperY}, FaceSize, {FaceX - FaceReach, UpperY + 12.0f}},
		{EKeys::Gamepad_Right2D, {RightStickX, LowerY}, 54.0f, {RightStickX + 26.0f, LowerY + 6.0f}},
		{EKeys::Gamepad_RightThumbstick, {RightStickX, LowerY}, 0.0f, {RightStickX + 12.0f, LowerY + 24.0f}},
	};
	return Controls;
}

/** Where a row's line turns from level toward its button: beside it, except for a button behind others. */
static float FindTurn(const FPadControl& Control)
{
	if (Control.Key == EKeys::Gamepad_Special_Left || Control.Key == EKeys::Gamepad_Special_Right ||
		Control.Key == EKeys::Gamepad_FaceButton_Left)
	{
		return Control.End.X;
	}
	if (Control.Key == EKeys::Gamepad_DPad_Right)
	{
		return Control.End.X;
	}
	return FMath::Sign(Control.End.X) * 205.0f;
}

/** The pad itself: its body, the plain D-pad and the lines. The buttons are SAcUiButtonPrompt's pictures over it. */
class SAcGamepadDrawing final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcGamepadDrawing) {}
		SLATE_ARGUMENT(float, Scale)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Scale = InArgs._Scale;
		SetCanTick(false);
		Bar = FSlateRoundedBoxBrush(FLinearColor::White, 3.0f * Scale);
	}

	FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(PadWidth, PadHeight) * Scale;
	}

	int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool) const override
	{
		const FLinearColor Tint = Style.GetColorAndOpacityTint();
		const FVector2f Middle = FVector2f(Geometry.GetLocalSize()) * 0.5f;
		const auto ToLocal = [this, &Middle](const FVector2f& Point) { return Middle + Point * Scale; };
		const SAcGamepadControls::FPadBody Shape = SAcGamepadControls::MakePadBody();

		const FLinearColor Body = AcTextStyle::Color(EPalette::PanelRaised, 1.0f) * Tint;
		const FSlateRenderTransform& Transform = Geometry.GetAccumulatedRenderTransform();
		TArray<FSlateVertex> Vertices;
		for (const FVector2f& Point : Shape.Outline)
		{
			Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, ToLocal(Point), FVector2f(0.5f, 0.5f),
				Body.ToFColor(true)));
		}
		const FSlateResourceHandle White = FSlateApplication::Get().GetRenderer()->GetResourceHandle(
			*FCoreStyle::Get().GetBrush("WhiteBrush"));
		FSlateDrawElement::MakeCustomVerts(Out, Layer++, White, Vertices, Shape.Triangles, nullptr, 0, 0);

		const auto Line = [&](const TArray<FVector2f>& Points, const FLinearColor& Color, float Thickness)
		{
			TArray<FVector2f> Local;
			for (const FVector2f& Point : Points)
			{
				Local.Add(ToLocal(Point));
			}
			FSlateDrawElement::MakeLines(Out, Layer, Geometry.ToPaintGeometry(), MoveTemp(Local), ESlateDrawEffect::None,
				Color * Tint, true, Thickness);
		};
		TArray<FVector2f> Closed = Shape.Outline;
		// Past the start, so the line closes without a notch.
		Closed.Append({FVector2f(Shape.Outline[0]), FVector2f(Shape.Outline[1])});
		Line(Closed, AcTextStyle::Color(EPalette::TextMuted), 2.0f * Scale);
		++Layer;

		const FLinearColor Lead = AcTextStyle::Color(EPalette::Accent, 0.75f);
		for (const TConstArrayView<FPadControl>& Side : {LeftControls(), RightControls()})
		{
			for (int32 Row = 0; Row < Side.Num(); ++Row)
			{
				const FPadControl& Control = Side[Row];
				const float Edge = FMath::Sign(Control.End.X) * PadWidth * 0.5f;
				const float RowY = (Row + 0.5f) * ControlsRowHeight - PadHeight * 0.5f;
				Line({FVector2f(Edge, RowY), FVector2f(FindTurn(Control), RowY), Control.End}, Lead, 1.25f * Scale);
			}
		}
		++Layer;

		const auto Box = [&](const FVector2f& Center, const FVector2f& Size, const FLinearColor& Color)
		{
			FSlateDrawElement::MakeBox(Out, Layer++, Geometry.ToPaintGeometry(Size * Scale,
				FSlateLayoutTransform(ToLocal(Center) - Size * Scale * 0.5f)), &Bar, ESlateDrawEffect::None, Color * Tint);
		};
		const FVector2f DPad(DPadX, LowerY);
		const FLinearColor Light = AcTextStyle::Color(EPalette::Text);
		const FLinearColor Dark = AcTextStyle::Color(EPalette::Backdrop, 1.0f);
		static constexpr float Arm = 20.0f;
		static constexpr float Rim = 3.0f;
		Box(DPad, FVector2f(Arm, DPadReach * 2.0f), Light);
		Box(DPad, FVector2f(DPadReach * 2.0f, Arm), Light);
		Box(DPad, FVector2f(Arm - Rim, DPadReach * 2.0f - Rim), Dark);
		Box(DPad, FVector2f(DPadReach * 2.0f - Rim, Arm - Rim), Dark);
		return Layer;
	}

private:
	float Scale = 1.0f;
	FSlateBrush Bar;
};

SAcGamepadControls::FPadBody SAcGamepadControls::MakePadBody()
{
	/** Points between two of the corners below. */
	static constexpr int32 Steps = 8;
	static const FVector2f Half[] = {
		{0.0f, -84.0f}, {52.0f, -84.0f}, {88.0f, -92.0f}, {128.0f, -92.0f}, {164.0f, -78.0f}, {184.0f, -44.0f},
		{198.0f, 10.0f}, {208.0f, 70.0f}, {204.0f, 118.0f}, {180.0f, 138.0f}, {150.0f, 124.0f}, {122.0f, 88.0f},
		{92.0f, 74.0f}, {48.0f, 72.0f}, {0.0f, 72.0f}};
	static constexpr int32 HalfCount = UE_ARRAY_COUNT(Half);
	TArray<FVector2f> Corners(Half, HalfCount);
	for (int32 Index = HalfCount - 2; Index > 0; --Index)
	{
		Corners.Add(FVector2f(-Half[Index].X, Half[Index].Y));
	}
	FPadBody Body;
	const int32 Count = Corners.Num();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FVector2f& From = Corners[Index];
		const FVector2f& To = Corners[(Index + 1) % Count];
		const FVector2f Leave = (To - Corners[(Index + Count - 1) % Count]) * 0.5f;
		const FVector2f Arrive = (Corners[(Index + 2) % Count] - From) * 0.5f;
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			Body.Outline.Add(FMath::CubicInterp(From, Leave, To, Arrive, static_cast<float>(Step) / Steps));
		}
	}

	// Each half has one upper and one lower edge from the middle out to its tip. Walked together from the middle, always
	// on to the nearer next point, they are joined by triangles that never leave the outline, the grips' hollow included.
	const int32 Total = Body.Outline.Num();
	const int32 Bottom = (HalfCount - 1) * Steps;
	int32 Tip = 0;
	for (int32 Index = 1; Index < Bottom; ++Index)
	{
		Tip = Body.Outline[Index].X > Body.Outline[Tip].X ? Index : Tip;
	}
	int32 Upper = 0;
	int32 Lower = Bottom;
	while (Lower - Upper > 1)
	{
		const bool bUpper = Lower <= Tip || (Upper < Tip && Body.Outline[Upper + 1].X <= Body.Outline[Lower - 1].X);
		const int32 Next = bUpper ? Upper + 1 : Lower - 1;
		Body.Triangles.Append({static_cast<SlateIndex>(Upper), static_cast<SlateIndex>(Next), static_cast<SlateIndex>(Lower)});
		// The same on the left, whose points run the other way.
		Body.Triangles.Append({static_cast<SlateIndex>((Total - Upper) % Total), static_cast<SlateIndex>(Total - Lower),
			static_cast<SlateIndex>(Total - Next)});
		(bUpper ? Upper : Lower) = Next;
	}
	return Body;
}

static TSharedRef<SAcUiButtonPrompt> MakePicture(const FKey& Key, float Height)
{
	const TSharedRef<SAcUiButtonPrompt> Picture = SNew(SAcUiButtonPrompt);
	Picture->Show(Key, FText::GetEmpty(), Height);
	return Picture;
}

static TSharedRef<STextBlock> MakeWords(const FText& Text, AcTextStyle::EAcTextRole Role, EPalette Color)
{
	return SNew(STextBlock)
		.Font(AcTextStyle::Font(Role, AcTextStyle::EAcTextSurface::Shell))
		.ColorAndOpacity(AcTextStyle::Color(Color))
		.Text(Text);
}

static TSharedRef<SWidget> MakeColumn(TConstArrayView<FPadControl> Controls, const FAcInputBindingSet& Live, bool bLeft, float Scale)
{
	const TSharedRef<SVerticalBox> Column = SNew(SVerticalBox);
	for (const FPadControl& Control : Controls)
	{
		const FText Name = Control.Key == EKeys::Gamepad_Special_Right
			? LOCTEXT("ControlsSystemMenu", "System Menu") : AcGamepadControls::Describe(Live, Control.Key);
		const TSharedRef<STextBlock> Words = MakeWords(Name.IsEmpty() ? LOCTEXT("ControlsNothing", "Not used") : Name,
			AcTextStyle::EAcTextRole::Caption, Name.IsEmpty() ? EPalette::TextMuted : EPalette::Text);
		Words->SetWrapTextAt(ControlsNameWidth * Scale);
		Words->SetJustification(bLeft ? ETextJustify::Right : ETextJustify::Left);
		const TSharedRef<SWidget> Picture = SNew(SBox).WidthOverride(ControlsPictureHeight * 1.6f * Scale)
			.HAlign(HAlign_Center).VAlign(VAlign_Center)[MakePicture(Control.Key, ControlsPictureHeight * Scale)];
		const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		const TSharedRef<SWidget> Label = SNew(SBox).WidthOverride(ControlsNameWidth * Scale).VAlign(VAlign_Center)
		[
			// Two lines, for the longest names, shrink into the row.
			SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
			.HAlign(bLeft ? HAlign_Right : HAlign_Left)[Words]
		];
		Row->AddSlot().AutoWidth()[bLeft ? Label : Picture];
		Row->AddSlot().AutoWidth().Padding(FMargin(8.0f * Scale, 0.0f, 0.0f, 0.0f))[bLeft ? Picture : Label];
		Column->AddSlot().AutoHeight()
		[
			SNew(SBox).HeightOverride(ControlsRowHeight * Scale).VAlign(VAlign_Fill)[Row]
		];
	}
	return Column;
}

static TSharedRef<SWidget> MakePad(float Scale)
{
	const TSharedRef<SConstraintCanvas> Buttons = SNew(SConstraintCanvas);
	for (const TConstArrayView<FPadControl>& Side : {LeftControls(), RightControls()})
	{
		for (const FPadControl& Control : Side)
		{
			if (Control.Size > 0.0f)
			{
				Buttons->AddSlot().Anchors(FAnchors(0.5f, 0.5f)).Alignment(FVector2D(0.5, 0.5)).AutoSize(true)
					.Offset(FMargin(Control.Place.X * Scale, Control.Place.Y * Scale, 0.0f, 0.0f))
				[
					MakePicture(Control.Key, Control.Size * Scale)
				];
			}
		}
	}
	return SNew(SOverlay)
		+ SOverlay::Slot()[SNew(SAcGamepadDrawing).Scale(Scale)]
		+ SOverlay::Slot()[Buttons];
}

/** "X + up down What.": a button that is held, and what is pressed with it. */
static TSharedRef<SWidget> MakeHeldLine(const FKey& Held, TConstArrayView<FKey> Pressed, const FText& What, float Scale)
{
	const TSharedRef<SHorizontalBox> Line = SNew(SHorizontalBox);
	const auto AddPicture = [&Line, Scale](const FKey& Key)
	{
		Line->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(3.0f * Scale, 0.0f))[MakePicture(Key, 22.0f * Scale)];
	};
	AddPicture(Held);
	if (!Pressed.IsEmpty())
	{
		Line->AddSlot().AutoWidth().VAlign(VAlign_Center)
			[MakeWords(INVTEXT("+"), AcTextStyle::EAcTextRole::Caption, EPalette::TextMuted)];
	}
	for (const FKey& Key : Pressed)
	{
		AddPicture(Key);
	}
	Line->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(6.0f * Scale, 0.0f, 0.0f, 0.0f))
		[MakeWords(What, AcTextStyle::EAcTextRole::Caption, EPalette::Text)];
	return SNew(SBox).Padding(FMargin(0.0f, 2.0f * Scale))[Line];
}

/** The look stick's part while the Previous Target button is held (#10644); nothing without either. */
static TSharedRef<SWidget> MakeZoom(const FAcInputBindingSet& Live, float Scale)
{
	const auto Find = [&Live](const TCHAR* Action)
	{
		const FAcInputChord* Chord = Live.Find(Action, EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary);
		if (!Chord || !Chord->IsValid())
		{
			Chord = Live.Find(Action, EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Secondary);
		}
		return Chord && Chord->IsValid() ? Chord->Key : FKey();
	};
	const FKey Button = Find(TEXT("gamepad.target_previous"));
	const FKey Stick = Find(TEXT("gamepad.look"));
	if (!Button.IsValid() || !Stick.IsValid() || AcGamepad::IsWholeStick(AcGamepad::WholeStick(Button)))
	{
		return SNullWidget::NullWidget;
	}
	return MakeHeldLine(Button, {Stick}, LOCTEXT("ControlsZoom", "Zoom the camera, stick up for closer"), Scale);
}

/** The D-pad's part while the attack button is held; nothing when no button attacks. */
static TSharedRef<SWidget> MakeAttackHeight(const FAcInputBindingSet& Live, float Scale)
{
	for (const EAcInputBindingSlot Slot : {EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
	{
		const FAcInputChord* const Chord = Live.Find(TEXT("combat.attack_medium"), EAcInputBindingDevice::Gamepad, Slot);
		if (Chord && Chord->IsValid())
		{
			return SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					MakeHeldLine(Chord->Key, {EKeys::Gamepad_DPad_Up, EKeys::Gamepad_DPad_Down},
						LOCTEXT("ControlsHeight", "Attack higher or lower, with the attack button held"), Scale)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					MakeHeldLine(Chord->Key, {EKeys::Gamepad_DPad_Left, EKeys::Gamepad_DPad_Right},
						LOCTEXT("ControlsPower", "Less or more attack power or accuracy, with the attack button held"), Scale)
				];
		}
	}
	return SNullWidget::NullWidget;
}

/** "Hold LT, then the D-pad or A, B, X, Y: item shortcuts 1 to 8.", for each trigger that opens a set. */
static TSharedRef<SWidget> MakeTriggers(const FAcInputBindingSet& Live, float Scale)
{
	FKey Triggers[2];
	const FName Actions[] = {TEXT("gamepad.cross_left"), TEXT("gamepad.cross_right")};
	for (int32 Side = 0; Side < 2; ++Side)
	{
		for (const EAcInputBindingSlot Slot : {EAcInputBindingSlot::Secondary, EAcInputBindingSlot::Primary})
		{
			const FAcInputChord* const Chord = Live.Find(Actions[Side], EAcInputBindingDevice::Gamepad, Slot);
			Triggers[Side] = Chord && Chord->IsValid() ? Chord->Key : Triggers[Side];
		}
	}
	const TSharedRef<SVerticalBox> Lines = SNew(SVerticalBox);
	const auto AddLine = [&Lines, Scale](const FKey& First, const FKey& Second, const FText& What)
	{
		const TConstArrayView<FKey> Pressed = Second.IsValid() ? MakeConstArrayView(&Second, 1) : TConstArrayView<FKey>();
		Lines->AddSlot().AutoHeight()[MakeHeldLine(First, Pressed, What, Scale)];
	};
	if (!Triggers[0].IsValid() && !Triggers[1].IsValid())
	{
		return Lines;
	}
	const TSharedRef<SHorizontalBox> How = SNew(SHorizontalBox);
	How->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.0f, 0.0f, 6.0f * Scale, 0.0f))
		[MakeWords(LOCTEXT("ControlsHold", "Hold a trigger to see its eight slots, then press the D-pad or"), AcTextStyle::EAcTextRole::Caption, EPalette::Accent)];
	How->AddSlot().AutoWidth()[SAcGamepadHintBar::MakeLine({
		{EKeys::Gamepad_FaceButton_Left, FText::GetEmpty(), EKeys::Gamepad_FaceButton_Top},
		{EKeys::Gamepad_FaceButton_Bottom, FText::GetEmpty(), EKeys::Gamepad_FaceButton_Right}})];
	Lines->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(FMargin(0.0f, 0.0f, 0.0f, 4.0f * Scale))[How];
	if (Triggers[0].IsValid())
	{
		AddLine(Triggers[0], FKey(), LOCTEXT("ControlsLeftSet", "Item shortcuts 1 to 8"));
	}
	if (Triggers[1].IsValid())
	{
		AddLine(Triggers[1], FKey(), LOCTEXT("ControlsRightSet", "Item shortcuts 9 to 16"));
	}
	if (Triggers[0].IsValid() && Triggers[1].IsValid())
	{
		AddLine(Triggers[0], Triggers[1],
			LOCTEXT("ControlsBothSets", "Item shortcuts 17 and 18"));
	}
	return Lines;
}

void SAcGamepadControls::Construct(const FArguments& InArgs)
{
	check(InArgs._Bindings);
	const FAcInputBindingSet& Live = *InArgs._Bindings;
	const float Scale = AcUiPresentation::GetTextScale();
	SetVisibility(EVisibility::HitTestInvisible);
	Plate = FSlateRoundedBoxBrush(AcTextStyle::Color(EPalette::Backdrop, InArgs._OverMenu ? 1.0f : 0.9f), 10.0f,
		AcTextStyle::Color(EPalette::Accent, 0.6f), 1.0f);
	const FMargin Edge(30.0f * Scale, 16.0f * Scale);
	ChildSlot
	[
		SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(FMargin(16.0f, 16.0f, 16.0f, 40.0f))
		[
			SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
			[
				SNew(SBorder).BorderImage(&Plate).Padding(Edge)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(FMargin(0.0f, 0.0f, 0.0f, 6.0f * Scale))
					[
						MakeWords(LOCTEXT("ControlsTitle", "Gamepad Controls"), AcTextStyle::EAcTextRole::Title, EPalette::Accent)
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth()[MakeColumn(LeftControls(), Live, true, Scale)]
						+ SHorizontalBox::Slot().AutoWidth()[MakePad(Scale)]
						+ SHorizontalBox::Slot().AutoWidth()[MakeColumn(RightControls(), Live, false, Scale)]
					]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(FMargin(0.0f, 8.0f * Scale, 0.0f, 0.0f))
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()[MakeTriggers(Live, Scale)]
						+ SVerticalBox::Slot().AutoHeight()[MakeAttackHeight(Live, Scale)]
						+ SVerticalBox::Slot().AutoHeight()[MakeZoom(Live, Scale)]
					]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(FMargin(0.0f, 12.0f * Scale, 0.0f, 0.0f))
					[
						MakeWords(InArgs._OverMenu
							? LOCTEXT("ControlsCloseMenu", "Press any button to close. Change the buttons in Settings > Gamepad.")
							: LOCTEXT("ControlsClosePlay",
								"Press any button to close. See this again from the System Menu, and change the buttons in Settings > Gamepad."),
							AcTextStyle::EAcTextRole::Caption, EPalette::TextMuted)
					]
				]
			]
		]
	];
}

#undef LOCTEXT_NAMESPACE
