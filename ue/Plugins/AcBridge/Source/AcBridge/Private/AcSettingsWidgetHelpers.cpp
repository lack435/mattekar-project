#include "AcSettingsWidgetHelpers.h"

#include "AcInputActionCatalog.h"
#include "AcPlayerOptionCatalog.h"
#include "AcTextStyle.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Kit/AcUiButton.h"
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

	UTextBlock* AddSectionHeading(UWidgetTree* Tree, UVerticalBox* Box, FName Name, const FText& Title)
	{
		UTextBlock* Heading = AcTextStyle::MakeText(Tree, Name, Title, EAcTextRole::Heading,
			AcTextStyle::EAcTextSurface::Settings);
		const float Above = Box->GetChildrenCount() == 0 ? 4.0f : 14.0f;
		AddVertical(Box, Heading, FMargin(0.0f, Above, 0.0f, 4.0f));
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
