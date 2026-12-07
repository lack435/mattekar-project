#include "AcUpscalerDebugViewGuard.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "IUpscalerModularFeature.h"
#include "Misc/AutomationTest.h"
#include "SceneViewExtensionContext.h"
#include "ShowFlags.h"

// The console form the crash report used (ShowFlag.VisualizeBuffer 1) reaches a frame's flags
// only through EngineShowFlagOverride, which the guard applies itself because DLSS asks before
// the viewport does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcUpscalerDebugViewGuardShowFlagTest,
	"Mattekar.Upscaler.DebugViewGuard.ShowFlags",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUpscalerDebugViewGuardShowFlagTest::RunTest(const FString&)
{
	const FEngineShowFlags GameFlags(ESFIM_Game);
	TestFalse(TEXT("an ordinary frame keeps the temporal upscaler"),
		AcUpscalerDebugViewGuard::RequiresSpatialUpscale(GameFlags));

	FEngineShowFlags SubsurfaceFlags(ESFIM_Game);
	SubsurfaceFlags.SetVisualizeSSS(true);
	TestTrue(TEXT("subsurface visualization"), AcUpscalerDebugViewGuard::RequiresSpatialUpscale(SubsurfaceFlags));

	for (const TCHAR* Name : {TEXT("ShowFlag.VisualizeBuffer"), TEXT("ShowFlag.VisualizeSSS")})
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		if (!TestNotNull(Name, Variable))
		{
			continue;
		}
		// ShowFlag.X writes the engine's force-on/force-off masks, which EngineShowFlagOverride
		// applies to every flag. Set and restore at the variable's own priority (at least
		// SetByCode), so the test leaves no console-priority claim behind.
		const int32 Previous = Variable->GetInt();
		FEngineShowFlags Before = GameFlags;
		EngineShowFlagOverride(ESFIM_Game, VMI_Lit, Before, false);
		const EConsoleVariableFlags Priority = static_cast<EConsoleVariableFlags>(
			FMath::Max<uint32>(Variable->GetFlags() & ECVF_SetByMask, ECVF_SetByCode));
		Variable->Set(1, Priority);
		FEngineShowFlags Overridden = GameFlags;
		EngineShowFlagOverride(ESFIM_Game, VMI_Lit, Overridden, false);
		TestTrue(FString::Printf(TEXT("%s 1 needs spatial upscale"), Name),
			AcUpscalerDebugViewGuard::RequiresSpatialUpscale(Overridden));
		Variable->Set(Previous, Priority);
		FEngineShowFlags Restored = GameFlags;
		EngineShowFlagOverride(ESFIM_Game, VMI_Lit, Restored, false);
		TestEqual(FString::Printf(TEXT("%s restored"), Name), AcUpscalerDebugViewGuard::RequiresSpatialUpscale(Restored),
			AcUpscalerDebugViewGuard::RequiresSpatialUpscale(Before));
	}
	return true;
}

// An upscaler that registers after the guard (DLSS loads after AcBridge) still gets its functor,
// the functor gives no opinion where it cannot see a viewport, and an upscaler that goes away is
// forgotten (Shutdown would otherwise reach through a dangling pointer).
class FAcFakeUpscalerFeature final : public UE::VirtualProduction::IUpscalerModularFeature
{
public:
	const FName& GetName() const override
	{
		static const FName Name(TEXT("AcFakeUpscaler"));
		return Name;
	}
	const FText& GetDisplayName() const override
	{
		return FText::GetEmpty();
	}
	const FText& GetTooltipText() const override
	{
		return FText::GetEmpty();
	}
	bool IsFeatureEnabled() const override
	{
		return true;
	}
	bool AddSceneViewExtensionIsActiveFunctor(const FSceneViewExtensionIsActiveFunctor& IsActiveFunction) override
	{
		Functors.Add(IsActiveFunction);
		return true;
	}
	bool RemoveSceneViewExtensionIsActiveFunctor(const FGuid& FunctorGuid) override
	{
		return Functors.RemoveAll([&FunctorGuid](const FSceneViewExtensionIsActiveFunctor& Functor)
			{
				return Functor.GetGuid() == FunctorGuid;
			}) > 0;
	}
	void SetupSceneView(const FInstancedPropertyBag&, FSceneView&) override
	{
	}
	bool PostConfigureViewFamily(const FInstancedPropertyBag&, const UE::VirtualProduction::FUpscalerModularFeatureParameters&,
		FSceneViewFamilyContext&) override
	{
		return false;
	}

	TArray<FSceneViewExtensionIsActiveFunctor> Functors;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcUpscalerDebugViewGuardRegistrationTest,
	"Mattekar.Upscaler.DebugViewGuard.Registration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUpscalerDebugViewGuardRegistrationTest::RunTest(const FString&)
{
	using FUpscalerFeature = UE::VirtualProduction::IUpscalerModularFeature;
	FAcFakeUpscalerFeature Fake;
	IModularFeatures::Get().RegisterModularFeature(FUpscalerFeature::ModularFeatureName, &Fake);
	if (TestEqual(TEXT("a late upscaler gets the guard's functor"), Fake.Functors.Num(), 1))
	{
		const TOptional<bool> Answer = Fake.Functors[0](nullptr, FSceneViewExtensionContext());
		TestFalse(TEXT("no viewport, no opinion"), Answer.IsSet());
	}
	IModularFeatures::Get().UnregisterModularFeature(FUpscalerFeature::ModularFeatureName, &Fake);

	// Restarting the guard removes its functor only from upscalers still registered.
	AcUpscalerDebugViewGuard::Shutdown();
	AcUpscalerDebugViewGuard::Startup();
	TestEqual(TEXT("an unregistered upscaler is not reached again"), Fake.Functors.Num(), 1);
	return true;
}

#endif
