#pragma once

#include "AcDomain.h"
#include "AcFindTarget.h"
#include "AcFindTargetNearby.h"
#include "Containers/Set.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcFindTargetDomain.generated.h"

class SWidget;
class UAcBridgeInput;
class UGameViewportClient;
class USoundWave;
class UAcBridgeSubsystem;
class UAcChatDomain;
class UAcFindTargetWidget;
class UAcUiWindowManager;
struct FAcUiRadarState;

/**
 * #8743: Find Target (find_target.md) for every Interface theme. While Settings > Interface's Enable Find Target is on
 * (off by default) it watches the objects the radar knows for the names the player lists, twice a second whether its
 * window is open or not: a new target writes one green local line in Chat, and the nearest 16 get a red x on the
 * Compass. The list and the options are saved per character (Accounts/<token>/FindTarget/<iid>.json, never while
 * tooling acts or the layout session is read-only). Its window (panel FindTarget) opens with ui.find_target, unbound by
 * default; a click on a detected target selects it and makes its place the Compass's destination.
 *
 * The Nearby tab lists the named objects around the character, grouped and ordered (AcFindTargetNearby.h), built about
 * once a second while it is in front. With the native session both it and the watch read the session's nearby list
 * (every named object out to 240 m: doors, portals and signs too); on retail they read the radar's contacts.
 *
 * With Sound Alert on, a look that finds new targets plays the chosen sound (a WAV file the player picks, kept as the
 * client's own copy beside the list, else the default chime) at Alert Volume. With Mark Targets in the World on, a
 * green diamond hangs over each of the nearest 16 targets (a hit-test-invisible viewport overlay, hidden by the clean
 * feed and in Original View).
 *
 * It reads the UI model's radar and asks the native session (through the radar domain) for contacts out to the
 * detection range; it is registered after the radar domain and before Chat, which shows its lines the same frame.
 */
UCLASS()
class ACBRIDGE_API UAcFindTargetDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** Settings > Interface's Enable Find Target. */
	bool IsEnabled() const;
	/** Bumps on every change the window shows (targets, list, options). */
	int32 GetChangeSerial() const { return ChangeSerial; }
	TConstArrayView<AcFindTarget::FTarget> GetDetected() const { return Watch.GetTargets(); }
	TConstArrayView<AcFindTarget::FWatchName> GetWatchList() const { return WatchList; }
	const AcFindTarget::FOptions& GetOptions() const { return Options; }
	/** The name of the object selected in the world, or empty. */
	FString GetSelectedName() const;

	AcFindTarget::EAddResult AddWatchName(const FString& Text, bool bExact);
	void RemoveWatchName(int32 Index);
	void SetWatchNameEnabled(int32 Index, bool bEnabled);
	void SetOptions(const AcFindTarget::FOptions& InOptions);
	/**
	 * #8790: the chat tabs Chat Alert may name besides Main Chat (the Chat window's main tab), in Chat's tab order: every
	 * other tab, attached or in its own window. Empty without Chat.
	 */
	TArray<AcFindTarget::FChatTabChoice> GetChatTabChoices() const;
	/** The tab the next alert line would go to now: the chosen one while it is there and shown, else Main Chat. */
	FString ResolveAlertTab() const;
	/** A row's click: select the object and make where it is now the destination (false: it is no longer known). */
	bool ActivateTarget(int64 ObjectIid);

	/** The Nearby tab's rows from its last build, filtered by Filter. */
	TArray<AcFindTarget::FNearbyRow> MakeNearbyRows(const FString& Filter) const;
	/** Whether Nearby has been built since the window opened (its empty state waits for the first). */
	bool HasNearby() const { return Nearby.HasBuilt(); }
	/** Open or close a Nearby group; forgotten when the window closes. */
	void ToggleNearbyGroup(const FString& GroupKey);
	/** The item art for an icon id (null while it loads, or with no inventory domain). */
	class UTexture2D* ResolveIcon(uint32 IconId) const;
	/** Play the alert sound now at Alert Volume, also with Sound Alert off (the Options tab's Test). */
	bool TestSound();
	/** Open the file dialog for a sound; the game runs on while it is open (false: it is open, or there is none). */
	bool ChooseSound();
	bool IsChoosingSound() const { return bChoosingSound; }
	/**
	 * Use the WAV file at Path as the alert sound, keeping the client's own copy beside the list (false: refused,
	 * nothing changes, and GetSoundMessage says why).
	 */
	bool UseSoundFile(const FString& Path);
	/** Back to the default chime. */
	void UseDefaultSound();
	/** Whether a chosen sound is loaded (false with the default chime, or a copy that can no longer be read). */
	bool HasSoundLoaded() const { return AlertWave != nullptr; }
	/** Why the last file chosen was refused, for the window's footer (empty: nothing to say). */
	const FText& GetSoundMessage() const { return SoundMessage; }
	/** Where each world mark sits (centimeters), nearest target first; the overlay projects them as it paints. */
	TConstArrayView<FVector> GetWorldMarks() const { return WorldMarks; }
	/** The window says whether Nearby is in front: it is built only then, at once when a build is due. */
	void SetNearbyInFront(bool bInFront) { bNearbyInFront = bInFront; }

	bool OpenWindow();
	void CloseWindow();
	bool IsWindowOpen() const;
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);

	/** Tests: run without a live viewport, presenting through WindowManager. */
	void BindForTesting(UWorld* World, UAcUiWindowManager* WindowManager);
	/** Tests: look at Now with these candidates, as a tick would. */
	void LookForTesting(double Now, TConstArrayView<AcFindTarget::FCandidate> Candidates);
	/** Tests: the next alert line the queue would send at Now. */
	bool PopAlertForTesting(double Now, FString& OutLine) { return AlertQueue.Pop(Now, OutLine); }
	/** Tests: the Chat the alert lines go to (a live session finds the subsystem's). */
	void SetChatForTesting(UAcChatDomain* Chat) { ChatForTesting = Chat; BindChatTabs(); }
	/** Tests: send the next alert line due at Now, as a tick would. */
	void SendAlertsForTesting(double Now) { SendAlerts(Now); }
	/** Tests: the character's list is read from, and saved to, Path. */
	void UseStoreForTesting(int64 PlayerIid, const FString& Path);
	/** Tests: build Nearby at Now from these objects, as a tick would. */
	void BuildNearbyForTesting(double Now, TConstArrayView<AcFindTarget::FNearbyObject> Objects);
	/** Tests: how many alert sounds were asked for (a look's or Test's), played or not. */
	int32 GetAlertSoundsForTesting() const { return AlertSounds; }
	/** Tests: open a sound request as Choose Sound... does, without the dialog; answer it with FinishChoosingSound. */
	int32 BeginChooseSoundForTesting() { bChoosingSound = true; return ++SoundRequest; }
	void FinishChoosingSoundForTesting(int32 Request, const FString& Path) { FinishChoosingSound(Request, Path); }

