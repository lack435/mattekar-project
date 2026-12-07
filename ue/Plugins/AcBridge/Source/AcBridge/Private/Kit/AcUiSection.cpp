#include "Kit/AcUiSection.h"

#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Components/ButtonSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/PanelSlot.h"
#include "Components/TextBlock.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

namespace AcUiSectionDetail
{
	/** The engine's own tree arrow (the one its Slate styles draw), tinted, at Size. */
	FSlateBrush MakeChevron(bool bExpanded, float Size, const FLinearColor& Tint)
	{
		return FSlateImageBrush(FPaths::EngineContentDir() / (bExpanded
			? TEXT("Slate/Common/TreeArrow_Expanded.png") : TEXT("Slate/Common/TreeArrow_Collapsed.png")),
			FVector2D(Size, Size), FSlateColor(Tint));
	}
}

UAcUiSection::UAcUiSection(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// The header and the content take their own clicks; the section passes the rest through.
	SetVisibilityInternal(ESlateVisibility::SelfHitTestInvisible);
}

void UAcUiSection::SetTitle(const FText& InTitle)
{
	Title = InTitle;
	ApplyContent();
}

void UAcUiSection::SetCount(int32 InCount)
{
	Count = InCount < 0 ? -1 : InCount;
	ApplyContent();
}

void UAcUiSection::SetExpanded(bool bInExpanded)
{
	bExpanded = bInExpanded;
	ApplyContent();
	ApplyTheme();
}

void UAcUiSection::Toggle()
{
	SetExpanded(!bExpanded);
	// A copy: a handler may change the section's payload, or rebuild the window that holds it.
	const FAcUiPayload Changed = Payload;
	const bool bNowExpanded = bExpanded;
	OnExpansionChanged.Broadcast(this, bNowExpanded, Changed);
	ExpansionChanged.Broadcast(*this, bNowExpanded, Changed);
}

void UAcUiSection::SetPayload(const FAcUiPayload& InPayload)
{
	Payload = InPayload;
}

bool UAcUiSection::IsContentShown() const
{
	const UPanelSlot* ContentSlot = GetContentSlot();
	return bExpanded && ContentSlot != nullptr && ContentSlot->Content != nullptr;
}

void UAcUiSection::ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const
{
	if (HeaderButton != nullptr)
	{
		Visitor(*HeaderButton);
	}
}

void UAcUiSection::EnsureHeader()
{
	if (HeaderButton != nullptr || IsTemplate())
	{
		return;
	}
	// Tooling finds it as <Section>/Header (IAcUiKitChrome). A quiet control: no plate at rest.
	HeaderButton = NewObject<UAcUiButton>(this, TEXT("Header"), RF_Transient);
	HeaderButton->SetRole(EAcUiButtonRole::Ghost);
	HeaderButton->OnPayloadClicked().AddUObject(this, &UAcUiSection::HandleHeaderClicked);
	HeaderRow = NewObject<UHorizontalBox>(this, TEXT("HeaderRow"), RF_Transient);
	HeaderRow->SetVisibility(ESlateVisibility::HitTestInvisible);
	Chevron = NewObject<UImage>(this, TEXT("Chevron"), RF_Transient);
	TitleText = NewObject<UTextBlock>(this, TEXT("Title"), RF_Transient);
	CountText = NewObject<UTextBlock>(this, TEXT("Count"), RF_Transient);
	if (UHorizontalBoxSlot* ChevronSlot = HeaderRow->AddChildToHorizontalBox(Chevron))
	{
		ChevronSlot->SetVerticalAlignment(VAlign_Center);
		ChevronSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitMetrics::SectionGlyphGap, 0.0f));
	}
	if (UHorizontalBoxSlot* TitleSlot = HeaderRow->AddChildToHorizontalBox(TitleText))
	{
		TitleSlot->SetVerticalAlignment(VAlign_Center);
	}
	if (UHorizontalBoxSlot* CountSlot = HeaderRow->AddChildToHorizontalBox(CountText))
	{
		CountSlot->SetVerticalAlignment(VAlign_Center);
		CountSlot->SetPadding(FMargin(AcUiKitMetrics::SectionCountGap, 0.0f, 0.0f, 0.0f));
	}
	if (UButtonSlot* RowSlot = Cast<UButtonSlot>(HeaderButton->SetContent(HeaderRow)))
	{
		// The header spans the section, its words at the left edge.
		RowSlot->SetHorizontalAlignment(HAlign_Fill);
		RowSlot->SetVerticalAlignment(VAlign_Center);
	}
}

