#pragma once

#include "AcServerDataFetch.h"

#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcServerRecords.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "../../AcClientCoreTests/DatTestFile.h"

/** A server's published data and how its web server behaves. Set it up while no fetch runs. */
class FAcServerDataTestWeb final : public IAcServerDataTransport
{
public:
	void Publish(const TMap<uint32, TArray<uint8>>& Records)
	{
		Files.Reset();
		TArray<uint8> All;
		FString Lines;
		for (const TPair<uint32, TArray<uint8>>& Record : Records)
		{
			TArray<uint8> Served = {0, 0, 1, 0, 9, 0, 0, 0};
			Served.Append(Record.Value);
			Lines += FString::Printf(TEXT("%08X 1 9 %d %s\n"), Record.Key, Record.Value.Num(), *Digest(Served));
			All.Append(Served);
			Files.Add(FString::Printf(TEXT("/rec/%08X"), Record.Key), MoveTemp(Served));
		}
		const FString Manifest = FString::Printf(TEXT("AC-OVERLAY 1\nALL %d %s\n%sEND %d\n"), All.Num(), *Digest(All),
			*Lines, Records.Num());
		const FTCHARToUTF8 Utf8(*Manifest);
		Files.Add(TEXT("/manifest"), TArray<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()));
		Files.Add(TEXT("/all"), MoveTemp(All));
		Files.Add(TEXT("/hello"), {'O', 'K'});
		Asked.Reset();
	}

	static FString Digest(const TArray<uint8>& Bytes)
	{
		const AcCore::FSha256Digest Hash = AcCore::ComputeSha256(Bytes.GetData(), Bytes.Num());
		return BytesToHex(Hash.data(), static_cast<int32>(Hash.size())).ToLower();
	}

	EAcServerDataGetResult Get(const FAcServerDataGet& Request, TFunctionRef<bool(TConstArrayView<uint8>)> Receive,
		const std::atomic<bool>& bCancel) override
	{
		const FString Path = Request.Url.RightChop(4);
		TArray<uint8> Body;
		{
			const FScopeLock Scope(&Lock);
			Asked.Add(Request.Total > 0 ? FString::Printf(TEXT("%s %llu-%llu"), *Path, Request.First, Request.Last) : Path);
		}
		if (BeforeAnswer)
		{
			BeforeAnswer(Path);
		}
		if (bDown)
		{
			return EAcServerDataGetResult::Broken;
		}
		{
			const FScopeLock Scope(&Lock);
			if (!Files.Contains(Path))
			{
				return EAcServerDataGetResult::Refused;
			}
			Body = Files[Path];
		}
		if (Request.Total > 0)
		{
			if (!bRanges || Request.Total != Body.Num())
			{
				return EAcServerDataGetResult::Refused;
			}
			Body = TArray<uint8>(Body.GetData() + Request.First, static_cast<int32>(Request.Last - Request.First + 1));
		}
		for (int32 Start = 0; Start < Body.Num(); Start += 700)
		{
			while (bHangs && !bCancel)
			{
				FPlatformProcess::Sleep(0.01f);
			}
			if (bCancel)
			{
				return EAcServerDataGetResult::Cancelled;
			}
			const int32 Size = FMath::Min(700, Body.Num() - Start);
			if (Path != TEXT("/manifest") && Path != TEXT("/hello") && (BytesUntilBreak -= Size) < 0)
			{
				BytesUntilBreak = BytesAfterBreak;
				return EAcServerDataGetResult::Broken;
			}
			if (!Receive(MakeArrayView(Body.GetData() + Start, Size)))
			{
				return EAcServerDataGetResult::Complete;
			}
		}
		return EAcServerDataGetResult::Complete;
	}

	TArray<FString> TakeAsked()
	{
		const FScopeLock Scope(&Lock);
		return MoveTemp(Asked);
	}

	FCriticalSection Lock;
	TMap<FString, TArray<uint8>> Files;
	TFunction<void(const FString& Path)> BeforeAnswer;
	TArray<FString> Asked;
	bool bRanges = true;
	bool bDown = false;
	std::atomic<bool> bHangs{false};
	std::atomic<int64> BytesUntilBreak{MAX_int64};
	int64 BytesAfterBreak = MAX_int64;
};

/** One server's folder and the player's DATs under it. */
struct FAcServerDataTestWorld
{
	FAcServerDataTestWorld()
		: Root(FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) / TEXT("Automation") / FGuid::NewGuid().ToString())
	{
		Plan.BaseUrl = TEXT("web:");
		Plan.HelloUrl = TEXT("web:/hello");
		Plan.DatDirectory = Root / TEXT("dat");
		Plan.OverlayDirectory = Root / TEXT("overlay/play_1");
		Plan.InUseSeconds = 0.3;
		Plan.RetrySeconds = 0.0;
		IFileManager::Get().MakeDirectory(*Plan.DatDirectory, true);
		const std::filesystem::path Dats(*Plan.DatDirectory);
		std::vector<uint8_t> Iterations(12);
		AcCoreTest::PutWord(Iterations, 0, 5);
		AcCoreTest::PutWord(Iterations, 4, 0u - 5u);
		AcCoreTest::PutWord(Iterations, 8, 1);
		AcCoreTest::WriteMovementDat(Dats / "client_portal.dat", {{0x01000001u, {1}}, {AcCore::DatIterationRecordId, Iterations}});
		AcCoreTest::WriteMovementDat(Dats / "client_cell_1.dat", {{0x0420FFFFu, {2}}, {AcCore::DatIterationRecordId, Iterations}});
		AcCoreTest::WriteMovementDat(Dats / "client_local_English.dat", {{0x21000001u, {3}}, {AcCore::DatIterationRecordId, Iterations}});
	}

	~FAcServerDataTestWorld()
	{
		AcCore::DeactivateDatOverlay();
		IFileManager::Get().DeleteDirectory(*Root, false, true);
	}

	FAcServerDataResult Fetch()
	{
		FAcServerDataFetch Running(Plan, Web);
		while (!Running.FindResult())
		{
			FPlatformProcess::Sleep(0.002f);
		}
		Progress = Running.GetProgress();
		return *Running.FindResult();
	}

	/** What the game reads for a portal record afterwards; -1 without one. */
	int32 ReadFirstByte(uint32 Id) const
	{
		std::vector<uint8> Bytes;
		if (!AcCore::ActivateDatOverlay(std::filesystem::path(*(Root / TEXT("overlay"))), "play_1",
			std::filesystem::path(*Plan.DatDirectory)))
		{
			return -2;
		}
		const AcCore::EDatOverlayRecord Read = AcCore::ReadDatOverlayRecord(AcCore::EDatOverlayFile::Portal, Id, Bytes, 1 << 20);
		return Read == AcCore::EDatOverlayRecord::Available && !Bytes.empty() ? Bytes[0] : -1;
	}

	static TMap<uint32, TArray<uint8>> MakeRecords(uint8 Value)
	{
		TMap<uint32, TArray<uint8>> Records;
		for (uint32 Index = 0; Index < 40; ++Index)
		{
			TArray<uint8> Bytes;
			Bytes.Init(Value, 5000);
			Records.Add(0x01000100u + Index, MoveTemp(Bytes));
		}
		return Records;
	}

	const FString Root;
	FAcServerDataFetchPlan Plan;
	TSharedRef<FAcServerDataTestWeb> Web = MakeShared<FAcServerDataTestWeb>();
	FAcServerDataProgress Progress;
};
