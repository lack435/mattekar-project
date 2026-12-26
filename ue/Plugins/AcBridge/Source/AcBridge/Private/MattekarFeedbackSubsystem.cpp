#include "MattekarFeedbackSubsystem.h"

#include "AcAudioDomain.h"
#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AudioDevice.h"
#include "AudioMixerDevice.h"
#include "AudioThread.h"
#include "AcHeldKeyReport.h"
#include "AcInstallRelease.h"
#include "AcBridgeSubsystem.h"
#include "AcBugSnapshot.h"
#include "AcCharacterPresentationDomain.h"
#include "AcFeedbackWidget.h"
#include "AcGameThreadStallWatch.h"
#include "AcNotificationsDomain.h"
#include "AcScreenshot.h"
#include "AcUiWindowManager.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcLobbyStore.h"
#include "AcNativeDecalSidecar.h"
#include "AcNativeOperationHistory.h"
#include "AcNativeSessionTypes.h"
#include "AcPresentationFrame.h"
#include "AcPresentationFrameDomain.h"
#include "AcUpscalerPolicy.h"
#include "AcWineCompat.h"
#include "MattekarPlayerSettings.h"
#include "Algo/AllOf.h"
#include "Async/Async.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "HttpModule.h"
#include "Misc/FileHelper.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/App.h"
#include "Misc/Char.h"
#include "Misc/Compression.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DateTime.h"
#include "MattekarIntelXe.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarSettingsSubsystem.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RHI.h"
#include "Tasks/Task.h"

static const TCHAR* const FeedbackSection = TEXT("Mattekar.Feedback");
static const TCHAR* const HistorySection = TEXT("Mattekar.FeedbackHistory");

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<FString> CVarFeedbackDevDsn(TEXT("ac.Feedback.DevDsn"), FString(),
	TEXT("#7423: a developer build sends feedback only to this DSN, a local capture on this machine (127.0.0.1 or ")
	TEXT("localhost), never to the [Mattekar.Feedback] key. Empty: feedback is unavailable in this build."));
#endif

static int64 NowUnix()
{
	return FDateTime::UtcNow().ToUnixTimestamp();
}

// #8961: a Decal plugin host crash dump as a report carries it, gzipped (about a third of its size): false when it
// cannot be read or compressed.
static bool LoadCrashDump(const FString& Path, AcFeedback::FAttachment& OutAttachment)
{
	TArray<uint8> Dump;
	if (!FFileHelper::LoadFileToArray(Dump, *Path, FILEREAD_Silent) || Dump.IsEmpty())
	{
		return false;
	}
	int32 Size = FCompression::CompressMemoryBound(NAME_Gzip, Dump.Num());
	TArray<uint8> Compressed;
	Compressed.SetNumUninitialized(Size);
	if (!FCompression::CompressMemory(NAME_Gzip, Compressed.GetData(), Size, Dump.GetData(), Dump.Num()))
	{
		return false;
	}
	Compressed.SetNum(Size);
	OutAttachment = {TEXT("decal-host.dmp.gz"), TEXT("application/gzip"), MoveTemp(Compressed)};
	return true;
}

// The release the host named (-MattekarRelease, -MattekarChannel), validated as the crash reports' tag is
// (ue/Source/Mattekar/Mattekar.cpp).
static void ReadRelease(FString& OutRelease, FString& OutChannel)
{
	FString Version;
	FString Channel;
	FParse::Value(FCommandLine::Get(), TEXT("MattekarRelease="), Version);
	FParse::Value(FCommandLine::Get(), TEXT("MattekarChannel="), Channel);
	const bool bVersion = !Version.IsEmpty() && Version.Len() <= 32 &&
		Algo::AllOf(Version, [](TCHAR Character) { return FChar::IsDigit(Character) || Character == TEXT('.'); });
	const bool bChannel = !Channel.IsEmpty() && Channel.Len() <= 16 &&
		Algo::AllOf(Channel, [](TCHAR Character) { return Character >= TEXT('a') && Character <= TEXT('z'); });
	OutRelease = bVersion ? TEXT("mattekar@") + Version : FString();
	OutChannel = bChannel ? Channel : FString();
}

void UMattekarFeedbackSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	LoadHistory();
	WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddUObject(this, &UMattekarFeedbackSubsystem::HandleWorldCleanup);
}

void UMattekarFeedbackSubsystem::Deinitialize()
{
	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
	CloseWindow();
	if (Request.IsValid())
	{
		Request->OnProcessRequestComplete().Unbind();
		Request->CancelRequest();
		Request.Reset();
	}
	PendingDone.Unbind();
	Super::Deinitialize();
}

bool UMattekarFeedbackSubsystem::ResolveDsn(AcFeedback::FDsn& OutDsn) const
{
#if UE_BUILD_SHIPPING
	// A session that cannot ask the player (unattended, no rendering) has no one to write a report.
	if (FApp::IsUnattended() || !FApp::CanEverRender())
	{
		return false;
	}
	FString Text;
	GConfig->GetString(FeedbackSection, TEXT("Dsn"), Text, GEngineIni);
	return AcFeedback::ParseDsn(Text, OutDsn);
#else
	// A developer build never reaches a real project, whatever DSN is pasted in: only a capture on this machine.
	if (!AcFeedback::ParseDsn(CVarFeedbackDevDsn.GetValueOnGameThread(), OutDsn))
	{
		return false;
	}
	const FString& Host = OutDsn.Host;
	return Host == TEXT("127.0.0.1") || Host.Equals(TEXT("localhost"), ESearchCase::IgnoreCase);
#endif
}

bool UMattekarFeedbackSubsystem::IsAvailable() const
{
	AcFeedback::FDsn Dsn;
	return ResolveDsn(Dsn);
}

