#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

class FConfigFile;
class UWorld;

/**
 * ADR 0060: the modern behaviour switches. Each retail quirk with a modern fix gets one check box on Settings >
 * Gameplay > Modern Behaviour; ticked (the default) modernizes it. Original View always behaves as the original,
 * whatever the box says. The switches act only on the native backend. Most change only presentation; one may change
 * the client simulation, the local player's own movement included, when that makes the game feel better to play, as
 * long as the server stays authoritative, it causes no new server corrections and gives no advantage beyond feel,
 * and its description says plainly what it changes (Firm Melee Stops).
 * Agents set one live through the editor's ControlSettings: action `modern`, setting the id, category on | off
 * (applies) or status.
 */

/** What a switch resolves to in the current view. */
enum class EMattekarModernMode : uint8
{
	Faithful,
	Modern
};

/** One registered behaviour. */
struct FMattekarModernBehaviour
{
	/** Stable id, `gameplay.modern.<snake_case>`; never reused for another behaviour. */
	FName Id;
	/** The ini key's PascalCase part: the key is `Modern.<Key>`. */
	const TCHAR* Key = nullptr;
	FText Label;
	FText Description;
};

/**
 * Each switch's stored state, true when ticked. Persisted by name (MattekarUser.ini `Modern.<Key>=True|False`); a
 * behaviour missing from the map is ticked.
 */
using FMattekarModernSettings = TMap<FName, bool>;

namespace MattekarModernBehaviours
{
	/** Every registered behaviour, in page order. A behaviour is registered once its modern mode works. */
	ACBRIDGE_API TConstArrayView<FMattekarModernBehaviour> Registered();
	ACBRIDGE_API const FMattekarModernBehaviour* Find(FName Id);

	/** Original View is always Faithful (ADR 0027 section 7); elsewhere a ticked box is Modern. */
	ACBRIDGE_API EMattekarModernMode Resolve(bool bTicked, bool bOriginalView);
	/** Whether a behaviour's box is ticked in a switch set, a missing one counting as ticked. */
	ACBRIDGE_API bool IsTicked(const FMattekarModernSettings& Settings, FName Id);

	/**
	 * The live mode of a registered behaviour: the committed box resolved for the world's view. Cheap enough to call
	 * every frame; a consumer should, since a view change does not broadcast. Unregistered: Faithful.
	 */
	ACBRIDGE_API EMattekarModernMode GetMode(FName Id, const UWorld* World);
	inline bool IsModern(FName Id, const UWorld* World) { return GetMode(Id, World) == EMattekarModernMode::Modern; }

	/** Broadcast after an Apply that changed a switch has saved; never for a preview or a failed save. */
	ACBRIDGE_API FSimpleMulticastDelegate& OnSettingsChanged();
	/** Whether two switch sets agree on every registered behaviour, a missing one counting as ticked. */
	ACBRIDGE_API bool SettingsEqual(const FMattekarModernSettings& Left, const FMattekarModernSettings& Right);

	ACBRIDGE_API FString ConfigKey(const FMattekarModernBehaviour& Behaviour);

	/**
	 * Read each behaviour's box from the settings section. A missing key reads ticked. The three-way values the
	 * switches once stored migrate once (Auto and Modern tick, Faithful clears) and an unknown value reads ticked;
	 * either sets bOutRepaired so the owner publishes the new value. Keys of unregistered behaviours are ignored.
	 */
	ACBRIDGE_API FMattekarModernSettings ReadFromConfig(const FConfigFile& Config, const TCHAR* Section,
		TConstArrayView<FMattekarModernBehaviour> Behaviours, bool& bOutRepaired);
	/** Write each behaviour's box (ticked when absent) into the settings section; other keys are untouched. */
	ACBRIDGE_API void WriteToConfig(FConfigFile& Config, const TCHAR* Section, TConstArrayView<FMattekarModernBehaviour> Behaviours,
		const FMattekarModernSettings& Settings);

#if WITH_DEV_AUTOMATION_TESTS
	/** Replaces the registry for a test's scope, so tests need no placeholder in the shipped list. */
	class ACBRIDGE_API FScopedRegistryForTest
	{
	public:
		explicit FScopedRegistryForTest(TArray<FMattekarModernBehaviour> Behaviours);
		~FScopedRegistryForTest();
		FScopedRegistryForTest(const FScopedRegistryForTest&) = delete;
		FScopedRegistryForTest& operator=(const FScopedRegistryForTest&) = delete;

	private:
		TArray<FMattekarModernBehaviour> Behaviours;
		const TArray<FMattekarModernBehaviour>* Previous = nullptr;
	};
#endif
}
