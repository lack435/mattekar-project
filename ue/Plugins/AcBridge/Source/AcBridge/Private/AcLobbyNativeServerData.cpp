#include "AcLobbyNativeServerData.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcInstallRelease.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeSession.h"
#include "AcNativeDatDirectory.h"
#include "AcNativeSession.h"
#include "AcNotificationsDomain.h"
#include "AcServerDataHttp.h"
#include "AcTeleportGate.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "MattekarGpuCrashDiagnostics.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Util/AcAtomicFile.h"

static TAutoConsoleVariable<int32> CVarServerData(
	TEXT("ac.ServerData"), 0,
	TEXT("Fetch the DAT records a listed server publishes before logging in to it (#10013).\n")
	TEXT(" 0: off, a server's own login patches only (the default, the editor included)\n")
	TEXT(" 1: on (the test channel's default); read when the server list opens"),
	ECVF_Default);

#if !UE_BUILD_SHIPPING
// A developer's own list, key and web server, over plain http too (tools/server_data_list.py make --test-key).
static TAutoConsoleVariable<FString> CVarServerDataListUrl(
	TEXT("ac.ServerData.ListUrl"), TEXT(""), TEXT("Development: read the server list from here instead (with ac.ServerData.ListKey)."));
static TAutoConsoleVariable<FString> CVarServerDataListKey(
	TEXT("ac.ServerData.ListKey"), TEXT(""), TEXT("Development: the public key the list at ac.ServerData.ListUrl is signed for."));
#endif

static const TCHAR* const AcServerDataListUrl = TEXT("https://download.mattekar.ac/player/server-data.txt");

bool AcLobbyServerData::ApplyChannelDefault(IConsoleVariable& Variable, const FString& Channel)
{
	return MattekarGpuCrashDiagnostics::ApplyTestChannelDefault(Variable, Channel);
}

void AcLobbyServerData::ApplyStartupDefault()
{
	const TOptional<FAcInstallRelease> Release =
		AcInstallRelease::Find(FPlatformProcess::ExecutablePath(), GIsEditor);
	if (Release.IsSet() && ApplyChannelDefault(*CVarServerData.AsVariable(), Release->Channel))
	{
		UE_LOG(LogAcBridge, Log, TEXT("Servers' published records are fetched on the test channel (#10013)"));
	}
}

FAcLobbyServerDataSource::~FAcLobbyServerDataSource()
{
	if (Request)
	{
		Request->OnProcessRequestComplete().Unbind();
		Request->CancelRequest();
	}
}

void FAcLobbyServerDataSource::Open(const FString& StoreDirectory)
{
	if (CVarServerData.GetValueOnGameThread() == 0)
	{
		return;
	}
	PublicKey = AcServerDataList::GetProductionPublicKey();
	FString Url = AcServerDataListUrl;
	FString CopyName = TEXT("server-data.txt");
#if !UE_BUILD_SHIPPING
	if (const FString Developer = CVarServerDataListUrl.GetValueOnGameThread(); !Developer.IsEmpty())
	{
		Url = Developer;
		PublicKey = CVarServerDataListKey.GetValueOnGameThread();
		bAllowPlainHttp = true;
		// Never in the place of the real one's copy.
		CopyName = TEXT("server-data-developer.txt");
	}
#endif
	CopyPath = StoreDirectory.IsEmpty() ? FString() : StoreDirectory / CopyName;
	TArray<uint8> Copy;
	if (!CopyPath.IsEmpty() && FPaths::FileExists(CopyPath) && FFileHelper::LoadFileToArray(Copy, *CopyPath))
	{
		Accept(Copy);
	}
	Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(Url);
	Request->SetVerb(TEXT("GET"));
	Request->SetHeader(TEXT("User-Agent"), TEXT("Mattekar"));
	Request->SetTimeout(5.0f);
	Request->OnProcessRequestComplete().BindSPLambda(this,
		[this](FHttpRequestPtr Finished, FHttpResponsePtr Response, bool bSucceeded)
	{
		const int32 Status = Response ? Response->GetResponseCode() : 0;
		// The engine follows a redirect; a list from another address is none.
		const bool bOurs = Finished && Finished->GetEffectiveURL() == Finished->GetURL();
		if (bSucceeded && bOurs && Status == 200 && Accept(Response->GetContent()) && !CopyPath.IsEmpty())
		{
			AcUtil::AcWriteFileAtomically(CopyPath, Response->GetContent());
		}
		UE_LOG(LogAcBridge, Log, TEXT("Server data: the list came with status %d; number %u of %s, %d servers"),
			Status, List.Number, List.Date.IsEmpty() ? TEXT("no date") : *List.Date, List.Servers.Num());
		Request.Reset();
	});
	Request->ProcessRequest();
}