int64 UMattekarFeedbackSubsystem::GetSecondsUntilAllowed(bool& bOutDailyLimit) const
{
	return AcFeedback::SecondsUntilAllowed(History, NowUnix(), AcFeedback::LocalUtcOffsetSeconds(), bOutDailyLimit);
}

AcFeedback::FRedactor UMattekarFeedbackSubsystem::MakeRedactor() const
{
	AcFeedback::FRedactor Redactor;
	// Folders before names: the longest value is replaced first anyway, these just read best whole.
	Redactor.Add(FPlatformProcess::UserHomeDir(), TEXT("<home>"));
	Redactor.Add(FPlatformProcess::UserDir(), TEXT("<documents>"));
	Redactor.Add(FPlatformProcess::UserSettingsDir(), TEXT("<appdata>"));
	Redactor.Add(FPlatformProcess::UserName(false), TEXT("<user>"));
	Redactor.Add(FPlatformProcess::ComputerName(), TEXT("<computer>"));
	const UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (const UAcLobbyDomain* Lobby = Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr)
	{
		Redactor.Add(Lobby->GetLoginAccountName(), TEXT("<account>"));
		for (const FAcLobbyAccount& Account : Lobby->GetState().Accounts)
		{
			Redactor.Add(Account.UserName, TEXT("<account>"));
			Redactor.Add(Account.Alias, TEXT("<account>"));
		}
		for (const FAcLobbyServer& Server : Lobby->GetState().Servers)
		{
			Redactor.Add(Server.Host, TEXT("<server>"));
		}
		if (const FAcNativeSessionUpdate* Update = Lobby->GetNativeUpdate())
		{
			for (const FAcNativeCharacter& Character : Update->Characters)
			{
				Redactor.Add(Character.Name, TEXT("<character>"));
			}
		}
	}
	return Redactor;
}

TArray<FString> UMattekarFeedbackSubsystem::BuildLogExcerpt() const
{
	return MakeRedactor().RedactLog(AcBugSnapshot::ReadLogTail());
}

void UMattekarFeedbackSubsystem::AddAudioTags(const UWorld* World, const UAcAudioDomain* Audio,
	AcFeedback::FReport& Report) const
{
	FString Device = TEXT("none");
	FAudioDevice* const AudioDevice = World ? World->GetAudioDeviceRaw() : nullptr;
	if (AudioDevice)
	{
		// Every UE5 audio device is the mixer. Its device info is rewritten on the audio thread when the output
		// device swaps, so copy it there behind a fence (inline when there is no audio thread).
		const Audio::FMixerDevice* const Mixer = static_cast<Audio::FMixerDevice*>(AudioDevice);
		Audio::FAudioPlatformDeviceInfo Info;
		FAudioThread::RunCommandOnAudioThread([Mixer, &Info]() { Info = Mixer->GetPlatformDeviceInfo(); });
		FAudioCommandFence Fence;
		Fence.BeginFence();
		Fence.Wait();
		// A device name can carry the Windows user or computer name: redacted as the log is.
		Device = FString::Printf(TEXT("%s (%d ch, %d Hz)"), Info.Name.IsEmpty() ? TEXT("<unnamed>") : *Info.Name,
			Info.NumChannels, Info.SampleRate);
		Device = MakeRedactor().Redact(Device);
	}
	Report.Tags.Emplace(TEXT("audio_device"), Device.Left(200));
	if (const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get())
	{
		Report.Tags.Emplace(TEXT("audio_volume"), FString::Printf(
			TEXT("master=%.2f world=%.2f ambience=%.2f weather=%.2f interface=%.2f music=%.2f unfocused=%.2f"),
			Settings->GetMattekarEffectsVolume(), Settings->GetWorldVolume(), Settings->GetAmbienceVolume(),
			Settings->GetWeatherVolume(), Settings->GetInterfaceVolume(), Settings->GetMusicVolume(),
			FApp::GetUnfocusedVolumeMultiplier()));
	}
	if (Audio)
	{
		Report.Tags.Emplace(TEXT("audio_owner"), Audio->DescribeOwnerForReport());
		Report.Tags.Emplace(TEXT("audio_registry"), Audio->DescribeRegistryForReport());
		// The full readiness line goes to the attached log, which is read from the file next.
		UE_LOG(LogAcUi, Log, TEXT("Feedback: audio at report: %s"), *Audio->DescribeOwnershipReadiness());
		GLog->Flush();
	}
}

