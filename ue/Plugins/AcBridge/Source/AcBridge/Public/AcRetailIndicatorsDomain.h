#pragma once

#include "AcDomain.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "AcRetailIndicatorsDomain.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBridgeSubsystem;
class UAcRetailDialogSurface;
class UAcRetailUiDomain;
class UAcRetailWindowSurface;
class UWorld;

/**
 * #5403: retail's floating indicators window (gmFloatyIndicatorsUI) on Original View's retail UI host
 * (re/wire/ui-indicators.md), drawn from the player's DATs. Its indicators take the states retail's give them: the
 * burden from the Inventory's encumbrance, the vitae from the character's, the mini-game from a game in progress, and
 * the link from the link status model, read every four seconds and flashing while it fails. The logoff button asks
 * retail's question and, on Yes, returns the character to the character list. Registered after the domains it reads;
 * the host places the window, shown or hidden by retail's saved layout (ADR 0010).
 */
UCLASS()
class ACBRIDGE_API UAcRetailIndicatorsDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** Open the shared Original View confirmation before leaving the world. */
	void RequestLogoffConfirmation();

	/** Whether the window stands on the host now. */
	bool IsShown() const { return Window.IsValid(); }

private:
	friend class FAcRetailIndicatorsTest;

	/** Retail's link state (gmUIElement_LinkStatusIndicator): good, late (yellow), failing (flashing) and lost (red). */
	enum class ELinkState : uint8
	{
		Good = 1,
		Late,
		Failing,
		Lost,
	};
	enum class EPage : uint8
	{
		Link,
		Vitae,
	};

	void Release();
	UAcRetailWindowSurface* EnsureSurface(UWorld& World);
	/** Each indicator's state from the models; Now (seconds) times the link's readings and its flashing. */
	void SyncIndicators(double Now);
	void SyncLink(double Now);
	void SyncLogoffQuestion(UAcRetailUiDomain& Host, const IAcOriginalViewUiAppearance& Appearance);
	void HandleButtonClicked(uint32 ElementId);
	void AnswerLogoffQuestion(uint32 Button);
	void TogglePage(EPage Page);
	void ClosePage(EPage Page);
	void ReleasePages();
	void SyncPage(UAcRetailUiDomain& Host, const IAcOriginalViewUiAppearance& Appearance, double Now);
	FString BuildPageText(EPage Page, const IAcOriginalViewUiAppearance& Appearance) const;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailDialogSurface> LogoffQuestion = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> LinkPageSurface = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> VitaePageSurface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> LinkPageWindow;
	TSharedPtr<IAcOriginalViewRetailWindow> VitaePageWindow;
	TOptional<EPage> ActivePage;
	double NextLinkPageRefresh = 0.0;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	/** The appearance the window was drawn from; a new one draws it again. */
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	/** The link state shown, when it was last read (unset for a window just built) and when it began failing. */
	ELinkState LinkState = ELinkState::Good;
	TOptional<double> LastLinkReading;
	double LinkFailingSince = 0.0;
	/** The logoff button's question is open (one at a time). */
	bool bLogoffAsked = false;
};
