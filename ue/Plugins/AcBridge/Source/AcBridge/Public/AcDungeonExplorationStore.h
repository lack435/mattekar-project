#pragma once

#include "AcBackgroundSave.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"

enum class EAcDungeonExplorationState : uint8
{
	/** No writable account scope or no player yet: exploration is kept for the session only. */
	ReadOnlyNoAccount,
	Ready,
	Recovered,
	/** The current and recovery files are both invalid: they are left alone, never overwritten. */
	ReadOnlyDamaged,
};

/** A door the character has seen (ADR 0058 section 6): where it stands, landblock-local metres, and its width's angle. */
struct FAcDungeonDoor
{
	uint16 Cell = 0;
	FVector Position{FVector::ZeroVector};
	/** The compass angle of the door's width (its local x axis), degrees clockwise from north, 0..360. */
	float AngleDegrees = 0.0f;
};

/** ADR 0058 section 6's landmarks: what a remembered landmark is (its file key: portal, lifestone, switch). */
enum class EAcDungeonLandmarkKind : uint8
{
	Portal,
	Lifestone,
	/** A lever, button or the like (AC_OBJ_IS_SWITCH, a rule: the client is never told what one is). */
	Switch,
};

/**
 * A portal, lifestone or switch the character has seen: where it stands, landblock-local metres, and what the client
 * called it (its name; a portal's destination once the player has examined it), each empty until known.
 */
struct FAcDungeonLandmark
{
	EAcDungeonLandmarkKind Kind = EAcDungeonLandmarkKind::Portal;
	uint16 Cell = 0;
	FVector Position{FVector::ZeroVector};
	FString Name;
	FString Destination;
};

/**
 * ADR 0058 section 4's persisted exploration (schema 1): the cells a character has stood in, per
 * landblock, at Saved/Mattekar/Accounts/<scope>/DungeonMaps/<player-iid>.json, written as the Journal's
 * pages are (temporary file, atomic replace, a last-known-good .lkg copy).
 */
class FAcDungeonExplorationStore
{
public:
	using FVisited = TMap<uint32, TSet<uint16>>;
	using FDoors = TMap<uint32, TArray<FAcDungeonDoor>>;
	using FLandmarks = TMap<uint32, TArray<FAcDungeonLandmark>>;

	static constexpr int32 MaximumDocumentBytes = 4 * 1024 * 1024;
	static constexpr int32 MaximumLandblocks = 4096;
	static constexpr int32 MaximumRanges = 4096;
	static constexpr uint16 FirstCell = 0x0100;
	static constexpr uint16 LastCell = 0xFFFD;
	static constexpr int32 MaximumDoors = 512;
	static constexpr int32 MaximumLandmarks = 512;
	/** A landmark's name or destination, at most this many UTF-8 bytes, with no line break. */
	static constexpr int32 MaximumLandmarkTextBytes = 128;
	static constexpr double MaximumDoorCoordinate = 4096.0;
	/** A door seen within this of a remembered one is that door (it replaces the record). */
	static constexpr double SameDoorMetres = 0.75;

	/** The player's file for the current account scope; empty when exploration cannot be saved. */
	static FString ResolvePath(uint32 PlayerIid);
	const FString& GetPath() const { return StorePath; }
	/** Loads the player's file for the current account scope; the store starts empty when there is none. */
	void Load(uint32 PlayerIid, FString& OutDiagnostic);
	/** Writes the file and its recovery copy, after waiting for a write still running. */
	bool Save(FString& OutDiagnostic);
	/** Starts the same write on a worker; nothing while one is pending. Its result comes from TakeBackgroundSave. */
	void SaveInBackground();
	bool IsSavePending() const { return BackgroundSave.IsPending(); }
	/** The worker's result, once: unset while it runs (bWait waits for it) and when none was started. */
	TOptional<FAcBackgroundSave::FResult> TakeBackgroundSave(bool bWait) { return BackgroundSave.Take(bWait); }
	void Reset();

	/**
	 * True when the cell was not visited before. Cells outside FirstCell..LastCell are refused, and so is
	 * a cell that would take its landblock past MaximumLandblocks or MaximumRanges.
	 */
	bool MarkVisited(uint32 Landblock, uint16 Cell);
	const TSet<uint16>* FindVisited(uint32 Landblock) const { return Visited.Find(Landblock); }
	/**
	 * Remembers a door seen in a landblock the character has visited; true when that changed the record (a new
	 * door, or one that moved or turned). Refused outside the file's bounds.
	 */
	bool RecordDoor(uint32 Landblock, const FAcDungeonDoor& Door);
	const TArray<FAcDungeonDoor>* FindDoors(uint32 Landblock) const { return Doors.Find(Landblock); }
	/**
	 * Remembers a landmark seen in a landblock the character has visited, as RecordDoor does a door: one of its kind
	 * within SameDoorMetres is that landmark. A name or destination seen replaces the one kept; one not seen (empty)
	 * keeps it. Text past its bound or with a line break is not kept. True when that changed the record.
	 */
	bool RecordLandmark(uint32 Landblock, const FAcDungeonLandmark& Landmark);
	const TArray<FAcDungeonLandmark>* FindLandmarks(uint32 Landblock) const { return Landmarks.Find(Landblock); }
	/** Forgets the remembered door, or landmark of Kind, at Position (one the server removed); true when one was. */
	bool ForgetDoor(uint32 Landblock, const FVector& Position);
	bool ForgetLandmark(uint32 Landblock, EAcDungeonLandmarkKind Kind, const FVector& Position);
	/**
	 * The player's own reset (ac.DungeonMap forget): forgets these cells of a landblock, and the doors and landmarks in
	 * them; ForgetAll forgets every landblock. Each returns how many visited cells it forgot.
	 */
	int32 ForgetCells(uint32 Landblock, const TSet<uint16>& Cells);
	int32 ForgetAll();
	bool IsWritable() const { return bWritable; }
	uint32 GetPlayerIid() const { return PlayerIid; }
	EAcDungeonExplorationState GetState() const { return State; }

	/** How many ranges the file writes for these cells: runs of consecutive cell indices. */
	static int32 CountRanges(const TSet<uint16>& Cells);
	/**
	 * The document's text; InDoors and InLandmarks, when given, add each landblock's doors and landmarks (only where it
	 * has visited cells).
	 */
	static FString Encode(uint32 PlayerIid, const FVisited& InVisited, const FDoors* InDoors = nullptr,
		const FLandmarks* InLandmarks = nullptr);
	static bool Decode(const FString& Text, uint32 PlayerIid, FVisited& OutVisited, FString& OutError, FDoors* OutDoors = nullptr,
		FLandmarks* OutLandmarks = nullptr);
	static bool LoadDocument(const FString& Path, uint32 PlayerIid, FVisited& OutVisited, FString& OutError,
		FDoors* OutDoors = nullptr, FLandmarks* OutLandmarks = nullptr);
	static bool SaveDocument(const FString& Path, uint32 PlayerIid, const FVisited& InVisited, FString& OutError,
		const FDoors* InDoors = nullptr, const FLandmarks* InLandmarks = nullptr);

private:
	friend struct FAcDungeonExplorationTestAccess;

	FAcBackgroundSave BackgroundSave;
	FString StorePath;
	uint32 PlayerIid = 0;
	bool bWritable = false;
	EAcDungeonExplorationState State = EAcDungeonExplorationState::ReadOnlyNoAccount;
	FVisited Visited;
	FDoors Doors;
	FLandmarks Landmarks;
};
