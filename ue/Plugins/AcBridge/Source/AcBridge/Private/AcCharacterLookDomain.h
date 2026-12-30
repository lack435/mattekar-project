#pragma once

#include "AcCharacterLooks.h"
#include "AcDomain.h"
#include "Tasks/Task.h"
#include "AcCharacterLookDomain.generated.h"

class UAcBridgeSubsystem;
struct FAcNativeCharacter;

/** A held item of a composed look: how it is dressed, and where it hangs on the figure (UE axes, centimetres). */
struct FAcComposedHeldItem
{
	FAcNativeObjectAppearance Appearance;
	float Scale = 1.0f;
	uint32 PlacementId = 0;
	/** The figure's part (its setup's part index) it rides, and its transform on that part. */
	uint32 ParentPart = 0;
	FTransform PartRelative = FTransform::Identity;
};

/** A record ready for UAcCharacterPreviewStage: Body's setup, Signature (the generation) and dress. */
struct FAcComposedLook
{
	FAcNativeObjectAppearance Body;
	float Scale = 1.0f;
	TArray<FAcComposedHeldItem> Held;
	/** Nobody this PC has seen: one dark cloaked shape (AcCharacterSceneCloak), nothing else here set. */
	bool bUnknown = false;

	static FAcComposedLook Make(FAcNativeCharacterAppearance&& Appearance);
};

/**
 * The look records (#9476): remembers how the character in world looks on the native backend, whatever
 * ac.CharacterScreens is, so the records are there once the character screens are. Only with that switch on are they read
 * and does this answer character select from them. FAcCharacterLookRecorder says when a record is written; files are read
 * and written on workers.
 *
 * Game thread. The records are of the account logged in now. The server's roster says which characters exist: ask for
 * those, by the roster's id and name, and never list a character because of a record.
 */
UCLASS()
class UAcCharacterLookDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/**
	 * How CharacterId looked when last played here. Null with no record, while the records still load, for a file that
	 * is damaged or of another version, when the record is of another Name (a reused id), and with the switch off. The
	 * pointer is good until the next call on this domain; keep a copy.
	 */
	const FAcCharacterLook* FindLook(uint32 CharacterId, const FString& Name);
	/** Look is of a character just created here, so character select shows them before they are first played. */
	void RememberCreated(const FAcCharacterLook& Look);
	/** Changes whenever an answer of FindLook may have changed. */
	uint32 GetRevision();
	/** The records are still being read, so FindLook does not know yet. */
	bool IsLoading();
	/** The account scope whose records this domain holds or is loading; empty without one. */
	const FString& GetLoadedScope();
	/**
	 * The id of the enter-eligible character in Characters with the latest LastPlayedUtc look record (matching id and
	 * name); 0 when the switch is off, records are still loading, or none matches.
	 */
	uint32 FindLastPlayedCharacterId(TConstArrayView<FAcNativeCharacter> Characters);
	/** Pure selection helper shared by FindLastPlayedCharacterId and automation tests. */
	static uint32 SelectLastPlayedCharacterId(
		const TMap<uint32, FAcCharacterLook>& InLooks, TConstArrayView<FAcNativeCharacter> Characters);
	/**
	 * Look through the DATs of the login that is open, at the character list or in world. False when they lack its body
	 * (it was recorded with other DATs): show no figure. It reads the DATs, so call it when the look changes.
	 */
	bool ComposeLook(const FAcCharacterLook& Look, FAcComposedLook& Out) const;

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FAcCharacterLookDomainTestAccess;
#endif
	/** How often the character in world is looked at. */
	static constexpr double ObserveSeconds = 1.0;

	/** The account scope of the native login, empty without one. */
	FString FindAccountScope() const;
	FString ResolveDirectory(const FString& Scope) const;
	/** Brings Looks in line with the account logged in: starts its load, or takes a finished one. */
	void Synchronize();
	/** Deletes the records of characters not in Roster (empty: unknown, so none) and, with the screens on, reads the rest. */
	void StartLoading(TArray<uint32>&& Roster);
	void FlushPendingCreatedSaves();
	void DrainPendingCreatedSaves();
	void Remember(const FAcCharacterLook& Look);
	/** Records CharacterId from their Entry into the world on. True when it is time to look at them again. */
	bool FollowCharacter(uint32 CharacterId, uint64 Entry, double Now);
	/** The followed character as they are at Now. True when a write of it started. */
	bool Observe(FAcCharacterLook&& Look, double Now);
	void EndRecording();
	bool ReadCharacter(const FAcFrameContextV2& Ctx, FAcCharacterLook& Out) const;
	FAcCharacterPlace ReadPlace(const FAcFrameContextV2& Ctx) const;

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	FAcCharacterLookRecorder Recorder;
	/** The account whose records Looks holds or is loading. */
	FString LoadedScope;
	/** LoadedScope's files; until they are read (bFilesRead), only those recorded in this login. */
	TMap<uint32, FAcCharacterLook> Looks;
	/** Looks' files were read, or are being read. */
	bool bFilesRead = false;
	/** The character screens are on, so FindLook answers. */
	bool bAnswers = false;
	/** Created characters whose disk write waits for Loading (and its DeleteOthers pass) to finish. */
	TArray<FAcCharacterLook> PendingCreatedSaves;
	UE::Tasks::TTask<TMap<uint32, FAcCharacterLook>> Loading;
	uint32 Revision = 1;
	/** The character being recorded, and their entry into the world. */
	uint32 RecordedCharacter = 0;
	uint64 RecordedEntry = 0;
	double NextObserveSeconds = 0.0;
#if WITH_DEV_AUTOMATION_TESTS
	TOptional<FString> ScopeOverrideForTest;
	FString DirectoryOverrideForTest;
#endif
};
