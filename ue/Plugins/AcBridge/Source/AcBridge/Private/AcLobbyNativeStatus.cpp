#include "AcLobbyNativeStatus.h"

#include "AcBridgeSubsystem.h"
#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcDatContainer.h"
#include "AcLobbyDomain.h"
#include "AcNativeDatDirectory.h"
#include "AcNativeSessionTypes.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

#include <filesystem>

static FAcLobbyStatusMessage MakeStatus(const FText& Headline, const FText& Detail = FText::GetEmpty(),
	EAcLobbyStatusAction Action = EAcLobbyStatusAction::None, const FText& ServerSaid = FText::GetEmpty())
{
	FAcLobbyStatusMessage Message;
	Message.Headline = Headline;
	Message.Detail = Detail;
	Message.Action = Action;
	const FString RawServer = ServerSaid.ToString().TrimStartAndEnd();
	if (!RawServer.IsEmpty()
		&& !RawServer.Equals(Headline.ToString().TrimStartAndEnd(), ESearchCase::IgnoreCase)
		&& !RawServer.Equals(Detail.ToString().TrimStartAndEnd(), ESearchCase::IgnoreCase))
	{
		Message.ServerSaid = FText::FromString(RawServer);
	}
	return Message;
}

FAcLobbyStatusMessage AcLobbyNativeStatus::DescribeError(EAcNativeSessionError Error, bool bNeedsGdleSetting)
{
	switch (Error)
	{
	case EAcNativeSessionError::Socket:
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "NativeSocketHead", "Couldn't connect to this server"),
			NSLOCTEXT("MattekarLobby", "NativeSocketDetail", "Check the server's address."));
	case EAcNativeSessionError::Authentication:
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "NativeAuthHead", "The server didn't accept that login"),
			NSLOCTEXT("MattekarLobby", "NativeAuthDetail", "Check your account name and password."));
	case EAcNativeSessionError::NoServerResponse:
		if (bNeedsGdleSetting)
		{
			return MakeStatus(
				NSLOCTEXT("MattekarLobby", "NativeNoServerResponseHead", "The server didn't respond"),
				NSLOCTEXT("MattekarLobby", "NativeNeedsGdleDetail", "Set its Server Software to GDLE and try again."),
				EAcLobbyStatusAction::ServerSettings);
		}
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "NativeNoServerResponseHead", "The server didn't respond"),
			NSLOCTEXT("MattekarLobby", "NativeTryAgainDetail", "Try again."));
	case EAcNativeSessionError::ServerFull:
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "NativeServerFullHead", "The server is full"),
			NSLOCTEXT("MattekarLobby", "NativeServerFullDetail", "Try again later."));
	case EAcNativeSessionError::LoginTimeout:
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "NativeLoginTimeoutHead", "The server didn't finish logging in"),
			NSLOCTEXT("MattekarLobby", "NativeTryAgainDetail", "Try again."));
	case EAcNativeSessionError::DatNegotiation:
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "NativeDatNegotiationHead", "The server refused your game data"),
			NSLOCTEXT("MattekarLobby", "NativeDatNegotiationDetail", "Choose this server's data folder."),
			EAcLobbyStatusAction::ChooseDataFolder);
	case EAcNativeSessionError::Character:
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "NativeCharacterHead", "The server refused the character login"));
	case EAcNativeSessionError::EnterTimeout:
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "NativeEnterTimeoutHead", "The server didn't finish entering the world"),
			NSLOCTEXT("MattekarLobby", "NativeTryAgainDetail", "Try again."));
	case EAcNativeSessionError::LogoffTimeout:
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "NativeLogoffTimeoutHead", "The server didn't confirm character logoff"),
			NSLOCTEXT("MattekarLobby", "NativeLogoffTimeoutDetail", "Wait a moment before logging in again."));
	default:
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "NativeConnectionLostHead", "The connection to the server ended"));
	}
}

FAcLobbyStatusMessage AcLobbyNativeStatus::DescribeClassicServerDats(const FString& DatDirectory, const FString& /*CustomDatFolderName*/)
{
	AcCore::FDatContainer Portal;
	if (!Portal.Open(std::filesystem::path(*DatDirectory) / "client_portal.dat") ||
		!AcCore::LacksOriginalWeaponSkills(Portal))
	{
		return {};
	}
	return MakeStatus(
		NSLOCTEXT("MattekarLobby", "NativeClassicServerDatsHead", "This server runs an earlier version of the game"),
		NSLOCTEXT("MattekarLobby", "NativeClassicServerDatsDetail",
			"Choose its data folder, or press Play again to continue anyway."),
		EAcLobbyStatusAction::ChooseDataFolder);
}

