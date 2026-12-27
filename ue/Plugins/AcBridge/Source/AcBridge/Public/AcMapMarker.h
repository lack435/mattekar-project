#pragma once

#include "CoreMinimal.h"

struct ACBRIDGE_API FAcMapMarkerRecord
{
	FString Id;
	FString Name;
	FString Note;
	FString IconKey;
	FString ColorKey;
	FVector2D Normalized = FVector2D::ZeroVector;
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	FDateTime CreatedUtc;
	FDateTime UpdatedUtc;
	/**
	 * ADR 0058: a marker inside a dungeon (the file's dungeon_markers) stands in DungeonCell of DungeonLandblock, at
	 * DungeonPosition (landblock-local metres) in place of Dereth coordinates. A Dereth marker's DungeonCell is 0.
	 */
	uint32 DungeonLandblock = 0;
	uint16 DungeonCell = 0;
	FVector DungeonPosition{FVector::ZeroVector};

	bool IsInDungeon() const { return DungeonCell != 0; }
};

/** Bounded account/server-scoped personal marker state with a persistent LKG. */
class ACBRIDGE_API FAcMapMarkerStore
{
public:
	static constexpr int64 MaximumDocumentBytes = 1 * 1024 * 1024;
	static constexpr int32 MaximumRecords = 256;

	bool Load(FString& OutDiagnostic);
	bool Create(double EastWest, double NorthSouth, const FString& Name,
		const FString& Note, const FString& IconKey, const FString& ColorKey,
		FString& OutId, FString& OutDiagnostic);
	bool Update(const FString& Id, const FString& Name, const FString& Note,
		const FString& IconKey, const FString& ColorKey, FString& OutDiagnostic);
	bool Move(const FString& Id, FVector2D Normalized, FString& OutDiagnostic);
	/** ADR 0058: a marker inside a dungeon, standing in Cell of Landblock at Position (landblock-local metres). */
	bool CreateInDungeon(uint32 Landblock, uint16 Cell, const FVector& Position, const FString& Name, const FString& Note,
		const FString& IconKey, const FString& ColorKey, FString& OutId, FString& OutDiagnostic);
	bool MoveInDungeon(const FString& Id, uint16 Cell, const FVector& Position, FString& OutDiagnostic);
	bool Delete(const FString& Id, FString& OutDiagnostic);

	const TArray<FAcMapMarkerRecord>& GetRecords() const { return Records; }
	const FAcMapMarkerRecord* Find(const FString& Id) const;
	const FString& GetPath() const { return MarkerPath; }
	const FString& GetDiagnostic() const { return Diagnostic; }
	bool IsWritable() const { return bWritable; }
	bool IsUnreadable() const { return bUnreadable; }

	static bool ParseDocumentBytes(const TArray<uint8>& Bytes,
		TArray<FAcMapMarkerRecord>& OutRecords, FString& OutError);
	static bool SerializeDocumentBytes(const TArray<FAcMapMarkerRecord>& Records,
		TArray<uint8>& OutBytes, FString& OutError);
#if WITH_DEV_AUTOMATION_TESTS
	static void SkipNextRecoveryWriteForTesting();
#endif

private:
	friend struct FAcUiModelTestAccess;

	bool LoadCandidate(const FString& Path, TArray<FAcMapMarkerRecord>& OutRecords,
		FString& OutError, TArray<uint8>* OutValidatedBytes = nullptr,
		bool* bOutReadFailed = nullptr) const;
	bool Publish(const TArray<FAcMapMarkerRecord>& Candidate, FString& OutWarningOrError) const;
	bool WriteBytesToPath(const TArray<uint8>& Bytes, const FString& Path,
		FString& OutError) const;

	TArray<FAcMapMarkerRecord> Records;
	FString MarkerPath;
	FString Diagnostic;
	bool bWritable = false;
	bool bUnreadable = false;
#if WITH_DEV_AUTOMATION_TESTS
	static bool bSkipNextRecoveryWriteForTesting;
	/** Every store's writes of its current file, for tests that count them. */
	static int32 PublishesForTesting;
#endif
};
