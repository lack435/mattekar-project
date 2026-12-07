#include "../../../../../shared/include/ac_physics_shadow_samples.h"

#include <cassert>
#include <vector>

int main()
{
	using namespace AcPhysicsShadowSamples;
	std::vector<uint8_t> Dispatched;
	FInboundDispatch Dispatch([&](double, const uint8_t* Data, size_t Size)
	{
		assert(Size == 1);
		Dispatched.push_back(*Data);
	});
	const double Tick = 5.0;
	const uint8_t OlderMove = 1;
	uint8_t CurrentMove = 2;
	const uint8_t CurrentPosition = 3;
	const uint8_t OtherQueue = 4;

	Dispatch.BeforeTiming(AC_PHYSICS_SHADOW_WORLD_TICK_RECORD, Tick, {});
	Dispatch.Push(10, Tick - 0.01, &OlderMove, sizeof(OlderMove));
	Dispatch.Push(10, Tick, &CurrentMove, sizeof(CurrentMove));
	Dispatch.Push(9, Tick, &OtherQueue, sizeof(OtherQueue));
	Dispatch.BeforeTiming(AC_PHYSICS_SHADOW_ACTIVATION_RECORD, Tick, {});
	Dispatch.BeforeTiming(AC_PHYSICS_SHADOW_OBJECT_TICK_RECORD, Tick, {});
	Dispatch.Push(10, Tick, &CurrentPosition, sizeof(CurrentPosition));
	assert((Dispatched == std::vector<uint8_t>{1, 4}));
	CurrentMove = 0;
	Dispatch.FinishPhysics();
	assert((Dispatched == std::vector<uint8_t>{1, 4, 2, 3}));

	Dispatch.BeforeTiming(AC_PHYSICS_SHADOW_WORLD_TICK_RECORD, Tick + 0.04, {});
	Dispatch.Push(10, Tick + 0.04, &CurrentPosition, sizeof(CurrentPosition));
	FTiming Entry{};
	Entry.bEnteredWorld = true;
	Dispatch.BeforeTiming(AC_PHYSICS_SHADOW_ACTIVATION_RECORD, Tick + 0.04, Entry);
	Dispatch.Push(10, Tick + 0.04, &OlderMove, sizeof(OlderMove));
	assert((Dispatched == std::vector<uint8_t>{1, 4, 2, 3, 3, 1}));
}