void UMattekarFeedbackSubsystem::FillReport(AcFeedback::FReport& Report) const
{
	FString Channel;
	ReadRelease(Report.Release, Channel);
	Report.Environment = Channel.IsEmpty() ? TEXT("development") : Channel;
	Report.OsVersion = FPlatformMisc::GetOSVersion();
	Report.Gpu = AcFeedback::ReadRhiGpu();
	Report.Tags.Emplace(TEXT("process"), TEXT("game"));
	Report.Tags.Emplace(TEXT("build"), LexToString(FApp::GetBuildConfiguration()));
	// Proton players report as Windows 10 (MATTEKAR-W/X): name the Wine version so a report says it ran under Wine.
	const FString WineVersion = AcWineCompat::GetWineVersion();
	if (!WineVersion.IsEmpty())
	{
		Report.Tags.Emplace(TEXT("wine"), WineVersion.Left(200));
	}
	if (!Channel.IsEmpty())
	{
		Report.Tags.Emplace(TEXT("channel"), Channel);
	}
	if (const FString Flavor = AcInstallRelease::ReadFlavor(FCommandLine::Get()); !Flavor.IsEmpty())
	{
		Report.Tags.Emplace(TEXT("flavor"), Flavor);
	}
	const UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcLobbyDomain* Lobby = Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr;
	Report.Tags.Emplace(TEXT("backend"), Lobby && Lobby->IsNativeBackend() ? TEXT("native") : TEXT("retail"));
	// Decal in tags too, which come even when the player leaves the log out: whether it was asked for and its plugin
	// host ran, and what the host said failed to load (Decal plugin and service names, never the player's).
	if (Lobby)
	{
		Report.Tags.Emplace(TEXT("decal"), Lobby->GetDecalReportState());
		const TArray<FString> Failed = Lobby->GetDecalFailedComponents();
		if (!Failed.IsEmpty())
		{
			// The names come from the registry, which a player could have edited: redacted as the log is. Sentry keeps
			// a tag value up to 200 characters.
			Report.Tags.Emplace(TEXT("decal_failed"), MakeRedactor().Redact(FString::Join(Failed, TEXT(", "))).Left(200));
		}
		// #7498: how the plugin host ended (an exit code names a crash), searchable without the log.
		const FString Exit = Lobby->GetDecalExitReport();
		if (!Exit.IsEmpty())
		{
			Report.Tags.Emplace(TEXT("decal_exit"), Exit);
		}
	}
	// #7892: the upscaler that ran and the Intel features' state, searchable without the log (an Arc tester's report).
	if (const UMattekarSettingsSubsystem* Settings = GetGameInstance() ? GetGameInstance()->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr)
	{
		const AcUpscalerPolicy::FResolved& Effective = Settings->GetEffectivePolicy();
		Report.Tags.Emplace(TEXT("upscaler"), AcUpscalerPolicy::UpscalerDisplayName(Effective.Upscaler).ToString());
		Report.Tags.Emplace(TEXT("frame_generation"), Effective.IsFrameGenerationActive() ? TEXT("on") : TEXT("off"));
		Report.Tags.Emplace(TEXT("xess_test_features"), MattekarIntelXe::AreTestFeaturesEnabled() ? TEXT("on") : TEXT("off"));
	}
	const UAcLegacyViewDomain* LegacyView = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
	Report.Tags.Emplace(TEXT("view"), LegacyView && LegacyView->GetMode() != EAcLegacyViewMode::Remastered
		? TEXT("original") : TEXT("remastered"));
	// #8237: which render path each presentation family was on; "view" only tells Original View from the rest.
	if (const UMattekarRenditionSubsystem* Rendition = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr)
	{
		const UAcCharacterPresentationDomain* Characters = Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
		AcFeedback::AddPresentation(Rendition->GetStatusSnapshotRef(),
			Characters ? TOptional<bool>(Characters->IsCreatureReplacementRemastered()) : TOptional<bool>(), Report);
	}
	// #8949: why a game would be silent while music plays: the output device, the audio owner and the volumes.
	AddAudioTags(World, Bridge ? Bridge->GetDomain<UAcAudioDomain>() : nullptr, Report);
	// #8410: a key the engine holds while the OS says it is up lost its release somewhere, and its next press does
	// nothing. The tag names each such key; the log line has every held key's layers and the hold-run state.
	if (const UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr)
	{
		const TArray<FAcHeldKeyState> HeldKeys = Input->CollectHeldKeyStates();
		Report.Tags.Emplace(TEXT("held_key_mismatch"), AcHeldKeyReport::SummarizeMismatches(HeldKeys));
		Report.Tags.Emplace(TEXT("run_key"), Input->IsRunKeyHeld() ? TEXT("held") : TEXT("up"));
		UE_LOG(LogAcUi, Log, TEXT("Feedback: held keys at report: %s"),
			*AcHeldKeyReport::DescribeAll(HeldKeys, Input->IsRunKeyHeld()));
		// The attached log is read from the file next: put this line in it.
		GLog->Flush();
	}
	// Where the player stood: a landblock and cell are places in the game world, not the player's.
	const UAcPresentationFrameDomain* Frames = Bridge ? Bridge->GetDomain<UAcPresentationFrameDomain>() : nullptr;
	const TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> Place =
		Frames ? Frames->GetWorldPresentationContext() : nullptr;
	const bool bInWorld = Place.IsValid() && Place->bInWorld && Place->PlayerCellId != 0;
	Report.Tags.Emplace(TEXT("in_world"), bInWorld ? TEXT("yes") : TEXT("no"));
	if (bInWorld)
	{
		Report.Tags.Emplace(TEXT("landblock"), FString::Printf(TEXT("0x%04X"), Place->PlayerCellId >> 16));
		Report.Tags.Emplace(TEXT("cell"), FString::Printf(TEXT("0x%08X"), Place->PlayerCellId));
	}
	if (const UGameUserSettings* Settings = UGameUserSettings::GetGameUserSettings())
	{
		Report.Tags.Emplace(TEXT("quality"), FString::FromInt(Settings->GetOverallScalabilityLevel()));
	}
	FVector2D Viewport = FVector2D::ZeroVector;
	if (UGameViewportClient* Client = World ? World->GetGameViewport() : nullptr)
	{
		Client->GetViewportSize(Viewport);
		Report.Tags.Emplace(TEXT("resolution"),
			FString::Printf(TEXT("%dx%d"), FMath::RoundToInt(Viewport.X), FMath::RoundToInt(Viewport.Y)));
	}
	// #8694: searchable low-cardinality Sentry tags for game/render stalls and long Win32 modal loops.
	FAcStallReportSummary StallSummary = AcGameThreadStallWatchdog::BuildReportSummary();
	if (!StallSummary.WorstTopModule.IsEmpty())
	{
		StallSummary.WorstTopModule = MakeRedactor().Redact(StallSummary.WorstTopModule).Left(200);
	}
	AcGameThreadStallWatchdog::AddReportTags(StallSummary, Report.Tags);
}

