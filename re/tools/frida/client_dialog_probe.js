// client_dialog_probe.js -- client-local callback dialogs (DialogFactory::MakeCallbackDialogInCurrentUI,
// @die, mana stone, altars, ...; re/offsets/client-dialogs.md).
//
// Logs each callback dialog made (context, callback, text read through the client's own
// StringInfo::GetString), each ConfirmationDialog element as it opens (this, m_nContext +0x5F8), and
// each DialogFactory::CloseDialog(context). Everything that calls into the client runs on the game
// thread from CInputManager::UseTime (0x431D60, once per main-loop iteration, render or sim-only; the
// bridge does not hook it):
//   - DISMISS_CONTEXT (nonzero): first, close that already-open dialog with CloseDialog(context)
//     (no 0x92 answer in its data, so its callback does nothing);
//   - TRIGGER: then type that command through ClientCommunicationSystem::OnChatCommand, as the bridge does;
//   - ANSWER: 1.5 s after the callback dialog's element opens, press its Yes (0x17) or No (0x19)
//     through ConfirmationDialog::ListenToElementMessage, the buttons' own path.
'use strict';

var DISMISS_CONTEXT = 0;  // a dialog left open by an earlier run, or 0
var TRIGGER = '';         // a command to type once hooked, or ''
var ANSWER = 'no';        // 'yes', 'no' or '' (watch only)

var base = Process.getModuleByName('acclient.exe').base;
function va(a) { return base.add(a - 0x400000); }

var MAKE_CALLBACK_DIALOG = va(0x478830);  // cdecl (PropertyCollection*, cb) -> context
var CONFIRMATION_SET_DATA = va(0x476890); // thiscall (ConfirmationDialog*, PropertyCollection*)
var CLOSE_DIALOG_ADDR = va(0x478560);     // cdecl (context)
var INPUT_USE_TIME = va(0x431D60);        // CInputManager::UseTime, the pump
var CLOSE_DIALOG = new NativeFunction(CLOSE_DIALOG_ADDR, 'void', ['uint32'], 'mscdecl');
var LISTEN = new NativeFunction(va(0x476A30), 'int', ['pointer', 'pointer'], 'thiscall');
var STRINGINFO_CTOR = new NativeFunction(va(0x42DC80), 'pointer', ['pointer'], 'thiscall');
var STRINGINFO_DTOR = new NativeFunction(va(0x42E590), 'void', ['pointer'], 'thiscall');
var STRINGINFO_GET = new NativeFunction(va(0x42E980), 'pointer', ['pointer', 'pointer', 'uint8'], 'thiscall');
var GET_COMMUNICATION = new NativeFunction(va(0x56F230), 'pointer', [], 'mscdecl');
var ON_CHAT_COMMAND = new NativeFunction(va(0x5821A0), 'int', ['pointer', 'pointer', 'int'], 'thiscall');
var PSTRING_WIDE_CTOR = new NativeFunction(va(0x402730), 'pointer', ['pointer', 'pointer'], 'thiscall');
var PSTRING_WIDE_DTOR = new NativeFunction(va(0x4011B0), 'void', ['pointer'], 'thiscall');

var PROP_TEXT = 0xC5;
var DIALOG_CONTEXT = 0x5F8;
var DIALOG_DATA = 0x5FC;

// The BaseProperty value of Key in a PropertyCollection (buckets +0x68, count +0x70; a node is
// key +0, next +4, BaseProperty {desc +8, value +0xC}), or null.
function findValue(props, key) {
    var buckets = props.add(0x68).readPointer();
    var count = props.add(0x70).readU32();
    if (buckets.isNull() || count === 0) return null;
    for (var node = buckets.add((key % count) * 4).readPointer(); !node.isNull(); node = node.add(4).readPointer()) {
        if (node.readU32() === key) return node.add(0xC).readPointer();
    }
    return null;
}

function textOf(props) {
    var value = findValue(props, PROP_TEXT);
    if (!value || value.isNull()) return null;
    var info = Memory.alloc(0x200);
    STRINGINFO_CTOR(info);
    var getInfo = new NativeFunction(value.readPointer().add(0xC0).readPointer(), 'uint8', ['pointer', 'pointer'], 'thiscall');
    var text = null;
    if (getInfo(value, info)) {
        var out = Memory.alloc(8);
        out.writePointer(ptr(0));
        STRINGINFO_GET(info, out, 0);
        var chars = out.readPointer();
        text = chars.isNull() ? '' : chars.readUtf16String();
        PSTRING_WIDE_DTOR(out);
    }
    STRINGINFO_DTOR(info);
    return text;
}

