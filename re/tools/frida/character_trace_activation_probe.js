// character_trace_activation_probe.js -- second bounded ADR 0032 P0 trace.
//
// Exercise activation and magic/hit commands before the terminal death hold,
// then prove the explicit Ready command returns the source node after the hold.
'use strict';

globalThis.MATTEKAR_TRACE_SCENARIOS = [
  { at_ms: 1000, id: 'activation-alive', command: '@animation EnterPortal' },
  { at_ms: 4500, id: 'default-after-activation', command: '@animation Ready' },
  { at_ms: 6500, id: 'magic-stance-motion', command: '@animation Magic' },
  { at_ms: 9500, id: 'cast-motion-magic-stance', command: '@animation MagicBlast' },
  { at_ms: 12500, id: 'hit-reaction-alive', command: '@animation StaggerBackward' },
  { at_ms: 15500, id: 'default-after-hit', command: '@animation Ready' },
  { at_ms: 17500, id: 'death-terminal-hold', command: '@animation Dead' },
  { at_ms: 21000, id: 'default-after-death', command: '@animation Ready' },
];

// #include character_trace_probe.js
