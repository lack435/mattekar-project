#include "AcNativeSessionWorker.h"

#include "AcCore/AcDatDownloadMessages.h"
#include "AcCore/AcDatOverlay.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"

#include <filesystem>
#include <string>

// #7539: a DAT-patching server (ACE's EnableDATPatching) sends the iterations the client lacks after the
// interrogation. Native keeps them in a per-server overlay under the install's cache\dat-overlay
// (AcCore/AcDatOverlay.h) instead of writing the player's DATs, and FDatContainer::Open reads through it.

static constexpr uint32 DatPatchClientLanguage = 2u;
static constexpr uint32 DatPatchProgressInterval = 500u;

static FString FindDatOverlayRoot()
{
	FString InstallRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_INSTALL_ROOT"));
	if (InstallRoot.IsEmpty())
	{
		const FString LocalAppData = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
		if (!LocalAppData.IsEmpty())
		{
			InstallRoot = LocalAppData / TEXT("Mattekar");
		}
	}
	return InstallRoot.IsEmpty() ? FString() : InstallRoot / TEXT("cache/dat-overlay");
}

FString AcFindNativeDatOverlayDirectory(const FString& Host, uint16 Port, const FString& OverlaySourceKey)
{
	const FString Root = FindDatOverlayRoot();
	const std::filesystem::path Directory = AcCore::FindDatOverlayDirectory(std::filesystem::path(*Root),
		AcCore::MakeDatOverlayServerKey(TCHAR_TO_UTF8(*Host), Port), TCHAR_TO_UTF8(*OverlaySourceKey));
#if PLATFORM_WINDOWS
	return FString(Directory.c_str());
#else
	return FString(UTF8_TO_TCHAR(Directory.c_str()));
#endif
}

void FAcNativeSessionWorker::OpenDatOverlay()
{
	// Before the interrogation, which reports the overlay's iterations, and before any world-entry DAT open.
	const FString Root = FindDatOverlayRoot();
	if (Root.IsEmpty() || DatDirectory.IsEmpty())
	{
		AcCore::DeactivateDatOverlay();
		UE_LOG(LogAcNativeSession, Warning, TEXT("Native DAT overlay unavailable (no %s); server DAT patches are not kept"),
			Root.IsEmpty() ? TEXT("install directory") : TEXT("DAT directory"));
		return;
	}
	const std::string Key = AcCore::MakeDatOverlayServerKey(TCHAR_TO_UTF8(*Host), Port);
	if (!AcCore::ActivateDatOverlay(std::filesystem::path(*Root), Key, std::filesystem::path(*DatDirectory),
		TCHAR_TO_UTF8(*OverlaySourceKey)))
	{
		UE_LOG(LogAcNativeSession, Warning, TEXT("Native DAT overlay %s/%s did not open; server DAT patches are not kept"),
			*Root, UTF8_TO_TCHAR(Key.c_str()));
		return;
	}
	const std::filesystem::path Directory = AcCore::GetActiveDatOverlayDirectory();
#if PLATFORM_WINDOWS
	const FString OverlayDirectory(Directory.c_str());
#else
	const FString OverlayDirectory(UTF8_TO_TCHAR(Directory.c_str()));
#endif
	UE_LOG(LogAcNativeSession, Log, TEXT("Native DAT overlay %s: portal %u, cell %u, language %u"),
		*OverlayDirectory, AcCore::GetEffectiveDatIteration(AcCore::EDatOverlayFile::Portal),
		AcCore::GetEffectiveDatIteration(AcCore::EDatOverlayFile::Cell),
		AcCore::GetEffectiveDatIteration(AcCore::EDatOverlayFile::Language));
}

void FAcNativeSessionWorker::AnswerDatInterrogation()
{
	// Retail reports each DAT's installed iterations; with no overlay to keep patches in, report none, so a
	// patching server finds nothing to send.
	std::vector<uint8_t> Response;
	if (!AcCore::EncodeDddInterrogationResponse(AcCore::MakeDatOverlayInterrogationResponse(DatPatchClientLanguage),
		Response))
	{
		UE_LOG(LogAcNativeSession, Warning, TEXT("Native DAT iterations exceed the interrogation's limit; reporting none"));
		AcCore::FDddInterrogationResponse Empty{};
		Empty.ClientLanguage = DatPatchClientLanguage;
		AcCore::EncodeDddInterrogationResponse(Empty, Response);
	}
	Send(DatabaseQueue, MoveTemp(Response));
}

