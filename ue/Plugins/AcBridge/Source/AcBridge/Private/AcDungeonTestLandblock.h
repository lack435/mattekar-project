#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcDungeonDressing.h"
#include "AcDungeonGenerationFamily.h"
#include "AcDungeonGenerationService.h"
#include "AcTestScratch.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "Async/TaskGraphInterfaces.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

/** Dresses every room it is given with a record that names the room's shape, while it has its inputs. */
class FAcDungeonTestFamily final : public IAcDungeonGenerationFamily
{
public:
	const TCHAR* GetLogName() const override { return TEXT("DungeonTestFamily"); }
	bool HasSettled() override { return true; }
	bool OwnsCell() const override { return true; }
	FJob MakeJob(const TSharedRef<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>& Block) override
	{
		if (!bInputs) { return {}; }
		return [Block]()
		{
			AcDungeonGeneration::FGeneratedBlock Result;
			for (const TPair<uint32, FAcEnvCell>& Cell : Block->Cells)
			{
				const TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
				Record->SetNumberField(TEXT("shape"), Cell.Value.ShapeKey);
				Record->SetArrayField(TEXT("pieces"), {});
				Result.Cells.Add({Cell.Key, Result.Records.Add(Record), {}});
			}
			return Result;
		};
	}
	void Dress(UAcDungeonGenerationService&, UStaticMeshComponent&, const FAcEnvCell&, uint32, int32,
		const TMap<FName, int32>&, TFunctionRef<const FAcEnvCell*(uint16)>) override {}
	FName GetPieceTag() const override { return NAME_None; }
	FName GetBindingTag(const FJsonObject&, int32) const override { return NAME_None; }
	void OnAttached(UStaticMeshComponent&, const FJsonObject&, const TArray<UStaticMeshComponent*>&) override {}
	void ForgetFits() override {}
	void Reset() override { bInputs = false; }
	void Reload() override { bInputs = true; }

private:
	bool bInputs = true;
};

/** One landblock of rooms a test writes, and a dressing whose only generated family is FAcDungeonTestFamily. */
class FAcDungeonTestLandblock final
{
public:
	static constexpr uint32 Word = 0x0102;

	FAcDungeonTestLandblock(UAcWorldStreamer& InStreamer, UAcDungeonDressing& InDressing)
		: Service(NewObject<UAcDungeonGenerationService>(&InDressing))
		, Streamer(InStreamer)
		, Dressing(InDressing)
	{
		Streamer.DungeonDressing = &Dressing;
		Dressing.Streamer = &Streamer;
		Dressing.FamilyBlocks = MakeShared<FAcDungeonBlockSource>();
		Dressing.GeneratedFamilies = {Service};
		Service->Initialize(Streamer, MakeUnique<FAcDungeonTestFamily>(), Dressing.FamilyBlocks);
	}

	~FAcDungeonTestLandblock()
	{
		Service->Reset();
		Streamer.State().EnvCellsBin = {};
		for (const FString& Path : Exports) { IFileManager::Get().Delete(*Path, false, true, true); }
	}

	/** Stream the landblock from an export of these rooms (cell number, shape), as landblock_envcells.bin stores them. */
	bool SelectExport(std::initializer_list<TPair<uint16, uint32>> Rooms)
	{
		TArray<uint8> Bytes;
		const auto Write = [&Bytes](auto Value) { Bytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value)); };
		for (const TPair<uint16, uint32>& Room : Rooms)
		{
			Write(Room.Key);
			Write(Room.Value);
			for (const float Value : {1.0f, 2.0f, 3.0f, 1.0f, 0.0f, 0.0f, 0.0f}) { Write(Value); }
			Write(static_cast<uint16>(0)); // statics
			Write(static_cast<uint16>(0)); // visible rooms
			Write(static_cast<uint8>(0));
			Write(static_cast<uint16>(0)); // surfaces
		}
		const FString Path = Exports.Add_GetRef(FPaths::CreateTempFilename(*AcTestScratch::Dir(), TEXT("rooms"), TEXT(".bin")));
		FAcPlacementBin& Bin = Streamer.State().EnvCellsBin;
		Bin = {};
		Bin.Path = Path;
		Bin.PlacementRecordBytes = 40;
		Bin.bHasPlacementIds = true;
		FAcPlacementBin::FSpan& Span = Bin.Table.Add(Word);
		Span.Count = static_cast<int32>(Rooms.size());
		Span.Bytes = Bytes.Num();
		return FFileHelper::SaveArrayToFile(Bytes, *Path);
	}

	/** Ask for the landblock's dressing and let its worker finish. */
	bool Generate()
	{
		constexpr uint32 AnyCell = Word << 16;
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		do
		{
			Dressing.Prefetch(Word);
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FPlatformProcess::Sleep(0.001f);
		}
		while (Service->IsAwaiting(AnyCell) && FPlatformTime::Seconds() < Deadline);
		return !Service->IsAwaiting(AnyCell);
	}

	/** The shape the room was dressed by, or 0. */
	uint32 Shape(uint32 FullCellId) const
	{
		const FJsonObject* Record = Service->HasFit(FullCellId) ? Service->FindRecord(Service->Cache->Find(FullCellId)) : nullptr;
		return Record ? static_cast<uint32>(Record->GetNumberField(TEXT("shape"))) : 0;
	}

	UAcDungeonGenerationService* const Service;

private:
	UAcWorldStreamer& Streamer;
	UAcDungeonDressing& Dressing;
	TArray<FString> Exports;
};

#endif // WITH_DEV_AUTOMATION_TESTS
