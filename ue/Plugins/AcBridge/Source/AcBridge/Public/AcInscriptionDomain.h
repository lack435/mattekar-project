#pragma once

#include "AcBridgeReaderTypes.h"
#include "AcDomain.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "AcInscriptionDomain.generated.h"

class UAcBridgeSubsystem;
class UAcInventoryDomain;
class UAcNotificationsDomain;

/** Whether the player may inscribe an item now (UAcInscriptionDomain::GetAvailability). */
enum class EAcInscriptionAvailability : uint8
{
	/** The item takes no inscription, or its appraisal has not said yet: nothing is offered. */
	None,
	/** The player may write or change it. */
	Available,
	/** Someone else inscribed it: retail lets only its scribe change it. */
	OtherScribe,
	/** The player does not carry it (retail inscribes only an item the player owns). */
	NotCarried,
	/** Its inscription is longer than the item detail carries, so a change would cut it. */
	TooLong,
	/** An inscription is on its way to the client. */
	Busy,
};

/**
 * #4010 (protocol v161): inscribing an item. Retail's examine panel shows an inscription field for an item that takes
 * one, editable when the player owns the item and nobody else inscribed it (ItemExamineUI::SetInscriptionEditableState),
 * and sends it when the field loses focus (CM_Writing::Event_SetInscription); the server keeps it and answers nothing.
 * The panel is hidden with the rest of the client, so the Inventory offers Inscribe, which asks for the words and
 * sends them here: through the bridge's inscription request, as retail's panel sends them. Once the client has sent
 * them the item is appraised again, so its tooltip shows what the server kept; a refusal says why on the HUD.
 *
 * What the item takes and who wrote it come with its appraisal (the v161 inscription record, FAcItemInscription); its
 * words are the detail's Text. One inscription is on its way at a time. Registered after the Inventory (its model and
 * its appraisal) and Notifications; the Inventory widget reaches it through UAcInventoryDomain::GetInscription.
 */
UCLASS()
class ACBRIDGE_API UAcInscriptionDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** Whether the player may inscribe the item Iid now, from its appraisal and the Inventory. */
	EAcInscriptionAvailability GetAvailability(int64 Iid) const;
	/** The item's inscription (empty for none) and who wrote it (empty for nobody), from its appraisal. */
	FString GetInscription(int64 Iid) const;
	FString GetScribeName(int64 Iid) const;

	/**
	 * Send Text as the item's inscription (an empty one erases it), filtered as FilterText does. False, sending
	 * nothing, when the item is not Available or the text is what it already says.
	 */
	bool Inscribe(int64 Iid, const FString& Text);
	/** An inscription is on its way to the client. */
	bool IsBusy() const { return InFlight.IsSet(); }

	/**
	 * What the player typed, as an inscription can carry it: CRLF (or a lone CR) is a new line, other control characters
	 * and characters Windows-1252 cannot carry are dropped, and it stops where the item detail could no longer read it
	 * back whole.
	 */
	static FString FilterText(const FString& Typed);

#if WITH_DEV_AUTOMATION_TESTS
	/** Tests: no bridge; requests go to RequestSink (false: the bridge is busy), answers come from ApplyAnswerForTesting. */
	void ConnectForTesting(UAcInventoryDomain* InInventory, UAcNotificationsDomain* InNotifications,
		TFunction<bool(uint32 BridgeEpoch, uint32 Iid, const FString& Text, uint32& OutPublishSeq)> RequestSink);
	/** Tests: one tick with the bridge's answer (null: none yet). */
	void ApplyAnswerForTesting(const FAcInscriptionAnswer* Answer, float Dt = 0.0f);
#endif

private:
	struct FInscriptionRequest
	{
		uint32 Iid = 0;
		FString Text;
		uint32 Seq = 0;
		float Seconds = 0.0f;
		bool bSaidLate = false;
	};

	void Advance(const FAcInscriptionAnswer* Answer, float Dt);
	void Resolve(const FInscriptionRequest& Request, const FAcInscriptionAnswer& Answer);
	/** Appraise the item again once the Inventory takes the request (an Inspect may already be on its way). */
	void PumpRefresh(float Dt);
	bool Send(FInscriptionRequest& Request);
	FText ItemName(uint32 Iid) const;
	void Say(const FText& Text, bool bWarning) const;

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> Inventory = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcNotificationsDomain> Notifications = nullptr;

	/** The inscription the bridge has not answered yet. */
	TOptional<FInscriptionRequest> InFlight;
	/** The item to appraise again once the Inventory takes it, and how long it has waited. */
	uint32 RefreshIid = 0u;
	float RefreshSeconds = 0.0f;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<bool(uint32, uint32, const FString&, uint32&)> RequestSinkForTesting;
#endif
};