private:
	/** Read the character's list when the character (or the account) changes. */
	void SyncCharacter(int64 PlayerIid);
	/** Start over for this character, with the list kept at Path (empty: not saved). */
	void LoadStore(int64 PlayerIid, const FString& Path);
	void Save();
	bool IsWriteBlocked() const;
	/** Everything stops: no targets, no lines waiting, no marks. */
	void StopWatching();
	void RunLook(double Now, TConstArrayView<AcFindTarget::FCandidate> Candidates);
	void PushMarks();
	void SendAlerts(double Now);
	void Changed() { ++ChangeSerial; }
	/** The objects to build Nearby from: the native list, else the radar's contacts. */
	void GatherNearby(const FAcUiRadarState& Radar, TArray<AcFindTarget::FNearbyObject>& Out) const;
	/** Where the object is from the character (X right, Y ahead), from the radar or the nearby list. */
	bool FindRelative(int64 ObjectIid, FVector& OutRelative) const;
	void BuildNearby(double Now, TConstArrayView<AcFindTarget::FNearbyObject> Objects);
	void ResetNearby();
	UAcUiWindowManager* GetWindowManager() const;
	UAcChatDomain* FindChat() const;
	/** Follow Chat's tab changes, so the Options tab offers the tabs as they are (Chat ticks after this domain). */
	void BindChatTabs();
	/** AcFindTargetDomainAlerts.cpp: the alert sound and the world marks. */
	bool PlayAlertSound();
	/** A dialog's answer, applied only while Request is still the open one (no character change, no new store). */
	void FinishChoosingSound(int32 Request, const FString& Path);
	/** The client's copy of the chosen sound, beside the list (empty while the list is not saved). */
	FString GetSoundCopyPath() const;
	void LoadSoundCopy();
	/** Place the world marks again when due, and show or hide their overlay. */
	void UpdateWorldMarks(double Now, bool bShown);
	void HideWorldMarks();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcBridgeInput> Input = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcFindTargetWidget> Window = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWorld> TestWorld = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowManager> TestWindowManager = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcChatDomain> ChatForTesting = nullptr;
	TWeakObjectPtr<UAcChatDomain> BoundChat;
	FDelegateHandle ChatTabsHandle;

	TArray<AcFindTarget::FWatchName> WatchList;
	AcFindTarget::FOptions Options;
	AcFindTarget::FWatch Watch;
	AcFindTarget::FAlertQueue AlertQueue;
	/** The character the list belongs to, and where it is saved (empty: not saved). */
	int64 LoadedPlayerIid = 0;
	FString StorePath;
	double NextLookSeconds = 0.0;
	AcFindTarget::FNearbyList Nearby;
	TSet<FString> OpenGroups;
	double NextNearbySeconds = 0.0;
	double NearbyBuiltSeconds = 0.0;
	bool bNearbyInFront = false;
	bool bWasEnabled = false;
	UPROPERTY(Transient) TObjectPtr<USoundWave> AlertWave = nullptr;
	FText SoundMessage;
	bool bChoosingSound = false;
	/** Bumped by each dialog opened and by every change of character or store: an older dialog's answer is dropped. */
	int32 SoundRequest = 0;
	int32 AlertSounds = 0;
	TArray<FVector> WorldMarks;
	double NextWorldMarksSeconds = 0.0;
	TSharedPtr<SWidget> MarksOverlay;
	TWeakObjectPtr<UGameViewportClient> MarksViewport;
	int32 ChangeSerial = 0;
};
