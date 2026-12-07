#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcNativePresentationAudit.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/OutputDevice.h"

static void DescribeNativePresentation(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	const UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	const TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> Audit = Reader ? Reader->GetNativePresentationAudit() : nullptr;
	if (!Audit)
	{
		Output.Log(TEXT("Native presentation accounting unavailable (no native session)."));
		return;
	}
	if (Arguments.Contains(TEXT("reset")))
	{
		Audit->Reset();
	}
	Output.Logf(TEXT("Native presentation:\n%s"), *Audit->Snapshot(FPlatformTime::Seconds()).Describe());
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice NativePresentationReportCommand(
	TEXT("ac.Native.PresentationReport"), TEXT("Report bounded native presentation requests and actual starts; reset starts a new window."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&DescribeNativePresentation));
