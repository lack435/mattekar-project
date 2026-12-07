#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Vector.h"

/**
 * The CPython numerics the wide Olthoi room fitters depend on (#4432, ADR 0055). The run-time
 * generator must reproduce tools/world_art's reference fitter bit for bit, so each function here
 * matches one CPython 3.12+ primitive exactly: compensated sum(), math.dist/hypot, float %,
 * round() used as a key, min/max tie order, and random.Random (MT19937). The definitions compile
 * with precise floating point in AcOlthoiWideRoomGeneratorMath.cpp; keep math out of headers.
 */
namespace AcOlthoiGeneratorMath
{
	/** builtin sum() over floats: Neumaier compensated summation, the result of 0 + the items. */
	double Sum(TConstArrayView<double> Values);
	/** fit.dot: sum(x * y). */
	double Dot(const FVector& A, const FVector& B);
	/** fit.cross, in Python's component order. */
	FVector Cross(const FVector& A, const FVector& B);
	/** math.hypot(*Values) and math.dist(A, B): CPython's vector_norm. */
	double Hypot(TConstArrayView<double> Values);
	double Distance2(double Ax, double Ay, double Bx, double By);
	double Distance3(const FVector& A, const FVector& B);
	/** Python float % float (the result takes the divisor's sign). */
	double Modulo(double Value, double Divisor);
	/** Python min(A, B) / max(A, B): A unless B is strictly smaller / larger. */
	double Min(double A, double B);
	double Max(double A, double B);
	/** round(Value, Digits) as an equality key: the correctly rounded fixed-point text, with -0 as 0. */
	FString RoundKey(double Value, int32 Digits);
	/** The plain C pow the fitters reach through x ** y. */
	double Power(double Base, double Exponent);
	/** round(Value, Digits) as the float Python returns (-0.0 stays -0.0). */
	double RoundTo(double Value, int32 Digits);
	/** round(Value): the nearest integer, ties to even. */
	double RoundHalfEven(double Value);
	/** statistics.median over floats. */
	double Median(TArray<double> Values);
	/**
	 * The libm functions CPython's math module calls. Out of line on purpose: a loop of
	 * inlined calls may be vectorised onto a vector maths library that rounds differently.
	 */
	double Sin(double Value);
	double Cos(double Value);
	double Asin(double Value);
	double Atan2(double Y, double X);
	double Exp(double Value);
	double Log1p(double Value);
	double Tanh(double Value);
	/** repr(float): CPython's shortest round-trip text (the str() of a list of floats is built from it). */
	FString Repr(double Value);
	/** math.tau and math.pi. */
	inline constexpr double Tau = 6.283185307179586;
	inline constexpr double Pi = 3.141592653589793;

	/** random.Random(Seed) for a non-negative integer seed: MT19937 with init_by_array. */
	class FPythonRandom final
	{
	public:
		explicit FPythonRandom(uint64 Seed);
		/** random.random(): 53 random bits in [0, 1). */
		double Random();
		uint32 NextWord();

	private:
		static constexpr int32 StateSize = 624;
		uint32 State[StateSize] = {};
		int32 Index = StateSize + 1;
		void InitGenerator(uint32 Seed);
		void InitByArray(TConstArrayView<uint32> Key);
	};
}
