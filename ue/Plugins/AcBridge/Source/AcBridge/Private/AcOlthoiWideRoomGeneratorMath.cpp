#include "AcOlthoiWideRoomGeneratorMath.h"

#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

// Generator maths must round exactly as CPython does: no reassociation, no contraction.
#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiGeneratorMath
{
double Sum(TConstArrayView<double> Values)
{
	if (Values.IsEmpty()) { return 0.0; }
	// The int start 0 plus the first float is that float (but never -0.0).
	double Result = 0.0 + Values[0];
	double Compensation = 0.0;
	for (int32 Index = 1; Index < Values.Num(); ++Index)
	{
		const double Value = Values[Index];
		const double Total = Result + Value;
		if (std::fabs(Result) >= std::fabs(Value)) { Compensation += (Result - Total) + Value; }
		else { Compensation += (Value - Total) + Result; }
		Result = Total;
	}
	if (Compensation != 0.0 && std::isfinite(Compensation)) { Result += Compensation; }
	return Result;
}

double Dot(const FVector& A, const FVector& B)
{
	const double Products[3] = {A.X * B.X, A.Y * B.Y, A.Z * B.Z};
	return Sum(Products);
}

FVector Cross(const FVector& A, const FVector& B)
{
	return FVector(A.Y * B.Z - A.Z * B.Y, A.Z * B.X - A.X * B.Z, A.X * B.Y - A.Y * B.X);
}

struct FDoubleLength
{
	double High = 0.0;
	double Low = 0.0;
};

static FDoubleLength MultiplyExact(double X, double Y)
{
	const double Product = X * Y;
	return {Product, std::fma(X, Y, -Product)};
}

static FDoubleLength FastSum(double A, double B)
{
	const double Total = A + B;
	return {Total, (A - Total) + B};
}

// CPython Modules/mathmodule.c vector_norm, over magnitudes no larger than Largest.
static double VectorNorm(TArrayView<double> Values, double Largest)
{
	if (std::isinf(Largest)) { return Largest; }
	for (const double Value : Values) { if (std::isnan(Value)) { return Value; } }
	if (Largest == 0.0 || Values.Num() <= 1) { return Largest; }
	int32 Exponent = 0;
	std::frexp(Largest, &Exponent);
	if (Exponent < -1023)
	{
		for (double& Value : Values) { Value /= DBL_MIN; }
		return DBL_MIN * VectorNorm(Values, Largest / DBL_MIN);
	}
	const double Scale = std::ldexp(1.0, -Exponent);
	double Total = 1.0;
	double FirstFraction = 0.0;
	double SecondFraction = 0.0;
	for (const double Value : Values)
	{
		const double Scaled = Value * Scale;
		const FDoubleLength Square = MultiplyExact(Scaled, Scaled);
		const FDoubleLength Added = FastSum(Total, Square.High);
		Total = Added.High;
		FirstFraction += Square.Low;
		SecondFraction += Added.Low;
	}
	double Root = std::sqrt(Total - 1.0 + (FirstFraction + SecondFraction));
	const FDoubleLength Square = MultiplyExact(-Root, Root);
	const FDoubleLength Added = FastSum(Total, Square.High);
	Total = Added.High;
	FirstFraction += Square.Low;
	SecondFraction += Added.Low;
	const double Correction = Total - 1.0 + (FirstFraction + SecondFraction);
	Root += Correction / (2.0 * Root);
	return Root / Scale;
}

double Hypot(TConstArrayView<double> Values)
{
	double Magnitudes[8] = {};
	check(Values.Num() <= 8);
	double Largest = 0.0;
	for (int32 Index = 0; Index < Values.Num(); ++Index)
	{
		Magnitudes[Index] = std::fabs(Values[Index]);
		if (Magnitudes[Index] > Largest) { Largest = Magnitudes[Index]; }
	}
	return VectorNorm(TArrayView<double>(Magnitudes, Values.Num()), Largest);
}

double Distance2(double Ax, double Ay, double Bx, double By)
{
	const double Differences[2] = {Ax - Bx, Ay - By};
	return Hypot(Differences);
}

double Distance3(const FVector& A, const FVector& B)
{
	const double Differences[3] = {A.X - B.X, A.Y - B.Y, A.Z - B.Z};
	return Hypot(Differences);
}

double Modulo(double Value, double Divisor)
{
	double Result = std::fmod(Value, Divisor);
	if (Result != 0.0)
	{
		if ((Divisor < 0) != (Result < 0)) { Result += Divisor; }
	}
	else
	{
		Result = std::copysign(0.0, Divisor);
	}
	return Result;
}

double Min(double A, double B)
{
	return B < A ? B : A;
}

double Max(double A, double B)
{
	return B > A ? B : A;
}

FString RoundKey(double Value, int32 Digits)
{
	char Buffer[400] = {};
	const std::to_chars_result Written = std::to_chars(Buffer, Buffer + sizeof(Buffer) - 1, Value, std::chars_format::fixed, Digits);
	*Written.ptr = '\0';
	// round() returns a float: -0.0 and 0.0 are the same key.
	const char* Text = Buffer;
	if (Buffer[0] == '-' && std::strspn(Buffer + 1, "0.") == std::strlen(Buffer + 1)) { ++Text; }
	return FString(ANSI_TO_TCHAR(Text));
}

FORCENOINLINE double Power(double Base, double Exponent)
{
	return std::pow(Base, Exponent);
}

double RoundTo(double Value, int32 Digits)
{
	// The correctly rounded fixed-point text, read back as the nearest double: CPython's round().
	if (!std::isfinite(Value)) { return Value; }
	char Buffer[400] = {};
	const std::to_chars_result Written = std::to_chars(Buffer, Buffer + sizeof(Buffer) - 1, Value, std::chars_format::fixed, Digits);
	double Result = 0.0;
	std::from_chars(Buffer, Written.ptr, Result);
	return Result;
}

double RoundHalfEven(double Value)
{
	const double Lower = std::floor(Value);
	const double Fraction = Value - Lower;
	if (Fraction > .5) { return Lower + 1.0; }
	if (Fraction < .5) { return Lower; }
	return std::fmod(Lower, 2.0) == 0.0 ? Lower : Lower + 1.0;
}

double Median(TArray<double> Values)
{
	Values.Sort();
	const int32 Count = Values.Num();
	if (Count % 2) { return Values[Count / 2]; }
	return (Values[Count / 2 - 1] + Values[Count / 2]) / 2;
}

FORCENOINLINE double Sin(double Value) { return std::sin(Value); }
FORCENOINLINE double Cos(double Value) { return std::cos(Value); }
FORCENOINLINE double Asin(double Value) { return std::asin(Value); }
FORCENOINLINE double Atan2(double Y, double X) { return std::atan2(Y, X); }
FORCENOINLINE double Exp(double Value) { return std::exp(Value); }
FORCENOINLINE double Log1p(double Value) { return std::log1p(Value); }
FORCENOINLINE double Tanh(double Value) { return std::tanh(Value); }

FString Repr(double Value)
{
	if (!std::isfinite(Value)) { return std::isnan(Value) ? TEXT("nan") : Value > 0 ? TEXT("inf") : TEXT("-inf"); }
	if (Value == 0.0) { return std::signbit(Value) ? TEXT("-0.0") : TEXT("0.0"); }
	// The shortest round-trip digits, laid out as float_repr_style 'short' does: fixed notation
	// for a decimal point position in (-4, 16], else d[.ddd]e+XX with at least two exponent digits.
	char Buffer[64] = {};
	const std::to_chars_result Written = std::to_chars(Buffer, Buffer + sizeof(Buffer) - 1, std::fabs(Value), std::chars_format::scientific);
	*Written.ptr = '\0';
	const char* Mark = std::strchr(Buffer, 'e');
	std::string Digits;
	for (const char* At = Buffer; At < Mark; ++At) { if (*At != '.') { Digits.push_back(*At); } }
	while (Digits.size() > 1 && Digits.back() == '0') { Digits.pop_back(); }
	const int32 Exponent = std::atoi(Mark + 1);
	const int32 Point = Exponent + 1;
	std::string Text = Value < 0 ? "-" : "";
	const int32 Count = static_cast<int32>(Digits.size());
	if (Point > -4 && Point <= 16)
	{
		if (Point <= 0) { Text += "0." + std::string(-Point, '0') + Digits; }
		else if (Point >= Count) { Text += Digits + std::string(Point - Count, '0') + ".0"; }
		else { Text += Digits.substr(0, Point) + "." + Digits.substr(Point); }
	}
	else
	{
		Text += Digits.substr(0, 1);
		if (Count > 1) { Text += "." + Digits.substr(1); }
		char Suffix[16] = {};
		std::snprintf(Suffix, sizeof(Suffix), "e%c%02d", Exponent < 0 ? '-' : '+', Exponent < 0 ? -Exponent : Exponent);
		Text += Suffix;
	}
	return FString(ANSI_TO_TCHAR(Text.c_str()));
}

FPythonRandom::FPythonRandom(uint64 Seed)
{
	// random.seed(int) keys init_by_array with the seed's 32-bit words, least significant first.
	uint32 Key[2] = {static_cast<uint32>(Seed), static_cast<uint32>(Seed >> 32)};
	InitByArray(TConstArrayView<uint32>(Key, Key[1] ? 2 : 1));
}

void FPythonRandom::InitGenerator(uint32 Seed)
{
	State[0] = Seed;
	for (int32 Position = 1; Position < StateSize; ++Position)
	{
		State[Position] = 1812433253u * (State[Position - 1] ^ (State[Position - 1] >> 30)) + static_cast<uint32>(Position);
	}
	Index = StateSize;
}

void FPythonRandom::InitByArray(TConstArrayView<uint32> Key)
{
	InitGenerator(19650218u);
	int32 Position = 1;
	int32 KeyIndex = 0;
	for (int32 Count = FMath::Max(StateSize, Key.Num()); Count; --Count)
	{
		State[Position] = (State[Position] ^ ((State[Position - 1] ^ (State[Position - 1] >> 30)) * 1664525u)) +
			Key[KeyIndex] + static_cast<uint32>(KeyIndex);
		++Position;
		++KeyIndex;
		if (Position >= StateSize) { State[0] = State[StateSize - 1]; Position = 1; }
		if (KeyIndex >= Key.Num()) { KeyIndex = 0; }
	}
	for (int32 Count = StateSize - 1; Count; --Count)
	{
		State[Position] = (State[Position] ^ ((State[Position - 1] ^ (State[Position - 1] >> 30)) * 1566083941u)) -
			static_cast<uint32>(Position);
		++Position;
		if (Position >= StateSize) { State[0] = State[StateSize - 1]; Position = 1; }
	}
	State[0] = 0x80000000u;
}

uint32 FPythonRandom::NextWord()
{
	static constexpr uint32 Magic[2] = {0x0u, 0x9908b0dfu};
	constexpr int32 Shift = 397;
	if (Index >= StateSize)
	{
		int32 Position = 0;
		for (; Position < StateSize - Shift; ++Position)
		{
			const uint32 Word = (State[Position] & 0x80000000u) | (State[Position + 1] & 0x7fffffffu);
			State[Position] = State[Position + Shift] ^ (Word >> 1) ^ Magic[Word & 1u];
		}
		for (; Position < StateSize - 1; ++Position)
		{
			const uint32 Word = (State[Position] & 0x80000000u) | (State[Position + 1] & 0x7fffffffu);
			State[Position] = State[Position + (Shift - StateSize)] ^ (Word >> 1) ^ Magic[Word & 1u];
		}
		const uint32 Word = (State[StateSize - 1] & 0x80000000u) | (State[0] & 0x7fffffffu);
		State[StateSize - 1] = State[Shift - 1] ^ (Word >> 1) ^ Magic[Word & 1u];
		Index = 0;
	}
	uint32 Result = State[Index++];
	Result ^= Result >> 11;
	Result ^= (Result << 7) & 0x9d2c5680u;
	Result ^= (Result << 15) & 0xefc60000u;
	Result ^= Result >> 18;
	return Result;
}

double FPythonRandom::Random()
{
	const uint32 High = NextWord() >> 5;
	const uint32 Low = NextWord() >> 6;
	return (High * 67108864.0 + Low) * (1.0 / 9007199254740992.0);
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
