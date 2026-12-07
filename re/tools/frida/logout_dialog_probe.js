// logout_dialog_probe.js -- #3328: what gmGamePlayUI's logout dialog is. MakeLogoutConfirmationDialog
// (0x4EC330) is the client's own yes/no, built locally by two client UI notices: RecvNotice_Logoff (the
// quit path) and RecvNotice_EndCharacterSession, which retail's indicator bar (its logout button) raises.
// Neither notice carries a server message (re/offsets/client-dialogs.md). The probe logs the dialog's text
// (its StringInfo through StringInfo::GetString), the properties DialogFactory::MakeDialog (0x478290) is
// handed while it runs (0x8E kind, 0xC3 queue type, read through the values' uint getter, vslot +0xA8),
// the context it returns, and the element the factory then shows. With LOG_OFF set it logs the character
// off once, from the game thread (CInputManager::UseTime, the pump client_dialog_probe.js uses), through
// CPlayerSystem::LogOffCharacter(false), the call Mattekar's own logout makes: live (2026-10-20) that path
// never built the dialog, so the hooks stayed silent.
'use strict';

var LOG_OFF = false; // true logs the test character off once (it returns to character select)

var base = Process.getModuleByName('acclient.exe').base;
function va(a) { return base.add(a - 0x400000); }

var STRINGINFO_GET = new NativeFunction(va(0x42E980), 'pointer', ['pointer', 'pointer', 'uint8'], 'thiscall');
var PSTRING_WIDE_DTOR = new NativeFunction(va(0x4011B0), 'void', ['pointer'], 'thiscall');
var LOG_OFF_CHARACTER = new NativeFunction(va(0x5642C0), 'void', ['pointer', 'uint8'], 'thiscall');

function stringInfoText(info) {
    var out = Memory.alloc(8);
    out.writePointer(ptr(0));
    STRINGINFO_GET(info, out, 0);
    var chars = out.readPointer();
    var text = chars.isNull() ? '' : chars.readUtf16String();
    PSTRING_WIDE_DTOR(out);
    return text;
}

function findValue(props, key) {
    var buckets = props.add(0x68).readPointer();
    var count = props.add(0x70).readU32();
    if (buckets.isNull() || count === 0) return null;
    for (var node = buckets.add((key % count) * 4).readPointer(); !node.isNull(); node = node.add(4).readPointer()) {
        if (node.readU32() === key) return node.add(0xC).readPointer();
    }
    return null;
}

function uintOf(props, key) {
    var value = findValue(props, key);
    if (!value || value.isNull()) return null;
    var getter = new NativeFunction(value.readPointer().add(0xA8).readPointer(), 'void', ['pointer', 'pointer'], 'thiscall');
    var out = Memory.alloc(4);
    out.writeU32(0xFFFFFFFF);
    getter(value, out);
    return out.readU32();
}

function shownDialogs() {
    var table = va(0x819E28);
    var buckets = table.add(0x64).readPointer();
    var count = table.add(0x6C).readU32();
    var found = [];
    for (var i = 0; i < count && !buckets.isNull(); i++) {
        for (var node = buckets.add(i * 4).readPointer(); !node.isNull(); node = node.add(4).readPointer()) {
            var dialog = node.add(0x80).readPointer();
            found.push({ type: node.readU32(), dialog: dialog.toString(),
                         vtable: dialog.isNull() ? null : dialog.readPointer().sub(base).add(0x400000).toString(),
                         context: dialog.isNull() ? null : dialog.add(0x5F8).readU32() });
        }
    }
    return found;
}

var inLogoutDialog = false;

Interceptor.attach(va(0x4EC330), {
    onEnter: function (args) {
        inLogoutDialog = true;
        var text = null;
        try { text = stringInfoText(args[0]); } catch (e) { text = 'ERR ' + e; }
        send({ ev: 'logout_dialog', text: text });
    },
    onLeave: function (ret) {
        inLogoutDialog = false;
        send({ ev: 'logout_dialog_done', made: ret.toUInt32() & 0xFF, shown: shownDialogs() });
    }
});

Interceptor.attach(va(0x478290), {
    onEnter: function (args) {
        if (!inLogoutDialog) return;
        var props = args[1];
        send({ ev: 'make_dialog', kind_8E: uintOf(props, 0x8E), queue_C3: uintOf(props, 0xC3) });
    },
    onLeave: function (ret) {
        if (inLogoutDialog) send({ ev: 'make_dialog_context', context: ret.toUInt32() });
    }
});

var loggedOff = !LOG_OFF;
Interceptor.attach(va(0x431D60), {
    onEnter: function () {
        if (loggedOff) return;
        loggedOff = true;
        try {
            var playerSystem = va(0x87119C).readPointer();
            LOG_OFF_CHARACTER(playerSystem, 0);
            send({ ev: 'logged_off', playerSystem: playerSystem.toString() });
        } catch (e) {
            send({ ev: 'pump_error', error: String(e) });
        }
    }
});

send({ ev: 'ready' });
