# Retail melee/missile combat bar

2015 retail `acclient.exe`; used by `bridge/src/action_bar_capture.cpp` (capture)
and `input_apply.cpp` (input). Probes:
[`combat_bar_probe.js`](../tools/frida/combat_bar_probe.js) (read-only discovery)
and [`combat_bar_hold_probe.js`](../tools/frida/combat_bar_hold_probe.js)
(press/hold/release).

## Presentation contract

One Mattekar combat-bar child serves both melee and missile without calculating
attacks or inferring weapon rules: the client owns the resolved mode, desired
power, live charge, attack height, request lifecycle, and option-dependent repeat
behavior. The child is mutually exclusive with the spell child:

| Client mode | Presentation | Power tradeoff |
|---:|---|---|
| `2` | melee | Strength <-> Speed |
| `4` | missile | Accuracy <-> Speed |

Both modes use the same scalar desired-power control and the same low/medium/high
attack-height controls; only the power label changes. Peace hides the whole
container; magic shows the spell child.

`AdvancedCombatUI` is outside Mattekar's visibility policy (retail uses it to hide
or alter the legacy panel). `UseChargeAttack` and `AutoRepeatAttack` stay client
options, observed for diagnostics but not controls on this bar.

## Retail panel and controls

Container discovery is in [action-bar.md](action-bar.md). In both modes the
current child is panel id 17, vtable RVA `0x3B9770` (`gmCombatUI`). Element ids:

| Element | Id |
|---|---:|
| Power slider | `0x1000004F` |
| Live power meter | `0x10000050` |
| Height group | `0x10000056` |
| High attack | `0x10000057` |
| Medium attack | `0x10000058` |
| Low attack | `0x10000059` |

`gmCombatUI::RecvNotice_SetCombatMode` at RVA `0x0CD210` applies retail root state
`0x10000003` for melee and `0x10000004` for missile: the legacy visual switch
behind the two power meanings, not a second power value.

## Client-authored state

`ClientCombatSystem*` is the global at RVA `0x47166C`:

| Offset | Type | Meaning |
|---:|---|---|
| `+0x1C` | `uint32` | settled combat mode (`1/2/4/8`) |
| `+0x20` | `uint32` | pending combat mode |
| `+0x24` | `uint32` | requested attack height (`1/2/3`) |
| `+0x28` | `double` | power-build start client time |
| `+0x30` | `uint8` | power build in progress |
| `+0x34` | `uint32` | power-bar mode (`0` hidden, `1` normal) |
| `+0x38` | `float` | latest published live charge level |
| `+0x3C` | `uint8` | attack in progress |
| `+0x3D` | `uint8` | server response pending |
| `+0x3E` | `uint8` | height-button request held |
| `+0x40` | `float` | requested attack power |
| `+0x44` | `uint8` | repeat attacking |
| `+0x45` | `uint8` | current build is automatic |
| `+0x47` | `uint8` | queued attack after response |
| `+0x48` | `float` | queued attack power |
| `+0x4C` | `float` | UI desired-power slider |
| `+0x50` | `uint8` | legacy advanced-combat field; ignored by Mattekar |

`PlayerModule::AutoRepeatAttack` at RVA `0x1D3A90` reads option-mask bit 1.
`PlayerModule::UseChargeAttack` at RVA `0x1D4250` reads bit 28.

## Native input semantics

`gmCombatUI::ListenToElementMessage` at RVA `0x0CD020` receives one message
pointer: element id at `+0`, message type at `+8`, slider coordinate/value at `+12`.

Height buttons are true press/hold/release controls:

1. Message type `0x1C` (press) calls
   `ClientCombatSystem::SetRequestedAttackHeight(height)` at RVA `0x16D640`.
2. The client starts its power build and continuously publishes the live level.
3. Message type `1` (release) calls
   `ClientCombatSystem::EndAttackRequest(height, -1.0f)` at RVA `0x16CE30`.

**The `-1.0f` sentinel is essential:** it makes the client choose
`max(live_charge, desired_slider)`. A release before the slider uses the slider
minimum; a longer hold can exceed it. UE must never calculate or clamp the release
power itself.

The power slider message type is `10`. Retail normalizes the integer coordinate by
`0.001`, clamps it to `[0,1]`, and stores it at `ClientCombatSystem+0x4C`. Keyboard
power adjustment moves in `1/6` steps and publishes
`CM_Combat::DesiredAttackPowerChanged` (RVA `0x2AAE60`). A bridge slider intent
validates `[0,1]`, updates this field on the client thread, and emits the same
notice; the next client snapshot is authoritative.

The charge duration constant is a client `double` of `0.8` seconds. The live level
is `(client_time - build_start)/0.8`, clamped to `[0,1]`.

Wire result: melee emits opcode `0x08` and missile `0x0A` through their own
producers ([missile-wire.md](missile-wire.md)); with AutoRepeatAttack on, one
700 ms missile hold emits two `0x0A` orders. Frida does not re-enter sibling
interceptors for nested calls on the `EndScene` thread, so a probe that calls these
functions from an `EndScene` interceptor cannot observe the wire emission itself;
use the passive `missile_wire_probe.js` for that.

## Bridge contract

The action-bar channel carries a 32-byte `AcCombatBar`, and `AcInput` carries an
aligned desired-power/sequence pair. The bridge captures only the client fields
above and sets COMBAT_VALID only for a verified melee or missile child. UE renders
one pane with mode-specific Strength/Accuracy text and maps low/medium/high pointer
hold directly to the native press/release path.
