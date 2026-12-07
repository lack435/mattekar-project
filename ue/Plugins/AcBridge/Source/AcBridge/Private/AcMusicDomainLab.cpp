#include "AcMusicDomain.h"

#include "AcAudioDomain.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcMusicAudition.h"
#include "AcMusicSynthComponent.h"
#include "AcMusicLabWidget.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "AudioDevice.h"
#include "AudioThread.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Sound/SoundSubmix.h"
#include "Sound/SampleBufferIO.h"

static FAutoConsoleCommandWithWorld GMusicLabCommand(TEXT("ac.MusicMenu"),
	TEXT("Open or close the developer music audition window."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (World && World->IsGameWorld())
		{
			FAcUiControlOutcome Outcome{};
			AcUiPanels::Control(*World, TEXT("MusicLab"), EAcUiPanelOp::Toggle, INDEX_NONE, Outcome);
		}
	}));

void UAcMusicDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	const TWeakObjectPtr<UAcMusicDomain> Weak(this);
	FAcUiWindowHooks Hooks{};
	Hooks.Open = [Weak](int32, FAcUiControlOutcome& OutOutcome)
	{
		OutOutcome.Via = TEXT("UAcMusicDomain::OpenLab");
		return Weak.IsValid() && Weak->OpenLab();
	};
	Hooks.Close = [Weak](FAcUiControlOutcome& OutOutcome)
	{
		if (!Weak.IsValid())
		{
			return false;
		}
		Weak->CloseLab();
		OutOutcome.Via = TEXT("UAcMusicDomain::CloseLab");
		return true;
	};
	Hooks.Toggle = [Weak](FAcUiControlOutcome& OutOutcome)
	{
		OutOutcome.Via = TEXT("UAcMusicDomain::ToggleLab");
		return Weak.IsValid() && Weak->ToggleLab();
	};
	WindowManager.RegisterWindowHooks(TEXT("MusicLab"), MoveTemp(Hooks));
}

bool UAcMusicDomain::OpenLab()
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !World->IsGameWorld())
	{
		return false;
	}
	if (!LabWidget)
	{
		LabWidget = CreateWidget<UAcMusicLabWidget>(World, UAcMusicLabWidget::StaticClass());
		if (!LabWidget)
		{
			return false;
		}
		LabWidget->BindDomain(*this);
		UAcUiWindowManager::PresentIn(Subsystem, LabWidget);
	}
	LabWidget->ShowState(GetLabState());
	LabWidget->SetLabOpen(true);
	return true;
}

void UAcMusicDomain::CloseLab()
{
	if (LabWidget)
	{
		LabWidget->SetLabOpen(false);
	}
}

bool UAcMusicDomain::ToggleLab()
{
	if (LabWidget && LabWidget->IsLabOpen())
	{
		CloseLab();
		return true;
	}
	return OpenLab();
}

