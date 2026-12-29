#include "AcServerDataFetch.h"

#include "AcBridgeLog.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcServerRecords.h"
#include "Async/Async.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/ScopeLock.h"

#include <filesystem>
#include <string>
#include <vector>

/** Unwanted bytes between two missing records cost less than another request. */
static constexpr uint64 AcServerDataGapBytes = 64 * 1024;
static constexpr int32 AcServerDataAttempts = 3;
static constexpr int32 AcServerDataConnections = 4;
static const TCHAR* const AcServerDataLockName = TEXT("server-records.lock");

/** Opened so by all who play with the folder's set, and alone by one who changes it; a crash lets go of it. */
static TSharedPtr<IFileHandle> OpenAcServerDataFolderToPlay(const FString& Path)
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	if (!Files.FileExists(*Path))
	{
		delete Files.OpenWrite(*Path, true, false);
	}
	return MakeShareable(Files.OpenRead(*Path, false));
}

/** The fetch's own thread. */
class FAcServerDataFetchRun final : public FRunnable
{
public:
	FAcServerDataFetchRun(FAcServerDataFetch& InOwner, const FAcServerDataFetchPlan& InPlan,
		const TSharedRef<IAcServerDataTransport>& InTransport)
		: Owner(InOwner), Plan(InPlan), Transport(InTransport), Directory(*InPlan.OverlayDirectory)
	{
	}

	uint32 Run() override
	{
		FAcServerDataResult Result;
		Result.Outcome = Work(Result);
		if (Owner.bCancel)
		{
			Result.Outcome = EAcServerDataOutcome::Cancelled;
		}
		if (Result.MayPlay())
		{
			SayHello();
			Result.InUse = InUse;
			Result.InstalledAt = Installed.InstalledAt;
		}
		InUse.Reset();
		UE_LOG(LogAcBridge, Log, TEXT("Server data: outcome %d, %llu of %llu bytes fetched in %.1f s%s%s"),
			static_cast<int32>(Result.Outcome), Owner.BytesDone.load(), Owner.BytesTotal.load(),
			FPlatformTime::Seconds() - StartSeconds, Result.Detail.IsEmpty() ? TEXT("") : TEXT("; "), *Result.Detail);
		Owner.Result = MoveTemp(Result);
		Owner.bFinished = true;
		return 0;
	}

private:
	enum class EUse : uint8
	{
		Play,
		Change,
	};

	/** False when cancelled meanwhile. */
	bool Wait(double Seconds) const
	{
		const double End = FPlatformTime::Seconds() + Seconds;
		while (!Owner.bCancel && FPlatformTime::Seconds() < End)
		{
			FPlatformProcess::Sleep(0.05f);
		}
		return !Owner.bCancel;
	}

	/**
	 * Waits while others use the folder. Where the lock file cannot be made (a read-only folder) its set can be played
	 * with nothing held, and not be changed.
	 */
	bool TakeFolder(EUse Use, double Seconds)
	{
		InUse.Reset();
		const FString Path = Plan.OverlayDirectory / AcServerDataLockName;
		const double End = FPlatformTime::Seconds() + Seconds;
		do
		{
			InUse = Use == EUse::Play ? OpenAcServerDataFolderToPlay(Path)
				: MakeShareable(IPlatformFile::GetPlatformPhysical().OpenWrite(*Path, true, false));
			if (InUse)
			{
				return true;
			}
			if (!IPlatformFile::GetPlatformPhysical().FileExists(*Path))
			{
				return Use == EUse::Play;
			}
		}
		while (FPlatformTime::Seconds() < End && Wait(0.25));
		return false;
	}

	bool ReadInstalled()
	{
		Installed = {};
		return AcCore::ReadInstalledServerRecords(Directory, Installed);
	}

