#include "AcNativeCharacterData.h"
#include "AcNativeSession.h"
#include "AcNativeSessionWorker.h"
#include "Misc/ScopeLock.h"

bool FAcNativeSession::CopyCharacter(uint32& InOutRevision, FAcNativeCharacterData& Out) const
{
	return Worker && Worker->CopyCharacter(InOutRevision, Out);
}

bool FAcNativeSessionWorker::CopyCharacter(uint32& InOutRevision, FAcNativeCharacterData& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	const uint32 CharacterId = WorldState.GetPlayerId();
	const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities = WorldState.GetQualities();
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !CharacterId || !Qualities ||
		CharacterRevision == InOutRevision)
	{
		return false;
	}
	Out = {CharacterId, *Qualities, WorldState.GetEnchantmentRegistry()};
	InOutRevision = CharacterRevision;
	return true;
}

void FAcNativeSessionWorker::ObserveCharacterLocked(const AcCore::FInboundMessage& Message)
{
	const AcCore::FQualityDelta* Delta = std::get_if<AcCore::FQualityDelta>(&Message.Payload);
	const uint32 CharacterId = WorldState.GetPlayerId();
	if (std::holds_alternative<AcCore::FPlayerDescription>(Message.Payload) ||
		std::holds_alternative<AcCore::FPrivateQualityUpdate>(Message.Payload) ||
		(Delta && CharacterId && Delta->ObjectId.value_or(CharacterId) == CharacterId) ||
		std::holds_alternative<AcCore::FMagicCombatEvent>(Message.Payload))
	{
		if (++CharacterRevision == 0)
		{
			++CharacterRevision;
		}
	}
}
