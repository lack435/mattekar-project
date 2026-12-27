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
enum class EAcInputCombatModes : uint8;
struct FAcInputChord;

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
	 * #8689: ACUI uses Title Case, never ALL CAPS (standards/03_text.md:38). Returns Source verbatim under
	 * Mattekar and Classic, and converts all-caps headings to Title Case under ACUI (keeping acronyms like HUD/3D).
	 */
	FText FormatHeadingText(const FText& Source);
	/** Set Block's displayed heading text for the active theme and track it for live theme switches. */
	void RegisterHeadingText(UTextBlock* Block, const FText& Canonical);
	/** Re-apply every tracked Settings/System Menu title and section heading after a theme switch. */
	void RefreshHeadingTexts();
	/**
	 * A plain section heading over a group of a page's rows (#2534), in Graphics' ADVANCED QUALITY style: the
	 * heading face, never collapsible. The first child of a page sits at its top; any other has room above it. It sits
	 * in a row named Name + "Row", which ACUI dresses with its heading marker and line (AcUiKitHeading::Dress).
	 */
	UTextBlock* AddSectionHeading(UWidgetTree* Tree, UVerticalBox* Box, FName Name, const FText& Title);
	/** Heading (a heading-face text block) into Box at Padding, in a dressed row as AddSectionHeading's. */
	void AddHeadingRow(UWidgetTree* Tree, UVerticalBox* Box, UTextBlock* Heading, const FMargin& Padding);
	void SetSettingsAccessibleText(UWidget* Widget, const FText& Text);
	FText CategoryDisplayName(FName CategoryId);
	FText OnOffText(bool bValue);
	/** Why an option only the ACUI theme has is off (its line in a search). */
	FText AcuiOnlyText();
	/** "magic mode", for a binding that works only there (AcSettingsWidgetBindings.cpp). */
	FText CombatModesText(EAcInputCombatModes Modes);
	FText ChangedText(bool bChanged, bool bSuppressChangedMarker);
	FText ValueWithChanged(const FText& Value, bool bChanged,
		bool bSuppressChangedMarker);
	/** What the Resolution row says it does: Borderless takes the desktop's size and nothing here changes it (#9822). */
	FText ResolutionDescription(bool bBorderless);
	FText PercentText(float Value);
	FText QualityText(int32 Value);
	FText BindingDeviceText(EAcInputBindingDevice Device);
	FText BindingActionText(FName ActionId);
	FText BindingSlotText(EAcInputBindingSlot Slot);
	/** A chord in a message: in full, or on the Gamepad page as its button reads there ("Pad B"). */
	FText ChordText(const FAcInputChord& Chord, bool bGamepadPage);
	bool IsCertificationWidgetRendered(const UWidget* Widget);
}
