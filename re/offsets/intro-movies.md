# Intro-movie skip (gmIntroUI)

Retail 2015 `acclient.exe` (`SizeOfImage 0x56D000`, no `/DYNAMICBASE`, fixed base
`0x400000`). Every acclient spawn in this repo skips the intro movies
unconditionally (they are dead time before the character list), the same way every
spawn forces `-rodat on`.

## The site

`gmIntroUI::gmIntroUI` (RVA `0xEE790`) queues the intro playlist only when the
client's media lookup for DID `0x10000047` succeeds:

```
0x4EE810  68 47 00 00 10        push 0x10000047           ; the intro playlist DID
0x4EE815  8B C8                 mov  ecx, eax
0x4EE817  FF 92 D0 00 00 00     call dword ptr [edx+0xD0] ; lookup -> bool in al
0x4EE81D  84 C0                 test al, al
0x4EE81F  0F 84 CB 00 00 00     je   0x4EE8F0             ; lookup FAILED -> queue nothing
          ...                                             ; the enqueue loop
0x4EE8F0                                                  ; carry on with an EMPTY playlist
```

Turning that `JE` (`0F 84`) into a `JNE` (`0F 85`) -- one byte at RVA `0xEE820` --
sends the SUCCESS case, the only case that happens with intact dats, down the
no-movies path. An empty playlist is a supported state: further down the same
constructor the empty-list branch (`0x4EE970`) posts the mode's own advance message,
so the intro finishes immediately instead of never ending.

This is byte-for-byte Decal's optional `SplashDisable` patch (`clientpatches.xml`,
Decal 3.0). The applier treats a client Decal already patched as a no-op.

## Where it is implemented

- `bridge/src/intro_skip_policy.h` -- the byte signature and the pure scan. The
  signature wildcards the condition byte, so it matches a stock client and a
  Decal-patched one alike; the scan is exhaustive and refuses a second match rather
  than guessing which site to patch. Window is `0xF0000` (Decal's own
  `SplashDisableMaxOffset`); the one match sits at `0xEE810`.
- `bridge/tools/intro_skip.h` -- the Win32 applier used by the host (`MattekarHost.exe`) and
  `acinject.exe`. Re-validates the mapped PE headers at the fixed base, patches
  through `VirtualProtectEx`, and reads the byte back.
- `re/tools/frida/ac_intro_skip.py` -- the same patch for `ac_login.py`'s plain
  (non-Decal) launch. No Frida; constants are mirror-checked against the C++ header
  by `tools/harness/test_intro_skip.py`.

## Timing is load-bearing

The constructor runs during the client's own startup, so the write must land before
the client executes an instruction. Every caller creates the process `CREATE_SUSPENDED`,
patches, then resumes -- `achost` and `ac_login` directly, the Decal path inside
`acinject --launch`. Patching from the bridge is far too late: the bridge goes in at
the character list, after the intro has played.

Every failure path fails open and leaves the client untouched: an intro movie is a
nuisance, a launch that did not happen is not.
