#pragma once

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include <filesystem>

class FAcNativeSessionWorker;

// Write and open the generated movement DATs and seed one grounded player.
bool AcOpenNativeMovementTestFixture(FAcNativeSessionWorker& Worker, const std::filesystem::path& Folder);

#endif
