#include "AcSettingsWidgetHelpers.h"

#include "AcInputActionCatalog.h"
#include "AcPlayerOptionCatalog.h"
#include "AcTextStyle.h"
#include "AcUiTheme.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitHeading.h"
#include "Widgets/SWidget.h"

using AcTextStyle::EAcTextRole;

namespace AcSettingsWidgetPrivate
{
	FText QualityText(int32 Value)
	{
		switch (Value)
		{
		case 0: return NSLOCTEXT("MattekarSettings", "QualityLow", "Low");
		case 1: return NSLOCTEXT("MattekarSettings", "QualityMedium", "Medium");
		case 2: return NSLOCTEXT("MattekarSettings", "QualityHigh", "High");
		case 3: return NSLOCTEXT("MattekarSettings", "QualityUltra", "Ultra");
		default: return NSLOCTEXT("MattekarSettings", "QualityCustom", "Custom");
		}
	}

	void AddVertical(UVerticalBox* Box, UWidget* Child, const FMargin& Padding)
	{
		if (UVerticalBoxSlot* Slot = Box->AddChildToVerticalBox(Child))
		{
			Slot->SetPadding(Padding);
		}
	}

	UTextBlock* MakeBody(UWidgetTree* Tree, FName Name, const FText& Text, bool bCaption)
	{
		// The whole system menu and settings panel is one desk-distance surface (#427);
		// every text site here routes through it so none inherits the pre-world scale.
		return AcTextStyle::MakeText(Tree, Name, Text,
			bCaption ? EAcTextRole::Caption : EAcTextRole::Body,
			AcTextStyle::EAcTextSurface::Settings);
	}

	/**
	 * A row's label is a heading seated in the bounded copy column (AddCopyColumn).
	 * Headings do not auto-wrap, so a label wider than the column -- "Horizontal Look
	 * Sensitivity" is the worst case -- overflowed its edge and ran under the control
	 * beside it (#427). Wrapping keeps every label inside its column; short labels are
	 * unaffected.
	 */
	UTextBlock* MakeRowLabel(UWidgetTree* Tree, FName Name, const FText& Label)
	{
		UTextBlock* Text = AcTextStyle::MakeText(Tree, Name, Label,
			EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Settings);
		Text->SetAutoWrapText(true);
		return Text;
	}

	namespace
	{
		struct FTrackedHeading
		{
			TWeakObjectPtr<UTextBlock> Block;
			FText Canonical;
		};
	}

	static TArray<FTrackedHeading> TrackedHeadings;

