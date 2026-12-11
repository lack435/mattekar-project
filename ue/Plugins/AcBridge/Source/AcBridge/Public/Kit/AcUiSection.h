#pragma once

#include "Components/ContentWidget.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitTypes.h"
#include "Templates/Function.h"

#include "AcUiSection.generated.h"

class SBox;
class SImage;
class UAcUiButton;
class UAcUiSection;
class UHorizontalBox;
class UImage;
class UTextBlock;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FAcUiOnSectionExpansionChanged, UAcUiSection*, Section, bool, bExpanded,
	const FAcUiPayload&, Payload);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FAcUiSectionExpansionEvent, UAcUiSection&, bool, const FAcUiPayload&);

/**
 * ADR 0046 P3 kit: a collapsible section of a list or page. A header (a chevron, a title and an
 * optional count, muted and grouped: "Trained 1,234", over a gilt rule) over its content (the rows of
 * the section, one widget: a vertical box). A click on the header expands or collapses the
 * section and says so (OnExpansionChanged, with the section's payload); a collapsed section
 * collapses its content, so tooling reports what is inside no_geometry until it is expanded.
 *
 * The window decides what a section's state means and keeps it: SetExpanded restores a state
 * with no event (a saved preference, a search that opens a section with matches), and Toggle acts
 * as a header click. The payload's Key names the section for the window (its persistence key).
 *
 * The header is the section's own control (IAcUiKitChrome): a kit button in the Ghost role (no
 * plate at rest, the raised plate under the pointer), which tooling reaches as `<Section>/Header`
 * (CharacterSectionAugmentationsNotAcquired/Header) and a screen reader hears as "Not acquired (12),
 * expanded". It never takes keyboard focus. Name the section `<Window>Section<Name>`, and keep
 * it: a window that rebuilds its content re-adds the same sections.
 *
 * Paint (AcUiKitStyle::ResolveSection): a heading, not another row (#2532): the chevron and the
 * title in horn (color.accent, as the Settings section headings), the count in muted text, and a
 * horn rule across the section under the header, whether or not it is expanded. A window gives a
 * section more room above it than the rule leaves below. Repaints itself on a High Contrast, Text
 * Scale or theme change.
 * Stable (ADR 0046 Contracts: its reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Section (Mattekar)"))
class ACBRIDGE_API UAcUiSection : public UContentWidget, public IAcUiKitChrome
{
	GENERATED_BODY()

public:
	UAcUiSection(const FObjectInitializer& ObjectInitializer);

	/** The header's title, in sentence case ("Trained"): the functional face, never small caps. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Section")
	void SetTitle(const FText& InTitle);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Section")
	FText GetTitle() const { return Title; }

	/** How many the section holds, shown grouped after the title; -1 (the default) shows none. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Section")
	void SetCount(int32 InCount);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Section")
	int32 GetCount() const { return Count; }

	/** Show or hide the content, as the window restores it: no event. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Section")
	void SetExpanded(bool bInExpanded);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Section")
	bool IsExpanded() const { return bExpanded; }

	/** Expand or collapse, as a header click does: OnExpansionChanged fires. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Section")
	void Toggle();

	/** What the section stands for; its Key names it for the window (the key it keeps its state under). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Section")
	void SetPayload(const FAcUiPayload& InPayload);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Section")
	FAcUiPayload GetPayload() const { return Payload; }

	/** The section is expanded and has content to show. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Section")
	bool IsContentShown() const;

	/** The section was expanded or collapsed by its header (or Toggle), with its payload. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|Section")
	FAcUiOnSectionExpansionChanged OnExpansionChanged;

	/** OnExpansionChanged for C++ windows, whose handlers need not be UFUNCTIONs. */
	FAcUiSectionExpansionEvent& OnSectionExpansionChanged() { return ExpansionChanged; }

	/** The header ("Header"), once the section has built it. */
	UAcUiButton* GetHeaderButton() const { return HeaderButton; }

	//~ IAcUiKitChrome: the header (Header).
	virtual void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const override;

	//~ UWidget
	virtual void SynchronizeProperties() override;
	/** Keeps its Slate handles while its Slate tree is still alive (reused by TakeWidget); see the .cpp. */
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void OnSlotAdded(UPanelSlot* InSlot) override;
	virtual void OnSlotRemoved(UPanelSlot* InSlot) override;

private:
	/** Create the header (button, chevron, title, count) on first use (never on the class default). */
	void EnsureHeader();
	/** Show the title, count and chevron for the state, the content or not, and the accessible label. */
	void ApplyContent();
	/** Paint the chevron, title and count from the theme, contrast setting and Text Scale. */
	void ApplyTheme();
	void HandleHeaderClicked(UAcUiButton& Button, const FAcUiPayload& ButtonPayload);

	UPROPERTY(EditAnywhere, Category = "Section", meta = (AllowPrivateAccess = "true"))
	FText Title;

	UPROPERTY(EditAnywhere, Category = "Section", meta = (AllowPrivateAccess = "true"))
	int32 Count = -1;

	UPROPERTY(EditAnywhere, Category = "Section", meta = (AllowPrivateAccess = "true"))
	bool bExpanded = true;

	UPROPERTY(EditAnywhere, Category = "Section", meta = (AllowPrivateAccess = "true"))
	FAcUiPayload Payload;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> HeaderButton = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UHorizontalBox> HeaderRow = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UImage> Chevron = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TitleText = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> CountText = nullptr;

	TSharedPtr<SBox> ContentBox;
	/** The rule under the header (a white brush tinted by ApplyTheme). */
	TSharedPtr<SImage> Rule;
	FAcUiSectionExpansionEvent ExpansionChanged;
	FDelegateHandle PresentationRefreshHandle;
};
