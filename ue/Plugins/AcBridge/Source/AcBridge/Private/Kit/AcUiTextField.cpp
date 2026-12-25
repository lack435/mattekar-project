#include "Kit/AcUiTextField.h"

#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/SAcUiSkinPaint.h"

#include "Engine/Texture2D.h"
#include "Input/Events.h"
#include "Internationalization/Culture.h"
#include "Internationalization/FastDecimalFormat.h"
#include "Internationalization/Internationalization.h"
#include "Input/Reply.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

/** The clear control's glyph: the multiplication sign, as the window frame's close control draws. */
static constexpr TCHAR GAcUiTextFieldClearGlyph = static_cast<TCHAR>(0x00D7);

/**
 * A Numeric field's key filter: digits, digit grouping (",", and the culture's own separator: #2320, the
 * stepper shows "12,345") and editing keys pass; any other character is refused.
 */
static FReply AcUiTextFieldRefuseNonDigit(const FGeometry& Geometry, const FCharacterEvent& Event)
{
	(void)Geometry;
	const TCHAR Character = Event.GetCharacter();
	// Control characters (Backspace, Enter, Tab, Escape) keep their editing meaning.
	const bool bControl = Character < TEXT(' ') || Character == static_cast<TCHAR>(0x7F);
	const bool bGrouping = Character == TEXT(',') || Character ==
		FInternationalization::Get().GetCurrentCulture()->GetDecimalNumberFormattingRules().GroupingSeparatorCharacter;
	return FChar::IsDigit(Character) || bGrouping || bControl ? FReply::Unhandled() : FReply::Handled();
}

UAcUiTextField::UAcUiTextField(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// A text field takes the keyboard (typing is text entry), unlike the other kit controls;
	// its paint comes from the theme once it has a role or is built.
}

void UAcUiTextField::SetRole(EAcUiTextFieldRole InRole)
{
	Role = InRole;
	ApplyRole();
	ApplyTheme();
}

void UAcUiTextField::SetSurface(EAcUiSurface InSurface)
{
	Surface = InSurface;
	ApplyTheme();
}

void UAcUiTextField::SetPlaceholder(const FText& InPlaceholder)
{
	Placeholder = InPlaceholder;
	if (PlaceholderBlock.IsValid())
	{
		PlaceholderBlock->SetText(Placeholder);
	}
}

void UAcUiTextField::SetLeadingGlyph(UTexture2D& Glyph, float Size)
{
	LeadingGlyph = &Glyph;
	LeadingGlyphSize = Size;
	LeadingGlyphBrush.SetResourceObject(&Glyph);
	ApplyTheme();
}

float UAcUiTextField::GetLeadingGlyphRoom() const
{
	return LeadingGlyph ? static_cast<float>(LeadingGlyphBrush.ImageSize.X) + GetWidgetStyle().Padding.Left : 0.0f;
}

bool UAcUiTextField::IsPlaceholderShown() const
{
	return PlaceholderBlock.IsValid() && MyEditableTextBlock.IsValid() && !Placeholder.IsEmpty() &&
		MyEditableTextBlock->GetText().IsEmpty();
}

void UAcUiTextField::MoveCaretToEnd()
{
	if (MyEditableTextBlock.IsValid())
	{
		MyEditableTextBlock->GoTo(ETextLocation::EndOfDocument);
	}
}

bool UAcUiTextField::ClearSearch()
{
	if (Role != EAcUiTextFieldRole::Search || GetText().IsEmpty())
	{
		return false;
	}
	SetText(FText::GetEmpty());
	OnTextChanged.Broadcast(FText::GetEmpty());
	return true;
}

bool UAcUiTextField::IsClearShown() const
{
	return Role == EAcUiTextFieldRole::Search && ClearButton != nullptr && MyEditableTextBlock.IsValid() &&
		!MyEditableTextBlock->GetText().IsEmpty();
}

void UAcUiTextField::ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const
{
	if (ClearButton != nullptr && Role == EAcUiTextFieldRole::Search)
	{
		Visitor(*ClearButton);
	}
}

void UAcUiTextField::EnsureClearButton()
{
	if (ClearButton != nullptr || IsTemplate())
	{
		return;
	}
	// A kit Icon button: it never takes the keyboard, so a click leaves focus where it was. Tooling finds it
	// as <Field>/Clear (IAcUiKitChrome).
	ClearButton = NewObject<UAcUiButton>(this, TEXT("Clear"), RF_Transient);
	ClearButton->SetRole(EAcUiButtonRole::Icon);
	ClearButton->SetLabel(FText::FromString(FString::Chr(GAcUiTextFieldClearGlyph)));
	ClearButton->SetAccessibleLabel(LOCTEXT("ClearSearch", "Clear Search"));
	ClearButton->OnPayloadClicked().AddUObject(this, &UAcUiTextField::HandleClearClicked);
	ClearButton->VisibilityDelegate.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UAcUiTextField, GetClearVisibility));
}

ESlateVisibility UAcUiTextField::GetClearVisibility() const
{
	if (Role != EAcUiTextFieldRole::Search)
	{
		return ESlateVisibility::Collapsed;
	}
	return IsClearShown() ? ESlateVisibility::Visible : ESlateVisibility::Hidden;
}

