#include "Kit/AcUiStateBlock.h"

#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

UAcUiStateBlock::UAcUiStateBlock(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Words, and an action button that takes its own clicks: the block itself passes the
	// pointer through to the window.
	SetVisibilityInternal(ESlateVisibility::SelfHitTestInvisible);
}

void UAcUiStateBlock::SetState(EAcUiStateKind InKind, const FText& InTitle, const FText& InDetail)
{
	Kind = InKind;
	Title = InTitle;
	Detail = InDetail;
	ApplyContent();
	ApplyTheme();
}

void UAcUiStateBlock::SetAction(const FText& InLabel, const FAcUiPayload& InPayload)
{
	ActionLabel = InLabel;
	ActionPayload = InPayload;
	if (!ActionLabel.IsEmpty())
	{
		EnsureActionButton();
	}
	ApplyContent();
}

void UAcUiStateBlock::SetSurface(EAcUiSurface InSurface)
{
	Surface = InSurface;
	ApplyTheme();
}

void UAcUiStateBlock::ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const
{
	if (ActionButton != nullptr)
	{
		Visitor(*ActionButton);
	}
}

void UAcUiStateBlock::ForEachWrappingText(TFunctionRef<void(STextBlock&)> Visitor) const
{
	for (const TSharedPtr<STextBlock>& Line : {TitleBlock, DetailBlock})
	{
		if (Line.IsValid())
		{
			Visitor(*Line);
		}
	}
}

void UAcUiStateBlock::EnsureActionButton()
{
	if (ActionButton != nullptr || IsTemplate())
	{
		return;
	}
	// Tooling finds it as <Block>/Action (IAcUiKitChrome).
	ActionButton = NewObject<UAcUiButton>(this, TEXT("Action"), RF_Transient);
	ActionButton->SetRole(EAcUiButtonRole::Secondary);
	ActionButton->OnPayloadClicked().AddUObject(this, &UAcUiStateBlock::HandleActionClicked);
	if (ActionBox.IsValid())
	{
		ActionBox->SetContent(ActionButton->TakeWidget());
	}
}

TSharedRef<SWidget> UAcUiStateBlock::RebuildWidget()
{
	// The lines fill the block's width and centre their words: wrapped text in a centred slot
	// would size itself from its own last width and wrap into a narrow column.
	MyRoot = SNew(SBox)
		.Padding(FMargin(AcUiKitMetrics::StateBlockPaddingX, AcUiKitMetrics::StateBlockPaddingY))
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Top)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			[
				SAssignNew(RuleWidget, SBox)
				.WidthOverride(AcUiKitMetrics::StateBlockRuleWidth)
				.HeightOverride(AcUiKitMetrics::StateBlockRuleHeight)
				[
					SNew(SImage).Image(&RuleBrush)
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			.Padding(FMargin(0.0f, AcUiKitMetrics::StateBlockLineGap, 0.0f, 0.0f))
			[
				SAssignNew(TitleBlock, STextBlock)
				.AutoWrapText(true)
				.Justification(ETextJustify::Center)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			.Padding(FMargin(0.0f, AcUiKitMetrics::StateBlockLineGap, 0.0f, 0.0f))
			[
				SAssignNew(DetailBlock, STextBlock)
				.AutoWrapText(true)
				.Justification(ETextJustify::Center)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			.Padding(FMargin(0.0f, AcUiKitMetrics::StateBlockActionGap, 0.0f, 0.0f))
			[
				SAssignNew(ActionBox, SBox)
			]
		];
	if (!ActionLabel.IsEmpty())
	{
		EnsureActionButton();
	}
	if (ActionButton != nullptr)
	{
		ActionBox->SetContent(ActionButton->TakeWidget());
	}
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the block (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyContent();
	ApplyTheme();
	return MyRoot.ToSharedRef();
}

void UAcUiStateBlock::ApplyContent()
{
	if (TitleBlock.IsValid())
	{
		TitleBlock->SetText(Title);
		TitleBlock->SetVisibility(Title.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible);
	}
	if (DetailBlock.IsValid())
	{
		DetailBlock->SetText(Detail);
		DetailBlock->SetVisibility(Detail.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible);
	}
	if (ActionButton != nullptr)
	{
		ActionButton->SetLabel(ActionLabel);
		ActionButton->SetPayload(ActionPayload);
		ActionButton->SetVisibility(ActionLabel.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	}
	if (ActionBox.IsValid())
	{
		ActionBox->SetVisibility(ActionLabel.IsEmpty() ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible);
	}
}

void UAcUiStateBlock::ApplyTheme()
{
	const AcUiKitStyle::FStateBlockPaint Paint = AcUiKitStyle::ResolveStateBlock(Kind, AcUiPresentation::IsHighContrast(),
		Surface);
	// A square-cornered procedural box: a solid rule with no texture behind it.
	RuleBrush = FSlateBrush();
	RuleBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
	RuleBrush.TintColor = FSlateColor(Paint.Rule);
	RuleBrush.OutlineSettings.CornerRadii = FVector4(0.0f, 0.0f, 0.0f, 0.0f);
	RuleBrush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	if (RuleWidget.IsValid())
	{
		RuleWidget->Invalidate(EInvalidateWidgetReason::Paint);
	}
	if (TitleBlock.IsValid())
	{
		TitleBlock->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Hud));
		TitleBlock->SetColorAndOpacity(FSlateColor(Paint.Title));
	}
	if (DetailBlock.IsValid())
	{
		DetailBlock->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud));
		DetailBlock->SetColorAndOpacity(FSlateColor(Paint.Detail));
	}
}

void UAcUiStateBlock::HandleActionClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	// A copy: a handler may change the block's state and action.
	const FAcUiPayload Clicked = Payload;
	OnActionClicked.Broadcast(this, Clicked);
	ActionClicked.Broadcast(*this, Clicked);
}

void UAcUiStateBlock::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the words, kind or action reaches a built block here.
	if (!ActionLabel.IsEmpty())
	{
		EnsureActionButton();
	}
	ApplyContent();
	ApplyTheme();
}

void UAcUiStateBlock::ReleaseSlateResources(bool bReleaseChildren)
{
	if (GetCachedWidget().IsValid())
	{
		// Our Slate tree outlives this release (a window rebuilding its content from inside a click
		// took us out of our panel while the click's widget path holds the tree, and TakeWidget will
		// reuse it): keep the handles into it, as UAcUiSection does.
		return;
	}
	Super::ReleaseSlateResources(bReleaseChildren);
	if (ActionButton != nullptr)
	{
		ActionButton->ReleaseSlateResources(bReleaseChildren);
	}
	MyRoot.Reset();
	TitleBlock.Reset();
	DetailBlock.Reset();
	ActionBox.Reset();
	RuleWidget.Reset();
}

#if WITH_EDITOR
const FText UAcUiStateBlock::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
