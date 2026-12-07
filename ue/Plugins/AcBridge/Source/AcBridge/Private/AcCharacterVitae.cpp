#include "AcCharacterVitae.h"

#include "Math/UnrealMathUtility.h"

FAcCharacterVitae FAcCharacterVitae::FromBridge(bool bInPresent, float Multiplier, uint32 CpPool, uint32 CpThreshold)
{
	FAcCharacterVitae Out;
	Out.Multiplier = bInPresent && Multiplier > 0.0f && Multiplier < 1.0f ? Multiplier : 1.0f;
	// gmVitaeUI::Update: 100 - (int)(vitae * 100 + 0.5), and the threshold less the pool. A multiplier
	// that rounds to no loss is retail's "no penalty" text, so it shows nothing here.
	const int32 PercentLost = 100 - static_cast<int32>(Multiplier * 100.0f + 0.5f);
	if (!bInPresent || PercentLost <= 0)
	{
		return Out;
	}
	Out.bPresent = true;
	Out.PercentLost = PercentLost;
	Out.XpToNextPercent = FMath::Max<int64>(0, static_cast<int64>(CpThreshold) - static_cast<int64>(CpPool));
	return Out;
}
