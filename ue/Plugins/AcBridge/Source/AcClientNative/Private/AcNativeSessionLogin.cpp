#include "AcNativeSessionWorker.h"
#include "AcNativeDecalChannel.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatNames.h"

#include "Misc/ScopeLock.h"

#include <filesystem>
#include <map>
#include <set>
#include <vector>

bool FAcNativeSessionWorker::RequestEnter(uint32 CharacterId)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::CharacterList ||
		!CharacterId || IsCharacterMutationPendingLocked() || RequestedCharacter.load())
	{
		return false;
	}
	RequestedCharacter.store(CharacterId);
	return true;
}

void FAcNativeSessionWorker::PumpCharacterEntry(double Now)
{
	const uint32 CharacterId = RequestedCharacter.load();
	if (Phase != EAcNativeSessionPhase::CharacterList || !CharacterId)
	{
		RequestedCharacter.store(0);
		return;
	}
	// Update is only written by this thread. Game-thread Poll only reads it.
	if (Update.Characters.ContainsByPredicate([CharacterId](const FAcNativeCharacter& Character)
	{
		return Character.Id == CharacterId && !Character.bDeleted && Character.GreyedSeconds == 0;
	}))
	{
		{
			FScopeLock Lock(&UpdateMutex);
			Update.EntryRefusedCharacterId = 0;
		}
		SelectedId = CharacterId;
		bLogoffConfirmed = false;
		bLoggedBadPlayerPose = false;
		bLoggedBadObjectPose = false;
		ApplicationDeadline = Now + LoginTimeoutSeconds;
		Publish(EAcNativeSessionPhase::Entering);
		Send(LoginQueue, Words({AcCore::EnterWorldRequestMessageType}));
	}
	else
	{
		{
			FScopeLock Lock(&UpdateMutex);
			Update.EntryRefusedCharacterId = CharacterId;
		}
		Publish(EAcNativeSessionPhase::CharacterList);
	}
	RequestedCharacter.store(0);
}

void FAcNativeSessionWorker::SendEnterWorld()
{
	// The player's description, which the server sends next, holds properties only the DAT types (#9036).
	AcCore::FDatContainer Portal;
	AcCore::FUiPropertyTypes PropertyTypes;
	if (!DatDirectory.IsEmpty() && Portal.Open(std::filesystem::path(*DatDirectory) / "client_portal.dat")
		&& AcCore::ReadUiPropertyTypes(Portal, PropertyTypes))
	{
		WorldState.SetPropertyTypes(MoveTemp(PropertyTypes));
	}
	std::vector<uint8_t> Enter = Words({AcCore::EnterWorldMessageType, SelectedId});
	const uint16 Length = static_cast<uint16>(AccountBytes.size());
	Enter.push_back(static_cast<uint8>(Length));
	Enter.push_back(static_cast<uint8>(Length >> 8));
	Enter.insert(Enter.end(), AccountBytes.begin(), AccountBytes.end());
	Enter.resize((Enter.size() + 3) & ~size_t{3});
	if (Send(LoginQueue, std::move(Enter)))
	{
		PlayerId = SelectedId;
	}
}

