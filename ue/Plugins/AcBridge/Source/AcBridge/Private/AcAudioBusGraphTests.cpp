#include "AcAudioDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundSubmix.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioMasterVolumeBusGraphTest,
	"Mattekar.Audio.BusGraph.MasterVolumeParentsEveryBus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #2811: the committed graph puts every bus class, Music and OriginalView included, under the
// Mattekar Effects class (the player's Master Volume), while Music and OriginalView keep their own
// submix roots so the Original View crossfade stays independent of the Effects submix.
bool FAcAudioMasterVolumeBusGraphTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TStrongObjectPtr<UAcAudioDomain> Domain(NewObject<UAcAudioDomain>());
	Domain->LoadBusGraphForTesting();
	if (!TestTrue(TEXT("committed bus graph passes the load-time coherence gate"), Domain->HasBusGraph()))
	{
		return false;
	}
	const USoundClass* const MasterClass = LoadObject<USoundClass>(
		nullptr, TEXT("/Game/Mattekar/Audio/SC_AcMattekarEffects.SC_AcMattekarEffects"));
	if (!TestNotNull(TEXT("master sound class"), MasterClass))
	{
		return false;
	}
	static const TCHAR* const Buses[] = {
		TEXT("World"), TEXT("Ambience"), TEXT("Weather"), TEXT("Interface"), TEXT("Music"), TEXT("OriginalView")};
	for (const TCHAR* Bus : Buses)
	{
		USoundClass* const BusClass = Domain->GetBusClass(FName(Bus));
		TestTrue(FString::Printf(TEXT("%s class is under Master Volume"), Bus),
			BusClass != nullptr && BusClass->ParentClass == MasterClass &&
			MasterClass->ChildClasses.Contains(BusClass));
	}
	static const TCHAR* const SubmixRoots[] = {TEXT("Music"), TEXT("OriginalView")};
	for (const TCHAR* Root : SubmixRoots)
	{
		const USoundSubmix* const Submix = Domain->GetBusSubmix(FName(Root));
		TestTrue(FString::Printf(TEXT("%s submix stays its own root"), Root),
			Submix != nullptr && Submix->ParentSubmix == nullptr);
	}
	return true;
}

#endif