void FAcNativeSessionWorker::BeginDatPatch(const AcCore::FDddBegin& Begin, double Now)
{
	size_t Offered = 0;
	for (const AcCore::FDddMissingIteration& Missing : Begin.MissingIterations)
	{
		Offered += Missing.DownloadIds.size();
	}
	DatPatch.Begin(Begin);
	UE_LOG(LogAcNativeSession, Log, TEXT("Native DAT patch: server offers %d iterations, %llu records (%u bytes); %llu to come"),
		static_cast<int32>(Begin.MissingIterations.size()), static_cast<uint64>(Offered), Begin.ExpectedDataBytes,
		static_cast<uint64>(DatPatch.GetPendingCount()));
	ObserveDatPatchProgress(Now, true);
}

void FAcNativeSessionWorker::ReceiveDatPatch(const uint8* Data, size_t Size, double Now)
{
	AcCore::FDddData Record;
	if (!AcCore::DecodeDddData(Data, Size, Record))
	{
		UE_LOG(LogAcNativeSession, Warning, TEXT("Native DAT patch: a stored record did not decode (%llu bytes)"),
			static_cast<uint64>(Size));
		return;
	}
	if (bSentDatEnd && (Phase == EAcNativeSessionPhase::InWorld || !DatPatch.HasBegun()))
	{
		const bool bStored = AcCore::StoreDatDownload(Record);
		if (Record.DatFileStamp == AcCore::GetDatOverlayFileStamp(AcCore::EDatOverlayFile::Cell) &&
			Record.DataId != AcCore::DatIterationRecordId)
		{
			if (!bStored)
			{
				AcCore::FailWorldDatRequest(Record.DataType, Record.DataId);
			}
			UE_LOG(LogAcNativeSession, Verbose, TEXT("Native DAT world record %08X: %s"), Record.DataId,
				bStored ? TEXT("stored") : TEXT("store failed"));
		}
		return;
	}
	const bool bProgress = DatPatch.Receive(Record);
	if (DatPatch.GetReceivedCount() % DatPatchProgressInterval == 0)
	{
		UE_LOG(LogAcNativeSession, Log, TEXT("Native DAT patch: %u records received, %llu to come"),
			DatPatch.GetReceivedCount(), static_cast<uint64>(DatPatch.GetPendingCount()));
	}
	ObserveDatPatchProgress(Now, bProgress);
}

void FAcNativeSessionWorker::ObserveDatPatchProgress(double Now, bool bProgress)
{
	if (bSentDatEnd)
	{
		return;
	}
	if (DatPatch.HasFailed())
	{
		// EndDDD would tell the server the patch is applied while the overlay lacks it.
		DatPatchDeadline = TNumericLimits<double>::Max();
		UE_LOG(LogAcNativeSession, Error, TEXT("Native DAT patch: the overlay write failed; ending the login"));
		BeginClose(EAcNativeSessionError::DatNegotiation);
		return;
	}
	if (DatPatch.IsComplete())
	{
		DatPatchDeadline = TNumericLimits<double>::Max();
		UE_LOG(LogAcNativeSession, Log, TEXT("Native DAT patch complete: %u records; portal %u, cell %u, language %u"),
			DatPatch.GetReceivedCount(), AcCore::GetEffectiveDatIteration(AcCore::EDatOverlayFile::Portal),
			AcCore::GetEffectiveDatIteration(AcCore::EDatOverlayFile::Cell),
			AcCore::GetEffectiveDatIteration(AcCore::EDatOverlayFile::Language));
		FinishDatNegotiation();
		return;
	}
	// A server streams about a thousand records a minute: each one that strikes a pending record keeps the login
	// alive; repeats and records the offer does not list do not.
	if (!bProgress)
	{
		return;
	}
	DatPatchDeadline = Now + DatPatchStallSeconds;
	ApplicationDeadline = FMath::Max(ApplicationDeadline, DatPatchDeadline + LoginTimeoutSeconds);
}

void FAcNativeSessionWorker::PumpDatPatch(double Now)
{
	if (!DatPatch.HasBegun() || bSentDatEnd || Now < DatPatchDeadline)
	{
		return;
	}
	UE_LOG(LogAcNativeSession, Warning,
		TEXT("Native DAT patch stalled: no record for %.0f s, %llu still to come; ending the download with what arrived"),
		DatPatchStallSeconds, static_cast<uint64>(DatPatch.GetPendingCount()));
	DatPatchDeadline = TNumericLimits<double>::Max();
	FinishDatNegotiation();
}

void FAcNativeSessionWorker::PumpWorldDatRequests()
{
	for (const AcCore::FDddWorldRequest& Request : AcCore::TakeWorldDatRequests())
	{
		UE_LOG(LogAcNativeSession, Verbose, TEXT("Native DAT world request %08X (type %u)"),
			Request.Id, static_cast<uint32>(Request.Type));
		if (!Send(DatabaseQueue, Words({AcCore::DddRequestDataMessageType, static_cast<uint32>(Request.Type), Request.Id})))
		{
			return;
		}
	}
}