bool FAcLobbyServerDataSource::Accept(TConstArrayView<uint8> Bytes)
{
	FAcServerDataList Read;
	FString Error;
	if (!AcServerDataList::Read(Bytes, PublicKey, bAllowPlainHttp, Read, Error))
	{
		UE_LOG(LogAcBridge, Warning, TEXT("Server data: a list is not used: %s"), *Error);
		return false;
	}
	if (Read.Number < List.Number)
	{
		return false;
	}
	List = MoveTemp(Read);
	return true;
}

static FText DescribeMegabytes(uint64 Bytes, bool bFraction)
{
	FNumberFormattingOptions Options;
	Options.SetMinimumFractionalDigits(bFraction ? 1 : 0);
	Options.SetMaximumFractionalDigits(bFraction ? 1 : 0);
	return FText::AsNumber(static_cast<double>(Bytes) / 1000000.0, &Options);
}

FAcLobbyStatusMessage AcLobbyServerData::DescribeProgress(const FAcServerDataProgress& Progress)
{
	FAcLobbyStatusMessage Message;
	switch (Progress.Step)
	{
	case EAcServerDataStep::Downloading:
	{
		const bool bSmall = Progress.BytesTotal < 10000000;
		Message.Headline = NSLOCTEXT("MattekarLobby", "ServerDataDownloading", "Downloading this server's world...");
		Message.Detail = FText::Format(NSLOCTEXT("MattekarLobby", "ServerDataSize", "{0} of {1} MB"),
			DescribeMegabytes(Progress.BytesDone, bSmall), DescribeMegabytes(Progress.BytesTotal, bSmall));
		break;
	}
	case EAcServerDataStep::Saving:
		Message.Headline = NSLOCTEXT("MattekarLobby", "ServerDataSaving", "Saving this server's world...");
		break;
	default:
		Message.Headline = NSLOCTEXT("MattekarLobby", "ServerDataChecking", "Checking this server's world...");
		break;
	}
	return Message;
}

FAcLobbyStatusMessage AcLobbyServerData::DescribeFailure(EAcServerDataOutcome Outcome, bool bCanRetry)
{
	FAcLobbyStatusMessage Message;
	Message.Action = bCanRetry ? EAcLobbyStatusAction::TryAgain : EAcLobbyStatusAction::None;
	switch (Outcome)
	{
	case EAcServerDataOutcome::Unreachable:
		Message.Headline = NSLOCTEXT("MattekarLobby", "ServerDataUnreachableHead", "Couldn't get this server's world");
		Message.Detail = NSLOCTEXT("MattekarLobby", "ServerDataUnreachable",
			"This server's website didn't answer. Check your internet connection, then try again.");
		break;
	case EAcServerDataOutcome::SaveFailed:
		Message.Headline = NSLOCTEXT("MattekarLobby", "ServerDataSaveFailedHead", "Couldn't save this server's world");
		Message.Detail = NSLOCTEXT("MattekarLobby", "ServerDataSaveFailed",
			"Check that your drive has free space, then try again.");
		break;
	case EAcServerDataOutcome::InUse:
		Message.Headline = NSLOCTEXT("MattekarLobby", "ServerDataInUseHead", "Another Mattekar is using this server's world");
		Message.Detail = NSLOCTEXT("MattekarLobby", "ServerDataInUse", "Close it, then try again.");
		break;
	default:
		Message.Headline = NSLOCTEXT("MattekarLobby", "ServerDataFailedHead", "Couldn't download this server's world");
		Message.Detail = NSLOCTEXT("MattekarLobby", "ServerDataFailed",
			"The download stopped before it was finished. Check your internet connection, then try again.");
		break;
	}
	return Message;
}

FText AcLobbyServerData::DescribeEarlierSet(const FAcServerDataResult& Result)
{
	const FText Date = FText::AsDate(FDateTime::FromUnixTimestamp(Result.InstalledAt), EDateTimeStyle::Long);
	switch (Result.Outcome)
	{
	case EAcServerDataOutcome::CurrentUnknown:
		return FText::Format(NSLOCTEXT("MattekarLobby", "ServerDataOffline",
			"Couldn't check for changes to this server's world. Playing with the version from {0}."), Date);
	case EAcServerDataOutcome::ChangesWait:
		return FText::Format(NSLOCTEXT("MattekarLobby", "ServerDataWaits",
			"This server's world has changes. Close the other Mattekar to get them. Playing with the version from {0}."), Date);
	default:
		return FText::GetEmpty();
	}
}