// The dialog DialogFactory shows now for a dialog type (default 2): its current-dialog table at
// 0x819E28 (buckets +0x64, count +0x6C; a node is key +0, next +4, DialogInfo +8 whose pointer is
// at +0x78), or null.
function shownDialog(type) {
    var table = va(0x819E28);
    var buckets = table.add(0x64).readPointer();
    var count = table.add(0x6C).readU32();
    if (buckets.isNull() || count === 0) return null;
    for (var node = buckets.add((type % count) * 4).readPointer(); !node.isNull(); node = node.add(4).readPointer()) {
        if (node.readU32() === type) {
            var dialog = node.add(8 + 0x78).readPointer();
            return dialog.isNull() ? null : dialog;
        }
    }
    return null;
}

var callbackContexts = {};
var target = null;
var armAt = 0;
var answered = false;
var dismissed = DISMISS_CONTEXT === 0;
var triggered = TRIGGER === '';

Interceptor.attach(MAKE_CALLBACK_DIALOG, {
    onEnter: function (args) { this.props = args[0]; this.cb = args[1]; },
    onLeave: function (ret) {
        var ctx = ret.toUInt32();
        var text = null;
        try { text = textOf(this.props); } catch (e) { text = 'ERR ' + e; }
        callbackContexts[ctx] = true;
        send({ ev: 'make', ctx: ctx, cb: this.cb.sub(base).add(0x400000).toString(), text: text });
    }
});

Interceptor.attach(CONFIRMATION_SET_DATA, {
    onEnter: function () { this.self = this.context.ecx; },
    onLeave: function () {
        var self = this.self;
        var ctx = self.add(DIALOG_CONTEXT).readU32();
        var text = null;
        try { text = textOf(self.add(DIALOG_DATA)); } catch (e) { text = 'ERR ' + e; }
        send({ ev: 'open', dialog: self.toString(), ctx: ctx, callback: !!callbackContexts[ctx], text: text });
        if (ANSWER && callbackContexts[ctx] && !target) {
            target = self;
            armAt = Date.now() + 1500;
        }
    }
});

Interceptor.attach(CLOSE_DIALOG_ADDR, {
    onEnter: function (args) {
        send({ ev: 'close', ctx: args[0].toUInt32(), callback: !!callbackContexts[args[0].toUInt32()] });
    }
});

Interceptor.attach(INPUT_USE_TIME, {
    onEnter: function () {
        try {
            if (!dismissed) {
                dismissed = true;
                CLOSE_DIALOG(DISMISS_CONTEXT);
                send({ ev: 'dismissed', ctx: DISMISS_CONTEXT });
                return;
            }
            if (!triggered) {
                triggered = true;
                var wide = Memory.allocUtf16String(TRIGGER);
                var pstring = Memory.alloc(8);
                pstring.writePointer(ptr(0));
                PSTRING_WIDE_CTOR(pstring, wide);
                var result = ON_CHAT_COMMAND(GET_COMMUNICATION(), pstring, 0);
                PSTRING_WIDE_DTOR(pstring);
                send({ ev: 'typed', command: TRIGGER, result: result });
                return;
            }
            if (!target && ANSWER && TRIGGER === '') {
                // Nothing typed this run: answer the dialog already on show (a ConfirmationDialog).
                var shown = shownDialog(2);
                if (shown && shown.readPointer().equals(va(0x79EE28))) {
                    target = shown;
                    armAt = 0;
                    send({ ev: 'adopted', dialog: shown.toString(), ctx: shown.add(DIALOG_CONTEXT).readU32(),
                           text: textOf(shown.add(DIALOG_DATA)) });
                }
            }
            if (target && !answered && Date.now() >= armAt) {
                answered = true;
                var ctx = target.add(DIALOG_CONTEXT).readU32();
                var msg = Memory.alloc(0x40);
                msg.add(0x0).writeU32(ANSWER === 'yes' ? 0x17 : 0x19); // idElement: Yes 0x17, No 0x19
                msg.add(0x4).writePointer(ptr(0));                       // pElement
                msg.add(0x8).writeU32(1);                                // idMessage: a click
                var listened = LISTEN(target, msg);
                var after = shownDialog(2);
                send({ ev: 'answered', ctx: ctx, answer: ANSWER, result: listened,
                       shown_after: after ? after.toString() : null, counter: va(0x83E718).readU32() });
            }
        } catch (e) {
            send({ ev: 'pump_error', error: String(e) });
        }
    }
});

send({ ev: 'ready', counter: va(0x83E718).readU32() });
