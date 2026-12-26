#include "AcNativeSessionWorker.h"

#include "AcCore/AcDatContainer.h"
#include "AcNativeLocalCommands.h"
#include "Misc/ScopeLock.h"

#include <filesystem>

// For local commands such as /endurance (#5969), AcNativeLocalCommands builds the reply
// from session data and this worker posts it to the chat window.

static constexpr uint32 LastOutdoorDeathPositionKey = 0x0Eu;

void FAcNativeSessionWorker::EnsureChatPoses()
{
	if (bReadChatPoses)
	{
		return;
	}
	bReadChatPoses = true;
	AcCore::FDatContainer Portal;
	std::vector<uint8_t> Record;
	if (Portal.Open(std::filesystem::path(*DatDirectory) / "client_portal.dat") &&
		Portal.ReadBytes(AcCore::FDatChatPoseTable::FileId, Record))
	{
		ChatPoses.Decode(Record.data(), Record.size());
	}
}

void FAcNativeSessionWorker::AnswerLocalCommand(const FAcNativeLocalCommand& Command)
{
	FAcNativeLocalContext Context;
	Context.ClientVersion = AcNativeClientVersion();
	Context.Rules = &GetClientRules();
	Context.bUsingTurbineChat = bUsingTurbineChat.load();
	if (Command.Kind == EAcNativeLocalCommand::Emotes)
	{
		EnsureChatPoses();
		Context.Poses = &ChatPoses;
	}
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load())
	{
		return;
	}
	if (Command.Kind == EAcNativeLocalCommand::Corpse)
	{
		if (const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities = WorldState.GetQualities())
		{
			const auto& Positions = Qualities->Properties.Positions.Entries;
			const auto Position = Positions.find(LastOutdoorDeathPositionKey);
			if (Position != Positions.end())
			{
				Context.LastOutdoorDeathCell = Position->second.CellId;
			}
		}
	}
	if (Command.Kind == EAcNativeLocalCommand::Friends)
	{
		Context.Friends = &SocialFriends;
	}
	if (Command.Kind == EAcNativeLocalCommand::FrameRate && !Command.bHasArguments)
	{
		AppendUiEvent({FAcNativeFrameRateToggle{}});
	}
	if (Command.Kind == EAcNativeLocalCommand::DecalRestart)
	{
		AppendUiEvent({FAcNativeDecalRestart{}});
	}
	TArray<FAcNativeGameplayText> Lines = AcAnswerNativeLocalCommand(Command, Context);
	for (FAcNativeGameplayText& Line : Lines)
	{
		AppendUiEvent({MoveTemp(Line)});
	}
}
