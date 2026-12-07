#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicSampleBank.h"

class FAutomationTestBase;

// The shipped bank for a test that renders with it. A bank behind its manifest is the local
// environment, not a coverage regression (#2781): this warns with the fetch command and returns
// null without an error, and the caller skips with `return !HasAnyErrors();`. The one hard
// failure for it is Mattekar.Audio.Music.Samples.ShippedBankIsFetched. A malformed bank is an error.
TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> LoadAcMusicTestBank(FAutomationTestBase& Test);
#endif
