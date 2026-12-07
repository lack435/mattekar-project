#include "AcSocialRequestWidget.h"

#include "AcCore/AcUiDialog.h"
#include "AcRetailDialogSurface.h"
#include "AcSocialDomain.h"
#include "AcSocialWidgetParts.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Misc/Char.h"

#define LOCTEXT_NAMESPACE "MattekarSocial"

/** The plate's width: room for a long name on two lines, never wider than the centre-screen lines. */
static constexpr float GAcInvitePlateMinWidth = 320.0f;
static constexpr float GAcInvitePlateMaxWidth = 440.0f;

UAcSocialRequestWidget::UAcSocialRequestWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("FellowshipInvite");
	SetIsFocusable(false);
}

void UAcSocialRequestWidget::SetKind(EAcSocialRequestKind InKind)
{
	Kind = InKind;
	HudPanelId = Kind == EAcSocialRequestKind::Allegiance ? FName(TEXT("AllegianceRequest")) : FName(TEXT("FellowshipInvite"));
}

FString UAcSocialRequestWidget::NamePrefix() const
{
	return HudPanelId.ToString();
}

TSharedRef<SWidget> UAcSocialRequestWidget::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		using namespace AcSocialWidgetParts;
		const FString Prefix = NamePrefix();
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		// Top centre, under the game's centre-screen lines; only the plate takes the pointer.
		Plate = AcTextStyle::MakePanel(WidgetTree, *(Prefix + TEXT("Plate")), AcTextStyle::Panel(), FMargin(14.0f, 10.0f));
		Plate->SetVisibility(ESlateVisibility::Visible);
		if (UCanvasPanelSlot* PlateSlot = Canvas->AddChildToCanvas(Plate))
		{
			PlateSlot->SetAnchors(FAnchors(0.5f, 0.0f));
			PlateSlot->SetAlignment(FVector2D(0.5, 0.0));
			PlateSlot->SetPosition(FVector2D(0.0, TopOffset));
			PlateSlot->SetAutoSize(true);
		}
		SetHudReportFrame(Plate);

		USizeBox* Width = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), *(Prefix + TEXT("Width")));
		Width->SetMinDesiredWidth(GAcInvitePlateMinWidth);
		Width->SetMaxDesiredWidth(GAcInvitePlateMaxWidth);
		Width->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Plate->SetContent(Width);

		UVerticalBox* Stack = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), *(Prefix + TEXT("Stack")));
		Stack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Width->AddChild(Stack);

		InviteText = MakeText(WidgetTree, *(Prefix + TEXT("Text")), FText::GetEmpty());
		InviteText->SetJustification(ETextJustify::Center);
		InviteText->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UVerticalBoxSlot* TextSlot = Stack->AddChildToVerticalBox(InviteText))
		{
			TextSlot->SetHorizontalAlignment(HAlign_Fill);
			TextSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 6.0f));
		}

		UHorizontalBox* Buttons = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			*(Prefix + TEXT("Buttons")));
		Buttons->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Stack->AddChildToVerticalBox(Buttons);
		AcceptButton = MakeButton(WidgetTree, *(Prefix + TEXT("Accept")), LOCTEXT("Accept", "Accept"),
			EAcUiButtonRole::Primary);
		DeclineButton = MakeButton(WidgetTree, *(Prefix + TEXT("Decline")), LOCTEXT("Decline", "Decline"));
		AddButton(Buttons, AcceptButton);
		AddButton(Buttons, DeclineButton);
		AcceptButton->OnClicked.AddUniqueDynamic(this, &UAcSocialRequestWidget::HandleAccept);
		DeclineButton->OnClicked.AddUniqueDynamic(this, &UAcSocialRequestWidget::HandleDecline);
	}
	ApplyInviteText();
	SetVisibility(bShowing ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	return Super::RebuildWidget();
}

void UAcSocialRequestWidget::ShowInvite(bool bShow, const FString& PlayerName)
{
	Requester = bShow ? PlayerName : FString();
	ApplyInviteText();
	if (bShow != bShowing)
	{
		bShowing = bShow;
		SetVisibility(bShow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}
	SyncPointerBlocker();
}

void UAcSocialRequestWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SyncPointerBlocker();
}

void UAcSocialRequestWidget::NativeDestruct()
{
	if (Plate && bBlockerRegistered)
	{
		UnregisterHudPointerBlocker(Plate);
	}
	bBlockerRegistered = false;
	Super::NativeDestruct();
}

void UAcSocialRequestWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	SyncPointerBlocker();
}

void UAcSocialRequestWidget::SyncPointerBlocker()
{
	if (!Plate)
	{
		return;
	}
	// ShowHUD's hide and a collapsed prompt both drop it.
	const bool bShown = bShowing && IsEffectivelyShown();
	if (bShown != bBlockerRegistered)
	{
		if (bShown)
		{
			RegisterHudPointerBlocker(Plate);
		}
		else
		{
			UnregisterHudPointerBlocker(Plate);
		}
		bBlockerRegistered = bShown;
	}
}

bool UAcSocialRequestWidget::IsPointerBlockerRegisteredForTesting() const
{
	return Plate && IsHudPointerBlockerRegistered(Plate);
}

void UAcSocialRequestWidget::ApplyInviteText()
{
	if (InviteText && !Requester.IsEmpty() && Requester != ShownRequester)
	{
		InviteText->SetText(MakeInviteText());
		ShownRequester = Requester;
	}
}

FText UAcSocialRequestWidget::MakeInviteText() const
{
	return AcFormatSocialInviteText(Kind, Requester, Domain && Domain->UsesNativeSocial());
}

static bool IsSocialInviteName(const FString& Text)
{
	// A social confirmation can carry just the display name, including the server's
	// marker. A question has additional punctuation or exceeds the character-name field.
	const int32 Start = Text.StartsWith(TEXT("+")) || Text.StartsWith(TEXT("^")) ? 1 : 0;
	if (Text.Len() <= Start || Text.Len() - Start > 34 || !FChar::IsAlpha(Text[Start]))
	{
		return false;
	}
	for (int32 Index = Start + 1; Index < Text.Len(); ++Index)
	{
		const TCHAR Character = Text[Index];
		if (!FChar::IsAlpha(Character) && Character != TEXT(' ') &&
			Character != TEXT('-') && Character != TEXT('\''))
		{
			return false;
		}
	}
	return true;
}

FText AcFormatSocialInviteText(EAcSocialRequestKind Kind, const FString& Requester, bool bMayBeServerQuestion)
{
	if (bMayBeServerQuestion && !IsSocialInviteName(Requester))
	{
		return FText::FromString(Requester);
	}
	return FText::Format(Kind == EAcSocialRequestKind::Allegiance
		? LOCTEXT("AllegianceInvite", "{0} would like to swear allegiance to you. Do you accept?")
		: LOCTEXT("FellowshipInvite", "{0} has invited you to join their fellowship. Do you accept?"),
		FText::FromString(Requester));
}

void UAcSocialRequestWidget::SyncRetailDialog(UAcRetailUiDomain* Host, const IAcOriginalViewUiAppearance* Appearance,
	const FString& ServerPrompt)
{
	if (!RetailDialog && Host && bShowing)
	{
		RetailDialog = CreateWidget<UAcRetailDialogSurface>(this, UAcRetailDialogSurface::StaticClass());
		const TWeakObjectPtr<UAcSocialRequestWidget> Weak(this);
		RetailDialog->OnClicked = [Weak](uint32 Button)
		{
			if (UAcSocialRequestWidget* Widget = Weak.Get(); Widget && (Button == AcCore::UiDialogYes ||
				Button == AcCore::UiDialogNo))
			{
				Widget->Answer(Button == AcCore::UiDialogYes);
			}
		};
	}
	if (RetailDialog)
	{
		const FText Text = ServerPrompt.IsEmpty() ? MakeInviteText() : AcFormatSocialInviteText(Kind, ServerPrompt, true);
		RetailDialog->Sync(Host, Appearance, bShowing && !Requester.IsEmpty(), AcCore::UiConfirmationDialogRoot,
			Text.ToString());
	}
}

void UAcSocialRequestWidget::Answer(bool bAccept)
{
	if (!Domain)
	{
		return;
	}
	if (Kind == EAcSocialRequestKind::Allegiance)
	{
		Domain->AnswerAllegianceInvite(bAccept);
	}
	else
	{
		Domain->AnswerFellowshipInvite(bAccept);
	}
}

void UAcSocialRequestWidget::HandleAccept()
{
	Answer(true);
}

void UAcSocialRequestWidget::HandleDecline()
{
	Answer(false);
}

#undef LOCTEXT_NAMESPACE