void UMattekarFeedbackSubsystem::Send(const FAcFeedbackDraft& Draft, FAcFeedbackSendDone OnDone)
{
	check(IsInGameThread());
	auto Refuse = [&OnDone](EAcFeedbackSendResult Result)
	{
		OnDone.ExecuteIfBound(Result);
	};
	AcFeedback::FDsn Dsn;
	if (!ResolveDsn(Dsn))
	{
		return Refuse(EAcFeedbackSendResult::Unavailable);
	}
	if (bSending)
	{
		return Refuse(EAcFeedbackSendResult::Busy);
	}
	if (!AcFeedback::ValidateMessage(Draft.Message).IsEmpty())
	{
		return Refuse(EAcFeedbackSendResult::InvalidMessage);
	}
	bool bDailyLimit = false;
	if (GetSecondsUntilAllowed(bDailyLimit) > 0)
	{
		return Refuse(EAcFeedbackSendResult::TooSoon);
	}
	if (Draft.ScreenshotJpeg.Num() > AcFeedback::MaximumScreenshotBytes)
	{
		return Refuse(EAcFeedbackSendResult::TooLarge);
	}

	// What needs the game's objects is read here; the log is read, redacted and packed off the game thread.
	AcFeedback::FReport Report;
	Report.Kind = Draft.Kind;
	Report.Message = Draft.Message;
	Report.Contact = Draft.Contact;
	FillReport(Report);
	if (Draft.ScreenshotJpeg.Num() > 0)
	{
		Report.Attachments.Add({TEXT("screenshot.jpg"), TEXT("image/jpeg"), Draft.ScreenshotJpeg});
	}
	// What the player left out, so a report with no attachment reads as their choice, not as one lost on the way.
	Report.Tags.Emplace(TEXT("screenshot"), Draft.ScreenshotJpeg.Num() > 0 ? TEXT("attached")
		: Screenshot.IsSet() ? TEXT("declined") : TEXT("unavailable"));
	Report.Tags.Emplace(TEXT("log"), Draft.bIncludeLog ? TEXT("attached") : TEXT("declined"));
	AcFeedback::FRedactor Redactor = Draft.bIncludeLog ? MakeRedactor() : AcFeedback::FRedactor();
	// #7498: the plugin host's lines for the whole login, which the log's tail misses when it failed at the start.
	TArray<FString> DecalHostLines;
	// #8961: the plugin host's newest crash dump, when it crashed within the last day (this run or the one before).
	FString DecalDumpPath;
	if (Draft.bIncludeLog)
	{
		const UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
		const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		if (const UAcLobbyDomain* Lobby = Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr)
		{
			DecalHostLines = Lobby->GetDecalReportLines();
		}
		DecalDumpPath = FAcNativeDecalSidecar::FindRecentCrashDump(FAcNativeDecalSidecar::GetCrashDumpDirectory(),
			FDateTime::UtcNow());
	}
	// #7892: the adapter, swapchain and XeSS / XeLL / XeFG start-up lines with the SDK's result codes, which the log's
	// tail misses because they come first.
	TArray<FString> XessLines;
	if (Draft.bIncludeLog)
	{
		XessLines = MattekarIntelXe::GetDiagnosticLines();
	}
	// #8679: the player's recent raises, casts, uses and stance changes with what came of each, which the log's tail
	// loses within minutes of play.
	TArray<FString> OperationLines;
	// #8694: full game/render thread stall stacks, RHI/GPU timings, and Win32 modal/focus/activation history.
	TArray<FString> StallLines;
	if (Draft.bIncludeLog)
	{
		OperationLines = FAcOperationHistory::Get().ReadLines();
		StallLines = AcGameThreadStallWatchdog::BuildReportLines();
	}
	ForgetUnsentReport();
	bSending = true;
	PendingDone = MoveTemp(OnDone);
	// #7455: the id is chosen here and logged with the result, so a report can be found in Sentry by it.
	PendingEventId = AcFeedback::NewEventId();
	const TWeakObjectPtr<UMattekarFeedbackSubsystem> WeakThis(this);
	UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[WeakThis, Dsn, Report = MoveTemp(Report), Redactor = MoveTemp(Redactor), bIncludeLog = Draft.bIncludeLog,
			DecalHostLines = MoveTemp(DecalHostLines), DecalDumpPath = MoveTemp(DecalDumpPath), XessLines = MoveTemp(XessLines),
			OperationLines = MoveTemp(OperationLines), StallLines = MoveTemp(StallLines), EventId = PendingEventId]() mutable
		{
			bool bDecalDumpAttached = false;
			if (bIncludeLog)
			{
				const FString Excerpt = FString::Join(Redactor.RedactLog(AcBugSnapshot::ReadLogTail()), TEXT("\n")) + TEXT("\n");
				AcFeedback::FAttachment Log{TEXT("mattekar-log.txt"), TEXT("text/plain"), {}};
				const FTCHARToUTF8 Utf8(*Excerpt, Excerpt.Len());
				Log.Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
				Report.Attachments.Add(MoveTemp(Log));
				if (!XessLines.IsEmpty())
				{
					AcFeedback::FAttachment Xess{TEXT("xess-diagnostics.txt"), TEXT("text/plain"),
						AcFeedback::BuildLineExcerpt(Redactor, XessLines)};
					Report.Attachments.Add(MoveTemp(Xess));
				}
				if (!DecalHostLines.IsEmpty())
				{
					AcFeedback::FAttachment Host{TEXT("decal-host.txt"), TEXT("text/plain"),
						AcFeedback::BuildLineExcerpt(Redactor, DecalHostLines)};
					Report.Attachments.Add(MoveTemp(Host));
				}
				if (!OperationLines.IsEmpty())
				{
					AcFeedback::FAttachment Operations{TEXT("operation-history.txt"), TEXT("text/plain"),
						AcFeedback::BuildLineExcerpt(Redactor, OperationLines)};
					Report.Attachments.Add(MoveTemp(Operations));
				}
				if (!StallLines.IsEmpty())
				{
					AcFeedback::FAttachment Stalls{TEXT("stall-diagnostics.txt"), TEXT("text/plain"),
						AcFeedback::BuildLineExcerpt(Redactor, StallLines)};
					Report.Attachments.Add(MoveTemp(Stalls));
				}
				if (!DecalDumpPath.IsEmpty())
				{
					AcFeedback::FAttachment Dump;
					if (LoadCrashDump(DecalDumpPath, Dump))
					{
						Report.Attachments.Add(MoveTemp(Dump));
						Report.Tags.Emplace(TEXT("decal_dump"), TEXT("attached"));
						bDecalDumpAttached = true;
					}
					else
					{
						Report.Tags.Emplace(TEXT("decal_dump"), TEXT("unreadable"));
					}
				}
			}
			TArray<uint8> Envelope = AcFeedback::BuildEnvelope(Report, EventId, NowUnix());
			// The dump is the one attachment the report can go without: one too large for the rest is left out.
			if (bDecalDumpAttached && Envelope.Num() > AcFeedback::MaximumEnvelopeBytes)
			{
				Report.Attachments.Pop();
				Report.Tags.FindByPredicate([](const TPair<FString, FString>& Tag)
				{
					return Tag.Key == TEXT("decal_dump");
				})->Value = TEXT("too_large");
				Envelope = AcFeedback::BuildEnvelope(Report, EventId, NowUnix());
			}
			AsyncTask(ENamedThreads::GameThread, [WeakThis, Dsn, Envelope = MoveTemp(Envelope), Report = MoveTemp(Report),
				EventId]() mutable
			{
				UMattekarFeedbackSubsystem* This = WeakThis.Get();
				if (!This)
				{
					return;
				}
				// #7489: held until it is sent, so a player whose send fails can keep it or post it another way.
				This->UnsentReport = MoveTemp(Report);
				This->UnsentEventId = EventId;
				if (Envelope.Num() > AcFeedback::MaximumEnvelopeBytes)
				{
					This->Finish(EAcFeedbackSendResult::TooLarge, false);
					return;
				}
				This->Request = FHttpModule::Get().CreateRequest();
				This->Request->SetURL(Dsn.EnvelopeUrl());
				This->Request->SetVerb(TEXT("POST"));
				This->Request->SetHeader(TEXT("Content-Type"), TEXT("application/x-sentry-envelope"));
				This->Request->SetHeader(TEXT("X-Sentry-Auth"), Dsn.AuthHeader());
				This->Request->SetTimeout(30.0f);
				This->Request->SetContent(MoveTemp(Envelope));
				This->Request->OnProcessRequestComplete().BindWeakLambda(This,
					[This](FHttpRequestPtr Sent, FHttpResponsePtr Response, bool bConnected)
					{
						const int32 Code = Response.IsValid() ? Response->GetResponseCode() : 0;
						if (bConnected && Code >= 200 && Code < 300)
						{
							This->Finish(EAcFeedbackSendResult::Sent, true);
						}
						else
						{
							// #7489: with no answer, how it failed and after how long tell a blocked host or a refused
							// certificate (ConnectionError, quickly) from a slow upload (TimedOut at the limit). HTTP's
							// own warning above this line has libcurl's error.
							UE_LOG(LogAcUi, Log, TEXT("Feedback: the report was not accepted (HTTP %d, %s after %.1f s)"), Code,
								Sent.IsValid() ? LexToString(Sent->GetFailureReason()) : TEXT("no request"),
								Sent.IsValid() ? Sent->GetElapsedTime() : 0.0f);
							This->Finish(Code > 0 ? EAcFeedbackSendResult::Refused : EAcFeedbackSendResult::NetworkError, Code > 0);
						}
					});
				if (!This->Request->ProcessRequest())
				{
					UE_LOG(LogAcUi, Log, TEXT("Feedback: the report could not be started"));
					This->Finish(EAcFeedbackSendResult::NetworkError, false);
				}
			});
		});
}