void UAcUiTextField::HandleClearClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	ClearSearch();
}

TSharedRef<SWidget> UAcUiTextField::RebuildWidget()
{
	// The cached widget stays the engine's text box, so SetKeyboardFocus and HasKeyboardFocus act
	// on it and the focused Slate widget is still an SEditableText (the text-entry test).
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	if (MyEditableTextBlock.IsValid())
	{
		// The box's content (an SBorder's) becomes a row of the text and, in a Search field, its clear control;
		// the placeholder goes over the whole row, using the control's room while the field is empty.
		EnsureClearButton();
		const TWeakObjectPtr<UAcUiTextField> WeakThis(this);
		const TSharedRef<SWidget> BoxContent = MyEditableTextBlock->GetContent();
		TSharedRef<SWidget> Glyph = SNullWidget::NullWidget;
		if (LeadingGlyph)
		{
			Glyph = SNew(SImage).Image(&LeadingGlyphBrush).Visibility(EVisibility::HitTestInvisible);
		}
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(TAttribute<FMargin>::CreateLambda([WeakThis]()
			{
				// The text's own inset before the glyph; the text brings the same again after it.
				const UAcUiTextField* Field = WeakThis.Get();
				return FMargin(Field && Field->LeadingGlyph ? Field->GetWidgetStyle().Padding.Left : 0.0f, 0.0f, 0.0f, 0.0f);
			}))
			[
				Glyph
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				BoxContent
			];
		if (ClearButton != nullptr)
		{
			// #7447: the control never makes the field taller than its text: it reaches into the field's own
			// vertical inset and is held to the text's height plus that inset (an Icon button is taller than a
			// line, and a Search field grew 10 units with it, which cost the Inventory its grid row at its minimum).
			const TAttribute<FMargin> ClearPadding = MakeAttributeLambda([WeakThis]()
			{
				const UAcUiTextField* Field = WeakThis.Get();
				const FMargin Inset = Field != nullptr ? Field->GetWidgetStyle().Padding : FMargin(0.0f);
				return FMargin(0.0f, -Inset.Top, 0.0f, -Inset.Bottom);
			});
			const TWeakPtr<SWidget> WeakContent = BoxContent;
			Row->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(ClearPadding)
				[
					SNew(SBox)
					.MaxDesiredHeight(MakeAttributeLambda([WeakThis, WeakContent]() -> FOptionalSize
					{
						const UAcUiTextField* Field = WeakThis.Get();
						const TSharedPtr<SWidget> Content = WeakContent.Pin();
						if (Field == nullptr || !Content.IsValid())
						{
							return FOptionalSize();
						}
						const FMargin Inset = Field->GetWidgetStyle().Padding;
						return FOptionalSize(static_cast<float>(Content->GetDesiredSize().Y) + Inset.Top + Inset.Bottom);
					}))
					[
						// Its visibility is its own (GetClearVisibility), so tooling sees what the player sees.
						ClearButton->TakeWidget()
					]
				];
		}
		const TWeakPtr<SEditableTextBox> WeakBox = MyEditableTextBlock;
		MyEditableTextBlock->SetContent(
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				// #8689: the skin's well over the whole box, under the text, at its density with its glow.
				SNew(SAcUiSkinPaint)
				.Paint([WeakThis, WeakBox](const SWidget&, const FGeometry&, FSlateWindowElementList& OutDrawElements,
					int32 LayerId, ESlateDrawEffect Effect, const FLinearColor& Tint)
				{
					const UAcUiTextField* Field = WeakThis.Get();
					const TSharedPtr<SEditableTextBox> Box = WeakBox.Pin();
					return Field && Box ? Field->PaintSkinWell(*Box, OutDrawElements, LayerId, Effect, Tint) : LayerId;
				})
			]
			+ SOverlay::Slot()
			[
				SNew(SBox)
				.MinDesiredHeight(MakeAttributeLambda([WeakThis]() -> FOptionalSize
				{
					const UAcUiTextField* Field = WeakThis.Get();
					if (Field == nullptr || AcUiKitStyle::ResolveSurface(Field->Surface) == EAcUiSurface::Vellum)
					{
						return FOptionalSize();
					}
					const FAcUiThemeSizes& Sizes = AcUiTheme::Get().Refs.Size;
					static const FName StepperField(TEXT("stepper_field"));
					const float Height = Field->SkinFamily == StepperField ? Sizes.InputLowHeight : Sizes.InputHeight;
					return Height > 0.0f ? FOptionalSize(Height) : FOptionalSize();
				}))
				.VAlign(VAlign_Center)
				[
					Row
				]
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			.Padding(MakeAttributeLambda([WeakThis]()
			{
				// The text's own inset, so the placeholder sits where typed text starts.
				const UAcUiTextField* Field = WeakThis.Get();
				return Field != nullptr ? Field->GetWidgetStyle().Padding + FMargin(Field->GetLeadingGlyphRoom(), 0.0f, 0.0f, 0.0f)
					: FMargin(0.0f);
			}))
			[
				SAssignNew(PlaceholderBlock, STextBlock)
				.Text(Placeholder)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Visibility(MakeAttributeLambda([WeakThis]()
				{
					const UAcUiTextField* Field = WeakThis.Get();
					return Field != nullptr && Field->IsPlaceholderShown() ? EVisibility::HitTestInvisible
						: EVisibility::Collapsed;
				}))
			]);
	}
	ApplyRole();
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the field (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyTheme();
	return Built;
}

void UAcUiTextField::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the placeholder or role reaches a built field here.
	if (PlaceholderBlock.IsValid())
	{
		PlaceholderBlock->SetText(Placeholder);
	}
	ApplyRole();
	ApplyTheme();
}