	EAcServerDataOutcome Work(FAcServerDataResult& OutResult)
	{
		// The last session's overlay may still be laid over the DATs; the login lays the finished one over them.
		AcCore::DeactivateDatOverlay();
		IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		if (!Files.CreateDirectoryTree(*Plan.OverlayDirectory))
		{
			OutResult.Detail = TEXT("cannot create the overlay folder");
			return EAcServerDataOutcome::SaveFailed;
		}
		// Another Mattekar may be fetching the same records: wait for it, however long its download takes.
		if (!TakeFolder(EUse::Play, TNumericLimits<double>::Max()))
		{
			return EAcServerDataOutcome::Cancelled;
		}
		bool bHasSet = ReadInstalled();
		AcCore::FServerManifest Manifest;
		if (!FetchManifest(Manifest, OutResult.Detail))
		{
			return bHasSet ? EAcServerDataOutcome::CurrentUnknown : EAcServerDataOutcome::Unreachable;
		}
		if (bHasSet && Installed.ManifestDigest == Manifest.Digest)
		{
			return EAcServerDataOutcome::Current;
		}
		if (!TakeFolder(EUse::Change, Plan.InUseSeconds))
		{
			if (!TakeFolder(EUse::Play, TNumericLimits<double>::Max()))
			{
				return EAcServerDataOutcome::Cancelled;
			}
			if (!InUse)
			{
				OutResult.Detail = TEXT("the overlay folder cannot be written");
				return EAcServerDataOutcome::SaveFailed;
			}
			OutResult.Detail = TEXT("another Mattekar uses the overlay folder");
			bHasSet = ReadInstalled();
			return !bHasSet ? EAcServerDataOutcome::InUse : Installed.ManifestDigest == Manifest.Digest
				? EAcServerDataOutcome::Current : EAcServerDataOutcome::ChangesWait;
		}
		EAcServerDataOutcome Outcome = Install(Manifest, OutResult.Detail);
		if (Outcome == EAcServerDataOutcome::DownloadFailed && !Owner.bCancel)
		{
			// Records that do not match may be newer than the manifest: the server was being updated.
			AcCore::FServerManifest Again;
			if (FetchManifest(Again, OutResult.Detail) && Again.Digest != Manifest.Digest)
			{
				Outcome = Install(Again, OutResult.Detail);
			}
		}
		if (Outcome == EAcServerDataOutcome::Current &&
			(!TakeFolder(EUse::Play, Plan.InUseSeconds) || !ReadInstalled()))
		{
			OutResult.Detail = TEXT("the finished set does not read back");
			return EAcServerDataOutcome::SaveFailed;
		}
		return Outcome;
	}

	bool FetchManifest(AcCore::FServerManifest& OutManifest, FString& OutDetail)
	{
		FAcServerDataGet Request;
		Request.Url = Plan.BaseUrl + TEXT("/manifest");
		Request.AnswerSeconds = 8.0;
		Request.TotalSeconds = 60.0;
		TArray<uint8> Bytes;
		EAcServerDataGetResult Got = EAcServerDataGetResult::Broken;
		for (int32 Attempt = 0; Attempt < 2 && Got == EAcServerDataGetResult::Broken && !Owner.bCancel; ++Attempt)
		{
			Bytes.Reset();
			Got = Transport->Get(Request, [&Bytes](TConstArrayView<uint8> Chunk)
			{
				Bytes.Append(Chunk);
				return Bytes.Num() <= static_cast<int32>(AcCore::MaximumServerManifestBytes);
			}, Owner.bCancel);
		}
		if (Got != EAcServerDataGetResult::Complete)
		{
			OutDetail = Got == EAcServerDataGetResult::Refused ? TEXT("the manifest was refused") : TEXT("no manifest came");
			return false;
		}
		std::string Error;
		if (!AcCore::DecodeServerManifest(Bytes.GetData(), Bytes.Num(), OutManifest, Error))
		{
			OutDetail = FString(TEXT("the manifest is no good: ")) + UTF8_TO_TCHAR(Error.c_str());
			return false;
		}
		return true;
	}

	EAcServerDataOutcome Install(const AcCore::FServerManifest& Manifest, FString& OutDetail)
	{
		OutDetail.Reset();
		Owner.Step = EAcServerDataStep::Checking;
		bWriteFailed = false;
		AcCore::FServerRecordInstall Records;
		std::string Error;
		if (!Records.Begin(Manifest, Directory, std::filesystem::path(*Plan.DatDirectory), Error))
		{
			OutDetail = UTF8_TO_TCHAR(Error.c_str());
			return EAcServerDataOutcome::SaveFailed;
		}
		if (!Download(Manifest, Records))
		{
			OutDetail = bWriteFailed ? FString(TEXT("a record could not be written"))
				: FString::Printf(TEXT("%llu records did not arrive"), static_cast<uint64>(Records.GetMissing().size()));
			return bWriteFailed ? EAcServerDataOutcome::SaveFailed : EAcServerDataOutcome::DownloadFailed;
		}
		if (Owner.bCancel)
		{
			return EAcServerDataOutcome::Cancelled;
		}
		Owner.Step = EAcServerDataStep::Saving;
		if (!Records.Finish(Error))
		{
			OutDetail = UTF8_TO_TCHAR(Error.c_str());
			return EAcServerDataOutcome::SaveFailed;
		}
		return EAcServerDataOutcome::Current;
	}

