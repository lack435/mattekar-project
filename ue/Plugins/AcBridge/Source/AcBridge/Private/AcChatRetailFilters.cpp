#include "AcChatDomain.h"

#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcChatRetailLayout.h"
#include "AcCore/AcUiLayoutState.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativePlayerState.h"
#include "AcNativePlayerState.h"
#include "AcUiInventoryModel.h"

// PlayerModule window ids, in the same order as AcRetailChatFilters.
static constexpr uint32 ChatWindowIds[] = {8u, 2u, 3u, 4u, 5u};
static_assert(UE_ARRAY_COUNT(ChatWindowIds) == AC_RETAIL_CHAT_WINDOW_COUNT);

TOptional<uint8> UAcChatDomain::ResolveDecalChatTarget(uint32 Target)
{
	if (Target == 0)
	{
		return {}; // A broadcast follows each window's text-type filter.
	}
	// Decal 2.9.8.3 ACHooks maps target 1 to the retail Main window (8).
	const uint32 WindowId = Target == 1u ? ChatWindowIds[0] : Target;
	for (uint32 Index = 0; Index < UE_ARRAY_COUNT(ChatWindowIds); ++Index)
	{
		if (ChatWindowIds[Index] == WindowId)
		{
			return static_cast<uint8>(1u << Index);
		}
	}
	return uint8{0}; // No retail chat window has this ID.
}

TOptional<uint8> UAcChatDomain::ResolveRetailWindowRoutes(const FAcBridgeReader& Reader, int32 TextType)
{
	if (TextType < 0 || TextType >= 64 || TextType == AcChatRetail::ScreenTextType)
	{
		return {};
	}
	const UAcUiInventoryModel* Inventory = Subsystem->GetInventoryModel();
	if (!Inventory || !UiModel || Inventory->GetPlayerIid() != UiModel->GetVitals().PlayerIid)
	{
		return {};
	}
	const uint32 Player = Inventory->GetPlayerIid();
	const bool bNative = Reader.IsNative();
	AcRetailChatFilters Retail{};
	if (bNative)
	{
		const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
		FAcNativePlayerState Account;
		if (Lobby && AcLobbyNativePlayerState::CopyPlayerState(*Lobby, NativeChatFilterRevision, Account))
		{
			NativeChatFilterPlayer = Account.PlayerId;
			NativeChatFilters.Reset();
			for (const uint32 WindowId : ChatWindowIds)
			{
				const std::optional<uint64_t> Mask = Account.GameplayOptions
					? AcCore::FindUiWindowOptions(*Account.GameplayOptions, WindowId).ChatTextFilter : std::nullopt;
				NativeChatFilters.Add(Mask ? TOptional<uint64>(*Mask) : TOptional<uint64>());
			}
		}
		if (!Player || NativeChatFilterPlayer != Player)
		{
			return {};
		}
	}
	else if (!Reader.ReadRetailChatFilters(Player, Inventory->GetPlayerEpoch(), Retail))
	{
		return {};
	}
	uint8 Routes = 0;
	for (uint32 Index = 0; Index < AC_RETAIL_CHAT_WINDOW_COUNT; ++Index)
	{
		const uint32 WindowBit = 1u << Index;
		const TOptional<uint64> Mask = bNative ? NativeChatFilters[Index]
			: ((Retail.window_mask & WindowBit) != 0u ? TOptional<uint64>(Retail.masks[Index]) : TOptional<uint64>());
		if (AcChatRetail::SelectsFilteredText(static_cast<int32>(Index) - 1, TextType, Mask))
		{
			Routes |= static_cast<uint8>(WindowBit);
		}
	}
	return Routes;
}
