#include "AcBridgeInstance.h"

#include "CoreGlobals.h"
#include "HAL/PlatformMisc.h"
#include "Logging/LogMacros.h"
#include "Misc/ConfigCacheIni.h"

#include "ac_bridge_protocol.h" // the IPC contract (shared/include)

DEFINE_LOG_CATEGORY_STATIC(LogAcBridgeInstance, Log, All);

#if WITH_EDITOR
// A developer checkout's own instance, so two full checkouts on one machine each drive their own
// client (#4718). The same key stack/checkout_settings.py reads; tools/checkout_instance.py writes it
// into the checkout's ue/Saved editor settings.
static const TCHAR* const CheckoutSection = TEXT("Mattekar.DevCheckout");
static const TCHAR* const BridgeInstanceKey = TEXT("BridgeInstance");

static uint32 CheckoutBridgeInstance()
{
	int32 Configured = 0;
	if (!GConfig || !GConfig->GetInt(CheckoutSection, BridgeInstanceKey, Configured, GEditorPerProjectIni))
	{
		return 0u;
	}
	if (Configured < 0 || Configured >= static_cast<int32>(AC_BRIDGE_MAX_INSTANCES))
	{
		UE_LOG(LogAcBridgeInstance, Error, TEXT("[%s] %s=%d is not a bridge instance; using instance 0"),
			CheckoutSection, BridgeInstanceKey, Configured);
		return 0u;
	}
	return static_cast<uint32>(Configured);
}
#endif

uint32 AcBridgeInstance::Get()
{
	static const uint32 Instance = []()
	{
		const FString Text = FPlatformMisc::GetEnvironmentVariable(UTF8_TO_TCHAR(AC_BRIDGE_INSTANCE_ENV));
		if (Text.IsEmpty())
		{
#if WITH_EDITOR
			const uint32 Configured = CheckoutBridgeInstance();
			if (Configured != 0u)
			{
				UE_LOG(LogAcBridgeInstance, Log, TEXT("bridge instance %u (this checkout's %s)"), Configured,
					BridgeInstanceKey);
			}
			return Configured;
#else
			return 0u;
#endif
		}
		unsigned Parsed = 0u;
		if (!AcBridge_ParseInstance(TCHAR_TO_ANSI(*Text), &Parsed))
		{
			// The host always writes a valid one; anything else would leave the world empty with
			// no other clue, so say which names this game reads instead.
			UE_LOG(LogAcBridgeInstance, Error, TEXT("%hs='%s' is not a bridge instance; using instance 0"),
				AC_BRIDGE_INSTANCE_ENV, *Text);
			return 0u;
		}
		UE_LOG(LogAcBridgeInstance, Log, TEXT("bridge instance %u"), Parsed);
		return static_cast<uint32>(Parsed);
	}();
	return Instance;
}

FString AcBridgeInstance::Name(const char* Base)
{
	char Buffer[64] = {};
	if (!AcBridge_InstanceName(Buffer, sizeof(Buffer), Base, Get()))
	{
		return FString();
	}
	return FString(ANSI_TO_TCHAR(Buffer));
}
