#pragma once

#include "AcCharacterPresentationDomain.h"
#include "MattekarRenditionSubsystem.h"
#include "Templates/Function.h"

// Runtime rigs are rendition-independent: per-frame demand owns their residency.
// This participant advertises the cache capability and commits generation changes
// without staging cooked assets or interrupting active playback.
class FAcSkeletalRenditionParticipant final
	: public IMattekarRenditionParticipant,
	  public TSharedFromThis<FAcSkeletalRenditionParticipant>
{
public:
	explicit FAcSkeletalRenditionParticipant(UAcCharacterPresentationDomain& InOwner)
		: Owner(&InOwner) {}

	virtual FName GetParticipantId() const override;
	virtual uint8 GetFamilyMask() const override;
	virtual EMattekarRenditionServiceCapability GetServiceCapabilities() const override;
	virtual void GetResidentKeys(TArray<uint64>& OutKeys) const override;
	virtual void Prepare(
		const FMattekarRenditionPrepareContext& Context,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)>) override;
	virtual bool RebaseContinuity(
		const FMattekarRenditionPrepareContext&,
		const FMattekarRenditionPreparedHandle&) override;
	virtual void Commit(
		const FMattekarRenditionPrepareContext&,
		const FMattekarRenditionPreparedHandle&) override;
	virtual void Abort(
		const FMattekarRenditionPrepareContext&,
		TSharedPtr<const FMattekarRenditionPreparedHandle>,
		TFunction<void()> Acknowledge) override;

private:
	TWeakObjectPtr<UAcCharacterPresentationDomain> Owner;
};
