#pragma once

// UAcPreWorldArtSubsystem's InterfaceArt rendition participant, extracted from AcPreWorldArt.cpp.
// It stays in the global namespace because UAcPreWorldArtSubsystem friends it by simple name.
// The class body lives here; the method bodies live in AcPreWorldArtParticipants.cpp. It reaches
// into UAcPreWorldArtSubsystem via Owner, uses the AcPreWorldArtTypes staging records, and the
// AcPreWorldArtPrivate utilities.

#include "AcPreWorldArt.h"               // UAcPreWorldArtSubsystem, FAcPreWorldArtAsset
#include "AcPreWorldArtTypes.h"          // FAcPreWorldArtPrepareOperation, FAcPreWorldArtPrepared
#include "MattekarRenditionSubsystem.h" // IMattekarRenditionParticipant, FMattekarRenditionPrepareContext, ...
#include "Templates/Function.h"         // TFunction
#include "Templates/SharedPointer.h"    // TSharedFromThis

class FAcPreWorldArtRenditionParticipant final
	: public IMattekarRenditionParticipant,
	  public TSharedFromThis<FAcPreWorldArtRenditionParticipant>
{
public:
	explicit FAcPreWorldArtRenditionParticipant(UAcPreWorldArtSubsystem& InOwner);

	virtual FName GetParticipantId() const override;
	virtual uint8 GetFamilyMask() const override;
	virtual void GetResidentKeys(TArray<uint64>& OutKeys) const override;
	virtual void Prepare(
		const FMattekarRenditionPrepareContext& Context,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed) override;
	virtual bool RebaseContinuity(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle& Handle) override;
	virtual void Commit(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle& Handle) override;
	virtual void Abort(
		const FMattekarRenditionPrepareContext& Context,
		TSharedPtr<const FMattekarRenditionPreparedHandle>,
		TFunction<void()> Acknowledge) override;

	static const FAcPreWorldArtAsset* FindAsset(
		const UAcPreWorldArtSubsystem& Art, const FString& Hash);

	void CompletePrepare(
		uint64 OperationKey, uint64 Token,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed);

	TWeakObjectPtr<UAcPreWorldArtSubsystem> Owner;
	FName ParticipantId;
	TMap<uint64, TSharedPtr<FAcPreWorldArtPrepareOperation>> Operations;
	TMap<uint64, FAcPreWorldArtPrepared> Prepared;
	uint64 LatestOperationKey = 0;
};
