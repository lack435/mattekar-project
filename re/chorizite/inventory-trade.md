# Inventory, Trade, and Vendor RE Reference

Scope: Inventory management, trade window, and vendor interaction structs + functions from the Chorizite C# bindings.

Source: `Chorizite.NativeClientBootstrapper/AcClient/Inventory.cs`, `Chorizite.NativeClientBootstrapper/AcClient/Trade.cs`, `Chorizite.NativeClientBootstrapper/AcClient/Vendor.cs`

---

## Structs

### InventoryPlacement

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | iid_ | UInt32 | unsigned int | item IID |
| 2 | loc_ | UInt32 | unsigned int | location mask |
| 3 | priority_ | UInt32 | unsigned int | placement priority |

### CObjectInventory

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | LongHashData | LongHashData | base (contains id) |
| 1 | _itemsList | IDList | IDList | items in this container |
| 2 | _containersList | IDList | IDList | child containers |
| 3 | _invPlacement | PackableList\<InventoryPlacement\> | PackableList\<InventoryPlacement\> | slot placement records |

### ShortCutData

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | index_ | int | int | slot index |
| 2 | objectID_ | UInt32 | unsigned int | item IID |
| 3 | spellID_ | UInt32 | unsigned int | spell ID (0 if item) |

### ShortCutManager

Offsets: OMIT -- `fixed int shortCuts_[18]` is a fixed 72-byte inline array.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | shortCuts_[18] | fixed int[18] | ShortCutData*[18] | packed as int; 18 slots total |

### CShortCutData

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | ShortCutData | ShortCutData | full base embed |

### PanelButtonInfo

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | button | UIElement* | UIElement* | pointer to button element |
| 1 | panelID | UInt32 | unsigned int | panel ID constant |

### gmToolbarUI

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | UI base |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | notice base |
| 2 | a2 | ItemListDragHandler | ItemListDragHandler | drag base |
| 3 | m_buttonInfoArray | SmartArray\<PanelButtonInfo\> | SmartArray\<PanelButtonInfo,1\> | panel button entries |
| 4 | m_pUseObjectButton | UIElement* | UIElement* | |
| 5 | m_pExamineObjectButton | UIElement* | UIElement* | |
| 6 | m_pSelObjectField | UIElement* | UIElement* | |
| 7 | m_pSelObjectName | UIElement_Text* | UIElement_Text* | |
| 8 | m_pSelObjectHealthMeter | UIElement_Meter* | UIElement_Meter* | |
| 9 | m_pSelObjectManaMeter | UIElement_Meter* | UIElement_Meter* | |
| 10 | m_pStackSizeEntryBox | UIElement_Text* | UIElement_Text* | |
| 11 | m_pStackSizeSlider | UIElement_Scrollbar* | UIElement_Scrollbar* | |
| 12 | m_pInventoryButtonDragOverlay | UIElement* | UIElement* | |
| 13 | m_iidSelectedObject | UInt32 | unsigned int | selected item IID |
| 14 | m_shortcutSlots | SmartArray\<PTR\<UIElement_ItemList\>\> | SmartArray\<UIElement_ItemList*,1\> | shortcut slot elements |
| 15 | m_lastShortcutNumDragged | UInt32 | unsigned int | |
| 16 | m_bToolbarActive | Byte | bool | |
| 17 | m_idAmmoObject | UInt32 | unsigned int | current ammo IID |

### gmFloatyToolbarUI

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | gmToolbarUI | gmToolbarUI | full base embed |
| 1 | m_eWindowID | UInt32 | unsigned int | |
| 2 | m_pTopBorder | UIElement* | UIElement* | |
| 3 | m_pLeftBorder | UIElement* | UIElement* | |
| 4 | m_pBottomBorder | UIElement* | UIElement* | |
| 5 | m_pRightBorder | UIElement* | UIElement* | |
| 6 | m_pTopLeftCorner | UIElement* | UIElement* | |
| 7 | m_pTopRightCorner | UIElement* | UIElement* | |
| 8 | m_pBottomLeftCorner | UIElement* | UIElement* | |
| 9 | m_pBottomRightCorner | UIElement* | UIElement* | |
| 10 | m_pTopBorder_Locked | UIElement* | UIElement* | |
| 11 | m_pLeftBorder_Locked | UIElement* | UIElement* | |
| 12 | m_pBottomBorder_Locked | UIElement* | UIElement* | |
| 13 | m_pRightBorder_Locked | UIElement* | UIElement* | |
| 14 | m_pTopLeftCorner_Locked | UIElement* | UIElement* | |
| 15 | m_pTopRightCorner_Locked | UIElement* | UIElement* | |
| 16 | m_pBottomLeftCorner_Locked | UIElement* | UIElement* | |
| 17 | m_pBottomRightCorner_Locked | UIElement* | UIElement* | |

### gm3DItemsUI

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | m_contentsText | UIElement_Text* | UIElement_Text* | |
| 3 | m_itemList | UIElement_ItemList* | UIElement_ItemList* | |

### gmBackpackUI

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | m_burdenText | UIElement_Text* | UIElement_Text* | |
| 3 | m_burdenMeter | UIElement_Meter* | UIElement_Meter* | |
| 4 | m_topContainer | UIElement_ItemList* | UIElement_ItemList* | |
| 5 | m_containerList | UIElement_ItemList* | UIElement_ItemList* | |

### gmPaperDollUI

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | a2 | QualityChangeHandler | QualityChangeHandler | |
| 3 | a3 | ItemListDragHandler | ItemListDragHandler | |
| 4 | m_neckSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 5 | m_leftWristSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 6 | m_leftRingSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 7 | m_rightWristSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 8 | m_rightRingSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 9 | m_weaponReadySlot | UIElement_ItemList* | UIElement_ItemList* | |
| 10 | m_ammoReadySlot | UIElement_ItemList* | UIElement_ItemList* | |
| 11 | m_shieldReadySlot | UIElement_ItemList* | UIElement_ItemList* | |
| 12 | m_clothesPantsSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 13 | m_clothesShirtSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 14 | m_trinketOneSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 15 | m_cloakSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 16 | m_sigilOneSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 17 | m_sigilTwoSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 18 | m_sigilThreeSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 19 | m_headSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 20 | m_chestSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 21 | m_abdomenSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 22 | m_upperArmSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 23 | m_lowerArmSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 24 | m_handSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 25 | m_upperLegSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 26 | m_lowerLegSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 27 | m_footSlot | UIElement_ItemList* | UIElement_ItemList* | |
| 28 | m_pInventoryObject | CPhysicsObj* | CPhysicsObj* | 3D inventory object |
| 29 | m_pPaperDoll | UIElement_Viewport* | UIElement_Viewport* | 3D viewport |
| 30 | m_didAnimation | UInt32 | unsigned int | |
| 31 | m_dragIcon | UIElement* | UIElement* | |
| 32 | m_paperDollDragMask | UIElement* | UIElement* | |
| 33 | m_paperDollDragOverlay | UIElement* | UIElement* | |
| 34 | m_sigilOneItem | UIElement* | UIElement* | |
| 35 | m_sigilTwoItem | UIElement* | UIElement* | |
| 36 | m_sigilThreeItem | UIElement* | UIElement* | |
| 37 | m_SlotCheckbox | UIElement_Button* | UIElement_Button* | |
| 38 | m_clickMap | RenderSurface* | RenderSurface* | hit-test surface |
| 39 | m_cFlipCount | UInt32 | unsigned int | |
| 40 | m_timeNextFlip | Double | long double | 8 bytes -- offsets non-trivial from here |
| 41 | m_selectionMask | UInt32 | unsigned int | body-part selection bitmask |