	static uint64 ServedSize(const AcCore::FServerRecord& Record)
	{
		return AcCore::ServerRecordHeaderSize + Record.Size;
	}

	void CountProgress(const AcCore::FServerManifest& Manifest, const std::vector<size_t>& Missing)
	{
		uint64 Left = 0;
		for (const size_t Index : Missing)
		{
			Left += ServedSize(Manifest.Records[Index]);
		}
		if (Owner.Step != EAcServerDataStep::Downloading)
		{
			Owner.BytesTotal = Left;
		}
		Owner.BytesDone = Owner.BytesTotal - FMath::Min(Left, Owner.BytesTotal.load());
		Owner.Step = EAcServerDataStep::Downloading;
	}

	bool Download(const AcCore::FServerManifest& Manifest, AcCore::FServerRecordInstall& Records)
	{
		bool bUseBundle = Manifest.bHasBundle;
		int32 Failures = 0;
		std::vector<size_t> Missing = Records.GetMissing();
		while (!Missing.empty() && !Owner.bCancel && !bWriteFailed)
		{
			CountProgress(Manifest, Missing);
			const size_t Before = Missing.size();
			EAcServerDataGetResult Got = bUseBundle ? GetRun(Manifest, Records, Missing) : GetSingles(Manifest, Records, Missing);
			Missing = Records.GetMissing();
			if (Got != EAcServerDataGetResult::Broken && bUseBundle)
			{
				// Refused, or a piece that is not the record listed: the single records are the server's other way.
				bUseBundle = Got == EAcServerDataGetResult::Complete && Missing.size() < Before && !bMismatch;
				continue;
			}
			Failures = Missing.size() < Before ? 0 : Failures + 1;
			if (Got == EAcServerDataGetResult::Refused || Failures >= AcServerDataAttempts || !Wait(Plan.RetrySeconds * Failures))
			{
				return false;
			}
		}
		return Missing.empty() && !bWriteFailed;
	}

	/** Keep one record; false ends the download it came in. */
	bool Keep(AcCore::FServerRecordInstall& Records, size_t Index, TConstArrayView<uint8> Bytes)
	{
		switch (Records.Receive(Index, Bytes.GetData(), Bytes.Num()))
		{
		case AcCore::FServerRecordInstall::EReceive::Kept:
			return true;
		case AcCore::FServerRecordInstall::EReceive::WriteFailed:
			bWriteFailed = true;
			return false;
		default:
			bMismatch = true;
			return false;
		}
	}

	/** The next stretch of missing records out of the one download of all of them. */
	EAcServerDataGetResult GetRun(const AcCore::FServerManifest& Manifest, AcCore::FServerRecordInstall& Records,
		const std::vector<size_t>& Missing)
	{
		const auto Start = [&Manifest](size_t Index) { return Manifest.Records[Index].BundleOffset; };
		const auto End = [&Manifest, &Start](size_t Index) { return Start(Index) + ServedSize(Manifest.Records[Index]); };
		size_t Count = 1;
		while (Count < Missing.size() && Start(Missing[Count]) - End(Missing[Count - 1]) <= AcServerDataGapBytes)
		{
			++Count;
		}
		FAcServerDataGet Request;
		Request.Url = Plan.BaseUrl + TEXT("/all");
		if (Count < Manifest.Records.size())
		{
			Request.First = Start(Missing[0]);
			Request.Last = End(Missing[Count - 1]) - 1;
			Request.Total = Manifest.BundleSize;
		}
		bMismatch = false;
		size_t Next = 0;
		uint64 Position = Start(Missing[0]);
		TArray<uint8> Record;
		return Transport->Get(Request, [&](TConstArrayView<uint8> Chunk)
		{
			while (Next < Count && !Chunk.IsEmpty())
			{
				const uint64 Skip = FMath::Min<uint64>(Start(Missing[Next]) - (Position - Record.Num()), Chunk.Num());
				Position += Skip;
				Chunk.RightChopInline(static_cast<int32>(Skip));
				const int32 Wanted = static_cast<int32>(ServedSize(Manifest.Records[Missing[Next]]));
				const int32 Taken = FMath::Min(Wanted - Record.Num(), Chunk.Num());
				Record.Append(Chunk.Left(Taken));
				Position += Taken;
				Owner.BytesDone += Taken;
				Chunk.RightChopInline(Taken);
				if (Taken > 0 && Record.Num() == Wanted)
				{
					if (!Keep(Records, Missing[Next], Record))
					{
						return false;
					}
					Record.Reset();
					++Next;
				}
			}
			return Next < Count;
		}, Owner.bCancel);
	}

