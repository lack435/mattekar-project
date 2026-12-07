#pragma once

#include <stdint.h>

// ADR 0017 P4a: the server-notice UI hook owns the committed-open IID and
// classifies the terminal reason. ClientUISystem fields are approach intent.
bool AcBridge_InstallExternalContainerHooks();
void AcBridge_ShutdownExternalContainerHooks();
uint32_t AcBridge_ReadExternalContainerOpenIid();
bool AcBridge_CloseExternalContainer(uint32_t iid);
void AcBridge_BeginExternalContainerSession(uint32_t iid, uint32_t sessionGeneration);
void AcBridge_ClearExternalContainerSessionState();
uint32_t AcBridge_ConsumeExternalContainerCloseReason(
    uint32_t iid, uint32_t sessionGeneration);