### gmInventoryUI

Handler ID: 5100018

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | m_paperDollUI | gmPaperDollUI* | gmPaperDollUI* | |
| 3 | m_backpackUI | gmBackpackUI* | gmBackpackUI* | |
| 4 | m_3DItemsUI | gm3DItemsUI* | gm3DItemsUI* | |
| 5 | m_titleText | UIElement_Text* | UIElement_Text* | |

### gmExternalContainerUI

Handler ID: 5100025

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | a2 | ObjectRangeHandler | ObjectRangeHandler | auto-close on range exit |
| 3 | a3 | ItemListDragHandler | ItemListDragHandler | |
| 4 | m_topContainer | UIElement_ItemList* | UIElement_ItemList* | |
| 5 | m_containerList | UIElement_ItemList* | UIElement_ItemList* | |
| 6 | m_itemList | UIElement_ItemList* | UIElement_ItemList* | |
| 7 | groundObjectID | UInt32 | unsigned int | IID of ground chest/container |

### AppraisalSystem

No instance fields; utility static functions only (see functions table).

---

### Trade

Offsets: OMIT -- contains Double (8-byte) `_stamp`.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | _self_list | PackableList\<ContentProfile\> | PackableList\<ContentProfile\> | this player's offered items |
| 2 | _partner_list | PackableList\<ContentProfile\> | PackableList\<ContentProfile\> | partner's offered items |
| 3 | _partner | UInt32 | unsigned int | partner IID |
| 4 | _stamp | Double | long double (8 bytes) | timestamp from server |
| 5 | _status | UInt32 | unsigned int | trade status |
| 6 | _initiator | int | int | initiator flag |
| 7 | _accepted | int | int | self accepted flag |
| 8 | _p_accepted | int | int | partner accepted flag |

### ClientTradeSystem

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | ClientSystem | ClientSystem | base system |
| 1 | m_cTurbineRefCount | Turbine_RefCount | Turbine_RefCount | ref-counting base |
| 2 | m_pTrade | Trade* | Trade* | active trade object |
| 3 | m_iidTradeInitiator | UInt32 | unsigned int | |
| 4 | m_iidTradePartner | UInt32 | unsigned int | |
| 5 | attemptTradeToPlayerID | UInt32 | unsigned int | pending outgoing trade player |
| 6 | attemptTradeObjectID | UInt32 | unsigned int | pending outgoing trade item |

### ContentProfile

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | m_iid | UInt32 | unsigned int | item IID |
| 2 | m_uContainerProperties | UInt32 | unsigned int | container property flags |

### gmSecureTradeUI

Handler ID: retrieved via `GlobalEventHandler.geh->ResolveHandler(5100083)`

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | a2 | ObjectRangeHandler | ObjectRangeHandler | auto-close on range exit |
| 3 | a3 | ItemListDragHandler | ItemListDragHandler | |
| 4 | m_pTradeButton | UIElement_Button* | UIElement_Button* | |
| 5 | m_pSelfPlayerName | UIElement_Text* | UIElement_Text* | |
| 6 | m_pSelfTotalItemsLabel | UIElement_Text* | UIElement_Text* | |
| 7 | m_pSelfItemsList | UIElement_ItemList* | UIElement_ItemList* | |
| 8 | m_pOtherTradeStatusIndicator | UIElement* | UIElement* | partner accept indicator |
| 9 | m_pOtherPlayerName | UIElement_Text* | UIElement_Text* | |
| 10 | m_pOtherTotalItemsLabel | UIElement_Text* | UIElement_Text* | |
| 11 | m_pOtherItemsList | UIElement_ItemList* | UIElement_ItemList* | |
| 12 | m_pClearAllItemsButton | UIElement_Button* | UIElement_Button* | |
| 13 | splitItemID | UInt32 | unsigned int | item being stack-split |
| 14 | splitItemClassID | UInt32 | unsigned int | |
| 15 | splitItemStackSize | UInt32 | unsigned int | |

---

### VendorProfile

Offsets: OMIT -- contains `PStringBase<char>` (variable-size embedded string struct).

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | PackObj | PackObj | base |
| 1 | item_types | UInt32 | unsigned int | ITEM_TYPE bitmask of accepted items |
| 2 | min_value | int | int | min value vendor will buy |
| 3 | max_value | int | int | max value vendor will buy |
| 4 | magic | int | int | magic acceptance flag |
| 5 | buy_price | Single | float | buy multiplier |
| 6 | sell_price | Single | float | sell multiplier |
| 7 | trade_id | UInt32 | unsigned int | alt-currency data ID |
| 8 | trade_num | int | int | alt-currency count required |
| 9 | trade_name | AC1Legacy.PStringBase\<char\> | AC1Legacy::PStringBase\<char\> | alt-currency name |

### gmVendorUI

Handler ID: retrieved via `GlobalEventHandler.geh->ResolveHandler(5100056)`

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | UIElement_Field | UIElement_Field | |
| 1 | a1 | gmNoticeHandler | gmNoticeHandler | |
| 2 | a2 | QualityChangeHandler | QualityChangeHandler | |
| 3 | a3 | ObjectRangeHandler | ObjectRangeHandler | auto-close on range exit |
| 4 | m_vendorPanel | UIElement_Panel* | UIElement_Panel* | |
| 5 | shopVendorID | UInt32 | unsigned int | current vendor IID |
| 6 | shopVendorProfile | VendorProfile* | VendorProfile* | vendor buy/sell settings |
| 7 | shopItemProfileList | PackableList\<ItemProfile\>* | PackableList\<ItemProfile\>* | server item list |
| 8 | m_buyList | PackableList\<ItemProfile\> | PackableList\<ItemProfile\> | items queued to buy |
| 9 | m_sellList | PackableList\<ItemProfile\> | PackableList\<ItemProfile\> | items queued to sell |
| 10 | m_itemsUI | VendorItemsUI* | VendorItemsUI* | shop browse sub-panel |
| 11 | m_buyUI | VendorBuyUI* | VendorBuyUI* | buy sub-panel |
| 12 | m_sellUI | VendorSellUI* | VendorSellUI* | sell sub-panel |
| 13 | m_totalValue | int | int | total transaction value |
| 14 | m_last_sale | int | int | |

### VendorSubUI

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | VendorSubUI.Vtbl* | vtable* | virtual dispatch |
| 1 | m_parent | gmVendorUI* | gmVendorUI* | owning vendor panel |

#### VendorSubUI Vtbl

| # | name | C++ signature |
|---|------|--------------|
| 0 | OpenVendor | void (VendorSubUI*, bool) |
| 1 | CloseVendor | void (VendorSubUI*) |
| 2 | HandleSetSelectedItem | void (VendorSubUI*, unsigned int, unsigned int) |

### VendorItemsUI

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | VendorSubUI | VendorSubUI | base (vtbl + m_parent) |
| 1 | m_shopList | UIElement_ItemList* | UIElement_ItemList* | vendor item list |
| 2 | m_itemTypeMenu | UIElement_Menu* | UIElement_Menu* | type filter dropdown |
| 3 | m_itemNameText | UIElement_Text* | UIElement_Text* | |
| 4 | m_itemCostText | UIElement_Text* | UIElement_Text* | |
| 5 | m_buyButton | UIElement* | UIElement* | |
| 6 | m_addButton | UIElement* | UIElement* | add-to-buy-list button |
| 7 | m_numTypeFilters | int | int | number of type filter entries |

