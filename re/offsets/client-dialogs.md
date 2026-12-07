# Client dialogs (DialogFactory)

Issue #3326, protocol v149. The client raises its own yes/no questions through `DialogFactory`;
Mattekar's client window is hidden, so the bridge publishes the callback ones in the dialog ring
(`bridge/src/client_dialog.cpp`, `server_dialog.cpp`) and answers them through the dialog's own
buttons. Everything below was checked live on 2026-10-20 (`re/tools/frida/client_dialog_probe.js`,
then the bridge) unless marked otherwise; the shapes come from static analysis of the retail
client (`DialogFactory`, `ConfirmationDialog`).

## Making one

- `DialogFactory::MakeCallbackDialogInCurrentUI` `0x478830`: static cdecl
  `(PropertyCollection const&, void (*callback)(PropertyCollection const&))`, plain `ret`, returns
  the dialog's context (the counter at `0x83E718`). Prologue `51 A1 2C E7 83 00 8B 4C 24 08`. It
  calls `MakeDialog` (`0x478290`) and keeps the callback in a table keyed by the context.
- Properties the callers set: 0x8E = 1 (a `ConfirmationDialog`, yes/no), 0xC5 = the text (a
  `StringInfo`), sometimes 0xC3 (queue type; default 2, 1 = unqueued), 0x8D (pre-empt) and caller
  payloads (0x1000003D-3F).
- Callers (static analysis; `@die` checked live): `@die` (`DoDie`), `@house abandon` (two questions),
  the PK and NPK altars, a volatile rare, a mana stone drain and the salvage warning (outside
  Mattekar's target mode, which hooks those itself), removing a spell from the spellbook, chess
  resign (type 1), skill training from retail's skill UI, closing a vendor with items staged.
  Mattekar's chess, vendor and training flows call the game directly and never raise theirs.

## Finding the one shown

- `DialogFactory`'s current dialog per type is a hash at `0x819E28`: buckets `+0x64`, count `+0x6C`;
  a node is key (the type) `+0`, next `+4`, `DialogInfo` `+8` whose `Dialog*` is at `+0x78`. The
  queued ones wait in another table and have no element yet.
- A `ConfirmationDialog` has vtable `0x79EE28`; `Dialog::m_nContext` `+0x5F8`, `m_cData`
  (`PropertyCollection`) `+0x5FC` (`sizeof(UIElement_Field)` = 0x5F8).
- Live: after `@die`, the type-2 node held `0x1B282800`, vtable `0x79EE28`, context 5 (the counter).

## Its text

- `PropertyCollection`: buckets `+0x68`, count `+0x70`; a node is key `+0`, next `+4`,
  `BaseProperty {desc +8, value +0xC}`.
- Text = the 0xC5 value's vslot `+0xC0` (thiscall `(value, StringInfo*)` -> bool) into a
  `StringInfo` (144 bytes; ctor `0x42DC80`, dtor `0x42E590`), then `StringInfo::GetString`
  `0x42E980` (thiscall `(this, PStringBase<ushort>*, bool)`, `ret 8`), released with
  `PStringBase<ushort>`'s dtor `0x4011B0`. Live: "Do you really want to kill your character? You may
  drop items and accrue a vitae penalty." The bridge calls these through an ESP save/restore.

## Answering it

- `ConfirmationDialog::ListenToElementMessage` `0x476A30`, thiscall `(this, UIElementMessageInfo*)`:
  `idMessage` (+8) 1 on `idElement` (+0) 0x17 (Yes) or 0x19 (No) writes property 0x92 (the answer)
  into the dialog's data and calls `DialogFactory::CloseDialog(context)` (`0x478560`), which runs the
  callback with that data, tears the element down and opens the next queued dialog. Returns 2
  (`lrStopProcessing`).
- Live: No on `@die` closed it (the type-2 node then empty) with no other effect; through the bridge
  and UE, Yes ran ACE's suicide ("Ack! You killed yourself!").
- `CloseDialog(context)` alone dismisses without an answer (no 0x92; every callback returns early).
- Call it on the game thread: the bridge does it from the object walk's tick. A Frida probe in
  sim-only gets no EndScene; `CInputManager::UseTime` (`0x431D60`, once per main-loop iteration, not
  hooked by the bridge) serves as its pump, and a Frida hook called from inside another hook is
  suppressed (so the probe cannot watch the dialog it raises from its pump).
- `Dialog::ListenToGlobalMessage` (`0x476F50`) did not fire for these dialogs (no timeout set).

## Not covered here

Dialogs made without a callback (`MakeDialogInCurrentUI`, `MakeDialog` direct, gmGamePlayUI's
confirmations) are answered by their owner UI's `RecvNotice_CloseDialog`. Mattekar covers those it
can reach: fellowship and allegiance through the social capture, housing's in its own window, the
pre-world's natively, and the server's questions of types 2, 3 and 6 (`server-dialogs.md`, #3327).

## The logout confirmation (#3328, not a gap)

`gmGamePlayUI::MakeLogoutConfirmationDialog` (`0x4EC330`) is retail's own "are you sure" before it
leaves the world, not a message from the server. Checked live on 2026-10-20 (disassembly and the
client's string table, `re/tools/frida/logout_dialog_probe.js`):

- It is a yes/no: 0x8E = 1, and 0xC3 = 1 (unqueued, beside any other dialog); the context goes to
  `m_logoutContext` (+0xB4), and `m_bLogoutConfirmed` (+0xC7) is cleared until the answer.
- `RecvNotice_EndCharacterSession(nonzero)` (`0x4ECB30`) asks string `0x0EB1C41D`, "This will exit your
  character from the game world.

Are you sure?". Its only sender is retail's indicator bar
  (`gmIndicatorsUI`, the logout button, through `CM_UI::SendNotice_EndCharacterSession` `0x479F40`).
- `RecvNotice_Logoff` (`0x4ECBA0`) asks string `0x09CF778D`, "This will exit your character from the
  game world and close the application.

Are you sure?" (quit-on-logout).
- Mattekar leaves the world through its own System Menu, which calls `CPlayerSystem::LogOffCharacter`
  (`0x5642C0`) directly, as retail's `EndSession` does once the question is answered: live, that
  logged the character off ("Logging off...", already mirrored as system text) without ever building
  this dialog. Neither retail surface that asks it (the indicator bar, the quit path) is reachable in
  Mattekar, so it needs no mirror.
