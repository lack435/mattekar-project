#include <windows.h>
#include <cassert>
#include <cstdint>
#include <vector>

// Run the real guard against a fake client image. No injection or real timer:
// startup and frame checks must protect entry even without a worker thread.
static HMODULE TestClientModule = nullptr;

static HMODULE WINAPI TestGetModuleHandleA(LPCSTR)
{
	return TestClientModule;
}

static HANDLE WINAPI TestCreateThread(
	LPSECURITY_ATTRIBUTES, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, LPDWORD)
{
	return nullptr;
}

#define GetModuleHandleA TestGetModuleHandleA
#define CreateThread TestCreateThread
#include "../src/idle_guard.cpp"
#undef CreateThread
#undef GetModuleHandleA

int main()
{
	std::vector<uint64_t> ClientImage((0x437ff4 + sizeof(void*) + 7) / 8, 0);
	alignas(8) unsigned char InputManager[32]{};
	TestClientModule = reinterpret_cast<HMODULE>(ClientImage.data());
	const uintptr_t Base = reinterpret_cast<uintptr_t>(ClientImage.data());
	void*& Manager = *reinterpret_cast<void**>(Base + 0x437ff4);
	double& Now = *reinterpret_cast<double*>(Base + 0x4379a8);
	double& LastInput = *reinterpret_cast<double*>(InputManager + 0x10);
	Manager = InputManager;
	Now = 304907780.0;

	// Regression: Start used to return with zero until the first five-second tick.
	AcBridge_StartIdleGuard();
	assert(LastInput == Now);

	// A manager unavailable at a frame boundary is harmless; when one appears,
	// its zero timestamp is corrected by the next frame, without waiting on a timer.
	Manager = nullptr;
	LastInput = 0.0;
	AcBridge_IdleGuardTick();
	assert(LastInput == 0.0);
	Manager = InputManager;
	AcBridge_IdleGuardTick();
	assert(LastInput == Now);

	// Ordinary idle animations and recent real input retain their own timestamp.
	LastInput = Now - 40.0;
	AcBridge_IdleGuardTick();
	assert(LastInput == Now - 40.0);
	LastInput = Now - 1099.0;
	AcBridge_IdleGuardTick();
	assert(LastInput == Now - 1099.0);
	LastInput = Now - 1100.0;
	AcBridge_IdleGuardTick();
	assert(LastInput == Now);

	AcBridge_StopIdleGuard();
	LastInput = 0.0;
	AcBridge_IdleGuardTick();
	assert(LastInput == 0.0);
	return 0;
}