### VendorBuyUI

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | VendorSubUI | VendorSubUI | base |
| 1 | m_buyShopList | UIElement_ItemList* | UIElement_ItemList* | pending purchase list |
| 2 | m_buyListText | UIElement_Text* | UIElement_Text* | |
| 3 | m_buyPurseText | UIElement_Text* | UIElement_Text* | current purse display |
| 4 | m_buyItemButton | UIElement* | UIElement* | |
| 5 | m_buyAllButton | UIElement* | UIElement* | |
| 6 | m_buyClearItemButton | UIElement* | UIElement* | |
| 7 | m_buyClearListButton | UIElement* | UIElement* | |
| 8 | m_transactionValue | int | int | total cost of buy list |

### VendorSellUI

Offsets: OMIT -- contains `Int16` (`m_splitItemStackSize`).

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | a0 | VendorSubUI | VendorSubUI | base |
| 1 | a1 | ItemListDragHandler | ItemListDragHandler | drag support |
| 2 | m_sellShopList | UIElement_ItemList* | UIElement_ItemList* | pending sell list |
| 3 | m_sellListText | UIElement_Text* | UIElement_Text* | |
| 4 | m_sellPurseText | UIElement_Text* | UIElement_Text* | |
| 5 | m_sellItemButton | UIElement* | UIElement* | |
| 6 | m_sellAllButton | UIElement* | UIElement* | |
| 7 | m_sellClearItemButton | UIElement* | UIElement* | |
| 8 | m_sellClearListButton | UIElement* | UIElement* | |
| 9 | m_transactionValue | int | int | |
| 10 | m_splitItem | UIElement_UIItem* | UIElement_UIItem* | item being stack-split |
| 11 | m_splitItemClassID | UInt32 | unsigned int | |
| 12 | m_splitItemStackSize | Int16 | short | 2-byte field |

### ShopSystem

No instance fields; static utility only.

---

## Functions

### InventoryPlacement

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| DetermineHigherPriority (static) | 0x004A4820 | 0x0A4820 | cdecl | InventoryPlacement* (InventoryPlacement*, InventoryPlacement*, unsigned int) |
| Pack | 0x004A3880 | 0x0A3880 | thiscall | unsigned int (void**, unsigned int) |
| UnPack | 0x004A38C0 | 0x0A38C0 | thiscall | int (void**, unsigned int) |

### CObjectInventory

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x006B5BC0 | 0x2B5BC0 | thiscall | void (unsigned int _objectID) |

### ShortCutData

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor (index,objectID,spellID) | 0x005D6730 | 0x1D6730 | thiscall | void (int, unsigned int, unsigned int) |
| __Ctor () | 0x005D6750 | 0x1D6750 | thiscall | void () |

### ShortCutManager

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x005D6880 | 0x1D6880 | thiscall | void () |
| AddShortCut | 0x005D68A0 | 0x1D68A0 | thiscall | int (ShortCutData*) |
| Destroy | 0x005D6770 | 0x1D6770 | thiscall | void () |
| Pack | 0x005D6820 | 0x1D6820 | thiscall | unsigned int (void**, unsigned int) |
| RemoveShortCut | 0x005D67A0 | 0x1D67A0 | thiscall | void (int index) |
| UnPack | 0x005D6930 | 0x1D6930 | thiscall | int (void**, unsigned int) |
| pack_size | 0x005D67D0 | 0x1D67D0 | thiscall | unsigned int () |

### CShortCutData

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x0059B5B0 | 0x19B5B0 | thiscall | void (int, unsigned int, unsigned int) |

### gmToolbarUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004BE3A0 | 0x0BE3A0 | thiscall | void (LayoutDesc*, ElementDesc*) |
| AddShortcut | 0x004BE630 | 0x0BE630 | thiscall | void (unsigned int _itemID, int _slot, bool _broadcast) |
| Create (static) | 0x004BE550 | 0x0BE550 | cdecl | UIElement* (LayoutDesc*, ElementDesc*) |
| CreateShortcutToItem | 0x004BE750 | 0x0BE750 | thiscall | void (unsigned int, int, bool, bool) |
| DynamicCast | 0x004BE460 | 0x0BE460 | thiscall | UIElement* (unsigned int) |
| FlushShortcuts | 0x004BE0B0 | 0x0BE0B0 | thiscall | void () |
| GetFirstEmptyShortcutToTheRightOf | 0x004BE1F0 | 0x0BE1F0 | thiscall | int (unsigned int) |
| GetUIElementType | 0x004BE480 | 0x0BE480 | thiscall | unsigned int () |
| HandleDropRelease | 0x004BF450 | 0x0BF450 | thiscall | void (UIElementMessageInfo*) |
| HandleInventoryButtonDragOver | 0x004BDE10 | 0x0BDE10 | thiscall | void (UIElement*) |
| HandleSelectionChanged | 0x004C0010 | 0x0C0010 | thiscall | void () |
| InitShortcutArray | 0x004BE9E0 | 0x0BE9E0 | thiscall | void () |
| IsShortcutEligible | 0x004BDE60 | 0x0BDE60 | thiscall | bool (ACCWeenieObject*) |
| IsShortcutSlotAvailable | 0x004BE270 | 0x0BE270 | thiscall | bool (int) |
| ListenToElementMessage | 0x004BFB20 | 0x0BFB20 | thiscall | UIElementMessageListenResult (UIElementMessageInfo*) |
| ListenToGlobalMessage | 0x004BF170 | 0x0BF170 | thiscall | void (unsigned int, int) |
| OnItemListDragOver | 0x004BDDE0 | 0x0BDDE0 | thiscall | bool (UIElement_UIItem*, unsigned int, unsigned int, DropItemFlags) |
| PostInit | 0x004BF710 | 0x0BF710 | thiscall | void () |
| RecvNotice_AddShortcut | 0x004BF620 | 0x0BF620 | thiscall | void (unsigned int, int) |
| RecvNotice_FullMergingItem | 0x004BF640 | 0x0BF640 | thiscall | void (unsigned int, unsigned int) |
| RecvNotice_ItemAttributesChanged | 0x004C0580 | 0x0C0580 | thiscall | void (unsigned int, unsigned int) |
| RecvNotice_ItemListBeginDrag | 0x004BE5C0 | 0x0BE5C0 | thiscall | void (UIElement*, int) |
| RecvNotice_PlayerDescReceived | 0x004C0610 | 0x0C0610 | thiscall | void (CACQualities*, CPlayerModule*) |
| RecvNotice_RemoveShortcut | 0x004BE580 | 0x0BE580 | thiscall | void (unsigned int) |
| RecvNotice_SelectionChanged | 0x004C0600 | 0x0C0600 | thiscall | void () |
| RecvNotice_ServerSaysMoveItem | 0x004BFF40 | 0x0BFF40 | thiscall | void (uint,uint,uint,uint,uint,int,uint,uint) |
| RecvNotice_SetCombatMode | 0x004BE2A0 | 0x0BE2A0 | thiscall | void (COMBAT_MODE) |
| RecvNotice_SetPanelVisibility | 0x004BDF90 | 0x0BDF90 | thiscall | void (unsigned int, bool) |
| RecvNotice_SplitStack | 0x004BDF30 | 0x0BDF30 | thiscall | void (unsigned int) |
| RecvNotice_UpdateItemMana | 0x004BDD50 | 0x0BDD50 | thiscall | void (unsigned int, float, bool) |
| RecvNotice_UpdateObjectHealth | 0x004BDDA0 | 0x0BDDA0 | thiscall | void (unsigned int, float) |
| RecvNotice_UseShortcut | 0x004BE5A0 | 0x0BE5A0 | thiscall | void (int) |
| Register (static) | 0x004BE730 | 0x0BE730 | cdecl | void () |
| RemoveShortcut | 0x004BE0E0 | 0x0BE0E0 | thiscall | int (unsigned int, bool) |
| RemoveShortcutInSlotNum | 0x004BE180 | 0x0BE180 | thiscall | unsigned int (int, bool) |
| UpdateAmmoID | 0x004BFEA0 | 0x0BFEA0 | thiscall | void () |
| UpdateAmmoNumber | 0x004BF670 | 0x0BF670 | thiscall | void () |
| UpdateFromPlayerDesc | 0x004C04A0 | 0x0C04A0 | thiscall | void () |
| UseShortcut | 0x004BDFE0 | 0x0BDFE0 | thiscall | void (int, bool) |

### gmFloatyToolbarUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Register (static) | 0x004D0450 | 0x0D0450 | cdecl | void () |

Note: all other gmFloatyToolbarUI functions are 0xDEADBEEF (unverified). Candidate .text addresses are listed in the source comments -- see Inventory.cs lines 267-303 for mangled names.

### gm3DItemsUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| Create (static) | 0x004A7440 | 0x0A7440 | cdecl | UIElement* (LayoutDesc*, ElementDesc*) |
| DynamicCast | 0x004A7410 | 0x0A7410 | thiscall | UIElement* (unsigned int) |
| GetUIElementType | 0x004A7430 | 0x0A7430 | thiscall | unsigned int () |
| PostInit | 0x004A7510 | 0x0A7510 | thiscall | void () |
| Register (static) | 0x004A74F0 | 0x0A74F0 | cdecl | void () |

### gmBackpackUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004A70E0 | 0x0A70E0 | thiscall | void (LayoutDesc*, ElementDesc*) |
| Create (static) | 0x004A7160 | 0x0A7160 | cdecl | UIElement* (LayoutDesc*, ElementDesc*) |
| DynamicCast | 0x004A7130 | 0x0A7130 | thiscall | UIElement* (unsigned int) |
| GetUIElementType | 0x004A7150 | 0x0A7150 | thiscall | unsigned int () |
| PostInit | 0x004A72E0 | 0x0A72E0 | thiscall | void () |
| RecvNotice_LoadChanged | 0x004A73F0 | 0x0A73F0 | thiscall | void (float) |
| RecvNotice_PlayerDescReceived | 0x004A73B0 | 0x0A73B0 | thiscall | void (CACQualities*, CPlayerModule*) |
| Register (static) | 0x004A71F0 | 0x0A71F0 | cdecl | void () |
| SetLoadLevel | 0x004A7210 | 0x0A7210 | thiscall | void (long double) |

### gmPaperDollUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004A4430 | 0x0A4430 | thiscall | void (LayoutDesc*, ElementDesc*) |
| AcceptDragObject | 0x004A3E80 | 0x0A3E80 | thiscall | bool (unsigned int, unsigned int*, UI_SLOT_SIDE*) |
| AcceptPaperDollDragObject | 0x004A4DE0 | 0x0A4DE0 | thiscall | bool (unsigned int) |
| ApplyPartSelectionLighting | 0x004A4010 | 0x0A4010 | thiscall | void (unsigned int, float, float) |
| BeginPartSelectionLighting | 0x004A4FC0 | 0x0A4FC0 | thiscall | void (unsigned int) |
| Create (static) | 0x004A45B0 | 0x0A45B0 | cdecl | UIElement* (LayoutDesc*, ElementDesc*) |
| CreateClickMap | 0x004A4BC0 | 0x0A4BC0 | thiscall | void () |
| DynamicCast | 0x004A3B30 | 0x0A3B30 | thiscall | UIElement* (unsigned int) |
| EndPartSelectionLighting | 0x004A3FE0 | 0x0A3FE0 | thiscall | void () |
| GetLocationInfoFromElementID | 0x004A3B60 | 0x0A3B60 | thiscall | void (unsigned int, unsigned int*, UI_SLOT_SIDE*) |
| GetPaperDollItemUnderMouse | 0x004A4C90 | 0x0A4C90 | thiscall | unsigned int (int, int) |
| GetSelectionMaskFromObject | 0x004A4EC0 | 0x0A4EC0 | thiscall | unsigned int (unsigned int) |
| GetUIElementType | 0x004A3B50 | 0x0A3B50 | thiscall | unsigned int () |
| GetUpperInvObj | 0x004A4AC0 | 0x0A4AC0 | thiscall | unsigned int (unsigned int) |
| HandleDropRelease | 0x004A50F0 | 0x0A50F0 | thiscall | void (UIElementMessageInfo*) |
| HandlePaperDollDragOver | 0x004A3DE0 | 0x0A3DE0 | thiscall | void (UIElement*) |
| ListenToElementMessage | 0x004A5FA0 | 0x0A5FA0 | thiscall | UIElementMessageListenResult (UIElementMessageInfo*) |
| ListenToGlobalMessage | 0x004A5020 | 0x0A5020 | thiscall | void (unsigned int, int) |
| OnItemListDragOver | 0x004A45E0 | 0x0A45E0 | thiscall | bool (UIElement_UIItem*, unsigned int, unsigned int, DropItemFlags) |
| OnQualityChanged | 0x004A4800 | 0x0A4800 | thiscall | void (CWeenieObject*, StatType, unsigned int) |
| PostInit | 0x004A56D0 | 0x0A56D0 | thiscall | void () |
| PrepareDragIcon | 0x004A48F0 | 0x0A48F0 | thiscall | bool (unsigned int) |
| RecvNotice_PlayerDescReceived | 0x004A4750 | 0x0A4750 | thiscall | void (CACQualities*, CPlayerModule*) |
| RecvNotice_PlayerObjDescChanged | 0x004A46C0 | 0x0A46C0 | thiscall | void () |
| RecvNotice_SetSelectedItem | 0x004A51E0 | 0x0A51E0 | thiscall | void (unsigned int, unsigned int) |
| RedressCreature | 0x004A3F30 | 0x0A3F30 | thiscall | void () |
| Register (static) | 0x004A48D0 | 0x0A48D0 | cdecl | void () |
| RemakeCharacterInventory | 0x004A6930 | 0x0A6930 | thiscall | bool () |
| ServerSaysMoveItem | 0x004A6810 | 0x0A6810 | thiscall | void (uint,uint,uint,uint,uint,int,uint,uint) |
| SetUIItemIntoLocation | 0x004A6300 | 0x0A6300 | thiscall | void (unsigned int, unsigned int) |
| UpdateAetheria | 0x004A41C0 | 0x0A41C0 | thiscall | void (CWeenieObject*) |
| UpdateForRace | 0x004A4240 | 0x0A4240 | thiscall | void (unsigned int heritage) |
| UpdateItemSlotTooltip | 0x004A5200 | 0x0A5200 | thiscall | void (UIElement_ItemList*, unsigned int) |
| UpdatePartSelectionLighting | 0x004A46D0 | 0x0A46D0 | thiscall | void () |

### gmInventoryUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004A69E0 | 0x0A69E0 | thiscall | void (LayoutDesc*, ElementDesc*) |
| Create (static) | 0x004A6A60 | 0x0A6A60 | cdecl | UIElement* (LayoutDesc*, ElementDesc*) |
| DynamicCast | 0x004A6A30 | 0x0A6A30 | thiscall | UIElement* (unsigned int) |
| GetUIElementType | 0x004A6A50 | 0x0A6A50 | thiscall | unsigned int () |
| PostInit | 0x004A6CB0 | 0x0A6CB0 | thiscall | void () |
| RecvNotice_EndPendingInPlayer | 0x004A6C20 | 0x0A6C20 | thiscall | void () |
| RecvNotice_ItemAttributesChanged | 0x004A6B80 | 0x0A6B80 | thiscall | void (unsigned int, unsigned int) |
| RecvNotice_NewParentContainer | 0x004A7000 | 0x0A7000 | thiscall | void (unsigned int) |
| RecvNotice_OpenContainedContainer | 0x004A6DF0 | 0x0A6DF0 | thiscall | void (unsigned int) |
| RecvNotice_PlayerDescReceived | 0x004A6F30 | 0x0A6F30 | thiscall | void (CACQualities*, CPlayerModule*) |
| RecvNotice_ServerSaysMoveItem | 0x004A6BB0 | 0x0A6BB0 | thiscall | void (uint,uint,uint,uint,uint,int,uint,uint) |
| RecvNotice_SetDisplayInventory | 0x004A6AC0 | 0x0A6AC0 | thiscall | void (int) |
| RecvNotice_ShowPendingInPlayer | 0x004A6EC0 | 0x0A6EC0 | thiscall | void (unsigned int) |
| RecvNotice_UpdateCharacterInformation | 0x004A6A90 | 0x0A6A90 | thiscall | void (CACQualities*) |
| Register (static) | 0x004A6DD0 | 0x0A6DD0 | cdecl | void () |

### gmExternalContainerUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004CC930 | 0x0CC930 | thiscall | void (LayoutDesc*, ElementDesc*) |
| CloseCurrentContainer | 0x004CC8A0 | 0x0CC8A0 | thiscall | void () |
| Create (static) | 0x004CCB10 | 0x0CCB10 | cdecl | UIElement* (LayoutDesc*, ElementDesc*) |
| DragItemAcceptable | 0x004CC750 | 0x0CC750 | thiscall | bool (unsigned int, bool) |
| DynamicCast | 0x004CC690 | 0x0CC690 | thiscall | UIElement* (unsigned int) |
| GetUIElementType | 0x004CC6B0 | 0x0CC6B0 | thiscall | unsigned int () |
| ListenToElementMessage | 0x004CC6C0 | 0x0CC6C0 | thiscall | UIElementMessageListenResult (UIElementMessageInfo*) |
| OnItemListDragOver | 0x004CCB70 | 0x0CCB70 | thiscall | bool (UIElement_UIItem*, unsigned int, unsigned int, DropItemFlags) |
| OnObjectRangeExit | 0x004CC900 | 0x0CC900 | thiscall | void (unsigned int) |
| OnVisibilityChanged | 0x004CCB40 | 0x0CCB40 | thiscall | void (bool) |
| PostInit | 0x004CC9D0 | 0x0CC9D0 | thiscall | void () |
| RecvNotice_ServerSaysMoveItem | 0x004CC720 | 0x0CC720 | thiscall | void (uint,uint,uint,uint,uint,int,uint,uint) |
| RecvNotice_SetGroundObject | 0x004CCBC0 | 0x0CCBC0 | thiscall | void (unsigned int) |
| RecvNotice_StopViewingObject | 0x004CC6F0 | 0x0CC6F0 | thiscall | void (unsigned int) |
| Register (static) | 0x004CCBD0 | 0x0CCBD0 | cdecl | void () |
| SetGroundObject | 0x004CC7C0 | 0x0CC7C0 | thiscall | void (unsigned int) |

### AppraisalSystem

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| AttunedStatusToString | 0x005B5900 | 0x1B5900 | cdecl | int (AttunedStatusEnum, PStringBase\<char\>*) |
| BondedStatusToString | 0x005B5930 | 0x1B5930 | cdecl | int (BondedStatusEnum, PStringBase\<char\>*) |
| ClothingPriorityToString | 0x005B5FE0 | 0x1B5FE0 | cdecl | int (unsigned int, PStringBase\<char\>*) |
| DamageResistanceToString | 0x005B6540 | 0x1B6540 | cdecl | int (DAMAGE_TYPE, int, float, PStringBase\<char\>*) |
| DamageTypeToString | 0x005B52B0 | 0x1B52B0 | cdecl | unsigned int (DAMAGE_TYPE, char*, unsigned int) |
| InqCreatureDisplayName | 0x005B6A90 | 0x1B6A90 | cdecl | int (unsigned int, PStringBase\<char\>*) |
| InqGenderDisplayName | 0x005B5870 | 0x1B5870 | cdecl | int (unsigned int, PStringBase\<char\>*) |
| InqGenderHeritageDisplay | 0x005B6B90 | 0x1B6B90 | cdecl | int (unsigned int, unsigned int, unsigned int, PStringBase\<char\>*) |
| InqHeritageGroupDisplayName | 0x005B57C0 | 0x1B57C0 | cdecl | int (unsigned int, PStringBase\<char\>*) |
| InqMaterialName | 0x005B5690 | 0x1B5690 | cdecl | int (unsigned int, PStringBase\<char\>*) |
| InqPluralizedGemName | 0x005B68B0 | 0x1B68B0 | cdecl | int (unsigned int, PStringBase\<char\>*) |
| InqWorkmanshipAdjective | 0x005B5990 | 0x1B5990 | cdecl | int (unsigned int, PStringBase\<char\>*, int) |
| LockpickSuccessPercentToString | 0x005B56B0 | 0x1B56B0 | cdecl | int (int, PStringBase\<char\>*) |
| SkillToString | 0x005B5AE0 | 0x1B5AE0 | cdecl | int (unsigned int, PStringBase\<char\>*) |
| WeaponTimeToString | 0x005B5A20 | 0x1B5A20 | cdecl | void (int, PStringBase\<char\>*) |

---

### Trade

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x005BB6A0 | 0x1BB6A0 | thiscall | void () |
| AddItem (list overload) | 0x005BB2F0 | 0x1BB2F0 | thiscall | int (unsigned int, PackableList\<ContentProfile\>*, unsigned int) |
| AddItem (id overload) | 0x005BB450 | 0x1BB450 | thiscall | int (unsigned int, unsigned int, unsigned int) |
| GetNumContainers | 0x005BB1E0 | 0x1BB1E0 | thiscall | unsigned int () |
| GetNumItems | 0x005BB1C0 | 0x1BB1C0 | thiscall | unsigned int () |
| GetNumPartnerContainers | 0x005BB220 | 0x1BB220 | thiscall | unsigned int () |
| GetNumPartnerItems | 0x005BB200 | 0x1BB200 | thiscall | unsigned int () |
| GetPackSize | 0x005BB060 | 0x1BB060 | thiscall | unsigned int () |
| IsPartnerTradingItem | 0x005BB0E0 | 0x1BB0E0 | thiscall | int (unsigned int) |
| Pack | 0x005BB130 | 0x1BB130 | thiscall | unsigned int (void**, unsigned int) |
| Register | 0x005BB030 | 0x1BB030 | thiscall | int (unsigned int partner, long double stamp) |
| RemoveItem | 0x005BB4E0 | 0x1BB4E0 | thiscall | int (unsigned int, unsigned int) |
| Reset | 0x005BB570 | 0x1BB570 | thiscall | int () |
| UnPack | 0x005BB5A0 | 0x1BB5A0 | thiscall | int (void**, unsigned int) |

