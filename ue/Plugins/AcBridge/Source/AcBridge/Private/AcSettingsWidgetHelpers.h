#pragma once

#include "Internationalization/Text.h"
#include "Layout/Margin.h"
#include "UObject/NameTypes.h"

class UTextBlock;
class UVerticalBox;
class UWidget;
class UWidgetTree;
enum class EAcInputBindingDevice : uint8;
enum class EAcInputBindingSlot : uint8;

namespace AcSettingsWidgetPrivate
{
	/** #2590: the Spell Bar Mode choice row's setting id (its stepper is SpellBarModeChoice). */
	inline const FName SpellBarModeSettingId(TEXT("SpellBarMode"));
	void AddVertical(UVerticalBox* Box, UWidget* Child,
		const FMargin& Padding = FMargin(0.0f));
	UTextBlock* MakeBody(UWidgetTree* Tree, FName Name, const FText& Text,
		bool bCaption = false);
	UTextBlock* MakeRowLabel(UWidgetTree* Tree, FName Name, const FText& Label);
	/**
	 * A plain section heading over a group of a page's rows (#2534), in Graphics' ADVANCED QUALITY style: the
	 * heading face, never collapsible. The first child of a page sits at its top; any other has room above it.
	 */
	UTextBlock* AddSectionHeading(UWidgetTree* Tree, UVerticalBox* Box, FName Name, const FText& Title);
	void SetSettingsAccessibleText(UWidget* Widget, const FText& Text);
	FText CategoryDisplayName(FName CategoryId);
	FText OnOffText(bool bValue);
	FText ChangedText(bool bChanged, bool bSuppressChangedMarker);
	FText ValueWithChanged(const FText& Value, bool bChanged,
		bool bSuppressChangedMarker);
	FText PercentText(float Value);
	FText QualityText(int32 Value);
	FText BindingDeviceText(EAcInputBindingDevice Device);
	FText BindingActionText(FName ActionId);
	FText BindingSlotText(EAcInputBindingSlot Slot);
	bool IsCertificationWidgetRendered(const UWidget* Widget);
}
