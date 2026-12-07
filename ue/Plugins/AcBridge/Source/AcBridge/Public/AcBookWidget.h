#pragma once

#include "AcHudPanel.h"
#include "Kit/AcUiKitTypes.h"
#include "AcBookWidget.generated.h"

class UAcBookDomain;
class UAcUiButton;
class UAcUiPage;
class UAcUiStateBlock;
class UAcUiTextArea;
class UAcUiWindowFrame;
class UScrollBox;
class USizeBox;
class UTextBlock;

/**
 * #3987: the Book window on the kit (ADR 0046), centred on screen while retail's book window is up. The frame's title
 * is retail's (the inscription, else the book's name; "Book" when it has none) and its close is the window hook (it
 * hides retail's window, which closes the book). The page is a document, so it sits on vellum: its text, wrapped, in a
 * scroll box, then a muted note when the bridge cut it short and the page's author, muted, as retail lists each page by
 * its author's name. A page whose text has not come, a blank page and a book with no pages are the kit's state blocks.
 * The footer holds Previous and Next (off at the ends, the tooltip saying why) and the page line, "Page 2 of 44".
 *
 * v160: a page the player may write on shows the kit's text area on the same vellum instead (BookPageEditor), holding
 * the domain's draft; it takes the keyboard only when the player clicks into it, and Escape gives it back before the
 * window closes. On the last page of a book with room, Next reads "Add page" (off after the player's own blank page).
 *
 * It holds no authority: every request goes to the book domain (UAcBookDomain), which owns it and refreshes it. It
 * shows the page retail's window shows.
 */
UCLASS()
class ACBRIDGE_API UAcBookWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcBookWidget(const FObjectInitializer& ObjectInitializer);

	/** Send the window's requests to Domain (null detaches). */
	void SetBookDomain(UAcBookDomain* InDomain) { Domain = InDomain; }
	/** Show the page, or collapse while the domain hides the window. */
	void Refresh();

	/** What the page shows (tests, tooling). */
	FText GetPageText() const;
	FText GetAuthorText() const;
	bool IsAuthorShown() const;
	bool IsTruncatedNoteShown() const;
	/** The state block shows instead of the page's text (a page on its way, a blank page or book). */
	bool IsStateShown() const;
	/** The page shows its text area (the player may write on it). */
	bool IsEditorShown() const;
	UAcUiTextArea* GetPageEditor() const { return PageEditor; }
	UAcUiStateBlock* GetPageState() const { return PageState; }
	UAcUiButton* GetPreviousButton() const { return PreviousButton; }
	UAcUiButton* GetNextButton() const { return NextButton; }

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeConstruct() override;
	void NativeDestruct() override;

private:
	void ApplyTheme();
	void ApplyPage();
	/** Show or hide the text area, holding the domain's draft; true when what it shows changed. */
	bool ApplyEditor(bool bEditable);
	void ApplyFooter();
	void HandlePreviousClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleNextClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	/** The player typed on the page: the domain keeps what the page can hold, and the area shows that. */
	UFUNCTION()
	void HandleEditorTextChanged(const FText& Text);

	UPROPERTY(Transient) TObjectPtr<UAcBookDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiPage> Sheet = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> PageScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PageText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TruncatedNote = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> AuthorText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> PageState = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextArea> PageEditor = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PreviousButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> NextButton = nullptr;
	/** The book and page shown, so a new one starts from its top. */
	uint32 ShownGeneration = 0u;
	int32 ShownPage = INDEX_NONE;
	bool bShownBefore = false;
};