	/** Every missing record by itself, a few at a time. */
	EAcServerDataGetResult GetSingles(const AcCore::FServerManifest& Manifest, AcCore::FServerRecordInstall& Records,
		const std::vector<size_t>& Missing)
	{
		FCriticalSection Lock;
		std::atomic<size_t> Next{0};
		std::atomic<bool> bStop{false};
		std::atomic<EAcServerDataGetResult> Worst{EAcServerDataGetResult::Complete};
		const auto Work = [&]()
		{
			TArray<uint8> Bytes;
			for (size_t Position = Next++; Position < Missing.size() && !bStop && !Owner.bCancel; Position = Next++)
			{
				const AcCore::FServerRecord& Record = Manifest.Records[Missing[Position]];
				const int32 Wanted = static_cast<int32>(ServedSize(Record));
				FAcServerDataGet Request;
				Request.Url = FString::Printf(TEXT("%s/rec/%08X"), *Plan.BaseUrl, Record.Id);
				Bytes.Reset();
				EAcServerDataGetResult Got = Transport->Get(Request, [&Bytes, Wanted](TConstArrayView<uint8> Chunk)
				{
					Bytes.Append(Chunk);
					return Bytes.Num() <= Wanted;
				}, Owner.bCancel);
				const FScopeLock Scope(&Lock);
				if (Got == EAcServerDataGetResult::Complete && !Keep(Records, Missing[Position], Bytes))
				{
					// The server's own copy is not what it lists: asking again now gives the same.
					Got = EAcServerDataGetResult::Refused;
				}
				Owner.BytesDone += Got == EAcServerDataGetResult::Complete ? Wanted : 0;
				if (Got != EAcServerDataGetResult::Complete)
				{
					Worst = Worst == EAcServerDataGetResult::Refused ? EAcServerDataGetResult::Refused : Got;
					bStop = true;
				}
			}
		};
		TArray<TFuture<void>> Others;
		for (int32 Index = 1; Index < FMath::Min<int32>(AcServerDataConnections, static_cast<int32>(Missing.size())); ++Index)
		{
			Others.Add(Async(EAsyncExecution::Thread, Work));
		}
		Work();
		for (TFuture<void>& Other : Others)
		{
			Other.Wait();
		}
		return Worst;
	}

	void SayHello()
	{
		if (Plan.HelloUrl.IsEmpty())
		{
			return;
		}
		FAcServerDataGet Request;
		Request.Url = Plan.HelloUrl;
		Request.AnswerSeconds = 5.0;
		const EAcServerDataGetResult Got = Transport->Get(Request, [](TConstArrayView<uint8>) { return false; }, Owner.bCancel);
		UE_LOG(LogAcBridge, Log, TEXT("Server data: hello %s"),
			Got == EAcServerDataGetResult::Complete ? TEXT("answered") : TEXT("not answered"));
	}

	FAcServerDataFetch& Owner;
	const FAcServerDataFetchPlan Plan;
	const TSharedRef<IAcServerDataTransport> Transport;
	const std::filesystem::path Directory;
	const double StartSeconds = FPlatformTime::Seconds();
	TSharedPtr<IFileHandle> InUse;
	AcCore::FInstalledServerRecords Installed;
	bool bMismatch = false;
	bool bWriteFailed = false;
};

FAcServerDataFetch::FAcServerDataFetch(const FAcServerDataFetchPlan& InPlan,
	const TSharedRef<IAcServerDataTransport>& InTransport)
	: Runnable(MakeUnique<FAcServerDataFetchRun>(*this, InPlan, InTransport))
{
	Thread.Reset(FRunnableThread::Create(Runnable.Get(), TEXT("AcServerDataFetch")));
	if (!Thread)
	{
		Result.Outcome = EAcServerDataOutcome::SaveFailed;
		bFinished = true;
	}
}

FAcServerDataFetch::~FAcServerDataFetch()
{
	Cancel();
	if (Thread)
	{
		Thread->WaitForCompletion();
	}
}

bool FAcServerDataFetch::HoldFolder(const FString& OverlayDirectory, TSharedPtr<IFileHandle>& OutInUse)
{
	OutInUse.Reset();
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	if (OverlayDirectory.IsEmpty() || !Files.CreateDirectoryTree(*OverlayDirectory))
	{
		return true;
	}
	const FString Path = OverlayDirectory / AcServerDataLockName;
	OutInUse = OpenAcServerDataFolderToPlay(Path);
	return OutInUse || !Files.FileExists(*Path);
}

FAcServerDataProgress FAcServerDataFetch::GetProgress() const
{
	return {Step, BytesDone, BytesTotal};
}
