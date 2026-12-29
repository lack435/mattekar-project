#pragma once

#include "AcServerDataFetch.h"
#include "Math/NumericLimits.h"

/** How long one download may go on: a server that sends a byte now and then must not hold the login for ever. */
class FAcServerDataPatience final
{
public:
	/** An answer under way must bring in this much in each stretch of time, about 2 KB a second. */
	static constexpr uint64 StretchBytes = 64 * 1024;
	static constexpr double StretchSeconds = 30.0;

	FAcServerDataPatience(const FAcServerDataGet& Request, double Now)
		: Deadline(Now + Request.AnswerSeconds)
		, End(Request.TotalSeconds > 0.0 ? Now + Request.TotalSeconds : TNumericLimits<double>::Max())
	{
	}

	/** Bytes of the answer's body came. */
	void Take(uint64 Bytes, double Now)
	{
		Stretch += Bytes;
		if (!bBegun || Stretch >= StretchBytes)
		{
			bBegun = true;
			Stretch = 0;
			Deadline = Now + StretchSeconds;
		}
	}

	bool IsOver(double Now) const { return Now >= Deadline || Now >= End; }

private:
	double Deadline = 0.0;
	double End = 0.0;
	uint64 Stretch = 0;
	bool bBegun = false;
};

/** The fetch's downloads through the engine's HTTP. An answer that was redirected counts as refused. */
class FAcServerDataHttp final : public IAcServerDataTransport
{
public:
	EAcServerDataGetResult Get(const FAcServerDataGet& Request, TFunctionRef<bool(TConstArrayView<uint8>)> Receive,
		const std::atomic<bool>& bCancel) override;
};