void UMattekarFeedbackSubsystem::Finish(const EAcFeedbackSendResult Result, const bool bReachedServer)
{
	// A report Sentry saw (taken or refused) counts against the limits, so a refusal is not retried at once.
	if (bReachedServer)
	{
		AcFeedback::RecordSend(History, NowUnix(), AcFeedback::LocalUtcOffsetSeconds());
		SaveHistory();
	}
	Request.Reset();
	bSending = false;
	if (Result == EAcFeedbackSendResult::Sent)
	{
		ForgetUnsentReport();
	}
	FAcFeedbackSendDone Done = MoveTemp(PendingDone);
	PendingDone.Unbind();
	const FString EventId = MoveTemp(PendingEventId);
	PendingEventId.Reset();
	UE_LOG(LogAcUi, Log, TEXT("Feedback: %s (event %s)"),
		Result == EAcFeedbackSendResult::Sent ? TEXT("report sent") : TEXT("report not sent"), *EventId);
	Done.ExecuteIfBound(Result);
}

void UMattekarFeedbackSubsystem::LoadHistory()
{
	FString Value;
	if (GConfig->GetString(HistorySection, TEXT("LastSendUnix"), Value, GGameUserSettingsIni))
	{
		LexFromString(History.LastSendUnix, *Value);
	}
	if (GConfig->GetString(HistorySection, TEXT("DayIndex"), Value, GGameUserSettingsIni))
	{
		LexFromString(History.DayIndex, *Value);
	}
	GConfig->GetInt(HistorySection, TEXT("SendsToday"), History.SendsToday, GGameUserSettingsIni);
	GConfig->GetString(HistorySection, TEXT("Contact"), RememberedContact, GGameUserSettingsIni);
	RememberedContact = AcFeedback::NormalizeContact(RememberedContact);
}

