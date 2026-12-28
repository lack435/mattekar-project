#include "AcProjectLinks.h"

#include "AcCharacterScreenStyle.h"
#include "AcLobbyStore.h"
#include "AcPreWorldScreenInternal.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "Kit/AcUiButton.h"

#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/TextBlock.h"
#include "HAL/PlatformProcess.h"

#define LOCTEXT_NAMESPACE "MattekarProjectLinks"

static const TCHAR* const ProjectWebsiteUrl = TEXT("https://mattekar.ac");
static const TCHAR* const ProjectDiscordUrl = TEXT("https://discord.gg/SmaZvU62Pd");

#if WITH_DEV_AUTOMATION_TESTS
static TFunction<void(const FString&)> GAcWebLinkOpener;

void AcWebLink::SetOpenerForTests(TFunction<void(const FString&)> Opener)
{
	GAcWebLinkOpener = MoveTemp(Opener);
}
#endif

void AcWebLink::Open(const FString& Url)
{
	if (!AcLobbyStore::IsOfferableLink(Url))
	{
		return;
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (GAcWebLinkOpener)
	{
		GAcWebLinkOpener(Url);
		return;
	}
#endif
	FPlatformProcess::LaunchURL(*Url, nullptr, nullptr);
}

void UAcProjectLinks::Build(UWidgetTree& Tree, UOverlay& Layer, const FString& Prefix)
{
	using namespace AcCharacterScreenStyle;
	UHorizontalBox* Line = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Prefix + TEXT("ProjectLinks")));
	Line->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Row = Line;
	// Whose they are: on the server list the chosen server's own links are not far off.
	UTextBlock* Whose = AcTextStyle::MakeText(&Tree, FName(Prefix + TEXT("ProjectLinksName")),
		FText::AsCultureInvariant(TEXT("Mattekar")), AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell, CaptionSize);
	AcTextStyle::RegisterTextColor(Whose, AcTextStyle::EAcPaletteRole::TextMuted);
	Whose->SetVisibility(ESlateVisibility::HitTestInvisible);
	ShadeOverScene(*Whose);
	UHorizontalBoxSlot* WhoseSlot = Line->AddChildToHorizontalBox(Whose);
	WhoseSlot->SetVerticalAlignment(VAlign_Center);
	WhoseSlot->SetPadding(FMargin(0.0f, 0.0f, RowGap, 0.0f));
	const auto Add = [&](const TCHAR* Name, const FText& Label, const FText& Tooltip)
	{
		UAcUiButton* Button = AcPreWorldScreenPrivate::MakeShellButton(Tree, FName(Prefix + Name), Label, EAcUiButtonRole::Ghost);
		Button->SetQuietLabel(true);
		Button->SetLabelSize(CaptionSize);
		Button->OnPayloadClicked().AddUObject(this, &UAcProjectLinks::HandleClicked);
		UAcTooltipWidget::Apply(Button, Tooltip);
		Line->AddChildToHorizontalBox(Button)->SetVerticalAlignment(VAlign_Center);
		return Button;
	};
	Website = Add(TEXT("ProjectWebsite"), LOCTEXT("Website", "Website"),
		LOCTEXT("WebsiteTooltip", "Open Mattekar's website in your browser."));
	Discord = Add(TEXT("ProjectDiscord"), LOCTEXT("Discord", "Discord"),
		LOCTEXT("DiscordTooltip", "Open the invite to Mattekar's Discord in your browser."));
	UOverlaySlot* Slot = Layer.AddChildToOverlay(Line);
	Slot->SetHorizontalAlignment(HAlign_Right);
	Slot->SetVerticalAlignment(VAlign_Bottom);
}

/** The row's foot: the view's margin, as the quiet actions across from it, or higher over a large stamp. */
static float FindProjectLinksFoot(float Edge, const UWidget& Stamp)
{
	/** What the buttons' own padding leaves under their words. */
	static constexpr float Under = 4.0f;
	return FMath::Max(Edge, AcCharacterScreenStyle::StampFootFor(Edge) + static_cast<float>(Stamp.GetDesiredSize().Y) - Under);
}

void UAcProjectLinks::Place(float Edge, const UWidget& Stamp)
{
	CastChecked<UOverlaySlot>(Row->Slot)->SetPadding(FMargin(0.0f, 0.0f, Edge, FindProjectLinksFoot(Edge, Stamp)));
}

float UAcProjectLinks::FindClearance(float Edge, const UWidget& Stamp) const
{
	return FindProjectLinksFoot(Edge, Stamp) + static_cast<float>(Row->GetDesiredSize().Y) + AcCharacterScreenStyle::GroupGap;
}

void UAcProjectLinks::HandleClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	AcWebLink::Open(&Button == Website ? ProjectWebsiteUrl : ProjectDiscordUrl);
}

#undef LOCTEXT_NAMESPACE
