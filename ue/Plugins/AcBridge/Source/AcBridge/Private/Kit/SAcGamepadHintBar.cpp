#include "Kit/SAcGamepadHintBar.h"

#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiZBands.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Engine/GameViewportClient.h"
#include "Kit/SAcUiButtonPrompt.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> SAcGamepadHintBar::MakeLine(const TArray<FAcGamepadHint>& Hints, const TAttribute<float>& Held)
{
	static constexpr float PictureHeight = 22.0f;
	const float Height = PictureHeight * AcUiPresentation::GetTextScale();
	const TSharedRef<SHorizontalBox> Line = SNew(SHorizontalBox);
	for (const FAcGamepadHint& Hint : Hints)
	{
		float Before = 9.0f;
		for (const FKey& Key : {Hint.Key, Hint.OtherKey})
		{
			if (Key.IsValid())
			{
				const TSharedRef<SAcUiButtonPrompt> Picture = SNew(SAcUiButtonPrompt);
				Picture->Show(Key, FText::GetEmpty(), Height);
				if (Hint.bHeld)
				{
					Picture->SetHeld(Held);
				}
				Line->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(Before, 0.0f, 0.0f, 0.0f))[Picture];
				Before = 3.0f;
			}
		}
		Line->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(Hint.bHeld ? 9.0f : 6.0f, 0.0f, 9.0f, 0.0f))
		[
			SNew(STextBlock)
			.Font(AcTextStyle::Font(Hint.bLarge ? AcTextStyle::EAcTextRole::Identity : AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Shell))
			.ColorAndOpacity(AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Text, AcUiPresentation::IsHighContrast()))
			.Text(Hint.Label)
		];
	}
	return Line;
}

void SAcGamepadHintBar::Construct(const FArguments&)
{
	SetVisibility(EVisibility::HitTestInvisible);
	Plate = FSlateRoundedBoxBrush(AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Backdrop, false).CopyWithNewOpacity(0.78f), 6.0f);
	ChildSlot
	[
		SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(FMargin(0.0f, 0.0f, 0.0f, 2.0f))
		[
			SNew(SBorder).BorderImage(&Plate).Padding(FMargin(14.0f, 2.0f))
			[
				SAssignNew(Line, SBox)
			]
		]
	];
}

void SAcGamepadHintBar::Show(UGameViewportClient& InViewport, const TArray<FAcGamepadHint>& Hints)
{
	if (Hints.IsEmpty())
	{
		Remove();
		return;
	}
	FString Wanted = FString::Printf(TEXT("%d %f"), AcUiPresentation::IsHighContrast(), AcUiPresentation::GetTextScale());
	for (const FAcGamepadHint& Hint : Hints)
	{
		Wanted += Hint.Key.ToString() + Hint.OtherKey.ToString() + Hint.Label.ToString();
	}
	if (Wanted != Shown)
	{
		Shown = Wanted;
		Line->SetContent(MakeLine(Hints));
	}
	if (Viewport.Get() != &InViewport)
	{
		Remove();
		Viewport = &InViewport;
		InViewport.AddViewportWidgetContent(SharedThis(this), AcUiZBands::GamepadHints);
	}
}

void SAcGamepadHintBar::Remove()
{
	if (UGameViewportClient* From = Viewport.Get())
	{
		From->RemoveViewportWidgetContent(SharedThis(this));
	}
	Viewport.Reset();
}