// GameUserSettings.ini is half of the settings pair: only its journaled commit may write it (#8707). A
// direct flush would write it behind the journal, and the next launch would report the drift as corruption.
void UMattekarFeedbackSubsystem::CommitSettings()
{
	FString Error;
	if (!UMattekarPlayerSettings::FlushUserConfig(Error))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Feedback: the send history was not saved: %s"), *Error);
	}
}

void UMattekarFeedbackSubsystem::SaveHistory() const
{
	if (bSettingsDetached)
	{
		return;
	}
	GConfig->SetString(HistorySection, TEXT("LastSendUnix"), *LexToString(History.LastSendUnix), GGameUserSettingsIni);
	GConfig->SetString(HistorySection, TEXT("DayIndex"), *LexToString(History.DayIndex), GGameUserSettingsIni);
	GConfig->SetInt(HistorySection, TEXT("SendsToday"), History.SendsToday, GGameUserSettingsIni);
	CommitSettings();
}

void UMattekarFeedbackSubsystem::ResetLimitsForDevelopment()
{
	History = AcFeedback::FSendHistory();
	SaveHistory();
}

void UMattekarFeedbackSubsystem::RememberContact(const FString& Contact)
{
	// A report sent with the field emptied forgets it: the player took it back.
	const FString Normalized = AcFeedback::NormalizeContact(Contact);
	if (RememberedContact == Normalized)
	{
		return;
	}
	RememberedContact = Normalized;
	if (bSettingsDetached)
	{
		return;
	}
	if (RememberedContact.IsEmpty())
	{
		GConfig->RemoveKey(HistorySection, TEXT("Contact"), GGameUserSettingsIni);
	}
	else
	{
		GConfig->SetString(HistorySection, TEXT("Contact"), *RememberedContact, GGameUserSettingsIni);
	}
	CommitSettings();
}

bool UMattekarFeedbackSubsystem::CanOpenWindow(const UWorld* World, FText& OutWhyNot) const
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (!IsAvailable())
	{
		OutWhyNot = NSLOCTEXT("MattekarFeedback", "NotAvailable", "Feedback is not available in this version of the game.");
		return false;
	}
	if (!Bridge || !Bridge->WasLastFrameInWorld())
	{
		OutWhyNot = NSLOCTEXT("MattekarFeedback", "NotInWorld", "Feedback can be sent once you are in the world.");
		return false;
	}
	OutWhyNot = FText::GetEmpty();
	return true;
}

bool UMattekarFeedbackSubsystem::IsWindowOpen() const
{
	return Window.IsValid() && Window->IsInViewport();
}

void UMattekarFeedbackSubsystem::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	if (HookedWindowManager.Get() == &WindowManager)
	{
		return;
	}
	HookedWindowManager = &WindowManager;
	const TWeakObjectPtr<UMattekarFeedbackSubsystem> Weak(this);
	// Close only (the registry's CloseOnly): the window opens from the System Menu and chat, with a screenshot.
	FAcUiWindowHooks Hooks;
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		if (!Weak.IsValid() || !Weak->IsWindowOpen())
		{
			return false;
		}
		Weak->CloseWindow();
		Outcome.Via = TEXT("UMattekarFeedbackSubsystem::CloseWindow");
		return true;
	};
	WindowManager.RegisterWindowHooks(TEXT("Feedback"), MoveTemp(Hooks));
}

void UMattekarFeedbackSubsystem::TakeScreenshot(UWorld& World)
{
	Screenshot.Reset();
	const AcScreenshot::FMode* Mode = AcScreenshot::FindMode(AcScreenshot::DefaultModeName);
	TArray<FColor> Pixels;
	FIntPoint Size = FIntPoint::ZeroValue;
	FString Error;
	if (!Mode || !AcScreenshot::CaptureGameViewportPixels(World.GetGameViewport(), *Mode, Pixels, Size, Error))
	{
		UE_LOG(LogAcUi, Log, TEXT("Feedback: no screenshot (%s)"), *Error);
		return;
	}
	AcFeedback::FScreenshot Shot;
	if (AcFeedback::EncodeScreenshot(Pixels, Size, Shot))
	{
		Screenshot = MoveTemp(Shot);
	}
	else
	{
		UE_LOG(LogAcUi, Log, TEXT("Feedback: the screenshot could not be made small enough to send"));
	}
}

bool UMattekarFeedbackSubsystem::OpenWindow(UWorld& World, const EAcFeedbackKind Kind, const FString& Message,
	FText& OutWhyNot)
{
	if (!CanOpenWindow(&World, OutWhyNot))
	{
		return false;
	}
	UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	if (UAcUiWindowManager* WindowManager = Bridge ? Bridge->GetDomain<UAcUiWindowManager>() : nullptr)
	{
		RegisterWindowHooks(*WindowManager);
	}
	if (!IsWindowOpen())
	{
		CloseWindow();
		// The picture is of the game as the player saw it, before this window covers it.
		TakeScreenshot(World);
		UAcFeedbackWidget* Created = CreateWidget<UAcFeedbackWidget>(&World, UAcFeedbackWidget::StaticClass());
		if (!Created)
		{
			OutWhyNot = NSLOCTEXT("MattekarFeedback", "NoWindow", "The feedback window could not be opened.");
			return false;
		}
		Created->SetFeedback(this);
		if (!UAcUiWindowManager::PresentIn(Bridge, Created))
		{
			OutWhyNot = NSLOCTEXT("MattekarFeedback", "NoWindow", "The feedback window could not be opened.");
			return false;
		}
		Window = Created;
	}
	Window->Begin(Kind, Message);
	return true;
}