FAcLobbyStatusMessage AcLobbyNativeStatus::DescribeServerEnd(const FString& ServerText, const FString& CustomDatFolderName)
{
	// The server's own boot reason when the character's location is missing from the client's DATs.
	if (!ServerText.Contains(TEXT("not present in your data files"), ESearchCase::IgnoreCase))
	{
		if (ServerText.TrimStartAndEnd().IsEmpty())
		{
			return MakeStatus(NSLOCTEXT("MattekarLobby", "NativeServerEndedHead", "The server ended the session"));
		}
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "NativeServerEndedHead", "The server ended the session"),
			FText::FromString(ServerText));
	}
	const FText Headline = NSLOCTEXT("MattekarLobby", "NativeDatMismatchHead", "Your data files don't match this server");
	const FText Detail = CustomDatFolderName.IsEmpty()
		? NSLOCTEXT("MattekarLobby", "NativeRetailDatMismatchDetail",
			"Download this server's data files, then choose their folder.")
		: NSLOCTEXT("MattekarLobby", "NativeCustomDatMismatchDetail",
			"It has probably updated them. Download the new files, then choose their folder.");
	return MakeStatus(Headline, Detail, EAcLobbyStatusAction::ChooseDataFolder, FText::FromString(ServerText));
}

FAcLobbyStatusMessage AcLobbyNativeStatus::DescribeDatProblem(const FString& DatDirectory)
{
	if (DatDirectory.IsEmpty())
	{
		return MakeStatus(
			NSLOCTEXT("MattekarLobby", "DatAssignmentMissingHead", "This server's data folder isn't available"),
			NSLOCTEXT("MattekarLobby", "DatAssignmentMissingDetail",
				"Choose another folder, or add it in Mattekar Setup."),
			EAcLobbyStatusAction::ChooseDataFolder);
	}
	const TArray<FString> Missing = AcFindMissingNativeDats(DatDirectory);
	if (Missing.IsEmpty())
	{
		return {};
	}
	return MakeStatus(
		NSLOCTEXT("MattekarLobby", "NativeMissingDatsHead", "This server's data folder is missing files"),
		FText::Format(NSLOCTEXT("MattekarLobby", "NativeMissingDatsDetail",
			"Missing {0}. Choose another folder, or repair it in Mattekar Setup."),
			FText::FromString(FString::Join(Missing, TEXT(", ")))),
		EAcLobbyStatusAction::ChooseDataFolder);
}

#if !UE_BUILD_SHIPPING
static FAutoConsoleCommandWithWorldAndArgs GAcLobbySampleStatusCommand(
	TEXT("ac.Lobby.SampleStatus"),
	TEXT("Show a sample server-select status (#9910): ac.Lobby.SampleStatus <clear|short|mismatch|classic|long>."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcLobbyDomain* Lobby = Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr;
		if (!Lobby || Args.IsEmpty())
		{
			return;
		}
		const FString Kind = Args[0].ToLower();
		if (Kind == TEXT("clear"))
		{
			Lobby->SetStatusForDevPreview(FAcLobbyStatusMessage(), EAcUiTone::Muted);
		}
		else if (Kind == TEXT("short"))
		{
			Lobby->SetStatusForDevPreview(AcLobbyNativeStatus::DescribeError(EAcNativeSessionError::ServerFull), EAcUiTone::Negative);
		}
		else if (Kind == TEXT("mismatch"))
		{
			Lobby->SetStatusForDevPreview(AcLobbyNativeStatus::DescribeServerEnd(
				TEXT("You have been booted from Asheron's Call because The location you are attempting to enter is not present in your data files."),
				TEXT("CustomDats")), EAcUiTone::Negative);
		}
		else if (Kind == TEXT("classic"))
		{
			FAcLobbyStatusMessage Classic;
			Classic.Headline = NSLOCTEXT("MattekarLobby", "SampleClassicHead", "This server runs an earlier version of the game");
			Classic.Detail = NSLOCTEXT("MattekarLobby", "SampleClassicDetail", "Choose its data folder, or press Play again to continue anyway.");
			Classic.Action = EAcLobbyStatusAction::ChooseDataFolder;
			Lobby->SetStatusForDevPreview(Classic, EAcUiTone::Negative);
		}
		else if (Kind == TEXT("long"))
		{
			Lobby->SetStatusForDevPreview(AcLobbyNativeStatus::DescribeServerEnd(
				TEXT("You have been booted from Asheron's Call for scheduled server maintenance. "
					"Please download the latest server patch notes and wait while the database finishes saving every character, "
					"allegiance house, and fellowship record. This maintenance window is expected to last about thirty minutes, "
					"after which the server will reopen with updated quest rewards and balance fixes across Dereth. "
					"Check the community Discord for live progress updates and full patch notes before logging back in."),
				FString()), EAcUiTone::Negative);
		}
	}));
#endif
