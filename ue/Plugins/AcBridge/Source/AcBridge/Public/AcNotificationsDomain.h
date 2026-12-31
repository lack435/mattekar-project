#pragma once

#include "AcDomain.h"
#include "AcNotificationStack.h"
#include "AcNotificationsDomain.generated.h"

class UAcBridgeSubsystem;
class UAcNotificationsWidget;
class UAcUiModel;
class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
struct FAcUiSystemMessage;

/** A Mattekar line was posted (Post): Chat logs it as a screen line (review C9-2). */
DECLARE_MULTICAST_DELEGATE_OneParam(FAcOnNotificationPosted, const FText&);

/**
 * F6b: the game's messages centre-screen, as retail's spew box shows them. It shows every line the
 * game itself shows there (UAcUiModel::OnSystemMessage with bScreen, in the game's own words), and
 * the few lines Mattekar posts where the game has none (Post: a use the client refused before it
 * reached the server). Everything about using an item says its result here; a window's footer
 * carries only that window's own messages (ADR 0046 s4).
 *
 * Registered right after the window manager and before the Inventory and target mode, which post to
 * it (they cache it in Initialize).
 */
UCLASS()
class ACBRIDGE_API UAcNotificationsDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** A Mattekar line (C++ only: mods read OnSystemMessage and paint their own). It also reaches Chat. */
	void Post(const FText& Text, EAcNotificationSeverity Severity = EAcNotificationSeverity::Info,
		bool bShowOutsideWorld = false);
	/** Takes a line of Post's off the screen: what it asked for is answered. Chat keeps it. */
	void Withdraw(const FText& Text) { Stack.Withdraw(Text); }
	/** Broadcast once per Post, after the line is on the stack. */
	FAcOnNotificationPosted& OnPosted() { return Posted; }
	/**
	 * #10364: a line of Chat's that refuses the player's own action, while no chat window shows it (the chat domain
	 * decides). Chat has it already, so it is not posted there again.
	 */
	void ShowChatRefusal(const FString& Text);
	/** One line the game showed; screen lines only reach the stack. */
	void AddGameLine(const FAcUiSystemMessage& Message);

	const FAcNotificationStack& GetStack() const { return Stack; }
	/** Ages the lines as a frame would (tests; the tick does this in world). */
	void AdvanceForTesting(float Seconds) { Stack.Tick(Seconds); }

	/**
	 * The seam for a later filter or reword of the game's lines (F6b Q2: the game's wording for now).
	 * False drops the line: with the Inventory open, a refused gift is its footer's to say (#10470). Pure.
	 */
	static bool ShapeGameLine(const FAcUiSystemMessage& Message, bool bInventoryOpen, FText& OutText);

private:
	UFUNCTION()
	void HandleSystemMessage(const FAcUiSystemMessage& Message);
	void EnsureWidget();
	void TeardownWidget();
	void PresentRetailNotices();
	void ClearRetailNotices();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiModel> UiModel = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcNotificationsWidget> Widget = nullptr;

	FAcNotificationStack Stack;
	FAcNotificationStack RetailStack;
	TSharedPtr<IAcOriginalViewRetailWindow> RetailWindow;
	TWeakPtr<const IAcOriginalViewUiAppearance> RetailWindowAppearance;
	FAcOnNotificationPosted Posted;
};