	static bool IsAcuiAcronym(const FString& Word)
	{
		static const TCHAR* const Acronyms[] = {
			TEXT("HUD"), TEXT("UI"), TEXT("3D"), TEXT("PK"), TEXT("XP"),
			TEXT("NPC"), TEXT("FPS"), TEXT("GPU"), TEXT("CPU"), TEXT("HDR"),
			TEXT("DLSS"), TEXT("AC")
		};
		for (const TCHAR* Acronym : Acronyms)
		{
			if (Word.Equals(Acronym, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	static bool IsMinorTitleWord(const FString& Word)
	{
		static const TCHAR* const Minor[] = {
			TEXT("and"), TEXT("of"), TEXT("to"), TEXT("for"),
			TEXT("in"), TEXT("on"), TEXT("or"), TEXT("the")
		};
		for (const TCHAR* Entry : Minor)
		{
			if (Word.Equals(Entry, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	static bool IsAllCapsWord(const FString& Word)
	{
		int32 Letters = 0;
		for (const TCHAR Ch : Word)
		{
			if (FChar::IsAlpha(Ch))
			{
				if (!FChar::IsUpper(Ch))
				{
					return false;
				}
				++Letters;
			}
		}
		return Letters >= 2;
	}

	FText FormatHeadingText(const FText& Source)
	{
		if (AcUiTheme::GetStyle() != EAcUiStyle::Acui)
		{
			return Source;
		}
		const FString Raw = Source.ToString();
		if (Raw.IsEmpty())
		{
			return Source;
		}
		TArray<FString> Words;
		Raw.ParseIntoArray(Words, TEXT(" "), false);
		bool bChanged = false;
		for (int32 Index = 0; Index < Words.Num(); ++Index)
		{
			FString& Word = Words[Index];
			if (!IsAllCapsWord(Word) || IsAcuiAcronym(Word))
			{
				continue;
			}
			bChanged = true;
			if (Index > 0 && IsMinorTitleWord(Word))
			{
				Word = Word.ToLower();
			}
			else
			{
				FString Lower = Word.ToLower();
				for (int32 CharIndex = 0; CharIndex < Lower.Len(); ++CharIndex)
				{
					if (FChar::IsAlpha(Lower[CharIndex]))
					{
						Lower[CharIndex] = FChar::ToUpper(Lower[CharIndex]);
						break;
					}
				}
				Word = MoveTemp(Lower);
			}
		}
		return bChanged ? FText::FromString(FString::Join(Words, TEXT(" "))) : Source;
	}

	void RegisterHeadingText(UTextBlock* Block, const FText& Canonical)
	{
		if (!Block)
		{
			return;
		}
		Block->SetText(FormatHeadingText(Canonical));
		TrackedHeadings.RemoveAll([](const FTrackedHeading& Entry) { return !Entry.Block.IsValid(); });
		for (FTrackedHeading& Entry : TrackedHeadings)
		{
			if (Entry.Block.Get() == Block)
			{
				Entry.Canonical = Canonical;
				return;
			}
		}
		TrackedHeadings.Add({Block, Canonical});
	}

	void RefreshHeadingTexts()
	{
		TrackedHeadings.RemoveAll([](const FTrackedHeading& Entry) { return !Entry.Block.IsValid(); });
		for (const FTrackedHeading& Entry : TrackedHeadings)
		{
			if (UTextBlock* Block = Entry.Block.Get())
			{
				Block->SetText(FormatHeadingText(Entry.Canonical));
			}
		}
	}

	void AddHeadingRow(UWidgetTree* Tree, UVerticalBox* Box, UTextBlock* Heading, const FMargin& Padding)
	{
		// #8689: a row of its own (Name + "Row"), the words filling it, which a skin with the heading pieces (ACUI)
		// dresses with its marker and line; the other themes show the words alone, as before.
		UHorizontalBox* Row = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			*(Heading->GetName() + TEXT("Row")));
		if (UHorizontalBoxSlot* TitleSlot = Row->AddChildToHorizontalBox(Heading))
		{
			TitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			TitleSlot->SetVerticalAlignment(VAlign_Center);
		}
		AcUiKitHeading::Dress(*Tree, *Row, *Heading);
		AddVertical(Box, Row, Padding);
	}

	UTextBlock* AddSectionHeading(UWidgetTree* Tree, UVerticalBox* Box, FName Name, const FText& Title)
	{
		UTextBlock* Heading = AcTextStyle::MakeText(Tree, Name, Title, EAcTextRole::Heading,
			AcTextStyle::EAcTextSurface::Settings);
		RegisterHeadingText(Heading, Title);
		const float Above = Box->GetChildrenCount() == 0 ? 4.0f : 14.0f;
		AddHeadingRow(Tree, Box, Heading, FMargin(0.0f, Above, 0.0f, 4.0f));
		return Heading;
	}

	void SetSettingsAccessibleText(UWidget* Widget, const FText& Text)
	{
		if (UAcUiButton* KitButton = Cast<UAcUiButton>(Widget))
		{
			// The kit button keeps its words through a rebuild, and builds nothing early (#2397: it is built
			// shell-focusable, which only holds before its Slate button exists).
			KitButton->SetAccessibleLabelWithoutTooltip(Text);
			return;
		}
#if WITH_ACCESSIBILITY
		if (Widget != nullptr)
		{
			Widget->TakeWidget()->SetAccessibleBehavior(
				EAccessibleBehavior::Custom, TAttribute<FText>(Text));
		}
#else
		(void)Widget;
		(void)Text;
#endif
	}

	FText CategoryDisplayName(FName CategoryId)
	{
		if (CategoryId == TEXT("Presentation"))
		{
			return NSLOCTEXT("MattekarSettings", "CategoryPresentation", "Presentation");
		}
		if (CategoryId == TEXT("Graphics"))
		{
			return NSLOCTEXT("MattekarSettings", "CategoryGraphics", "Graphics");
		}
		if (CategoryId == TEXT("Controls"))
		{
			return NSLOCTEXT("MattekarSettings", "CategoryControls", "Controls");
		}
		if (CategoryId == TEXT("Gamepad"))
		{
			return NSLOCTEXT("MattekarSettings", "CategoryGamepad", "Gamepad");
		}
		if (CategoryId == TEXT("Accessibility"))
		{
			return NSLOCTEXT("MattekarSettings", "CategoryAccessibility", "Accessibility");
		}
		if (CategoryId == TEXT("Audio"))
		{
			return NSLOCTEXT("MattekarSettings", "CategoryAudio", "Audio");
		}
		if (CategoryId == TEXT("Gameplay"))
		{
			return NSLOCTEXT("MattekarSettings", "CategoryGameplay", "Gameplay");
		}
		return NSLOCTEXT("MattekarSettings", "CategoryInterface", "Interface");
	}

	FText AcuiOnlyText()
	{
		return NSLOCTEXT("MattekarSettings", "AcuiOnly", "Only with the ACUI theme");
	}

	FText OnOffText(bool bValue)
	{
		return bValue
			? NSLOCTEXT("MattekarSettings", "ValueOn", "On")
			: NSLOCTEXT("MattekarSettings", "ValueOff", "Off");
	}

	/**
	 * A row's value reads " (changed)" to a screen reader and shows a compact accent
	 * marker on screen. Spelling it out inline was the problem: the phrase is longer
	 * than most of the values it annotates, so it either collided with the stepper
	 * button beside it or forced a column wide enough to look empty the rest of the
	 * time. The word survives where it costs nothing -- in the accessible text -- and
	 * the global "Unsaved changes. Apply or Cancel." line still states it in full.
	 */
	FText ChangedText(bool bChanged, bool bSuppressChangedMarker)
	{
		bChanged = bChanged && !bSuppressChangedMarker;
		return bChanged
			? NSLOCTEXT("MattekarSettings", "ChangedSuffix", " *")
			: FText::GetEmpty();
	}

	FText ResolutionDescription(bool bBorderless)
	{
		// About as long as each other, so the rows below stay put when the mode changes.
		return bBorderless
			? NSLOCTEXT("MattekarSettings", "ResolutionBorderlessDescription",
				"Borderless always uses the desktop resolution. It can't be changed.")
			: NSLOCTEXT("MattekarSettings", "ResolutionDescription",
				"Valid modes reported for this machine. Apply requires confirmation.");
	}

	FText ValueWithChanged(const FText& Value, bool bChanged,
		bool bSuppressChangedMarker)
	{
		return FText::Format(
			NSLOCTEXT("MattekarSettings", "ValueWithChanged", "{0}{1}"),
			Value, ChangedText(bChanged, bSuppressChangedMarker));
	}

	FText PercentText(float Value)
	{
		FNumberFormattingOptions NumberFormat;
		NumberFormat.MinimumFractionalDigits = 0;
		NumberFormat.MaximumFractionalDigits = 0;
		return FText::Format(
			NSLOCTEXT("MattekarSettings", "PercentValue", "{0}%"),
			FText::AsNumber(Value, &NumberFormat));
	}

	FText BindingDeviceText(EAcInputBindingDevice Device)
	{
		return Device == EAcInputBindingDevice::Gamepad
			? NSLOCTEXT("MattekarSettings", "DeviceGamepad", "gamepad")
			: NSLOCTEXT("MattekarSettings", "DeviceKeyboardMouse", "keyboard or mouse");
	}

	/**
	 * The player-facing name for an action. Never show Definition.Id: "move.forward" is
	 * the binding store's lookup key, and it leaked into the capture prompt, the
	 * changed-binding confirmation, and the conflict message.
	 */
	FText BindingActionText(FName ActionId)
	{
		const FAcInputActionDefinition* Definition =
			AcInputActionCatalog::Find(ActionId);
		return Definition != nullptr
			? Definition->DisplayName : FText::FromName(ActionId);
	}

	FText BindingSlotText(EAcInputBindingSlot Slot)
	{
		return Slot == EAcInputBindingSlot::Secondary
			? NSLOCTEXT("MattekarSettings", "SlotSecondary", "secondary")
			: NSLOCTEXT("MattekarSettings", "SlotPrimary", "primary");
	}

	FText ChordText(const FAcInputChord& Chord, bool bGamepadPage)
	{
		return FText::FromString(bGamepadPage ? Chord.ToShortDisplayString() : Chord.ToDisplayString());
	}

	bool IsCertificationWidgetRendered(const UWidget* Widget)
	{
		if (!IsValid(Widget) || !Widget->IsRendered() ||
			!Widget->GetCachedWidget().IsValid())
		{
			return false;
		}
		for (const UPanelWidget* Parent = Widget->GetParent(); Parent != nullptr;
			Parent = Parent->GetParent())
		{
			if (!Parent->IsRendered())
			{
				return false;
			}
		}
		const FVector2D Size = Widget->GetCachedGeometry().GetLocalSize();
		return Size.X > 1.0f && Size.Y > 1.0f;
	}
}
