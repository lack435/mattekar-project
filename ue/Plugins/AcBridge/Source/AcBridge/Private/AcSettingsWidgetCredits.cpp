#include "AcSettingsWidget.h"

#include "AcCredits.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcTextStyle.h"
#include "Kit/AcUiTextWrap.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

using AcTextStyle::EAcTextRole;
using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;

/**
 * The Credits page (#1809). A game that ships NVIDIA's RTX SDK credits it (RTX SDK EULA
 * 6.1(b)), and a product with credits carries Epic's two notice lines (the Unreal Engine
 * EULA). Both, and every other component Mattekar ships, come from the manifest the player
 * bundle's THIRD-PARTY-NOTICES.md is written from (AcCredits).
 */
void UAcSettingsWidget::BuildCreditsPage(UVerticalBox* Main)
{
	CreditsPanel = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("CreditsPanel"));
	if (UVerticalBoxSlot* PanelSlot = Main->AddChildToVerticalBox(CreditsPanel))
	{
		PanelSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	UTextBlock* Title = AcTextStyle::MakeText(
		WidgetTree, TEXT("CreditsTitle"),
		NSLOCTEXT("MattekarSettings", "CreditsTitle", "CREDITS"),
		EAcTextRole::Title, AcTextStyle::EAcTextSurface::Settings);
	Title->SetJustification(ETextJustify::Center);
	AddVertical(CreditsPanel, Title, FMargin(0.0f, 0.0f, 0.0f, 8.0f));

	CreditsScroll = WidgetTree->ConstructWidget<UScrollBox>(
		UScrollBox::StaticClass(), TEXT("CreditsScroll"));
	if (UVerticalBoxSlot* ScrollSlot = CreditsPanel->AddChildToVerticalBox(CreditsScroll))
	{
		ScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	CreditsRows = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("CreditsRows"));
	CreditsScroll->AddChild(CreditsRows);

	UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("CreditsActions"));
	AddVertical(CreditsPanel, Actions, FMargin(0.0f, 8.0f, 0.0f, 0.0f));
	CreditsBackButton = MakeActionButton(TEXT("CreditsBack"),
		NSLOCTEXT("MattekarSettings", "CreditsBack", "Back"), true);
	if (UHorizontalBoxSlot* BackSlot = Actions->AddChildToHorizontalBox(CreditsBackButton))
	{
		BackSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		BackSlot->SetPadding(FMargin(4.0f));
	}
	CreditsBackButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::ShowSystemRoot);
	CreditsPanel->SetVisibility(ESlateVisibility::Collapsed);
}

void UAcSettingsWidget::PopulateCredits()
{
	if (CreditsRows == nullptr || CreditsRows->GetChildrenCount() > 0)
	{
		return;
	}
	int32 SectionIndex = 0;
	auto AddSection = [this, &SectionIndex](const FText& Heading, const TArray<FText>& Lines)
	{
		UTextBlock* HeadingText = AcTextStyle::MakeText(
			WidgetTree, *FString::Printf(TEXT("CreditsHeading%d"), SectionIndex), Heading,
			EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Settings);
		HeadingText->SetAutoWrapText(true);
		AddVertical(CreditsRows, HeadingText,
			FMargin(0.0f, SectionIndex == 0 ? 0.0f : 14.0f, 0.0f, 4.0f));
		for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
		{
			UTextBlock* Line = MakeBody(WidgetTree,
				*FString::Printf(TEXT("CreditsLine%d_%d"), SectionIndex, LineIndex), Lines[LineIndex]);
			Line->SetAutoWrapText(true);
			AddVertical(CreditsRows, Line, FMargin(0.0f, 2.0f));
		}
		++SectionIndex;
	};

	AddSection(NSLOCTEXT("MattekarSettings", "CreditsMattekar", "Project Mattekar"), {
		NSLOCTEXT("MattekarSettings", "CreditsMattekarAbout",
			"A free, non-commercial fan project for Asheron's Call."),
		NSLOCTEXT("MattekarSettings", "CreditsMattekarLicence",
			"Mattekar's own code, including datpipe, which reads your game files, is under the MIT "
			"License."),
		NSLOCTEXT("MattekarSettings", "CreditsThanksAce",
			"With thanks to the ACEmulator (ACE) project and its contributors. Their server emulator "
			"keeps Asheron's Call alive, and without it Mattekar would not be possible."),
		NSLOCTEXT("MattekarSettings", "CreditsThanksGdle",
			"Thanks also to the GDLE project, another community server that keeps the game running."),
		NSLOCTEXT("MattekarSettings", "CreditsAsheronsCall",
			"Asheron's Call and related marks belong to their owners. Mattekar is not affiliated with "
			"or endorsed by them."),
	});
	const TArray<FAcCreditsSection> Sections = AcCredits::Load();
	for (const FAcCreditsSection& Section : Sections)
	{
		TArray<FText> Lines;
		for (const FString& Line : Section.Lines)
		{
			Lines.Add(FText::FromString(Line));
		}
		AddSection(FText::FromString(Section.Heading), Lines);
	}
	AddSection(NSLOCTEXT("MattekarSettings", "CreditsLicences", "Licences"), {
		Sections.IsEmpty()
			? NSLOCTEXT("MattekarSettings", "CreditsUnavailable",
				"The list of software Mattekar is built with could not be read.")
			: NSLOCTEXT("MattekarSettings", "CreditsNotices",
				"Every licence and notice, the libraries inside Unreal Engine included, is in "
				"Mattekar's install folder: THIRD-PARTY-NOTICES.md and the licenses folder."),
	});
}

void UAcSettingsWidget::ApplyCreditsWrapWidth()
{
	if (!CreditsRows || !CreditsScroll || !FrameSize || !FramePanel || !FrameSize->IsWidthOverride())
	{
		return;
	}
	// The list keeps its bar's room whether or not it scrolls, so the rows' width never waits on their height.
	const float BarRoom = AcUiTextWrap::ReserveScrollBarRoom(*CreditsScroll);
	const FMargin FramePadding = FramePanel->GetPadding();
	const FMargin Scrolled = CreditsScroll->GetWidgetStyle().VerticalScrolledContentPadding;
	const float Width = FrameSize->GetWidthOverride() - FramePadding.Left - FramePadding.Right - Scrolled.Left -
		Scrolled.Right - BarRoom;
	if (Width > 1.0f)
	{
		AcUiTextWrap::SetKnownWrapWidthUnder(*CreditsRows, Width);
	}
}

void UAcSettingsWidget::ShowCredits()
{
	Shell.bShowingSettings = false;
	Shell.bDirectSettingsEntry = false;
	Shell.bShowingCredits = true;
	PopulateCredits();
	if (RootPanel) { RootPanel->SetVisibility(ESlateVisibility::Collapsed); }
	if (SettingsPanel) { SettingsPanel->SetVisibility(ESlateVisibility::Collapsed); }
	if (CreditsPanel) { CreditsPanel->SetVisibility(ESlateVisibility::Visible); }
	if (CreditsScroll) { CreditsScroll->ScrollToStart(); }
	ApplyFrameSizeForMode();
	ResetStatusPresentation();
	if (CreditsBackButton) { CreditsBackButton->SetKeyboardFocus(); }
	AnnounceAccessibility(NSLOCTEXT("MattekarSettings", "CreditsAnnouncement", "Credits"));
}

void UAcSettingsWidget::HandleOpenCredits() { ShowCredits(); }