bool UAcLobbyDomain::BeginServerDataFetch()
{
	const FAcNativeLogin& Login = *Native->PendingLogin;
	const FAcServerDataEntry* Entry = Native->ServerDataSource ? Native->ServerDataSource->Find(Login.Host, Login.Port) : nullptr;
	if (!Entry)
	{
		return false;
	}
	FAcServerDataFetchPlan Plan;
	Plan.BaseUrl = Entry->BaseUrl;
	Plan.HelloUrl = FString::Printf(TEXT("http://%s:%d/ac-overlay/hello"), *Login.Host, Login.Port);
	Plan.DatDirectory = Login.DatDirectory;
	Plan.OverlayDirectory = AcFindNativeDatOverlayDirectory(Login.Host, Login.Port,
		AcResolveDatOverlaySourceKey(Login.DatDirectory, Login.DatFolderId));
	if (!Native->ServerDataTransport)
	{
		Native->ServerDataTransport = MakeShared<FAcServerDataHttp>();
	}
	Native->ServerDataFetch = MakeUnique<FAcServerDataFetch>(Plan, Native->ServerDataTransport.ToSharedRef());
	return true;
}

void UAcLobbyDomain::TickServerData()
{
	PostServerDataNotice();
	if (!Native->PendingLogin || GetFolderWait())
	{
		return;
	}
	if (!Native->ServerDataFetch)
	{
		if (Phase == EAcLobbyPhase::ClientEnding)
		{
			EndServerDataLogin({}, EAcUiTone::Muted);
		}
		else if (!Native->ServerDataSource || !Native->ServerDataSource->IsFirstListComing())
		{
			if (!BeginServerDataFetch())
			{
				BeginNativeSession();
			}
		}
		return;
	}
	const FAcServerDataResult* Result = Native->ServerDataFetch->FindResult();
	if (!Result)
	{
		const FAcLobbyStatusMessage Progress = AcLobbyServerData::DescribeProgress(Native->ServerDataFetch->GetProgress());
		if (Phase == EAcLobbyPhase::LoggingIn && Progress != StatusMessage)
		{
			SetStatus(Progress, EAcUiTone::Normal);
			Broadcast();
		}
		return;
	}
	const FAcServerDataResult Finished = *Result;
	const bool bCancelled = Native->ServerDataFetch->IsCancelled();
	Native->ServerDataFetch.Reset();
	if (bCancelled)
	{
		EndServerDataLogin({}, EAcUiTone::Muted);
		return;
	}
	if (!Finished.MayPlay())
	{
		const bool bCanRetry = State.FindServerAt(LoginServerHost, LoginServerPort) != nullptr;
		EndServerDataLogin(AcLobbyServerData::DescribeFailure(Finished.Outcome, bCanRetry), EAcUiTone::Negative);
		return;
	}
	Native->ServerDataInUse = Finished.InUse;
	if (BeginNativeSession())
	{
		Native->ServerDataNotice = AcLobbyServerData::DescribeEarlierSet(Finished);
	}
}

void UAcLobbyDomain::PostServerDataNotice()
{
	if (Native->ServerDataNotice.IsEmpty() || Phase != EAcLobbyPhase::NativeInWorld || !Subsystem)
	{
		return;
	}
	// A line lasts seconds: behind the arrival's portal it would be gone before the player looks, and Chat starts
	// over with the world.
	const UAcTeleportGate* Gate = Subsystem->GetDomain<UAcTeleportGate>();
	if (Gate && Gate->HidesWorld())
	{
		return;
	}
	if (UAcNotificationsDomain* Notifications = Subsystem->GetDomain<UAcNotificationsDomain>())
	{
		Notifications->Post(Native->ServerDataNotice, EAcNotificationSeverity::Warning);
	}
	Native->ServerDataNotice = FText::GetEmpty();
}

void UAcLobbyDomain::EndServerDataLogin(const FAcLobbyStatusMessage& Message, EAcUiTone Tone)
{
	Native->PendingLogin.Reset();
	Native->LauncherCharacter.Reset();
	Phase = EAcLobbyPhase::Idle;
	SetStatus(Message, Tone);
	Broadcast();
}
