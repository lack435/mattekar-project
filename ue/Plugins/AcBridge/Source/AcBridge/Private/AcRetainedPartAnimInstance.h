#pragma once

#include "Animation/AnimSingleNodeInstance.h"
#include "AcRetainedPartAnimInstance.generated.h"

struct FAcLowerBodySplit;

/** The cached clip stays immutable; each component owns its retained-part overlay. */
UCLASS(Transient)
class UAcRetainedPartAnimInstance : public UAnimSingleNodeInstance
{
	GENERATED_BODY()
public:
	/** Game thread only. Waits for an outstanding evaluation before changing proxy values. */
	bool SetRetainedParts(int32 FirstPart, const TArray<FTransform>& LocalParts);
	/** Whether an outfit's plates or mail were still moving in the last pose (#4486), so a held pose must be evaluated
	 *  again. Game thread only; waits for an outstanding evaluation. */
	bool IsSwinging();
	/**
	 * #7283 (b): blend the evaluated pose toward From (local bone transforms by mesh bone index, the pose before a clip
	 * switch) by Weight; a Weight of 0 clears it. Game thread only.
	 */
	void SetClipBlend(const TArray<FTransform>& From, float Weight);
	/**
	 * #7283: pose the legs from Legs (local bone transforms by mesh bone index, a locomotion clip) by Weight under the
	 * evaluated action, as Split assigns the bones; a Weight of 0 clears it. Game thread only.
	 */
	void SetLowerBody(const TArray<FTransform>& Legs, const FAcLowerBodySplit& Split, float Weight);
	/**
	 * Turn these bones (mesh bone indices, the first one the head) about the head's own upright axis over the evaluated
	 * pose (#9476); 0 degrees leaves the pose alone. Game thread only.
	 */
	void SetHeadTurn(TConstArrayView<int32> Bones, float YawDegrees);
protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
};
