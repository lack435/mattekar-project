# Character-generation UI type gates

Module-relative vtable RVAs (declared in `bridge/src/preworld_capture_internal.h`):

| Native object | Vtable RVA |
|---|---:|
| `gmCharGenMainUI` | `0x3C2F88` |
| `gmCGAppearancePage` | `0x3A0D88` |
| `gmCGSummaryPage` | `0x3A0080` |
| summary finish `UIElement_Button` | `0x39E280` |
| summary name `UIElement_Text` | `0x39D198` |

The top-level UI is reached through `UIFlow + 0x94`. In character-generation
mode, its persistent appearance page is at `gmCharGenMainUI + 0xBC`, its
summary page is at `+0xC4`, and its finish button is at `+0xE8`. The summary
name entry is at `gmCGSummaryPage + 0x608`.

These exact type checks must pass immediately before the bridge invokes the
corresponding native listener or text mutation. A pointer being readable is
not sufficient because a mode transition can replace the UI object while the
operation is pending.
