#pragma once

#include "CoreMinimal.h"

enum class EAcMapPoiOrigin : uint8
{
	Canonical,
	User,
	Personal,
	/** A portal, lifestone or vendor the character has seen (AcMapSeenPlaces.h). */
	Seen,
};

struct ACBRIDGE_API FAcMapPoiRecord
{
	FString Id;
	FString Category;
	FString Name;
	FString Description;
	FString IconKey;
	FVector2D Normalized = FVector2D::ZeroVector;
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	int32 MaximumVisibleLevel = 8;
	/** The most detailed level that still shows it: a region's name is hidden zoomed in (#2569). */
	int32 MinimumVisibleLevel = 0;
	/** The retail client labels this place itself, whatever DATs it runs with. Read from the shipped catalog only. */
	bool bRetailLabel = false;
	EAcMapPoiOrigin Origin = EAcMapPoiOrigin::Canonical;
};

struct ACBRIDGE_API FAcMapPoiOverlayEntry
{
	FString Id;
	bool bDeleted = false;
	FAcMapPoiRecord Record;
};

struct FAcMapPoiSource
{
	bool bUseRetailCatalog = true;
	FString Path;
	FString Digest;
	/** A map made from the player's own DATs: it shows Towns, the retail client's labels that stand in that world. */
	bool bRetailTownsInWorld = false;
	TArray<FAcMapPoiRecord> Towns;
};

/** Bounded canonical catalog plus one deterministic account-scoped user overlay. */
class ACBRIDGE_API FAcMapPoiStore
{
public:
	static constexpr int64 MaximumDocumentBytes = 5 * 1024 * 1024;
	static constexpr int32 MaximumRecords = 50000;

	bool Load(FString& OutDiagnostic, const FAcMapPoiSource& Source = {});
	bool ReloadUser(FString& OutDiagnostic);
	bool ImportUser(const FString& SourcePath, bool bReplace, bool bConfirmed,
		FString& OutDiagnostic);

	const TArray<FAcMapPoiRecord>& GetEffectiveRecords() const { return EffectiveRecords; }
	const FString& GetUserPath() const { return UserPath; }
	const FString& GetDiagnostic() const { return Diagnostic; }
	bool IsUserWritable() const { return bUserWritable && !bUserUnreadable; }
	bool IsUserUnreadable() const { return bUserUnreadable; }
	/** The locations the user file adds or replaces (its deletions are not counted). */
	int32 GetUserLocationCount() const;

	static bool ParseDocumentBytes(const TArray<uint8>& Bytes, bool bUserDocument,
		TArray<FAcMapPoiOverlayEntry>& OutEntries, TSet<FString>& OutRetiredIds,
		FString& OutError);
	/** The shipped catalog's places the retail client labels itself; empty when the catalog does not load. */
	static TArray<FAcMapPoiRecord> ReadRetailLabels();
	static bool ReadBoundedDocument(const FString& Path, TArray<uint8>& OutBytes,
		FString& OutError, bool* bOutReadFailed = nullptr);
	/** Canonical with Overlay applied; an overlay record never takes an id in RetiredIds (when given). */
	static void ApplyOverlay(const TArray<FAcMapPoiRecord>& Canonical,
		const TArray<FAcMapPoiOverlayEntry>& Overlay,
		TArray<FAcMapPoiRecord>& OutEffective, const TSet<FString>* RetiredIds = nullptr);

private:
	friend struct FAcUiModelTestAccess;

	bool LoadCanonical(FString& OutError, const FAcMapPoiSource& Source = {});
	bool LoadUserCandidate(const FString& Path, TArray<FAcMapPoiOverlayEntry>& OutEntries,
		FString& OutError, TArray<uint8>* OutValidatedBytes = nullptr,
		bool* bOutReadFailed = nullptr) const;
	bool WriteUserDocument(const TArray<FAcMapPoiOverlayEntry>& Entries,
		FString& OutError) const;
	bool WriteDocumentToPath(const TArray<FAcMapPoiOverlayEntry>& Entries,
		const FString& Path, FString& OutError) const;
	bool WriteBytesToPath(const TArray<uint8>& Bytes, const FString& Path,
		FString& OutError) const;
	void RebuildEffective();
	/** A shipped catalog file under the plugin's Resources/Map. */
	static FString ResolveCanonicalPath(const TCHAR* FileName);

	TArray<FAcMapPoiRecord> CanonicalRecords;
	TSet<FString> RetiredCanonicalIds;
	TArray<FAcMapPoiOverlayEntry> UserEntries;
	TArray<FAcMapPoiRecord> EffectiveRecords;
	FString UserPath;
	FString Diagnostic;
	bool bUserWritable = false;
	// The overlay exists but could not be loaded (nor its .lkg): saving stays off until a reload reads it.
	bool bUserUnreadable = false;
};
