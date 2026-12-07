#pragma once

#include "AcDomain.h"
#include "Util/AcRetailCameraMath.h"
#include "AcRetailCameraDomain.generated.h"

class UAcBridgeSubsystem;
class UAcCameraDomain;
class UAcCinematicCameraDomain;

/**
 * The retail camera match (#2892 P3, protocol v142; indoors v143): while the cinematic camera owns
 * the view (a path playing or held, or the free camera), each tick sends the Mattekar camera's
 * pose -- the one UAcCameraDomain just applied, with its FOV -- to the hidden retail client in AC
 * terms, so Original View revealed mid-shot frames the same picture, old and new. Indoors the
 * bridge resolves the pose's EnvCell itself. A missed renewal leaves the last pose on its lease.
 * When camera ownership ends, retry the withdrawal until sent. The bridge also lets go by itself
 * 500 ms after the requests stop.
 *
 * A follow move's pose is sent `ac.Cine.RetailLeadMs` of the character's motion ahead (default 0, off):
 * the retail client draws the character where its simulation has it now, a round trip ahead of the
 * pose the Mattekar camera followed, so without the lead a running character sits further out in
 * Original View than in Remastered.
 *
 * `ac.Cine.MatchRetail 0` turns it off; `ac.Cine.RetailCamera` prints
 * `AC_CINE_RETAIL publishing=0|1 state=.. request_seq=.. held_frames=.. cell=.. origin=..`.
 *
 * Registered after UAcCameraDomain, whose camera actor it reads this frame.
 */
UCLASS()
class ACBRIDGE_API UAcRetailCameraDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** The status line ac.Cine.RetailCamera prints. */
	FString DescribeStatus() const;

private:
	/** Renew the pose request when this frame has a valid pose and the input mailbox is available. */
	void Publish(const FAcFrameContextV2& Ctx);
	/** Withdraw the request, leaving the withdrawal pending if publishing fails. */
	void Withdraw();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcCinematicCameraDomain> Cinematic = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcCameraDomain> Camera = nullptr;

	FAcRetailLeadVelocity PlayerVelocity;
	bool bPublishing = false;
	uint32 LastCellId = 0;
	FVector LastOrigin{FVector::ZeroVector};
};
