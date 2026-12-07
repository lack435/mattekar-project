# Server dialogs (popups and yes/no questions)

Protocol v138 (#2902) publishes the server's OK popups and yes/no questions for UE and answers the
questions through the client's own response call. Retail still opens its own dialog in the hidden
window; the bridge detours only copy what it was handed (`bridge/src/server_dialog.cpp`).

Addresses are the 2015 client (no ASLR), disassembled on disk from `acclient.exe`; the entry
bytes are checked before each hook is installed.

| What | VA | RVA | Shape |
|---|---|---|---|
| `ClientCommunicationSystem::Handle_Communication__PopUpString` | 0x580B90 | 0x180B90 | thiscall(this, `AC1Legacy::PStringBase<char>*`), `ret 4`; entry `81 EC 14 01 00 00 56 57 8D 8C 24 8C 00 00 00` |
| `CM_Communication_DispatchUI_PopUpString` (caller) | 0x6A5E00 | 0x2A5E00 | unpacks the one string of game event 0x0004 |
| `CM_Character::SendNotice_YesNo_ConfirmationRequest` | 0x6A37F0 | 0x2A37F0 | cdecl(`PStringBase<char>*` text, uint context), plain `ret`; entry `E8 1B 70 DD FF 8B 10 68 7A D2 4D 00` (notice id 0x4DD27A) |
| `CM_Character::SendNotice_AlterSkill_ConfirmationRequest` (type 2) | 0x6A3380 | 0x2A3380 | same shape; entry `E8 8B 74 DD FF 8B 10 68 09 D2 4D 00` (0x4DD209) |
| `CM_Character::SendNotice_AlterAttribute_ConfirmationRequest` (type 3) | 0x6A3320 | 0x2A3320 | same shape; entry `E8 EB 74 DD FF 8B 10 68 0A D2 4D 00` (0x4DD20A) |
| `CM_Character::SendNotice_Augmentation_ConfirmationRequest` (type 6) | 0x6A33E0 | 0x2A33E0 | same shape; entry `E8 2B 74 DD FF 8B 10 68 0B D2 4D 00` (0x4DD20B) |
| `CM_Character::DispatchUI_ConfirmationRequest` (caller) | 0x6A3BB0 | 0x2A3BB0 | fans 0x0274 out by type: 2 AlterSkill, 3 AlterAttribute, 5 CraftInteraction (the inventory capture's), 6 Augmentation, 7 YesNo (1 and 4, allegiance and fellowship, are the social capture's) |
| `CM_Character::Event_ConfirmationResponse` | 0x6A2030 | 0x2A2030 | cdecl(type, context, response) -> bool; the craft and fellowship answers use it too |
| `CM_Character::SendNotice_AbortConfirmationRequest` | 0x6A3280 | 0x2A3280 | cdecl(type, context); ConfirmationDone (0x0276). Hooked once, by `social_capture.cpp`, which forwards to the server dialogs |

`gmGamePlayUI::RecvNotice_YesNo_ConfirmationRequest` (0x4EC9A0) stores type 7 and the context and
opens `MakeGameplayConfirmationDialog` (0x4EC520) with the server's text; the AlterSkill (0x4EC700),
AlterAttribute (0x4EC7E0) and Augmentation (0x4EC8C0) handlers store types 2, 3 and 6 and add
" Continue?" after it. `MakeGameplayConfirmationDialog` makes nothing while its one dialog is open
(`m_gameplayConfirmationContext`), though the handler has already stored the newer type and context,
so retail answers the open dialog under the newer question's ids. The bridge publishes from the
senders, before that, and answers each question by its own type and context: a newer question closes
only an older one of its own type in the ring (#3327).

Live (#3327, 2026-10-20): a Life Magic Gem of Forgetfulness (wcid 22332) asked type 2, "This action
will lower your Life Magic skill from specialized to trained and refund the skill credits and
experience invested in this skill. Continue?"; UE's No left the skill specialized.

The PString's one word points at the ref buffer: length including the NUL at +0x08, text at +0x14.

ACE sends the yes/no from an NPC's InqYesNo emote (a barber's "no refund" offer after a Trade Note)
and expires it after 30 s with ConfirmationDone. Popups come from Popup emotes: a new character's
welcome, the Training Academy's hints, a Pathwarden token's turn-in.
