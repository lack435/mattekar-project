#pragma once

#include "AcDomain.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "AcRetailEnvPanelDomain.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class FAcRetailSalvagePage;
class FAcRetailSlumlordPage;
class FAcRetailTradePage;
class FAcRetailVendorPage;
class UAcBridgeSubsystem;
class UAcRetailDialogSurface;
class UAcRetailWindowSurface;
class UDragDropOperation;
struct FAcUiExternalContainer;

/**
 * #5387, #5403: retail's floating environment panel (gmFloatyEnvPanelUI) on Original View's retail UI host
 * (re/wire/ui-env-panel.md). The panel shows one page at a time, and shows only while a page does; the page the game
 * opened last shows (the panel's RecvNotice_SetPanelVisibility). The loot page (gmExternalContainerUI) shows the open
 * container itself, its packs and the open container's items, drawn from the player's DATs; the vendor page
 * (gmVendorUI, FAcRetailVendorPage; re/wire/ui-vendor.md) the open vendor; the trade page (gmSecureTradeUI,
 * FAcRetailTradePage; re/wire/ui-trade.md) the open secure trade. A press selects an item, a double-click takes it
 * (except food in the standard Chest), and a drag carries it to the player's packs. A press on a pack opens it, and the close
 * button closes the container.
 * Registered after the inventory and the UI model it reads; the host places the window as it is handed over (ADR 0010).
 */
UCLASS()
class ACBRIDGE_API UAcRetailEnvPanelDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** Whether the panel stands on the host now. */
	bool IsShown() const { return bShown; }
	/**
	 * Whether the panel shows the page of the Mattekar panel PanelId now (ExternalContainer, Vendor, Trade,
	 * CraftingSalvage or HousingContext), for the panel probe (#5887).
	 */
	bool ShowsPanel(FName PanelId) const;
	/** The vendor page shows its Selling tab, now or when it next opens this tick. */
	void ShowVendorSelling();

private:
	friend class FAcRetailEnvPanelLootDragTest;
	friend class FAcRetailEnvPanelLootDoubleClickTest;
	friend class FAcRetailEnvPanelLootDepositTest;
	friend class FAcRetailEnvPanelVendorRefusalTest;
	friend class FAcRetailEnvPanelVendorSplitSellTest;
	friend class FAcRetailEnvPanelExamineTest;

	enum class EPage : uint8
	{
		None,
		Loot,
		Vendor,
		Trade,
		Salvage,
		Slumlord,
	};

	void Release();
	/** The page to show: the one the game opened last, else the other that is still open. */
	EPage ChoosePage(bool bLootOpen, int32 LootSession, bool bVendorOpen, int64 VendorIid, bool bTradeOpen,
		uint32 TradeSession, int64 SalvageSession, int64 SlumlordMarker);
	/** The vendor's type menu: its pop-up under the menu while it is open (re/wire/ui-panels.md, "Menus"). */
	void SyncMenuPopup(const IAcOriginalViewUiAppearance& Appearance);
	void HandlePressed(const FIntPoint& Pixel);
	/** The owned items a drag carries for sale: a pack's sellable contents, or the dragged items. */
	TArray<int64> FindDraggedForSale(const UDragDropOperation& Operation) const;
	bool HandleDragOver(const UDragDropOperation& Operation, const FIntPoint& Pixel);
	bool HandleDrop(UDragDropOperation& Operation, const FIntPoint& Pixel);
	/** The root or child pack under a loot drop, otherwise the container the item strip shows. */
	int64 FindLootDropDestination(const FIntPoint& Pixel) const;
	void SyncConfirmation(const IAcOriginalViewUiAppearance& Appearance);
	void AnswerConfirmation(uint32 Button);
	/** Hides the panel; the window stays built for the next page. */
	void HidePanel();
	void SyncLoot(const FAcUiExternalContainer& Container);
	/** The container the item list shows: one of the root's packs, else the root (retail's OpenFirstContainer). */
	int64 GetShownContainerIid(const FAcUiExternalContainer& Container) const;
	void HandleButton(uint32 ElementId);
	void HandleSlotPressed(uint32 ListId, int32 Index);
	void HandleSlotDoubleClicked(uint32 ListId, int32 Index);
	UDragDropOperation* BeginSlotDrag(uint32 ListId, int32 Index);
	/** A loot item or pack dragged out of the open container (#6725); none for the container's own slot. */
	UDragDropOperation* BeginLootDrag(uint32 ListId, int32 Index);
	int64 FindSlotIid(uint32 ListId, int32 Index) const;
	/** The item a slot of the shown page holds (0: none). */
	int64 FindShownSlotIid(uint32 ListId, int32 Index) const;
	/**
	 * #7127: a right press on an item slot of any page examines the item, as on retail's item lists; a right press in
	 * a target mode only leaves the mode (the targeted-use domain's press watcher).
	 */
	bool HandleRightPressed(const FIntPoint& Pixel);
	/** The pointer rests on a slot (0, INDEX_NONE: none): a loot stack's plural is asked for its tooltip. */
	void HandleSlotHovered(uint32 ListId, int32 Index);
	/** Tells the Inventory which item the hovered slot holds now, when that changed (the slot's item, a page change). */
	void RefreshHoveredStack();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> PopupSurface = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> PopupWindow;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailDialogSurface> CloseQuestion = nullptr;
	/** The appearance the window was drawn from; a new one draws it again. */
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	/** The items each list's slots hold, in slot order (0 for an empty slot). */
	TMap<uint32, TArray<int64>> SlotItems;
	/** The pack the item list shows (0: the container itself). */
	int64 ShownPackIid = 0;
	/** The container session the loot page shows; a new one opens on the container itself. */
	int32 ShownSession = 0;
	bool bShown = false;
	EPage ShownPage = EPage::None;
	/** The slot the pointer rests on (0, INDEX_NONE: none), and the item last told to the Inventory for it. */
	uint32 HoveredSlotList = 0;
	int32 HoveredSlotIndex = INDEX_NONE;
	int64 NotedHoveredIid = 0;
	/** The last container session and vendor seen open: a new one takes the panel (a vendor's refresh does not). */
	int32 SeenLootSession = 0;
	int64 SeenVendor = 0;
	uint32 SeenTradeSession = 0;
	int64 SeenSalvageSession = 0;
	int64 SeenSlumlordMarker = 0;
	TPimplPtr<FAcRetailVendorPage> VendorPage;
	TPimplPtr<FAcRetailTradePage> TradePage;
	TPimplPtr<FAcRetailSalvagePage> SalvagePage;
	TPimplPtr<FAcRetailSlumlordPage> SlumlordPage;
};
