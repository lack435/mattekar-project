# Several clients on one machine (#4238)

Four things in retail `acclient.exe` (2015 build, no ASLR, image base 0x400000) stop a second
client. All read statically with `dumpbin /disasm` and `/imports` on 2026-11-15; the IAT slots
were resolved from the import table. MattekarHost patches them all while the client is suspended
(`bridge/src/multi_client_policy.h`, `bridge/tools/multi_client_patch.h`).

## Client::IsAlreadyRunning (0x4122A0)

Called through vtable +0x80 at the top of `Client_Init`; a true return ends the client.

```
004122A0  56                 push  esi
004122A1  68 30 58 79 00     push  795830h            ; "Empyrean Client"
004122A6  6A 01              push  1                  ; lMaximumCount
004122A8  6A 00              push  0                  ; lInitialCount
004122AA  6A 00              push  0                  ; lpSemaphoreAttributes
004122AC  8B F1              mov   esi, ecx
004122AE  FF 15 44 31 79 00  call  [793144h]          ; KERNEL32!CreateSemaphoreA
004122B4  89 86 30 01 00 00  mov   [esi+130h], eax    ; Client::m_running_check
004122BA  FF 15 B4 30 79 00  call  [7930B4h]          ; KERNEL32!GetLastError
004122C0  3D B7 00 00 00     cmp   eax, 0B7h          ; ERROR_ALREADY_EXISTS
004122C5  75 3A              jne   00412301           ; patched to EB (jmp)
004122C7  ...                                         ; PlatformString_DisplayString(0xCC):
                                                      ; "There is a client already running..."
004122FD  B0 01              mov   al, 1
004122FF  5E                 pop   esi
00412300  C3                 ret
00412301  32 C0              xor   al, al             ; not running
00412303  5E                 pop   esi
00412304  C3                 ret
```

The patch makes the JNE a JMP, so the function always returns false. The semaphore is still
created and held, so a client started later without the patch (the dev stack's
`ac_login.py`) still refuses to start beside it.

## Client_Connect (0x413180): the unique-port flag

`[Net] ComputeUniquePort` is registered in `Client_InitPreferences` against
`Client::m_bPreferenceComputeUniquePort` (Client+0x110) and read once, when connecting, into
the net layer's bind description:

```
004131EB  FF 15 FC 31 79 00     call  [7931FCh]                    ; KERNEL32!InterlockedIncrement
004131F1  0F B6 96 10 01 00 00  movzx edx, byte ptr [esi+110h]     ; patched to BA 01 00 00 00 90 90
004131F8  8B 86 0C 01 00 00     mov   eax, [esi+10Ch]              ; m_strPreferenceBindInterface
004131FE  50                    push  eax
...
00413207  89 54 24 48           mov   [esp+48h], edx               ; bind description: unique port
```

ThwargLauncher asks multiboxers to set the preference in `UserPreferences.ini`; Mattekar never
edits that file (ADR 0006), so the read becomes `mov edx, 1` and every hosted client computes
a unique local port. The preference itself is untouched and saved back as the player wrote it.

## DiskDev::Open_File (0x677D80): DAT access

Every DAT opens with `FILE_SHARE_READ`, and with `GENERIC_READ | GENERIC_WRITE` unless the open
flags carry 4 (read-only). `-rodat on` does not set 4 for `client_portal.dat`,
`client_cell_1.dat` or `client_local_English.dat`: with one client running, a probe opening them
`GENERIC_READ` + `FILE_SHARE_READ` failed with ERROR_SHARING_VIOLATION (Restart Manager named
that client as the holder), and a second client showed "Can't open the data files. Check that
they exist and that you have permission to write to them." (2026-11-15).

```
00677E0D  F6 C3 04              test  bl, 4                     ; open flags
00677E10  B8 00 00 00 C0        mov   eax, 0C0000000h           ; GENERIC_READ | GENERIC_WRITE
00677E15  74 05                 je    00677E1C                  ; patched to 74 00
00677E17  B8 00 00 00 80        mov   eax, 80000000h            ; GENERIC_READ
00677E1C  33 C9                 xor   ecx, ecx
00677E1E  85 C0                 test  eax, eax
00677E20  79 05                 jns   00677E27
00677E22  B9 01 00 00 00        mov   ecx, 1                    ; FILE_SHARE_READ (both accesses)
00677E27  ...                   push 0 / push 0 / push disposition / push 0 / push ecx / push eax / push path
00677E35  FF 15 74 73 83 00     call  [837374h]                 ; CreateFileW
```

With the JE's displacement 0 every DAT opens read-only and several clients share them. A client
with read-only DATs reaches the world normally. MattekarHost applies it unless
`allow_writable_dats=1`; the dev launch (`ac_login.py`) applies it too, so a dev client never
locks a game out (Chorizite forces the same flag in `CLBlockAllocator::OpenDataFile`).

## DiskDev::Open_File: the share mode

The read-only access above still shares only reading (`mov ecx, 1` at 0x677E22), so it fails
while another process holds the file for writing: a plain retail client, or a ThwargLauncher
client with Decal's Dual Log. Dual Log (`Inject.dll`, `AllowDualLog` in Decal's registry key)
hooks `CreateSemaphoreA` (creates "Empyrean Client", then `SetLastError(0)`) and `CreateFileW`
(ORs `FILE_SHARE_READ | FILE_SHARE_WRITE` into every `.dat` open, access unchanged). Live
(2026-11-15): with such a client holding the DATs read/write, a probe opening them read-only
sharing read was refused, sharing read and write succeeded, and a Mattekar game with only the
read-only patch failed with "Can't open the data files".

```
00677E1E  85 C0                 test  eax, eax
00677E20  79 05                 jns   00677E27
00677E22  B9 01 00 00 00        mov   ecx, 1                    ; patched to B9 03: | FILE_SHARE_WRITE
```

With both DAT bytes the client opens read-only and shares reading and writing, as Dual Log
makes it, and starts beside any client in either order. The two bytes are independent (either
alone is valid code), and Mattekar's patches touch code, not the imports Dual Log hooks, so the
two coexist.
