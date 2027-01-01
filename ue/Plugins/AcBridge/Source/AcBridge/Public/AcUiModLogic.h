#pragma once

#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"
#include "AcUiModLogic.generated.h"

class UAcUiModel;

/** How long the game keeps a mod's logic running. */
UENUM(BlueprintType)
enum class EAcUiModLifetime : uint8
{
	/** Started when a character enters the world and stopped when they leave it. */
	InWorld,
	/** Started once the game has a session and kept across characters, until the game closes. */
	Session,
};

/**
 * #10577, UiModelVersion 23: a mod's logic with no panel. A mod makes a Blueprint of this class and lists it in its ini,
 * `[UiMod] +LogicClasses=/MyMod/BP_MyLogic.BP_MyLogic_C`; the game makes one object of it and runs it. Everything a panel
 * reads through GetUiModel is here too. Published like UAcUiModel: additive only.
 *
 * Its events come in this order: OnStarted, then OnEnteredWorld and OnLeftWorld for each character, then OnStopped. After
 * OnStopped the game lets go of everything the object bound (events, commands, hotkeys, timers, queued requests).
 */
UCLASS(Abstract, Blueprintable, BlueprintType)
class ACBRIDGE_API UAcUiModLogic : public UObject
{
	GENERATED_BODY()

public:
	/** The versioned mod API (UAcUiModel). Null only when the game is shutting down. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Logic")
	UAcUiModel* GetUiModel() const;

	/** Whether a character is in the world: true from OnEnteredWorld through OnLeftWorld. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Logic")
	bool IsInWorld() const { return bInWorld; }

	/** The game made this object and is about to run it. */
	UFUNCTION(BlueprintImplementableEvent, Category = "Mattekar|UI|Logic", meta = (DisplayName = "On Started"))
	void OnStarted();

	/** A character is in the world and the model has them. */
	UFUNCTION(BlueprintImplementableEvent, Category = "Mattekar|UI|Logic", meta = (DisplayName = "On Entered World"))
	void OnEnteredWorld();

	/** The character is leaving the world or the connection was lost. The model may already be empty; saved settings still work. */
	UFUNCTION(BlueprintImplementableEvent, Category = "Mattekar|UI|Logic", meta = (DisplayName = "On Left World"))
	void OnLeftWorld();

	/** Last call: the character left, the mod was switched off, or the game is closing. */
	UFUNCTION(BlueprintImplementableEvent, Category = "Mattekar|UI|Logic", meta = (DisplayName = "On Stopped"))
	void OnStopped();

	//~ UObject
	UWorld* GetWorld() const override;

	EAcUiModLifetime GetLifetime() const { return Lifetime; }

private:
	/** Runs it: the only caller of Start, EnterWorld, LeaveWorld and Stop. */
	friend class UAcUiModDomain;
	friend struct FAcUiModelTestAccess;

	void Start(UAcUiModel* InModel);
	void EnterWorld();
	void LeaveWorld();
	/** LeaveWorld if needed, OnStopped, then let go of all it bound; the object is garbage afterwards. */
	void Stop();

	/** When the game starts and stops this logic. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Mattekar|UI|Logic", meta = (AllowPrivateAccess = "true"))
	EAcUiModLifetime Lifetime = EAcUiModLifetime::InWorld;

	TWeakObjectPtr<UAcUiModel> UiModel;
	bool bInWorld = false;
};
