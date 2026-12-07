// #3473: drive repeated display changes and observe each one. Every STRESS_PERIOD_MS, on the
// client's main thread between frames (DoFrameSleep, the hook the bridge also uses), call
// retail's Device::ForceDisplayResolution with a size other than the bridge's; the bridge
// then forces its own size back on its next tick, so each cycle is two device resets. Stops
// after STRESS_CYCLES. Mutating: run it only against a test client, and expect a reset
// failure to end the process (that is what it is looking for).
// #include forced_display_probe.js

const STRESS_PERIOD_MS = 3000;
const STRESS_CYCLES = 12;
const STRESS_SIZES = [[1024, 768], [1280, 720]];
const frameSleepAddress = clientBase.add(0x392b0);
const forceDisplayResolution = new NativeFunction(forceAddress, 'void',
    ['uint32', 'uint32', 'uint32'], 'mscdecl');
let stressCycle = 0;
let stressNext = Date.now() + STRESS_PERIOD_MS;

Interceptor.attach(frameSleepAddress, {
    onEnter() {
        if (stressCycle >= STRESS_CYCLES || Date.now() < stressNext) return;
        const size = STRESS_SIZES[stressCycle % STRESS_SIZES.length];
        report({ event: 'stress_cycle', cycle: stressCycle, width: size[0], height: size[1] });
        ++stressCycle;
        stressNext = Date.now() + STRESS_PERIOD_MS;
        forceDisplayResolution(2, size[0], size[1]);
    }
});
