#include "AcAheadAllowance.h"

#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"

bool FAcAheadAllowance::bOn = false;
double FAcAheadAllowance::AllowedSeconds = 0.0;
double FAcAheadAllowance::SpentSeconds = 0.0;
double FAcAheadAllowance::OpenedSeconds = 0.0;

void FAcAheadAllowance::StartFrame(bool bAhead, double Seconds)
{
	bOn = bAhead;
	AllowedSeconds = Seconds;
	SpentSeconds = 0.0;
}

double FAcAheadAllowance::GetSpentSeconds()
{
	return SpentSeconds + (OpenedSeconds > 0.0 ? FPlatformTime::Seconds() - OpenedSeconds : 0.0);
}

double FAcAheadAllowance::GetSecondsLeft()
{
	return bOn ? FMath::Max(0.0, AllowedSeconds - GetSpentSeconds()) : UE_DOUBLE_BIG_NUMBER;
}

bool FAcAheadAllowance::HasRoomForStep()
{
	return !bOn || GetSpentSeconds() <= 0.5 * AllowedSeconds;
}

FAcAheadAllowance::FSpend::FSpend()
	: bOutermost(bOn && OpenedSeconds <= 0.0)
{
	if (bOutermost)
	{
		OpenedSeconds = FPlatformTime::Seconds();
	}
}

FAcAheadAllowance::FSpend::~FSpend()
{
	if (bOutermost)
	{
		SpentSeconds = GetSpentSeconds();
		OpenedSeconds = 0.0;
	}
}