### ClientTradeSystem

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x0056EB10 | 0x16EB10 | thiscall | void () |
| AcceptTrade | 0x0056E7A0 | 0x16E7A0 | thiscall | void () |
| AddItemToSelfTradeList | 0x0056E780 | 0x16E780 | thiscall | void (unsigned int, int) |
| AddPartnerItem | 0x0056EEB0 | 0x16EEB0 | thiscall | bool (unsigned int, unsigned int) |
| AttemptToOpenTradeNegotiations | 0x0056EC90 | 0x16EC90 | thiscall | bool (unsigned int) |
| AttemptToTradeItem | 0x0056ED30 | 0x16ED30 | thiscall | void (unsigned int, unsigned int) |
| CloseTradeNegotiations | 0x0056E7E0 | 0x16E7E0 | thiscall | void () |
| DeclineTrade | 0x0056E7C0 | 0x16E7C0 | thiscall | void () |
| GetItemLocationInPartnerTradeList | 0x0056EB80 | 0x16EB80 | thiscall | int (unsigned int) |
| GetNumPartnerObjectsInTrade | 0x0056E810 | 0x16E810 | thiscall | unsigned int () |
| GetNumSelfObjectsInTrade | 0x0056E7F0 | 0x16E7F0 | thiscall | unsigned int () |
| GetTradeSystem (static) | 0x0056E6B0 | 0x16E6B0 | cdecl | ClientTradeSystem* () |
| Handle_Trade__Recv_AcceptTrade | 0x0056E9F0 | 0x16E9F0 | thiscall | unsigned int (unsigned int source) |
| Handle_Trade__Recv_AddToTrade | 0x0056EF90 | 0x16EF90 | thiscall | unsigned int (unsigned int, unsigned int, unsigned int) |
| Handle_Trade__Recv_ClearTradeAcceptance | 0x0056E770 | 0x16E770 | thiscall | unsigned int () |
| Handle_Trade__Recv_CloseTrade | 0x0056EBE0 | 0x16EBE0 | thiscall | unsigned int (unsigned int etype) |
| Handle_Trade__Recv_DeclineTrade | 0x0056EA90 | 0x16EA90 | thiscall | unsigned int (unsigned int source) |
| Handle_Trade__Recv_OpenTrade | 0x0056E6E0 | 0x16E6E0 | thiscall | unsigned int (unsigned int source) |
| Handle_Trade__Recv_RegisterTrade | 0x0056EE00 | 0x16EE00 | thiscall | unsigned int (unsigned int, unsigned int, long double) |
| Handle_Trade__Recv_RemoveFromTrade | 0x0056E9B0 | 0x16E9B0 | thiscall | unsigned int (unsigned int, unsigned int) |
| Handle_Trade__Recv_ResetTrade | 0x0056E700 | 0x16E700 | thiscall | unsigned int (unsigned int source) |
| Handle_Trade__Recv_TradeFailure | 0x0056E740 | 0x16E740 | thiscall | unsigned int (unsigned int, unsigned int) |
| IsPartnerTradingItem | 0x0056E830 | 0x16E830 | thiscall | bool (unsigned int) |
| NotifyServerThatTradeIsOutOfSync | 0x0056EFF0 | 0x16EFF0 | thiscall | void () |
| OnEndCharacterSession | 0x0056E850 | 0x16E850 | thiscall | void () |
| OnShutdown | 0x0056E6C0 | 0x16E6C0 | thiscall | void () |
| QueryInterface | 0x0056E8E0 | 0x16E8E0 | thiscall | TResult* (TResult*, Turbine_GUID*, void**) |
| Release | 0x0056EBB0 | 0x16EBB0 | thiscall | unsigned int () |
| ResetTrade | 0x0056E7D0 | 0x16E7D0 | thiscall | void () |

### ContentProfile

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor (iid) | 0x006B0DA0 | 0x2B0DA0 | thiscall | void (unsigned int) |
| __Ctor () | 0x006B0DC0 | 0x2B0DC0 | thiscall | void () |
| operator== | 0x006B0D80 | 0x2B0D80 | thiscall | int (ContentProfile&) |
| Pack | 0x005A9890 | 0x1A9890 | thiscall | unsigned int (void**, unsigned int) |
| UnPack | 0x006B0DE0 | 0x2B0DE0 | thiscall | int (void**, unsigned int) |

### gmSecureTradeUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004CA3B0 | 0x0CA3B0 | thiscall | void (LayoutDesc*, ElementDesc*) |
| AcceptDragObject | 0x004CB630 | 0x0CB630 | thiscall | bool (unsigned int) |
| AcceptTheTrade | 0x004CA600 | 0x0CA600 | thiscall | void () |
| AddItem | 0x004CB370 | 0x0CB370 | thiscall | int (unsigned int, int, bool, bool, bool) |
| AddMyItem | 0x004CAA70 | 0x0CAA70 | thiscall | bool (unsigned int, unsigned int) |
| AddPartnerItem | 0x004CAB20 | 0x0CAB20 | thiscall | bool (unsigned int, unsigned int) |
| Create (static) | 0x004CA480 | 0x0CA480 | cdecl | UIElement* (LayoutDesc*, ElementDesc*) |
| DeclineTheTrade | 0x004CA680 | 0x0CA680 | thiscall | void () |
| DragItemAcceptable | 0x004CB290 | 0x0CB290 | thiscall | bool (unsigned int, bool) |
| DynamicCast | 0x004CA2C0 | 0x0CA2C0 | thiscall | UIElement* (unsigned int) |
| FlushTradeLists | 0x004CA6B0 | 0x0CA6B0 | thiscall | void () |
| GetUIElementType | 0x004CA2E0 | 0x0CA2E0 | thiscall | unsigned int () |
| HandleDropRelease | 0x004CBA00 | 0x0CBA00 | thiscall | void (UIElementMessageInfo*) |
| ItemAttributesChanged | 0x004CB5C0 | 0x0CB5C0 | thiscall | void (unsigned int, int) |
| ListenToElementMessage | 0x004CBA70 | 0x0CBA70 | thiscall | UIElementMessageListenResult (UIElementMessageInfo*) |
| OnItemListDragOver | 0x004CB570 | 0x0CB570 | thiscall | bool (UIElement_UIItem*, unsigned int, unsigned int, DropItemFlags) |
| OnObjectRangeExit | 0x004CB0B0 | 0x0CB0B0 | thiscall | void (unsigned int) |
| OnVisibilityChanged | 0x004CB060 | 0x0CB060 | thiscall | void (bool) |
| PostInit | 0x004CAD50 | 0x0CAD50 | thiscall | void () |
| RecvNotice_AcceptTrade | 0x004CA8D0 | 0x0CA8D0 | thiscall | void (unsigned int) |
| RecvNotice_AddItemToTrade | 0x004CB0F0 | 0x0CB0F0 | thiscall | void (unsigned int, unsigned int, unsigned int) |
| RecvNotice_ClearTradeAcceptance | 0x004CB130 | 0x0CB130 | thiscall | void () |
| RecvNotice_CloseTrade | 0x004CB140 | 0x0CB140 | thiscall | void (unsigned int) |
| RecvNotice_DeclineTrade | 0x004CA960 | 0x0CA960 | thiscall | void (unsigned int) |
| RecvNotice_ItemAttributesChanged | 0x004CB930 | 0x0CB930 | thiscall | void (unsigned int, unsigned int) |
| RecvNotice_RegisterTrade | 0x004CB1B0 | 0x0CB1B0 | thiscall | void (unsigned int, unsigned int, long double) |
| RecvNotice_RemoveItemFromTrade | 0x004CB220 | 0x0CB220 | thiscall | void (unsigned int, unsigned int) |
| RecvNotice_ResetTrade | 0x004CB260 | 0x0CB260 | thiscall | void (unsigned int) |
| RecvNotice_ServerSaysAttemptFailed | 0x004CA4B0 | 0x0CA4B0 | thiscall | void (unsigned int) |
| RecvNotice_ServerSaysMoveItem | 0x004CB920 | 0x0CB920 | thiscall | void (uint,uint,uint,uint,uint,int,uint,uint) |
| RecvNotice_TradeAnItemForDummies | 0x004CBB20 | 0x0CBB20 | thiscall | void (unsigned int) |
| RecvNotice_TradeFailure | 0x004CB270 | 0x0CB270 | thiscall | void (unsigned int, unsigned int) |
| Register (static) | 0x004CA8B0 | 0x0CA8B0 | cdecl | void () |
| RemoveAddedItem | 0x004CABB0 | 0x0CABB0 | thiscall | bool (unsigned int) |
| RemoveItem | 0x004CA7D0 | 0x0CA7D0 | thiscall | void (ACCWeenieObject*) |
| RemovePartnerItem | 0x004CAC50 | 0x0CAC50 | thiscall | bool (unsigned int) |
| Reset | 0x004CACF0 | 0x0CACF0 | thiscall | void () |
| ServerSaysMoveItem | 0x004CB810 | 0x0CB810 | thiscall | void (uint,uint,uint,uint,uint,int,uint,uint) |
| SetMyItemNumber | 0x004CA4C0 | 0x0CA4C0 | thiscall | void () |
| SetOtherItemNumber | 0x004CA560 | 0x0CA560 | thiscall | void () |
| SetTradePartner | 0x004CA9C0 | 0x0CA9C0 | thiscall | void (unsigned int) |
| TradeAnItemForDummies | 0x004CB940 | 0x0CB940 | thiscall | bool (unsigned int) |
| UpdateTradeButtonState | 0x004CA2F0 | 0x0CA2F0 | thiscall | void () |

