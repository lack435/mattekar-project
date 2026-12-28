#include "AcCharacterScreenLoading.h"

#include "AcCharacterScreenStyle.h"
#include "AcTextStyle.h"
#include "Kit/AcUiLabelFit.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/SizeBoxSlot.h"
#include "Components/TextBlock.h"

void UAcCharacterScreenLoading::Build(UWidgetTree& Tree, UOverlay& Frame, const TCHAR* Stem)
{
	const FString Name(Stem);
	Text = AcTextStyle::MakeText(&Tree, FName(Name + TEXT("Loading")), FText(), AcTextStyle::EAcTextRole::Identity,
		AcCharacterScreenStyle::LoadingSize);
	Text->SetJustification(ETextJustify::Center);
	AcTextStyle::RegisterTextColor(Text, AcTextStyle::EAcPaletteRole::Text);
	AcCharacterScreenStyle::ShadeOverScene(*Text);
	// A long name of a place takes the room there is on one line, smaller.
	UAcUiLabelFit* TextFit = Tree.ConstructWidget<UAcUiLabelFit>(UAcUiLabelFit::StaticClass(),
		FName(Name + TEXT("LoadingFit")));
	TextFit->SetContent(Text);
	// The words' own shadow is all: a pool of shade behind them cuts a hole into the lit stage floor.
	Box = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Name + TEXT("LoadingBox")));
	CastChecked<USizeBoxSlot>(Box->SetContent(TextFit))->SetHorizontalAlignment(HAlign_Center);
	Box->SetVisibility(ESlateVisibility::Collapsed);
	UOverlaySlot* BoxSlot = Frame.AddChildToOverlay(Box);
	BoxSlot->SetHorizontalAlignment(HAlign_Left);
	BoxSlot->SetVerticalAlignment(VAlign_Bottom);
}

void UAcCharacterScreenLoading::Say(const FText& Words)
{
	bOnTheWay = !Words.IsEmpty();
	if (bOnTheWay)
	{
		Text->SetText(Words);
	}
}

void UAcCharacterScreenLoading::Fit(float InLeft, float Width)
{
	Left = InLeft;
	Box->SetWidthOverride(Width);
}

void UAcCharacterScreenLoading::Tick(float DeltaSeconds, float Bottom, bool bStill)
{
	/** From the pick: a place that builds in a few tenths of a second stands by then. */
	static constexpr float QuietSeconds = 0.7f;
	static constexpr float ArriveSeconds = 0.25f;
	/** With the place's own rise out of the dark. */
	static constexpr float LeaveSeconds = 0.3f;
	WaitedSeconds = bOnTheWay ? WaitedSeconds + DeltaSeconds : 0.0f;
	const bool bSays = bOnTheWay && (Share > 0.0f || WaitedSeconds >= QuietSeconds);
	Share = FMath::FInterpConstantTo(Share, bSays ? 1.0f : 0.0f, DeltaSeconds, 1.0f / (bSays ? ArriveSeconds : LeaveSeconds));
	const ESlateVisibility Wanted = Share > 0.0f ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
	if (Box->GetVisibility() != Wanted)
	{
		Box->SetVisibility(Wanted);
	}
	if (Share <= 0.0f)
	{
		return;
	}
	const FMargin Padding(Left, 0.0f, 0.0f, Bottom + AcCharacterScreenStyle::GroupGap);
	UOverlaySlot* BoxSlot = CastChecked<UOverlaySlot>(Box->Slot);
	if (BoxSlot->GetPadding() != Padding)
	{
		BoxSlot->SetPadding(Padding);
	}
	Box->SetRenderOpacity(FMath::SmoothStep(0.0f, 1.0f, Share));
	if (bOnTheWay)
	{
		Text->SetRenderOpacity(bStill ? 1.0f : 0.92f + 0.08f * FMath::Cos((WaitedSeconds - QuietSeconds) * 4.0f));
	}
}
