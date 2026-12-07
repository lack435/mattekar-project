#include "AcCharacterPresentationParticipants.h"

FName FAcSkeletalRenditionParticipant::GetParticipantId() const
{
	return TEXT("characters.runtime_skeletal");
}

uint8 FAcSkeletalRenditionParticipant::GetFamilyMask() const
{
	return (1u << static_cast<uint8>(EMattekarRenditionFamily::Characters)) |
		(1u << static_cast<uint8>(EMattekarRenditionFamily::Animation));
}

EMattekarRenditionServiceCapability FAcSkeletalRenditionParticipant::GetServiceCapabilities() const
{
	const UAcCharacterPresentationDomain* Domain = Owner.Get();
	return Domain != nullptr && Domain->bRuntimeSkeletalReady
		? EMattekarRenditionServiceCapability::RuntimeContentCacheV1
		: EMattekarRenditionServiceCapability::None;
}

void FAcSkeletalRenditionParticipant::GetResidentKeys(TArray<uint64>& OutKeys) const { OutKeys.Reset(); }

void FAcSkeletalRenditionParticipant::Prepare(
	const FMattekarRenditionPrepareContext& Context,
	TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
	TFunction<void(FName)> Failed)
{
	// Runtime rigs do not replace assets during a rendition transition. Keep their
	// bindings live and publish the generation only at the coordinator's commit fence.
	if (!Owner.IsValid())
	{
		Failed(TEXT("RuntimeSkeletalOwnerUnavailable"));
		return;
	}
	TSharedRef<FMattekarRenditionPreparedHandle> Handle =
		MakeShared<FMattekarRenditionPreparedHandle>();
	Handle->PayloadIdentity = Context.TransactionToken;
	Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
	Ready(Handle);
}

bool FAcSkeletalRenditionParticipant::RebaseContinuity(
	const FMattekarRenditionPrepareContext& Context,
	const FMattekarRenditionPreparedHandle& Handle)
{
	return Owner.IsValid() && Handle.PayloadIdentity == Context.TransactionToken;
}

void FAcSkeletalRenditionParticipant::Commit(
	const FMattekarRenditionPrepareContext& Context,
	const FMattekarRenditionPreparedHandle& Handle)
{
	if (Owner.IsValid() && Handle.PayloadIdentity == Context.TransactionToken)
	{
		Owner->CommitRenditionGeneration(Context.ProposedGeneration);
		// Characters resolve per setup, so their global Effective field remains
		// Classic. Independent local registrations use the committed request and
		// validate availability/compatibility at their own setup binding.
		Owner->bCreatureReplacementRemastered = Context.Request.Get(
			EMattekarRenditionFamily::Characters) == EMattekarRenditionChoiceV1::Remastered;
		Owner->CommittedCharactersRequest = static_cast<uint8>(
			Context.Request.Get(EMattekarRenditionFamily::Characters));
		Owner->bCreatureRenditionCommitted = true;
	}
}

void FAcSkeletalRenditionParticipant::Abort(
	const FMattekarRenditionPrepareContext&,
	TSharedPtr<const FMattekarRenditionPreparedHandle>,
	TFunction<void()> Acknowledge)
{
	Acknowledge();
}