void UMattekarFeedbackSubsystem::HandleWorldCleanup(UWorld* World, const bool bSessionEnded, const bool bCleanupResources)
{
	(void)bSessionEnded;
	(void)bCleanupResources;
	if (World && Window.IsValid() && Window->GetWorld() == World)
	{
		CloseWindow();
	}
}

void UMattekarFeedbackSubsystem::CloseWindow()
{
	if (UAcFeedbackWidget* Open = Window.Get())
	{
		Open->SetFeedback(nullptr);
		Open->RemoveFromParent();
	}
	Window.Reset();
	Screenshot.Reset();
	// A send still on its way keeps its report until it ends: sent, or failed with its window gone, it is forgotten.
	if (!bSending)
	{
		ForgetUnsentReport();
	}
}

void UMattekarFeedbackSubsystem::ForgetUnsentReport()
{
	UnsentReport.Reset();
	UnsentEventId.Reset();
	UnsentFolder.Reset();
}

FString UMattekarFeedbackSubsystem::GetIssueUrl() const
{
	if (!IssueUrlOverride.IsEmpty())
	{
		return IssueUrlOverride;
	}
	FString Url;
	GConfig->GetString(FeedbackSection, TEXT("IssueUrl"), Url, GEngineIni);
	return Url;
}

bool UMattekarFeedbackSubsystem::CanOpenIssue() const
{
	return HasUnsentReport() && !AcFeedback::BuildIssueUrl(GetIssueUrl(), UnsentReport.GetValue()).IsEmpty();
}

bool UMattekarFeedbackSubsystem::WriteUnsentReport(const FString& Folder, FString& OutText) const
{
	if (!UnsentReport.IsSet() || !IFileManager::Get().MakeDirectory(*Folder, true))
	{
		return false;
	}
	OutText = AcFeedback::FormatReportText(UnsentReport.GetValue(), UnsentEventId);
	if (!FFileHelper::SaveStringToFile(OutText, *FPaths::Combine(Folder, TEXT("report.txt")),
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return false;
	}
	for (const AcFeedback::FAttachment& Attachment : UnsentReport->Attachments)
	{
		// The names are the game's own (screenshot.jpg, mattekar-log.txt), never the player's.
		if (!FFileHelper::SaveArrayToFile(Attachment.Bytes, *FPaths::Combine(Folder, Attachment.FileName)))
		{
			return false;
		}
	}
	return true;
}

bool UMattekarFeedbackSubsystem::SaveUnsentReport(FString& OutFolder)
{
	if (!HasUnsentReport())
	{
		return false;
	}
	FString Text;
	if (UnsentFolder.IsEmpty())
	{
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Feedback"),
			FDateTime::Now().ToString(TEXT("%Y-%m-%d_%H-%M-%S"))));
		if (!WriteUnsentReport(Folder, Text))
		{
			UE_LOG(LogAcUi, Warning, TEXT("Feedback: the unsent report could not be saved in %s"), *Folder);
			return false;
		}
		UnsentFolder = Folder;
		UE_LOG(LogAcUi, Log, TEXT("Feedback: the unsent report (event %s) was saved in %s"), *UnsentEventId, *Folder);
	}
	else
	{
		Text = AcFeedback::FormatReportText(UnsentReport.GetValue(), UnsentEventId);
	}
	FPlatformApplicationMisc::ClipboardCopy(*Text);
	FPlatformProcess::ExploreFolder(*UnsentFolder);
	OutFolder = UnsentFolder;
	return true;
}

bool UMattekarFeedbackSubsystem::OpenIssueForUnsentReport(bool& bOutSaved)
{
	bOutSaved = false;
	if (!CanOpenIssue())
	{
		return false;
	}
	const FString Url = AcFeedback::BuildIssueUrl(GetIssueUrl(), UnsentReport.GetValue());
	FString Folder;
	// The issue page opens even when the files could not be written: its text needs none of them.
	bOutSaved = SaveUnsentReport(Folder);
	FString Error;
	FPlatformProcess::LaunchURL(*Url, nullptr, &Error);
	if (!Error.IsEmpty())
	{
		UE_LOG(LogAcUi, Warning, TEXT("Feedback: the issue page could not be opened (%s)"), *Error);
		return false;
	}
	return true;
}

