#pragma once

#include "AcDomain.h"
#include "AcGamepadUseHint.h"

#include "AcGamepadUseHintDomain.generated.h"

class UAcBridgeSubsystem;
class UAcObjectMirror;
class UAcUiModel;

/**
 * #10023: asks the session what a gamepad's use button would use now, a few times a second, for the marker on it
 * (UAcSelectionIndicatorDomain) and the line that names it (UAcGamepadCursorDomain), which tick after this one. Nothing is
 * asked while ac.Gamepad or the setting is off.
 */
UCLASS()
class ACBRIDGE_API UAcGamepadUseHintDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	const FAcGamepadUseHint& GetHint() const { return Hint; }
	/** The use button goes down: what the player was shown it uses, 0 for nothing. */
	uint32 TakePress();
	/** The player sees the world and can act in it: alive, and in no portal. */
	bool IsWorldAtHand() const;
	/** "Talk to Academy Blacksmith". */
	static FText Describe(const FAcNativeUseHint& Shown);

private:
	bool IsWanted(const FAcFrameContextV2& Ctx) const;
	void Ask(const FAcFrameContextV2& Ctx);

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcObjectMirror> Mirror = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiModel> UiModel = nullptr;

	FAcGamepadUseHint Hint;
	uint32 Revision = 0;
	TArray<uint32> Corpses;
};
