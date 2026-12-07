#include "AcNativeTitles.h"
#include "AcNativeSession.h"
#include "AcNativeSessionWorker.h"

#include "AcCore/AcSocialEvents.h"
#include "Misc/ScopeLock.h"

#include <algorithm>

static bool AreNativeTitlesForPlayer(const AcCore::FCharacterTitleTable& Titles, uint32 Player)
{
	return Player && (!Titles.Envelope || !Titles.Envelope->ObjectId || Titles.Envelope->ObjectId == Player);
}

static bool IsNativeTitleSelectable(const AcCore::FCharacterTitleTable& Titles, uint32 Title)
{
	return Title && Title != Titles.DisplayTitleId &&
		std::find(Titles.TitleIds.begin(), Titles.TitleIds.end(), Title) != Titles.TitleIds.end();
}

bool FAcNativeSession::CopyTitles(uint32& InOutRevision, FAcNativeTitleSnapshot& Out) const
{
	return Worker && Worker->CopyTitles(InOutRevision, Out);
}

bool FAcNativeSession::RequestTitle(uint32 PlayerId, uint32 Revision, uint32 TitleId)
{
	return Worker && Worker->RequestTitle(PlayerId, Revision, TitleId);
}

bool FAcNativeSessionWorker::CopyTitles(uint32& InOutRevision, FAcNativeTitleSnapshot& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	const uint32 CharacterId = WorldState.GetPlayerId();
	const std::optional<AcCore::FCharacterTitleTable>& Titles = WorldState.GetTitles();
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !Titles ||
		!AreNativeTitlesForPlayer(*Titles, CharacterId) || InOutRevision == TitleRevision)
	{
		return false;
	}
	Out = {};
	Out.PlayerId = CharacterId;
	Out.DisplayTitleId = Titles->DisplayTitleId;
	Out.TitleIds.Append(Titles->TitleIds.data(), static_cast<int32>(Titles->TitleIds.size()));
	InOutRevision = TitleRevision;
	return true;
}

void FAcNativeSessionWorker::ObserveTitlesLocked(const AcCore::FInboundMessage& Message)
{
	if ((!Message.ObjectId || !WorldState.GetPlayerId() || Message.ObjectId == WorldState.GetPlayerId()) &&
		(std::holds_alternative<AcCore::FCharacterTitleTable>(Message.Payload) ||
			std::holds_alternative<AcCore::FAddOrSetCharacterTitle>(Message.Payload)))
	{
		if (++TitleRevision == 0)
		{
			++TitleRevision;
		}
	}
}

bool FAcNativeSessionWorker::RequestTitle(uint32 ExpectedPlayer, uint32 Revision, uint32 TitleId)
{
	FScopeLock Lock(&UpdateMutex);
	const std::optional<AcCore::FCharacterTitleTable>& Titles = WorldState.GetTitles();
	if (Update.Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load() || QueuedTitle ||
		ExpectedPlayer != WorldState.GetPlayerId() || Revision != TitleRevision || !Titles ||
		!AreNativeTitlesForPlayer(*Titles, ExpectedPlayer) || !IsNativeTitleSelectable(*Titles, TitleId))
	{
		return false;
	}
	QueuedTitle = TitleId;
	return true;
}

void FAcNativeSessionWorker::PumpTitleSelection()
{
	uint32 Title = 0;
	{
		FScopeLock Lock(&UpdateMutex);
		Title = QueuedTitle;
		QueuedTitle = 0;
		const std::optional<AcCore::FCharacterTitleTable>& Titles = WorldState.GetTitles();
		if (!Title || !Titles || !AreNativeTitlesForPlayer(*Titles, WorldState.GetPlayerId()) ||
			!IsNativeTitleSelectable(*Titles, Title))
		{
			return;
		}
	}
	const uint32 Sequence = LastActionSequence.load() + 1u;
	const std::array<uint8_t, 16> Bytes = AcCore::EncodeSetDisplayCharacterTitle(Sequence, Title);
	SendGameAction(Sequence, {Bytes.begin(), Bytes.end()});
}
