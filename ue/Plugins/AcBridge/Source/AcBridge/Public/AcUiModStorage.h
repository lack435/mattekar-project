#pragma once

#include "AcDomain.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "AcUiModStorage.generated.h"

/** Who a saved setting is for. */
UENUM(BlueprintType)
enum class EAcUiModStorageScope : uint8
{
	/** The character in the world, on this server and account. */
	Character,
	/** Every character played on this PC. */
	AllCharacters,
};

/**
 * #10577, UiModelVersion 23: a mod's saved settings (UAcUiModel::GetModStorage), named text, numbers and yes/no values.
 * Published like UAcUiModel: additive only.
 *
 * Each mod has its own, found from the class that asks (Owner, Self in Blueprint). Reading never fails: a name with no
 * value, or one of another kind, gives the default. Setting returns false when the value was not kept: over a limit (256
 * names, 64 characters a name, 4096 a text, 256 KB in all), a number that is not finite, or a Character value with no
 * character in the world (IsCharacterReady). The game writes the file a few seconds after a change, when the character
 * leaves the world and when it closes. Files are under Saved/Mattekar/ModData/<mod>, and stay when the mod is removed.
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcUiModStorage final : public UAcDomain
{
	GENERATED_BODY()

public:
	UAcUiModStorage();
	/** Declared here because FFile is only complete in the .cpp. */
	explicit UAcUiModStorage(FVTableHelper& Helper);
	~UAcUiModStorage() override;

	//~ UAcDomain
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;

	/** Whether Character settings can be read and set: true in the world, and still true in a mod logic's On Left World. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Storage")
	bool IsCharacterReady() const { return !CharacterFile.IsEmpty(); }

	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Storage", meta = (DefaultToSelf = "Owner"))
	bool SetText(UObject* Owner, const FString& Name, const FString& Value,
		EAcUiModStorageScope Scope = EAcUiModStorageScope::Character);

	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Storage", meta = (DefaultToSelf = "Owner"))
	bool SetNumber(UObject* Owner, const FString& Name, double Value,
		EAcUiModStorageScope Scope = EAcUiModStorageScope::Character);

	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Storage", meta = (DefaultToSelf = "Owner"))
	bool SetBool(UObject* Owner, const FString& Name, bool bValue,
		EAcUiModStorageScope Scope = EAcUiModStorageScope::Character);

	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Storage", meta = (DefaultToSelf = "Owner"))
	FString GetText(UObject* Owner, const FString& Name, const FString& Default,
		EAcUiModStorageScope Scope = EAcUiModStorageScope::Character);

	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Storage", meta = (DefaultToSelf = "Owner"))
	double GetNumber(UObject* Owner, const FString& Name, double Default,
		EAcUiModStorageScope Scope = EAcUiModStorageScope::Character);

	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Storage", meta = (DefaultToSelf = "Owner"))
	bool GetBool(UObject* Owner, const FString& Name, bool bDefault,
		EAcUiModStorageScope Scope = EAcUiModStorageScope::Character);

	/** Whether anything is saved under Name. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Storage", meta = (DefaultToSelf = "Owner"))
	bool HasValue(UObject* Owner, const FString& Name, EAcUiModStorageScope Scope = EAcUiModStorageScope::Character);

	/** Forget Name; false when there was nothing. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Storage", meta = (DefaultToSelf = "Owner"))
	bool RemoveValue(UObject* Owner, const FString& Name, EAcUiModStorageScope Scope = EAcUiModStorageScope::Character);

	// Callable, not pure: Blueprint evaluates a pure node again for every step of a loop over its list.

	/** Every saved name, sorted. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Storage", meta = (DefaultToSelf = "Owner"))
	TArray<FString> GetNames(UObject* Owner, EAcUiModStorageScope Scope = EAcUiModStorageScope::Character);

	// --- Internal C++ seam (not part of the mod contract) ---

	/** The mod loader has told every mod's logic the character left: write what changed and forget the character. */
	void LeaveWorld();

private:
	/** Automation tests give it a scratch folder, a character and a clock (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	struct FFile;

	void SetCharacter(uint32 PlayerId);
	/** The file Owner's mod keeps Scope in, read on first use; null when there is no character for it. */
	FFile* FindFile(const UObject* Owner, EAcUiModStorageScope Scope);
	void Read(FFile& File);
	void Write(FFile& File);
	void WriteChanged(bool bNow);
	double NowSeconds() const;

	TMap<FString, TUniquePtr<FFile>> Files;
	/** `<account>-<character>.json`: the character's file name in every mod's folder; empty with no character. */
	FString CharacterFile;
	uint32 CharacterId = 0;
	FString Root;
	TFunction<double()> ClockForTesting;
};
