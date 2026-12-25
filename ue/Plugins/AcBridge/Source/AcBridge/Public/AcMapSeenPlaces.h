#pragma once

#include "AcBackgroundSave.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Vector2D.h"

/** What a place the character has seen is (ADR 0026): the world map draws each with its own symbol. */
enum class EAcSeenPlaceKind : uint8
{
	Portal,
	Lifestone,
	Vendor,
};

/**
 * A portal, lifestone or vendor the character has seen in Dereth, as the client showed it: where it stands
 * (landblock-local metres east and north in its landblock) and the names the client gave it. Nothing here comes from
 * the server's data files; a place is known only once the character has been near it.
 */
struct ACBRIDGE_API FAcSeenPlace
{
	EAcSeenPlaceKind Kind = EAcSeenPlaceKind::Portal;
	/** The landblock word (the high 16 bits of a cell id: x in the high byte, y in the low). */
	uint32 Landblock = 0;
	FVector2D Local = FVector2D::ZeroVector;
	FString Name;
	/** A portal's destination, once the character has examined it. */
	FString Destination;
};

/**
 * The places one character has seen, saved under the account as Saved/Mattekar/Accounts/<token>/SeenPlaces/<iid>.json.
 * One sighting of a known place (the same kind and name, within SameRadiusMetres) updates it; a new one is added up to
 * MaximumPlaces. A file that does not read is left alone and the store stays read-only for the session.
 */
class ACBRIDGE_API FAcSeenPlaceStore
{
public:
	static constexpr int32 MaximumPlaces = 4096;
	static constexpr int64 MaximumDocumentBytes = 2 * 1024 * 1024;
	static constexpr int32 MaximumTextChars = 128;
	/** A sighting this close to a known place of its kind and name is that place. */
	static constexpr double SameRadiusMetres = 12.0;
	/** A known place moves only when seen this far from where it was recorded (a vendor's small steps do not save). */
	static constexpr double MoveMetres = 2.0;

	/** Loads PlayerIid's places from its account file (none when the account scope is not writable). */
	void Load(uint32 PlayerIid, FString& OutDiagnostic);
	/** Loads PlayerIid's places from Path, for a test's own file. */
	void LoadFromPath(uint32 PlayerIid, const FString& Path, FString& OutDiagnostic);
	void Reset();

	/**
	 * Records a sighting; true when what the map draws changed (a new place, a move, a name or destination learned).
	 * SeenTogether is every sighting of the same moment: two of one kind and name a few metres apart share one place, which
	 * stays with the one standing at it instead of moving to and fro between them, a save each time (#9436).
	 */
	bool Observe(const FAcSeenPlace& Sighting, TConstArrayView<FAcSeenPlace> SeenTogether = {});
	/** Forgets every place; true when there were any. */
	bool ForgetAll();
	/** Writes the places when they changed since the last save, after waiting for a write still running. */
	bool SaveIfDirty(FString& OutDiagnostic);
	/**
	 * Starts writing the places on a worker when they changed since the last save. They stay dirty until that write
	 * succeeded, which the next save of either kind finds out; one still running is left to finish first.
	 */
	void SaveInBackground(FString& OutDiagnostic);

	const TArray<FAcSeenPlace>& GetPlaces() const { return Places; }
	uint32 GetPlayerIid() const { return PlayerIid; }
	bool IsLoaded() const { return PlayerIid != 0u; }
	bool IsDirty() const { return bDirty || BackgroundSave.IsPending(); }
	bool IsWritable() const { return bWritable; }

	static FString Encode(uint32 PlayerIid, const TArray<FAcSeenPlace>& Places);
	static bool Decode(const FString& Text, uint32 PlayerIid, TArray<FAcSeenPlace>& OutPlaces, FString& OutError);
	static FString ResolvePath(uint32 PlayerIid);
	/** The kind's key in the file ("portal", "lifestone", "vendor"). */
	static const TCHAR* KindKey(EAcSeenPlaceKind Kind);

private:
	/** Takes the result of a write on a worker; the places are dirty again when it failed. */
	void FinishBackgroundSave(bool bWait, FString& OutDiagnostic);

	FAcBackgroundSave BackgroundSave;
	TArray<FAcSeenPlace> Places;
	FString StorePath;
	uint32 PlayerIid = 0;
	bool bWritable = false;
	bool bDirty = false;
};
