#include "Kit/AcUiPage.h"

#include "AcUiClassicArt.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

UAcUiPage::UAcUiPage(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// What the page holds takes its own clicks; the ground passes the pointer to the window.
	SetVisibilityInternal(ESlateVisibility::SelfHitTestInvisible);
	SetPadding(FMargin(AcUiKitMetrics::PagePaddingX, AcUiKitMetrics::PagePaddingY));
}

UTextBlock* UAcUiPage::MakeText(UWidgetTree& Tree, FName Name, const FText& Text, AcTextStyle::EAcTextRole Role,
	bool bMuted, bool bWrap, AcTextStyle::EAcTextSurface Surface)
{
	UTextBlock* Block = Tree.ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), Name);
	Block->SetText(Text);
	Block->SetAutoWrapText(bWrap);
	Block->SetVisibility(ESlateVisibility::HitTestInvisible);
	const bool bProse = Role == AcTextStyle::EAcTextRole::Lore;
	if (bProse)
	{
		Block->SetLineHeightPercentage(ProseLineHeightPercentage);
	}
	// The font follows Text Scale, and the colour its role: neither goes through the legacy text
	// registry, which repaints a block by matching the colour it was painted in.
	const bool bHudProse = bProse && Surface == AcTextStyle::EAcTextSurface::Hud;
	AcTextStyle::RegisterControlFont(Block, Role, Surface, bHudProse ? AcUiKitMetrics::PageProseSize : 0);
	AcTextStyle::RegisterTextColor(Block, bMuted ? AcTextStyle::EAcPaletteRole::DocumentInkMuted
		: AcTextStyle::EAcPaletteRole::DocumentInk);
	return Block;
}

UWidget* UAcUiPage::MakeRule(UWidgetTree& Tree, FName Name)
{
	UBorder* Rule = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), Name);
	Rule->SetVisibility(ESlateVisibility::HitTestInvisible);
	Rule->SetPadding(FMargin(0.0f));
	AcTextStyle::RegisterBrushColor(Rule, AcTextStyle::EAcPaletteRole::DocumentRule);
	USizeBox* Height = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(),
		FName(*(Name.ToString() + TEXT("Height"))));
	Height->SetHeightOverride(AcUiKitMetrics::PageRuleHeight);
	Rule->SetContent(Height);
	return Rule;
}

TSharedRef<SWidget> UAcUiPage::RebuildWidget()
{
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the page (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyTheme();
	return Built;
}

void UAcUiPage::SynchronizeProperties()
{
	// The engine hands the Slate border the brush here; the theme's paint goes in first.
	ApplyTheme();
	Super::SynchronizeProperties();
}

void UAcUiPage::ApplyTheme()
{
	// The brush carries the colours; nothing tints it again. Classic writes on its parchment (#7687).
	const FSlateBrush* Parchment = AcUiClassicArt::FindParchment();
	SetBrush(Parchment ? *Parchment
		: AcUiKitStyle::MakePagePlate(AcUiKitStyle::ResolvePage(AcUiPresentation::IsHighContrast())));
	SetBrushColor(FLinearColor::White);
}

#if WITH_EDITOR
const FText UAcUiPage::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
