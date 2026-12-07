#pragma once

#include "CoreMinimal.h"

/** Retail's floating environment panel (layout 0x2100006D) and its loot page (re/wire/ui-env-panel.md). */
namespace AcEnvPanelRetail
{
	inline constexpr uint32 LayoutId = 0x2100006Du;
	inline constexpr uint32 RootKey = 0x100005FBu;

	/** The pages, one shown at a time; each names its panel in property 0x10000029. */
	inline constexpr uint32 ExternalContainerPage = 0x1000005Du;
	inline constexpr uint32 SalvagePage = 0x1000005Eu;
	inline constexpr uint32 SecureTradePage = 0x1000005Fu;
	inline constexpr uint32 SlumlordPage = 0x10000060u;
	inline constexpr uint32 VendorPage = 0x10000062u;
	inline constexpr uint32 Pages[] = {ExternalContainerPage, SalvagePage, SecureTradePage, SlumlordPage, VendorPage};

	/** gmExternalContainerUI: the ground object, its packs, its close button and the open container's items. */
	inline constexpr uint32 TopContainerList = 0x10000064u;
	inline constexpr uint32 ContainerList = 0x10000067u;
	inline constexpr uint32 CloseButton = 0x10000068u;
	inline constexpr uint32 ItemList = 0x1000006Au;
	/** The item list's horizontal scrollbar. */
	inline constexpr uint32 ItemListScrollbar = 0x1000006Bu;

	inline FString FormatAmount(int64 Value)
	{
		const FString Digits = FString::Printf(TEXT("%lld"), Value);
		const int32 FirstDigit = Value < 0 ? 1 : 0;
		FString Formatted;
		for (int32 Index = 0; Index < Digits.Len(); ++Index)
		{
			if (Index > FirstDigit && (Digits.Len() - Index) % 3 == 0)
			{
				Formatted.AppendChar(TEXT(','));
			}
			Formatted.AppendChar(Digits[Index]);
		}
		return Formatted;
	}
}

/** The Salvage page inside the environment panel. */
namespace AcSalvageRetail
{
	inline constexpr uint32 ItemList = 0x10000074u;
	inline constexpr uint32 SubmitButton = 0x10000076u;
	inline constexpr uint32 CloseButton = 0x10000078u;
}

/** The Slumlord page, with the purchase and maintenance tabs. */
namespace AcSlumlordRetail
{
	struct FTab
	{
		uint32 TabId;
		uint32 PageId;
		uint32 RequirementsId;
		uint32 OwnerId;
		uint32 SubmitId;
		uint32 ListId;
	};

	inline constexpr FTab Buy{0x1000008Eu, 0x10000090u, 0x10000091u, 0x10000093u, 0x10000094u, 0x10000095u};
	inline constexpr FTab Maintenance{0x1000008Fu, 0x10000097u, 0x10000098u, 0x1000009Au, 0x1000009Bu, 0x1000009Cu};
	inline constexpr uint32 CloseButton = 0x1000009Eu;
	inline constexpr uint32 SelectedTab = 0x0Cu;
	inline constexpr uint32 UnselectedTab = 0x0Bu;
}

/** gmVendorUI on the environment panel's vendor page (re/wire/ui-vendor.md). */
namespace AcVendorRetail
{
	/** The tab panel's tabs (text elements) and the page each shows. */
	inline constexpr uint32 ItemsTab = 0x100000B9u;
	inline constexpr uint32 BuyingTab = 0x100000BAu;
	inline constexpr uint32 SellingTab = 0x100000BBu;
	inline constexpr uint32 ItemsPage = 0x100000BCu;
	inline constexpr uint32 BuyingPage = 0x100000C4u;
	inline constexpr uint32 SellingPage = 0x100000CDu;
	/** UIElement_Panel's tab states: the open tab, the others. */
	inline constexpr uint32 TabOpenState = 0x0Cu;
	inline constexpr uint32 TabClosedState = 0x0Bu;

	inline constexpr uint32 GoodsList = 0x100000BDu;
	inline constexpr uint32 TypeMenu = 0x100000BFu;
	/** The menu's selection display and arrow (Menu_Vendor's children) and its pop-up (layout 0x21000043). */
	inline constexpr uint32 MenuDisplay = 0x1000034Du;
	inline constexpr uint32 MenuArrow = 0x1000034Eu;
	inline constexpr uint32 MenuLayout = 0x21000043u;
	inline constexpr uint32 MenuPopupKey = 0x1000034Fu;
	inline constexpr uint32 MenuPopupList = 0x10000350u;
	inline constexpr uint32 MenuPopupEntryKey = 0x10000352u;
	inline constexpr uint32 GoodsName = 0x100000C0u;
	inline constexpr uint32 GoodsCost = 0x100000C1u;
	inline constexpr uint32 BuyButton = 0x100000C2u;
	inline constexpr uint32 AddToListButton = 0x100000C3u;

	inline constexpr uint32 BuyList = 0x100000C5u;
	inline constexpr uint32 BuyTotal = 0x100000C7u;
	inline constexpr uint32 BuyPurse = 0x100000C8u;
	inline constexpr uint32 BuyItemButton = 0x100000C9u;
	inline constexpr uint32 BuyAllButton = 0x100000CAu;
	inline constexpr uint32 BuyClearItemButton = 0x100000CBu;
	inline constexpr uint32 BuyClearListButton = 0x100000CCu;

	inline constexpr uint32 SellList = 0x100000CEu;
	inline constexpr uint32 SellTotal = 0x100000D0u;
	inline constexpr uint32 SellPurse = 0x100000D1u;
	inline constexpr uint32 SellItemButton = 0x100000D2u;
	inline constexpr uint32 SellAllButton = 0x100000D3u;
	inline constexpr uint32 SellClearItemButton = 0x100000D4u;
	inline constexpr uint32 SellClearListButton = 0x100000D5u;

	inline constexpr uint32 CloseButton = 0x100000D6u;
}

/** gmSecureTradeUI on the environment panel's trade page (re/wire/ui-trade.md). */
namespace AcTradeRetail
{
	inline constexpr uint32 PartnerName = 0x1000007Eu;
	inline constexpr uint32 PartnerIndicator = 0x1000007Fu;
	inline constexpr uint32 PartnerTotal = 0x10000080u;
	inline constexpr uint32 PartnerList = 0x10000081u;
	inline constexpr uint32 TradeButton = 0x10000086u;
	inline constexpr uint32 SelfTotal = 0x10000087u;
	inline constexpr uint32 SelfList = 0x10000088u;
	inline constexpr uint32 ClearAllButton = 0x1000008Au;
	inline constexpr uint32 CloseButton = 0x1000008Bu;
	/** The partner's indicator: accepted, not. */
	inline constexpr uint32 IndicatorAccepted = 6u;
	inline constexpr uint32 IndicatorNotAccepted = 0x0Du;
}
