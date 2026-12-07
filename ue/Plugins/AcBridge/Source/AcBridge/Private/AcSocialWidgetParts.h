#pragma once

// The Social window's shared pieces (AcSocialWidget.cpp, AcSocialWidgetPages.cpp,
// AcSocialWidgetRosters.cpp).

#include "CoreMinimal.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiTextField.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"

namespace AcSocialWidgetParts
{
	/** Each list's columns. */
	enum EFellowColumn : int32 { FellowNameColumn, FellowLevelColumn, FellowShareColumn, FellowColumnCount };
	enum EVassalColumn : int32 { VassalNameColumn, VassalXpColumn, VassalColumnCount };
	enum EFriendColumn : int32 { FriendNameColumn, FriendStatusColumn, FriendColumnCount };
	enum ESquelchColumn : int32 { SquelchNameColumn, SquelchKindColumn, SquelchColumnCount };

	/** What a row's payload says it stands for (its Id is the member's object id; a squelch's Text is its name). */
	inline const FName FellowKey(TEXT("Fellow"));
	inline const FName VassalKey(TEXT("Vassal"));
	inline const FName FriendKey(TEXT("Friend"));
	inline const FName SquelchKey(TEXT("Squelch"));
	/** The monarch's and the patron's rows: a click selects them in the world. */
	inline const FName AllegianceKey(TEXT("Allegiance"));

	/** What a question's payload says it asks (its Id and Text are the member it is about). */
	inline const FName SwearKey(TEXT("Swear"));
	inline const FName BreakKey(TEXT("Break"));
	inline const FName KickKey(TEXT("Kick"));
	inline const FName QuitKey(TEXT("Quit"));
	inline const FName DismissKey(TEXT("Dismiss"));
	inline const FName DisbandKey(TEXT("Disband"));
	inline const FName SquelchAccountKey(TEXT("SquelchAccount"));

	/** The space around a button in a row of them, and between two rows of a list. */
	inline constexpr float ButtonGap = 3.0f;
	inline constexpr float RowGap = 2.0f;

	inline FAcUiListColumn FixedColumn(float Width, EAcUiCellKind Kind = EAcUiCellKind::Text,
		EHorizontalAlignment Align = HAlign_Left)
	{
		FAcUiListColumn Column;
		Column.FixedWidth = Width;
		Column.Kind = Kind;
		Column.Align = Align;
		return Column;
	}

	/** A fellow: name (the leader marked), level, share of experience (retail's Fellow, LVL/XP%). */
	inline TArray<FAcUiListColumn> FellowColumns()
	{
		return {FAcUiListColumn(), FixedColumn(52.0f, EAcUiCellKind::Number, HAlign_Right),
			FixedColumn(72.0f, EAcUiCellKind::Number, HAlign_Right)};
	}

	/**
	 * A vassal: title and name, experience produced. The monarch's and patron's rows share the
	 * columns (the monarch's second is its followers).
	 */
	inline TArray<FAcUiListColumn> VassalColumns()
	{
		return {FAcUiListColumn(), FixedColumn(96.0f, EAcUiCellKind::Number, HAlign_Right)};
	}

	/** A friend: name, online or offline. */
	inline TArray<FAcUiListColumn> FriendColumns()
	{
		return {FAcUiListColumn(), FixedColumn(72.0f)};
	}

	/** A squelch: name, character or account. */
	inline TArray<FAcUiListColumn> SquelchColumns()
	{
		return {FAcUiListColumn(), FixedColumn(88.0f)};
	}

	/**
	 * A line of the window's own text, repainted by role on a theme or contrast change. It wraps to
	 * the page's width, so a long runtime name or sentence is never cut off at a large Text Scale;
	 * a name longer than a line (32 characters with no space) breaks between its characters.
	 */
	inline UTextBlock* MakeText(UWidgetTree* Tree, const TCHAR* Name,
		const FText& Value, AcTextStyle::EAcTextRole Role = AcTextStyle::EAcTextRole::Body)
	{
		UTextBlock* Text = Tree->ConstructWidget<UTextBlock>(
			UTextBlock::StaticClass(), FName(Name));
		Text->SetText(Value);
		Text->SetAutoWrapText(true);
		Text->SetWrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);
		Text->SetColorAndOpacity(FSlateColor(AcTextStyle::Text()));
		AcTextStyle::RegisterText(Text, Role, AcTextStyle::EAcTextSurface::Hud);
		return Text;
	}

	/**
	 * A kit button under its tooling name (SocialDisband and the like). A row of buttons shares the
	 * page's width; a label too long for its share at a large Text Scale shrinks to fit on one line
	 * (the kit's label-fit rule, UAcUiButton), so Social adds no wrap of its own.
	 */
	inline UAcUiButton* MakeButton(UWidgetTree* Tree, const TCHAR* Name, const FText& Label,
		EAcUiButtonRole Role = EAcUiButtonRole::Secondary)
	{
		UAcUiButton* Button = Tree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), FName(Name));
		Button->SetRole(Role);
		Button->SetLabel(Label);
		return Button;
	}

	/** A kit check box under its tooling name (SocialShareXp), with its label, which wraps to the page. */
	inline UAcUiCheckBox* MakeCheck(UWidgetTree* Tree, const TCHAR* Name, const FText& Label)
	{
		UAcUiCheckBox* Check = Tree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), FName(Name));
		Check->SetLabel(Label);
		if (UTextBlock* LabelText = Check->GetLabelText())
		{
			LabelText->SetAutoWrapText(true);
		}
		return Check;
	}

	/** A kit name field under its tooling name (SocialFriendName), with its placeholder. */
	inline UAcUiTextField* MakeField(UWidgetTree* Tree, const TCHAR* Name, const FText& Placeholder)
	{
		UAcUiTextField* Field = Tree->ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), FName(Name));
		Field->SetRole(EAcUiTextFieldRole::Entry);
		Field->SetPlaceholder(Placeholder);
		return Field;
	}

	/**
	 * A request waiting on the player (an invite): its line of text over Accept and Decline, on the
	 * confirmation's raised plate (the window repaints it, AcUiKitStyle::MakeConfirmationPlate).
	 */
	inline UBorder* MakePlate(UWidgetTree* Tree, const TCHAR* Name)
	{
		UBorder* Plate = Tree->ConstructWidget<UBorder>(UBorder::StaticClass(), FName(Name));
		Plate->SetPadding(FMargin(10.0f, 6.0f));
		Plate->SetVisibility(ESlateVisibility::Collapsed);
		return Plate;
	}

	/** Add Button to Row, sharing the row's width equally with the row's other buttons. */
	inline void AddButton(UHorizontalBox* Row, UWidget* Button)
	{
		if (UHorizontalBoxSlot* Slot = Row->AddChildToHorizontalBox(Button))
		{
			Slot->SetPadding(FMargin(ButtonGap));
			Slot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
	}
}