void UMattekarFeedbackSubsystem::SendFromWindow(const EAcFeedbackKind Kind, const FString& Message,
	const FString& Contact, const bool bAttachScreenshotNow, const bool bIncludeLog)
{
	FAcFeedbackDraft Draft;
	Draft.Kind = Kind;
	Draft.Message = Message;
	Draft.Contact = AcFeedback::NormalizeContact(Contact);
	Draft.bIncludeLog = bIncludeLog;
	if (bAttachScreenshotNow && Screenshot.IsSet())
	{
		Draft.ScreenshotJpeg = Screenshot->Jpeg;
	}
	const TWeakObjectPtr<UMattekarFeedbackSubsystem> Weak(this);
	// The window that sent: closed and opened again meanwhile, the new one is another draft the answer must not touch.
	const TWeakObjectPtr<UAcFeedbackWidget> Sender = Window;
	Send(Draft, FAcFeedbackSendDone::CreateLambda([Weak, Sender, SentContact = Draft.Contact](const EAcFeedbackSendResult Result)
	{
		UMattekarFeedbackSubsystem* This = Weak.Get();
		if (!This)
		{
			return;
		}
		if (Result == EAcFeedbackSendResult::Sent)
		{
			This->RememberContact(SentContact);
		}
		UAcFeedbackWidget* StillOpen = Sender.IsValid() && This->Window.Get() == Sender.Get() ? Sender.Get() : nullptr;
		if (Result != EAcFeedbackSendResult::Sent)
		{
			if (StillOpen)
			{
				StillOpen->ShowSendResult(Result);
			}
			else
			{
				// #7489: the window that sent closed meanwhile, so nothing can offer the report: it is not kept.
				This->ForgetUnsentReport();
			}
			return;
		}
		const UWorld* World = StillOpen ? StillOpen->GetWorld() : This->GetGameInstance()->GetWorld();
		if (StillOpen)
		{
			This->CloseWindow();
		}
		const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		if (UAcNotificationsDomain* Notifications = Bridge ? Bridge->GetDomain<UAcNotificationsDomain>() : nullptr)
		{
			Notifications->Post(NSLOCTEXT("MattekarFeedback", "Sent", "Thank you. Your report was sent."));
		}
	}));
}

#if WITH_DEV_AUTOMATION_TESTS
void UMattekarFeedbackSubsystem::SetScreenshotForTesting(const AcFeedback::FScreenshot* Shot)
{
	Screenshot.Reset();
	if (Shot)
	{
		Screenshot = *Shot;
	}
}

void UMattekarFeedbackSubsystem::SetUnsentReportForTesting(const AcFeedback::FReport& Report, const FString& EventId)
{
	ForgetUnsentReport();
	UnsentReport = Report;
	UnsentEventId = EventId;
}
#endif

#if !UE_BUILD_SHIPPING
static UMattekarFeedbackSubsystem* FindFeedback(UWorld* World)
{
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UMattekarFeedbackSubsystem>() : nullptr;
}

static FAutoConsoleCommandWithWorldAndArgs GAcFeedbackSendCommand(
	TEXT("ac.Feedback.Send"),
	TEXT("#7423: send a report as the dialog would: ac.Feedback.Send <bug|feedback> <message>. A bug carries the ")
	TEXT("redacted log. Developer builds send only to ac.Feedback.DevDsn."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Arguments, UWorld* World)
	{
		UMattekarFeedbackSubsystem* Feedback = FindFeedback(World);
		if (!Feedback || Arguments.Num() < 2)
		{
			UE_LOG(LogAcUi, Display, TEXT("AC_FEEDBACK refused: %s"), Feedback ? TEXT("usage ac.Feedback.Send <bug|feedback> <message>")
				: TEXT("no game instance"));
			return;
		}
		FAcFeedbackDraft Draft;
		Draft.Kind = Arguments[0].Equals(TEXT("bug"), ESearchCase::IgnoreCase) ? EAcFeedbackKind::Bug : EAcFeedbackKind::Feedback;
		Draft.bIncludeLog = Draft.Kind == EAcFeedbackKind::Bug;
		Draft.Message = FString::Join(TArrayView<const FString>(Arguments).RightChop(1), TEXT(" "));
		Feedback->Send(Draft, FAcFeedbackSendDone::CreateLambda([](EAcFeedbackSendResult Result)
		{
			UE_LOG(LogAcUi, Display, TEXT("AC_FEEDBACK result=%d"), static_cast<int32>(Result));
		}));
	}));

static FAutoConsoleCommandWithWorldAndArgs GAcFeedbackOpenCommand(
	TEXT("ac.Feedback.Open"),
	TEXT("#7423: open the feedback window as the System Menu does: ac.Feedback.Open [bug|feedback] [message]. ")
	TEXT("ac.Feedback.Open close closes it."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Arguments, UWorld* World)
	{
		UMattekarFeedbackSubsystem* Feedback = FindFeedback(World);
		if (!Feedback || !World)
		{
			UE_LOG(LogAcUi, Display, TEXT("AC_FEEDBACK_OPEN refused: no game instance"));
			return;
		}
		if (Arguments.Num() > 0 && Arguments[0].Equals(TEXT("close"), ESearchCase::IgnoreCase))
		{
			Feedback->CloseWindow();
			UE_LOG(LogAcUi, Display, TEXT("AC_FEEDBACK_OPEN closed"));
			return;
		}
		const EAcFeedbackKind Kind = Arguments.Num() > 0 && Arguments[0].Equals(TEXT("bug"), ESearchCase::IgnoreCase)
			? EAcFeedbackKind::Bug : EAcFeedbackKind::Feedback;
		const FString Message = Arguments.Num() > 1 ? FString::Join(TArrayView<const FString>(Arguments).RightChop(1), TEXT(" "))
			: FString();
		FText WhyNot;
		const bool bOpened = Feedback->OpenWindow(*World, Kind, Message, WhyNot);
		UE_LOG(LogAcUi, Display, TEXT("AC_FEEDBACK_OPEN %s%s"), bOpened ? TEXT("opened") : TEXT("refused: "),
			bOpened ? TEXT("") : *WhyNot.ToString());
	}));

static FAutoConsoleCommandWithWorldAndArgs GAcFeedbackResetLimitsCommand(
	TEXT("ac.Feedback.ResetLimits"),
	TEXT("#7423: forget when feedback was last sent, so the next report may go at once."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
	{
		if (UMattekarFeedbackSubsystem* Feedback = FindFeedback(World))
		{
			Feedback->ResetLimitsForDevelopment();
		}
	}));
#endif
