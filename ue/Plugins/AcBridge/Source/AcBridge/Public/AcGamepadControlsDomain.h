#pragma once

#include "AcDomain.h"
#include "AcGamepadControlsDomain.generated.h"

class UAcBridgeInput;
class UAcBridgeSubsystem;
class UAcTeleportGate;

/** When the controls picture comes up by itself (#9506), apart from the world so it can be tested. */
struct ACBRIDGE_API FAcGamepadControlsNotice
{
	struct FInputs
	{
		/** The pad was used last, in the world, with the game taking its buttons. */
		bool bPadPlays = false;
		/** Peace stance, no attack taken: nothing the picture could get in the way of. */
		bool bAtPeace = false;
		/** The player closed it before, in this game or an earlier one. */
		bool bSeen = false;
		float Health = 0.0f;
	};

	/** Whether the picture should be up now. It waits for a calm moment, and goes at the first sign of a fight. */
	bool Update(const FInputs& Inputs, float DeltaSeconds);
	/** The last update lost health. */
	bool IsHurt() const { return bHurt; }

private:
	float CalmSeconds = 0.0f;
	float LastHealth = 0.0f;
	bool bHurt = false;
};

/**
 * #9506: shows the controls picture once per computer, the first time a pad is used in the world, and takes down one that
 * came up by itself when a fight starts. After the teleport gate, which it asks whether the world shows.
 */
UCLASS()
class ACBRIDGE_API UAcGamepadControlsDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

private:
	void RememberSeen() const;

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcTeleportGate> TeleportGate = nullptr;
	FAcGamepadControlsNotice Notice;
};