void UAcUiTextField::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	PlaceholderBlock.Reset();
	if (ClearButton != nullptr)
	{
		ClearButton->ReleaseSlateResources(bReleaseChildren);
	}
}

void UAcUiTextField::ApplyRole()
{
	// A number reads right-aligned, like a column of figures. Another role keeps the alignment
	// it was given, unless it is undoing the Numeric role's.
	if (Role == EAcUiTextFieldRole::Numeric)
	{
		if (GetJustification() != ETextJustify::Right)
		{
			SetJustification(ETextJustify::Right);
		}
		bJustifiedForNumeric = true;
	}
	else if (bJustifiedForNumeric)
	{
		SetJustification(ETextJustify::Left);
		bJustifiedForNumeric = false;
	}
	if (!MyEditableTextBlock.IsValid())
	{
		return;
	}
	MyEditableTextBlock->SetOnKeyCharHandler(Role == EAcUiTextFieldRole::Numeric
		? FOnKeyChar::CreateStatic(&AcUiTextFieldRefuseNonDigit) : FOnKeyChar());
}

void UAcUiTextField::SetSkinFamily(FName Family)
{
	SkinFamily = Family;
	ApplyTheme();
}

FName UAcUiTextField::GetSkinFamilyInUse() const
{
	static const FName Input(TEXT("input"));
	return SkinFamily.IsNone() ? Input : SkinFamily;
}

bool UAcUiTextField::IsSkinDrawn() const
{
	return AcUiKitStyle::ResolveSurface(Surface) != EAcUiSurface::Vellum &&
		AcUiKitSkin::HasFamily(GetSkinFamilyInUse());
}

int32 UAcUiTextField::PaintSkinWell(const SEditableTextBox& Box, FSlateWindowElementList& OutDrawElements, int32 LayerId,
	ESlateDrawEffect Effect, const FLinearColor& Tint) const
{
	if (!IsSkinDrawn())
	{
		return LayerId;
	}
	// Held while typed in; a read-only field draws the family's disabled piece where it has one.
	const bool bEnabled = Box.IsEnabled() && !GetIsReadOnly();
	const AcUiSkin::FPiece* Piece = AcUiSkin::Find(GetSkinFamilyInUse(), AcUiKitSkin::HeldState(
		AcUiKitSkin::GetInteraction(bEnabled, Box.HasKeyboardFocus(), Box.IsHovered())));
	if (Piece)
	{
		const FGeometry& Geometry = Box.GetPaintSpaceGeometry();
		AcUiSkin::Draw(*Piece, OutDrawElements, LayerId, Geometry, FVector2f::ZeroVector,
			FVector2f(Geometry.GetLocalSize()), Effect, Tint);
	}
	return LayerId;
}

void UAcUiTextField::ApplyTheme()
{
	const AcUiKitStyle::FTextFieldPaint Paint = AcUiKitStyle::ResolveTextField(AcUiPresentation::IsHighContrast(),
		Surface);
	const FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
	FEditableTextBoxStyle Style = AcUiKitStyle::MakeTextFieldStyle(Paint, Font);
	if (IsSkinDrawn())
	{
		// #8689: the box's painter draws the skin's well (PaintSkinWell); its own ground draws nothing.
		const FSlateBrush None = AcUiKitSkin::MakeNoDrawBrush();
		Style.SetBackgroundImageNormal(None);
		Style.SetBackgroundImageHovered(None);
		Style.SetBackgroundImageFocused(None);
		Style.SetBackgroundImageReadOnly(None);
	}
	SetWidgetStyle(Style);
	// UEditableTextBox::SetWidgetStyle hands Slate the ARGUMENT's address, here a temporary, which
	// the box would read again on its next font sync (a crash on a live contrast toggle). Point it
	// back at the widget's own copy, as AcTextStyle does for the shell's text boxes.
	SetWidgetStyle(GetWidgetStyle());
	LeadingGlyphBrush.SetImageSize(FVector2f(LeadingGlyphSize * AcUiPresentation::GetTextScale()));
	LeadingGlyphBrush.TintColor = FSlateColor(Paint.Text);
	if (PlaceholderBlock.IsValid())
	{
		PlaceholderBlock->SetFont(Font);
		PlaceholderBlock->SetColorAndOpacity(FSlateColor(Paint.Placeholder));
		PlaceholderBlock->SetJustification(GetJustification());
	}
}

#if WITH_EDITOR
const FText UAcUiTextField::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
