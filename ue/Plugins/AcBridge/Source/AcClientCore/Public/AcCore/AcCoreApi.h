#pragma once

// Keep the modular Win64 UBT export independent of Unreal platform headers.
#if defined(AC_CORE_BUILD_DLL)
#define AC_CORE_API __declspec(dllexport)
#elif defined(AC_CORE_SHARED)
#define AC_CORE_API __declspec(dllimport)
#else
#define AC_CORE_API
#endif