bool UAcMusicDomain::SetRecording(bool bRecord, float LimitSeconds)
{
	if (bRecording == bRecord)
	{
		return true;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (bRecord)
	{
		if (bSavingRecording)
		{
			LabStatus = NSLOCTEXT("AcMusicLab", "WaitForSave", "The previous recording is still saving.");
			return false;
		}
		USoundSubmix* MusicBus = Audio ? Audio->GetBusSubmix(TEXT("Music")) : nullptr;
		if (!World || !World->IsGameWorld() || !Synth || !Parameters.bActive || !MusicBus || !World->GetAudioDevice().IsValid())
		{
			LabStatus = NSLOCTEXT("AcMusicLab", "RecordUnavailable", "Enter the world and enable music before recording.");
			return false;
		}
		RecordingDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Music"));
		if (!IFileManager::Get().MakeDirectory(*RecordingDirectory, true))
		{
			LabStatus = NSLOCTEXT("AcMusicLab", "RecordDirectoryFailed", "The recording folder could not be created.");
			return false;
		}
		RecordingName = TEXT("MattekarMusic-") + FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S")) +
			TEXT("-") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
		RecordingLimitSeconds = FMath::IsFinite(LimitSeconds) ? FMath::Clamp(LimitSeconds, 1.0f, 60.0f) : 60.0f;
		RecordingBus = MusicBus;
		RecordingBus->StartRecordingOutput(World, RecordingLimitSeconds);
		RecordingStarted = FPlatformTime::Seconds();
		RecordingSeconds = 0.0f;
		RecordingMissingSamplesAtStart = Synth->GetDiagnostics().MissingSamples;
		RecordingMaxVoices = 0;
		bRecording = true;
		LabStatus = FText::Format(NSLOCTEXT("AcMusicLab", "Recording", "Recording music. It will stop after {0} seconds."),
			FText::AsNumber(FMath::RoundToInt32(RecordingLimitSeconds)));
		return true;
	}
	// Finish while the bus and world still exist, including logout and domain teardown.
	bRecording = false;
	RecordingSeconds = static_cast<float>(FMath::Clamp(FPlatformTime::Seconds() - RecordingStarted, 0.0, static_cast<double>(RecordingLimitSeconds)));
	if (!World || !RecordingBus || !World->GetAudioDevice().IsValid())
	{
		LabStatus = NSLOCTEXT("AcMusicLab", "RecordDeviceLost", "Recording stopped because audio became unavailable.");
		return false;
	}
	// StartRecording queues an audio command. Drain it first so an immediate stop
	// cannot leave a deferred start recording forever after we reported an empty clip.
	FAudioCommandFence StartFence;
	StartFence.BeginFence();
	StartFence.Wait();
	float ChannelCount = 0.0f;
	float SampleRate = 0.0f;
	const Audio::FAlignedFloatBuffer& Recorded = World->GetAudioDevice()->StopRecording(RecordingBus, ChannelCount, SampleRate);
	RecordingBus = nullptr;
	if (Recorded.IsEmpty())
	{
		LabStatus = NSLOCTEXT("AcMusicLab", "EmptyRecording", "No audio was captured. Start recording again and let it play briefly.");
		return false;
	}
	if (!FMath::IsFinite(ChannelCount) || !FMath::IsFinite(SampleRate) || ChannelCount < 1.0f || ChannelCount > 64.0f || SampleRate < 1.0f || SampleRate > 384000.0f)
	{
		LabStatus = NSLOCTEXT("AcMusicLab", "InvalidRecording", "The captured audio format was unavailable.");
		return false;
	}
	const int32 Channels = FMath::RoundToInt(ChannelCount);
	const int32 Rate = FMath::RoundToInt(SampleRate);
	// A halted game thread can delay auto-stop; the exported file still ends at
	// exactly the limit and always contains complete interleaved frames.
	const int32 Frames = FMath::Min(Recorded.Num() / Channels, FMath::RoundToInt32(Rate * RecordingLimitSeconds));
	const int32 Samples = Frames * Channels;
	if (Samples == 0)
	{
		LabStatus = NSLOCTEXT("AcMusicLab", "EmptyRecording", "No audio was captured. Start recording again and let it play briefly.");
		return false;
	}
	const Audio::TSampleBuffer<int16> Input(Recorded.GetData(), Samples, Channels, Rate);
	RecordingWriter = MakeShared<Audio::FSoundWavePCMWriter>();
	if (!RecordingWriter->BeginWriteToWavFile(Input, RecordingName, RecordingDirectory))
	{
		RecordingWriter.Reset();
		LabStatus = NSLOCTEXT("AcMusicLab", "SaveFailed", "The recording could not be saved. Check the recording folder.");
		return false;
	}
	RecordingMinimumFileBytes = 44 + static_cast<int64>(Samples) * sizeof(int16);

	// The same analysis the offline audition writes, so a live take is judged alike.
	TArray<float> Stereo;
	Stereo.SetNumUninitialized(Frames * 2);
	for (int32 Frame = 0; Frame < Frames; ++Frame)
	{
		const float Left = Recorded[Frame * Channels];
		Stereo[Frame * 2] = Left;
		Stereo[Frame * 2 + 1] = Channels > 1 ? Recorded[Frame * Channels + 1] : Left;
	}
	FAcMusicAuditionReport Report{};
	Report.Seconds = static_cast<double>(Frames) / Rate;
	Report.MaxVoices = RecordingMaxVoices;
	if (Synth)
	{
		Report.MissingSamples = Synth->GetDiagnostics().MissingSamples - RecordingMissingSamplesAtStart;
	}
	AnalyzeAcMusicAudition(Stereo, Rate, Report);
	const TSharedRef<FJsonObject> Json = MakeAcMusicAuditionReportJson(Report, RecordingDirectory / (RecordingName + TEXT(".wav")));
	Json->SetStringField(TEXT("source"), TEXT("live"));
	Json->SetStringField(TEXT("status_at_stop"), DescribeState());
	PendingRecordingReport = SerializeAcMusicAuditionReportJson(Json);
	bSavingRecording = true;
	RecordingExportStarted = FPlatformTime::Seconds();
	LabStatus = NSLOCTEXT("AcMusicLab", "Saving", "Saving the music recording...");
	return true;
}

void UAcMusicDomain::FinishRecordingExport()
{
	// Teardown joins the writer by destroying it; the file size then says whether it landed.
	Audio::ESoundWavePCMWriterState State = Audio::ESoundWavePCMWriterState::Suceeded;
	if (RecordingWriter)
	{
		RecordingWriter->CheckStatus(&State);
	}
	bSavingRecording = false;
	const FString Path = RecordingDirectory / (RecordingName + TEXT(".wav"));
	if (State == Audio::ESoundWavePCMWriterState::Suceeded && IFileManager::Get().FileSize(*Path) >= RecordingMinimumFileBytes)
	{
		LabStatus = FText::Format(NSLOCTEXT("AcMusicLab", "Saved", "Recording saved to Saved/Music/{0}.wav."), FText::FromString(RecordingName));
		if (!FFileHelper::SaveStringToFile(PendingRecordingReport, *FPaths::ChangeExtension(Path, TEXT("json"))))
		{
			UE_LOG(LogAcAudio, Warning, TEXT("AC_MUSIC_RECORD the audition report beside %s could not be written"), *Path);
		}
		LastRecordingPath = Path;
		UE_LOG(LogAcAudio, Display, TEXT("AC_MUSIC_RECORD saved %s"), *Path);
	}
	else
	{
		LabStatus = NSLOCTEXT("AcMusicLab", "SaveFailed", "The recording could not be saved. Check the recording folder.");
	}
	PendingRecordingReport.Reset();
	RecordingWriter.Reset();
}

void UAcMusicDomain::TickLab(float DeltaSeconds)
{
	const float SafeDelta = FMath::IsFinite(DeltaSeconds) ? FMath::Max(0.0f, DeltaSeconds) : 0.0f;
	if (bRecording)
	{
		RecordingSeconds = static_cast<float>(FMath::Clamp(FPlatformTime::Seconds() - RecordingStarted, 0.0, static_cast<double>(RecordingLimitSeconds)));
		if (Synth)
		{
			RecordingMaxVoices = FMath::Max(RecordingMaxVoices, Synth->GetDiagnostics().ActiveVoices);
		}
		if (RecordingSeconds >= RecordingLimitSeconds)
		{
			SetRecording(false);
		}
	}
	if (bSavingRecording && RecordingWriter && RecordingWriter->IsDone())
	{
		FinishRecordingExport();
	}
	else if (bSavingRecording && FPlatformTime::Seconds() - RecordingExportStarted > 15.0)
	{
		// Keep the writer busy until it actually finishes. A timeout cannot authorize
		// a new capture whose name and status would collide with the pending save.
		LabStatus = NSLOCTEXT("AcMusicLab", "SaveTimeout", "The recording is taking longer to save. Please wait before recording again.");
	}
	LabRefreshCountdown -= SafeDelta;
	if (LabWidget && LabWidget->IsLabOpen() && LabRefreshCountdown <= 0.0f)
	{
		LabRefreshCountdown = 0.2f;
		LabWidget->ShowState(GetLabState());
	}
}