TSharedRef<SWidget> UAcUiSection::RebuildWidget()
{
	EnsureHeader();
	const UPanelSlot* ContentSlot = GetContentSlot();
	TSharedRef<SVerticalBox> Root = SNew(SVerticalBox);
	if (HeaderButton != nullptr)
	{
		Root->AddSlot()
			.AutoHeight()
			[
				HeaderButton->TakeWidget()
			];
		// The heading's rule, across the section (#2532): it ends the header, collapsed or not.
		Root->AddSlot()
			.AutoHeight()
			.Padding(FMargin(0.0f, AcUiKitMetrics::SectionRuleGap, 0.0f, 0.0f))
			[
				SNew(SBox)
				.HeightOverride(AcUiKitMetrics::SectionRuleThickness)
				.Visibility(EVisibility::HitTestInvisible)
				[
					SAssignNew(Rule, SImage)
					.Image(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
				]
			];
	}
	Root->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.0f, AcUiKitMetrics::SectionContentGap, 0.0f, 0.0f))
		[
			SAssignNew(ContentBox, SBox)
			[
				ContentSlot != nullptr && ContentSlot->Content != nullptr
					? ContentSlot->Content->TakeWidget() : SNullWidget::NullWidget
			]
		];
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the header (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyContent();
	ApplyTheme();
	return Root;
}

void UAcUiSection::ApplyContent()
{
	if (ContentBox.IsValid())
	{
		// Collapsed: the content keeps its widgets but takes no room and no clicks.
		ContentBox->SetVisibility(bExpanded ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed);
	}
	if (HeaderButton == nullptr)
	{
		return;
	}
	TitleText->SetText(Title);
	CountText->SetText(Count >= 0 ? FText::AsNumber(Count) : FText::GetEmpty());
	CountText->SetVisibility(Count >= 0 ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	FText Label;
	if (Count >= 0)
	{
		Label = FText::Format(bExpanded
			? LOCTEXT("SectionExpandedCount", "{0} ({1}), expanded")
			: LOCTEXT("SectionCollapsedCount", "{0} ({1}), collapsed"), Title, FText::AsNumber(Count));
	}
	else
	{
		Label = FText::Format(bExpanded
			? LOCTEXT("SectionExpanded", "{0}, expanded")
			: LOCTEXT("SectionCollapsed", "{0}, collapsed"), Title);
	}
	// A screen reader hears it, and the tooltip shows it (UAcUiButton::SetAccessibleLabel).
	HeaderButton->SetAccessibleLabel(Label);
}

void UAcUiSection::ApplyTheme()
{
	if (HeaderButton == nullptr)
	{
		return;
	}
	const AcUiKitStyle::FSectionPaint Paint = AcUiKitStyle::ResolveSection(AcUiPresentation::IsHighContrast());
	Chevron->SetBrush(AcUiSectionDetail::MakeChevron(bExpanded,
		AcUiKitMetrics::SectionGlyphSize * AcUiPresentation::GetTextScale(), Paint.Glyph));
	TitleText->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Hud));
	TitleText->SetColorAndOpacity(FSlateColor(Paint.Title));
	CountText->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud));
	CountText->SetColorAndOpacity(FSlateColor(Paint.Count));
	if (Rule.IsValid())
	{
		Rule->SetColorAndOpacity(FSlateColor(Paint.Rule));
	}
}

void UAcUiSection::HandleHeaderClicked(UAcUiButton& Button, const FAcUiPayload& ButtonPayload)
{
	(void)Button;
	(void)ButtonPayload;
	Toggle();
}

void UAcUiSection::OnSlotAdded(UPanelSlot* InSlot)
{
	if (ContentBox.IsValid() && InSlot != nullptr && InSlot->Content != nullptr)
	{
		ContentBox->SetContent(InSlot->Content->TakeWidget());
	}
}

void UAcUiSection::OnSlotRemoved(UPanelSlot* InSlot)
{
	(void)InSlot;
	if (ContentBox.IsValid())
	{
		ContentBox->SetContent(SNullWidget::NullWidget);
	}
}

void UAcUiSection::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the title, count or state reaches a built section here.
	ApplyContent();
	ApplyTheme();
}

void UAcUiSection::ReleaseSlateResources(bool bReleaseChildren)
{
	if (GetCachedWidget().IsValid())
	{
		// Our Slate tree outlives this release: a window that rebuilds its content from inside the
		// header's own click (the Character sheet) takes the section out of its panel (UMG releases it)
		// while the click's widget path still holds the tree, then adds it back, and TakeWidget reuses
		// that tree without rebuilding it. Dropping the handles into it here (the content box, the
		// content's own panel) would leave the reused section unable to show its content again, so
		// keep them; the tree is released when it is really gone.
		return;
	}
	Super::ReleaseSlateResources(bReleaseChildren);
	if (HeaderButton != nullptr)
	{
		HeaderButton->ReleaseSlateResources(bReleaseChildren);
	}
	ContentBox.Reset();
	Rule.Reset();
}

#if WITH_EDITOR
const FText UAcUiSection::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
