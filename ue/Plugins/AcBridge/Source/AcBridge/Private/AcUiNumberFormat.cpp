#include "AcUiNumberFormat.h"

#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<int32> CVarNumberAbbreviationThreshold(
		TEXT("ac.Ui.NumberAbbreviationThreshold"),
		1000,
		TEXT("Dense UI number abbreviation threshold. 0 disables K/M/B/T abbreviations."),
		ECVF_Default);
}

FString AcUiNumberFormat::Exact(int64 Value)
{
	return FText::AsNumber(Value).ToString();
}

FString AcUiNumberFormat::Dense(int64 Value)
{
	const int32 Threshold = FMath::Max(
		0, CVarNumberAbbreviationThreshold.GetValueOnGameThread());
	const long double Magnitude = Value < 0
		? -static_cast<long double>(Value)
		: static_cast<long double>(Value);
	if (Threshold == 0 || Magnitude < static_cast<long double>(Threshold))
	{
		return Exact(Value);
	}

	static const TCHAR* Suffixes[] = {
		TEXT(""), TEXT("K"), TEXT("M"), TEXT("B"), TEXT("T"),
	};
	int32 Unit = 0;
	long double Scaled = static_cast<long double>(Value);
	while (FMath::Abs(static_cast<double>(Scaled)) >= 1000.0 &&
		Unit + 1 < UE_ARRAY_COUNT(Suffixes))
	{
		Scaled /= 1000.0;
		++Unit;
	}
	if (Unit == 0)
	{
		return Exact(Value);
	}

	const double Display = static_cast<double>(Scaled);
	const double Absolute = FMath::Abs(Display);
	const int32 Precision = Absolute < 10.0 ? 2 : Absolute < 100.0 ? 1 : 0;
	FString Number;
	if (Precision == 2)
	{
		Number = FString::Printf(TEXT("%.2f"), Display);
	}
	else if (Precision == 1)
	{
		Number = FString::Printf(TEXT("%.1f"), Display);
	}
	else
	{
		Number = FString::Printf(TEXT("%.0f"), Display);
	}
	while (Number.Contains(TEXT(".")) && Number.EndsWith(TEXT("0")))
	{
		Number.LeftChopInline(1);
	}
	if (Number.EndsWith(TEXT(".")))
	{
		Number.LeftChopInline(1);
	}
	return Number + Suffixes[Unit];
}
