#pragma once

// UAcAssetLibrary's two rendition participants, extracted from AcAssetLibrary.cpp. They stay in
// the global namespace because UAcAssetLibrary friends them by simple name. Class bodies live
// here; method bodies live in AcAssetLibraryRenditionParticipants.cpp. The classes reach into
// UAcAssetLibrary via Owner and use the AcAssetLibraryPrivate mesh-key/plan helpers.

#include "AcAssetLibrary.h"              // UAcAssetLibrary, EAcSetupMeshPlanSource
#include "AcAssetLibraryTypes.h"         // FAcStaticMeshLoadOperation, FAcPreparedStaticMeshes, FAcContextualMesh*
#include "MattekarRenditionSubsystem.h"  // IMattekarRenditionParticipant, FMattekarRenditionPrepareContext, ...

class FAcStaticMeshRenditionParticipant final
	: public IMattekarRenditionParticipant,
	  public TSharedFromThis<FAcStaticMeshRenditionParticipant>
{
public:
	explicit FAcStaticMeshRenditionParticipant(UAcAssetLibrary& InOwner);

	FName GetParticipantId() const override { return ParticipantId; }

	uint8 GetFamilyMask() const override;

	EMattekarRenditionServiceCapability GetServiceCapabilities() const override;

	void GetResidentKeys(TArray<uint64>& OutKeys) const override;

	void Prepare(
		const FMattekarRenditionPrepareContext& Context,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed) override;

	bool RebaseContinuity(
		const FMattekarRenditionPrepareContext&,
		const FMattekarRenditionPreparedHandle&) override;

	void ReleasePreparedRuntimePins(const FAcPreparedStaticMeshes& Staged) const;

	void Commit(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle&) override;

	void Abort(
		const FMattekarRenditionPrepareContext& Context,
		TSharedPtr<const FMattekarRenditionPreparedHandle>,
		TFunction<void()> Acknowledge) override;

	void PollRuntimePrepares();

private:
	friend class FAcStaticMeshRenditionParticipantStateTest;

	void CompletePrepare(
		uint64 OperationKey,
		uint64 Token,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed);

	TWeakObjectPtr<UAcAssetLibrary> Owner;
	FName ParticipantId;
	TMap<uint64, TSharedPtr<FAcStaticMeshLoadOperation>> Operations;
	TMap<uint64, FAcPreparedStaticMeshes> Prepared;
	uint64 LatestOperationKey = 0;
#if WITH_DEV_AUTOMATION_TESTS
	bool bUseTestTransitionState = false;
	bool bTestTransitionActive = false;
	FMattekarRenditionStatusSnapshot TestTransitionStatus;
#endif
};

class FAcContextualMeshRenditionParticipant final
	: public IMattekarRenditionParticipant,
	  public TSharedFromThis<FAcContextualMeshRenditionParticipant>
{
public:
	explicit FAcContextualMeshRenditionParticipant(UAcAssetLibrary& InOwner);

	FName GetParticipantId() const override { return ParticipantId; }
	uint8 GetFamilyMask() const override;
	void GetResidentKeys(TArray<uint64>& OutKeys) const override;

	void Prepare(
		const FMattekarRenditionPrepareContext& Context,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed) override;

	bool RebaseContinuity(
		const FMattekarRenditionPrepareContext&,
		const FMattekarRenditionPreparedHandle&) override;

	void Commit(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle&) override;

	void Abort(
		const FMattekarRenditionPrepareContext& Context,
		TSharedPtr<const FMattekarRenditionPreparedHandle>,
		TFunction<void()> Acknowledge) override;

private:
	void CompletePrepare(
		uint64 OperationKey,
		uint64 Token,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed);

	static bool ContextAttemptCanRetry(const FMattekarRenditionPrepareContext& Context);

	TWeakObjectPtr<UAcAssetLibrary> Owner;
	FName ParticipantId;
	TMap<uint64, TSharedPtr<FAcContextualMeshLoadOperation>> Operations;
	TMap<uint64, FAcPreparedContextualMeshes> Prepared;
	uint64 LatestOperationKey = 0;
};