---

### VendorProfile

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x005D2BE0 | 0x1D2BE0 | thiscall | void () |
| operator= | 0x004C16E0 | 0x0C16E0 | thiscall | VendorProfile& () |
| GetPackSize | 0x005D2C60 | 0x1D2C60 | thiscall | unsigned int () |
| InqAcceptability | 0x005D2A90 | 0x1D2A90 | thiscall | unsigned int (PublicWeenieDesc*) |
| IsAcceptable | 0x005D2B50 | 0x1D2B50 | thiscall | int (PublicWeenieDesc*) |
| Pack | 0x005D2C80 | 0x1D2C80 | thiscall | unsigned int (void**, unsigned int) |
| UnPack | 0x005D2D20 | 0x1D2D20 | thiscall | int (void**, unsigned int) |
| VendorBuyPrice | 0x005D2B70 | 0x1D2B70 | thiscall | int (PublicWeenieDesc* vendor, PublicWeenieDesc* item) |
| VendorSellPrice | 0x005D2B00 | 0x1D2B00 | thiscall | int (PublicWeenieDesc*, unsigned int subAmount) |
| VendorTradeCurrency | 0x005D2BD0 | 0x1D2BD0 | thiscall | IDClass\<_tagDataID,32,0\>* (IDClass\<\>* result) |

### gmVendorUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004C3060 | 0x0C3060 | thiscall | void (LayoutDesc*, ElementDesc*) |
| AddItem | 0x004C20A0 | 0x0C20A0 | thiscall | int (UIElement_ItemList*, unsigned int, int, int, int, int, int, int) |
| AddMissingComp | 0x004C3A80 | 0x0C3A80 | thiscall | void (unsigned int wcid, PStringBase\<char\>*) |
| AdoptAsContents | 0x004C38F0 | 0x0C38F0 | thiscall | void (UIElement_ItemList*, PackableList\<ItemProfile\>*, bool) |
| BuySingleItem | 0x004C3410 | 0x0C3410 | thiscall | bool (unsigned int) |
| CloseVendor | 0x004C3C10 | 0x0C3C10 | thiscall | void (bool _updating) |
| CloseVendorDialogCallback (static) | 0x004C3C70 | 0x0C3C70 | cdecl | void (PropertyCollection*) |
| Create (static) | 0x004C3290 | 0x0C3290 | cdecl | UIElement* (LayoutDesc*, ElementDesc*) |
| DeleteItem | 0x004C0FC0 | 0x0C0FC0 | thiscall | void (UIElement_ItemList*, unsigned int, int) |
| DynamicCast | 0x004C3130 | 0x0C3130 | thiscall | UIElement* (unsigned int) |
| FillComponentList | 0x004C5130 | 0x0C5130 | thiscall | void (SpellComponentCategory, int) |
| FlushSellListSellState | 0x004C17C0 | 0x0C17C0 | thiscall | void (PackableList\<ItemProfile\>*) |
| GetUIElementType | 0x004C3150 | 0x0C3150 | thiscall | unsigned int () |
| HandleButtonClicks | 0x004C5CC0 | 0x0C5CC0 | thiscall | void (unsigned int) |
| HandleDropRelease | 0x004C6270 | 0x0C6270 | thiscall | void (UIElementMessageInfo*) |
| HandleMousePresses | 0x004C4CC0 | 0x0C4CC0 | thiscall | void (UIElementMessageInfo*) |
| InqListSlotCount | 0x004C1800 | 0x0C1800 | thiscall | void (PackableList\<ItemProfile\>*, unsigned int*, unsigned int*) |
| ListenToElementMessage | 0x004C62F0 | 0x0C62F0 | thiscall | UIElementMessageListenResult (UIElementMessageInfo*) |
| ListenToGlobalMessage | 0x004C1100 | 0x0C1100 | thiscall | void (unsigned int, int) |
| OnObjectRangeExit | 0x004C0F70 | 0x0C0F70 | thiscall | void (unsigned int) |
| OnQualityChanged | 0x004C56D0 | 0x0C56D0 | thiscall | void (CWeenieObject*, StatType, unsigned int) |
| OnQualityRemoved | 0x004C5750 | 0x0C5750 | thiscall | void (CWeenieObject*, StatType, unsigned int) |
| OnVisibilityChanged | 0x004C4410 | 0x0C4410 | thiscall | void (bool) |
| OpenTab | 0x004C1010 | 0x0C1010 | thiscall | void (unsigned int) |
| OpenVendor | 0x004C5790 | 0x0C5790 | thiscall | void (unsigned int, VendorProfile*, PackableList\<ItemProfile\>*, ShopMode) |
| PostInit | 0x004C1590 | 0x0C1590 | thiscall | void () |
| RecordContents | 0x004C1F00 | 0x0C1F00 | thiscall | bool (UIElement_ItemList*, PackableList\<ItemProfile\>*, int, int) |
| RecvNotice_AddItemToSell | 0x004C56B0 | 0x0C56B0 | thiscall | void (unsigned int) |
| RecvNotice_CloseVendor | 0x004C0F40 | 0x0C0F40 | thiscall | void (bool) |
| RecvNotice_FillComponentBuyList | 0x004C56C0 | 0x0C56C0 | thiscall | void (SpellComponentCategory, int) |
| RecvNotice_ItemAttributesChanged | 0x004C50E0 | 0x0C50E0 | thiscall | void (unsigned int, unsigned int) |
| RecvNotice_ItemListBeginDrag | 0x004C4F70 | 0x0C4F70 | thiscall | void (UIElement*, int) |
| RecvNotice_OpenVendor | 0x004C62E0 | 0x0C62E0 | thiscall | void (unsigned int, VendorProfile*, PackableList\<ItemProfile\>*, ShopMode) |
| RecvNotice_ServerSaysMoveItem | 0x004C5090 | 0x0C5090 | thiscall | void (uint,uint,uint,uint,uint,int,uint,uint) |
| RecvNotice_SetSelectedItem | 0x004C0F00 | 0x0C0F00 | thiscall | void (unsigned int, unsigned int) |
| RecvNotice_StackSliderChanged | 0x004C50F0 | 0x0C50F0 | thiscall | void (unsigned int, unsigned int) |
| Register (static) | 0x004C3BF0 | 0x0C3BF0 | cdecl | void () |
| RemoveProfileFromList | 0x004C1E50 | 0x0C1E50 | thiscall | bool (PackableList\<ItemProfile\>*, unsigned int, int) |
| ResetShopState | 0x004C32C0 | 0x0C32C0 | thiscall | void (bool) |
| SellSingleItem | 0x004C3730 | 0x0C3730 | thiscall | bool (unsigned int) |
| SendShopEvent | 0x004C0EA0 | 0x0C0EA0 | thiscall | void (unsigned int, PackableList\<ItemProfile\>*, unsigned int altCurrencyID, ShopEvent) |
| ShopHasItem | 0x004C1760 | 0x0C1760 | thiscall | bool (unsigned int wcid, int* amount_to_buy, unsigned int* retval) |
| UpdateDragOver | 0x004C1030 | 0x0C1030 | thiscall | void () |
| UpdateTotalValue | 0x004C54D0 | 0x0C54D0 | thiscall | void () |
| VendorItemSetSellState | 0x004C0FA0 | 0x0C0FA0 | thiscall | void (unsigned int, int) |

### VendorSubUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| GetShopVendorID | 0x004C0E90 | 0x0C0E90 | thiscall | unsigned int () |
| SetObjectStackSize | 0x004C1110 | 0x0C1110 | thiscall | void (ACCWeenieObject*, int) |

### VendorItemsUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004C1150 | 0x0C1150 | thiscall | void (gmVendorUI*) |
| AddToBuyList | 0x004C49B0 | 0x0C49B0 | thiscall | void (ACCWeenieObject*, int) |
| AddTypeFilter | 0x004C1240 | 0x0C1240 | thiscall | void (StringInfo*, unsigned int) |
| CloseVendor | 0x004C1210 | 0x0C1210 | thiscall | void () |
| HandleSetSelectedItem | 0x004C55A0 | 0x0C55A0 | thiscall | void (unsigned int, unsigned int) |
| ListContainsType | 0x004C1980 | 0x0C1980 | thiscall | bool (PackableList\<ItemProfile\>*, int) |
| OpenVendor | 0x004C22C0 | 0x0C22C0 | thiscall | void (bool) |
| RemoveFromShop | 0x004C48D0 | 0x0C48D0 | thiscall | void (ACCWeenieObject*, int) |
| UpdateItemsList | 0x004C2A90 | 0x0C2A90 | thiscall | void (int item_type, bool) |
| UpdateItemsUI | 0x004C44D0 | 0x0C44D0 | thiscall | void () |
| UpdateQuantityOverlay | 0x004C18B0 | 0x0C18B0 | thiscall | void () |

### VendorBuyUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004C1310 | 0x0C1310 | thiscall | void (gmVendorUI*) |
| CloseVendor | 0x004C10C0 | 0x0C10C0 | thiscall | void () |
| HandleSetSelectedItem | 0x004C1A90 | 0x0C1A90 | thiscall | void (unsigned int, unsigned int) |
| OpenVendor | 0x004C55C0 | 0x0C55C0 | thiscall | void (bool) |
| Update | 0x004C4B60 | 0x0C4B60 | thiscall | void () |
| UpdateBuyUI | 0x004C1A00 | 0x0C1A00 | thiscall | void () |
| UpdateTotalValue | 0x004C3FC0 | 0x0C3FC0 | thiscall | void () |
| UpdateTransactionValue | 0x004C3D40 | 0x0C3D40 | thiscall | void () |

### VendorSellUI

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| __Ctor | 0x004C13D0 | 0x0C13D0 | thiscall | void (gmVendorUI*) |
| AcceptDragObject | 0x004C5AF0 | 0x0C5AF0 | thiscall | bool (unsigned int) |
| AddItemToSell | 0x004C5610 | 0x0C5610 | thiscall | void (unsigned int) |
| CloseVendor | 0x004C10D0 | 0x0C10D0 | thiscall | void () |
| DragItemAcceptable | 0x004C2CB0 | 0x0C2CB0 | thiscall | bool (unsigned int, bool) |
| HandleSetSelectedItem | 0x004C1B40 | 0x0C1B40 | thiscall | void (unsigned int, unsigned int) |
| ItemAttributesChanged | 0x004C4BC0 | 0x0C4BC0 | thiscall | void (unsigned int, int) |
| OnItemListDragOver | 0x004C2EF0 | 0x0C2EF0 | thiscall | bool (UIElement_UIItem*, unsigned int, unsigned int, DropItemFlags) |
| OpenVendor | 0x004C3BA0 | 0x0C3BA0 | thiscall | void (bool) |
| Update | 0x004C4B90 | 0x0C4B90 | thiscall | void () |
| UpdateSellUI | 0x004C1AB0 | 0x0C1AB0 | thiscall | void () |
| UpdateTotalValue | 0x004C4340 | 0x0C4340 | thiscall | void () |
| UpdateTransactionValue | 0x004C41A0 | 0x0C41A0 | thiscall | void () |

### ShopSystem

| function | VA | RVA | conv | C++ signature |
|---|---|---|---|---|
| BuyPrice (static) | 0x006B7060 | 0x2B7060 | cdecl | int (int unit_value, ITEM_TYPE, float buy_price, int num_item) |
| SellPrice (static) | 0x006B70C0 | 0x2B70C0 | cdecl | int (int unit_value, ITEM_TYPE, float sell_price, int num_item) |

---

## Globals

| name | VA | RVA | type |
|---|---|---|---|
| ClientTradeSystem::s_pTradeSystem | 0x0087174C | 0x47174C | ClientTradeSystem* |
| gmVendorUI::m_curDialogContext | 0x00840534 | 0x440534 | unsigned int |

---

## Notes / Gotchas

- **gmFloatyToolbarUI**: All functions except `Register` are 0xDEADBEEF (unverified). The source comments carry valid mangled names and candidate .text addresses from a different analysis database. If you need these VAs, search the binary for the mangled names rather than using those comment addresses directly.
- **Trade._stamp** is declared `Double` / `long double` (8 bytes). This breaks the clean 4-byte offset run in `Trade` starting at `_stamp`. Field layout after `_partner` cannot be inferred from struct position alone without the actual struct size.
- **gmPaperDollUI** has `Double m_timeNextFlip` near the end -- offsets for `m_selectionMask` are non-trivial; do not assume sequential 4-byte steps from the prior pointer fields.
- **VendorSellUI** contains `Int16 m_splitItemStackSize` -- offsets after that field may have alignment padding; do not assume the struct is uniformly 4-byte aligned.
- **ClientTradeSystem::GetTradeSystem** (RVA 0x16E6B0) is the accessor for the singleton. The static pointer `s_pTradeSystem` (RVA 0x47174C) can be read directly from the bridge if needed to watch live trade state.
- **gmVendorUI::SendShopEvent** (RVA 0x0C0EA0) is the call that dispatches both buy and sell network messages; `ShopEvent` enum discriminates buy vs. sell.
- **ShopSystem::BuyPrice / SellPrice** (RVAs 0x2B7060 / 0x2B70C0) are the pure price-calculation functions that take ITEM_TYPE and a multiplier -- useful for validating price displays from the bridge without touching UI.
