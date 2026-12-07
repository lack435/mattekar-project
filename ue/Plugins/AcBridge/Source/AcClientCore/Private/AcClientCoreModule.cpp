#include "Modules/ModuleManager.h"

// The core's sources (Public/AcCore, Private/AcCore) include no engine header; this file is the only
// Unreal-facing piece of the module (ADR 0059 section 2).
IMPLEMENT_MODULE(FDefaultModuleImpl, AcClientCore)