void FAcNativeSessionWorker::ConfirmEnterWorld(std::vector<uint8_t> LoginComplete)
{
	constexpr uint32 LoginSequence = 1u;
	if (Send(GameQueue, std::move(LoginComplete)))
	{
		LastActionSequence.store(LoginSequence);
		ApplicationDeadline = TNumericLimits<double>::Max();
		const std::filesystem::path DataPath(*DatDirectory);
		bSpellDatReady = AcCore::LoadPlayerSpellDat(DataPath, SpellDat);
		{
			AcCore::FDatContainer Portal;
			AcCore::FQualityTables Tables;
			std::shared_ptr<AcCore::FDatNames> Names;
			if (!DataPath.empty() && Portal.Open(DataPath / "client_portal.dat"))
			{
				const bool bHasQualityTables = AcCore::LoadQualityTables(Portal, Tables);
				Names = std::make_shared<AcCore::FDatNames>(AcCore::LoadDatNames(Portal));
				AcCore::FDatContainer Language;
				if (Language.Open(DataPath / "client_local_English.dat"))
				{
					Names->Titles = AcCore::LoadDatTitles(Portal, Language);
				}
				AcCore::FDatRegionLighting Lighting;
				Lighting.Load(Portal);
				const uint32 HouseStorageClassId = FAcNativeExternalContainer::ReadHouseStorageClassId(Portal);
				FScopeLock Lock(&UpdateMutex);
				// A return to the character roster retains the renderer's installed sunlight.
				if (RegionLighting.GetDayGroupCount() == 0)
				{
					RegionLighting = MoveTemp(Lighting);
				}
				ExternalContainer.SetHouseStorageClassId(HouseStorageClassId);
				if (bHasQualityTables)
				{
					QualityTables = MoveTemp(Tables);
				}
			}
			AcCore::SetSessionDatNames(std::move(Names));
		}
		LoadAllegianceTitles();
		if (!PlayerMovement.Open(DataPath))
		{
			UE_LOG(LogAcNativeSession, Warning, TEXT("Native movement could not open the installed physics and motion DATs at %s"),
				*DatDirectory);
		}
		else if (!RemoteMovement.Open(DataPath, PlayerMovement, WorldState, FPlatformTime::Seconds()))
		{
			UE_LOG(LogAcNativeSession, Warning, TEXT("Native remote movement could not open the installed physics and motion DATs at %s"),
				*DatDirectory);
		}
		Publish(EAcNativeSessionPhase::InWorld);
		if (Decal)
		{
			UE_LOG(LogAcNativeSession, Log, TEXT("Native Decal endpoint %s for player 0x%08x"),
				*Decal->GetEndpoint(), PlayerId);
		}
		if (Commands)
		{
			UE_LOG(LogAcNativeSession, Log, TEXT("Native command endpoint %s for player 0x%08x"), *CommandEndpoint, PlayerId);
		}
		UE_LOG(LogAcNativeSession, Log, TEXT("Native character entered world (0x%08x); LoginComplete sent"), PlayerId);
	}
}

std::optional<std::vector<uint8_t>> FAcNativeSessionWorker::TakeInitialLoginComplete(double Now)
{
	if (Phase != EAcNativeSessionPhase::Entering || !PlayerId || bInitialLoginCompleteTaken || bCloseRequested.load())
	{
		return std::nullopt;
	}
	FScopeLock Lock(&UpdateMutex);
	const auto& Objects = WorldState.GetObjects();
	if (WorldState.GetPlayerId() != PlayerId || !WorldState.GetQualities() || !Objects.count(PlayerId))
	{
		return std::nullopt;
	}

	const auto& Items = WorldState.GetItems();
	if (WorldState.AreOwnedItemsUnread())
	{
		// No list says which items to wait for, so wait until they stop arriving.
		constexpr double UnreadItemsSettleSeconds = 1.0;
		if (UnreadItemsSettleAt == 0.0 || Items.size() != UnreadItemsSeen)
		{
			UnreadItemsSeen = Items.size();
			UnreadItemsSettleAt = Now + UnreadItemsSettleSeconds;
		}
		if (Now < UnreadItemsSettleAt)
		{
			return std::nullopt;
		}
	}
	std::map<uint32, std::vector<uint32>> Children;
	for (const auto& [Id, Item] : Items)
	{
		if (Item.ParentId == PlayerId && Item.bWielded && !Objects.count(Id))
		{
			return std::nullopt;
		}
		if (Item.ParentId && !Item.bWielded)
		{
			Children[Item.ParentId].push_back(Id);
		}
	}
	std::vector<uint32> Containers{PlayerId};
	std::set<uint32> Visited;
	while (!Containers.empty())
	{
		const uint32 Container = Containers.back();
		Containers.pop_back();
		if (!Visited.insert(Container).second)
		{
			return std::nullopt;
		}
		const auto Contents = Children.find(Container);
		if (Contents == Children.end())
		{
			continue;
		}
		for (const uint32 Id : Contents->second)
		{
			const auto Object = Objects.find(Id);
			if (Object == Objects.end())
			{
				return std::nullopt;
			}
			const AcCore::FShadowItem& Item = Items.at(Id);
			constexpr uint32 InitialLoginContainerItemType = 0x200;
			if (Item.IsPackSlot.value_or(false) ||
				(Object->second.Description.Weenie.ItemType & InitialLoginContainerItemType) != 0)
			{
				Containers.push_back(Id);
			}
		}
	}
	// Mark the one-shot decision before Send can reenter application dispatch.
	bInitialLoginCompleteTaken = true;
	return AcCore::EncodeLoginComplete({1u});
}
