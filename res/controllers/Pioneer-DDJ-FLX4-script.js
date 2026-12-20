// Pioneer-DDJ-FLX4-script.js
// ****************************************************************************
// * Mixxx mapping script file for the Pioneer DDJ-FLX4.
// * Mostly adapted from the DDJ-400 mapping script
// * Authors: Warker, nschloe, dj3730, jusko, Robert904
// ****************************************************************************
//
//  Implemented (as per manufacturer's manual):
//      * Mixer Section (Faders, EQ, Filter, Gain, Cue)
//      * Browsing and loading + Waveform zoom (shift)
//      * Jogwheels, Scratching, Bending, Loop adjust
//      * Cycle Temporange
//      * Beat Sync
//      * Hot Cue Mode
//      * Beat Loop Mode
//      * Beat Jump Mode
//      * Sampler Mode
//
//  Custom (Mixxx specific mappings):
//      * BeatFX: Assigned Effect Unit 1
//                v FX_SELECT Load next effect.
//                SHIFT + v FX_SELECT Load previous effect.
//                < LEFT Cycle effect focus leftward
//                > RIGHT Cycle effect focus rightward
//                ON/OFF toggles focused effect slot
//                SHIFT + ON/OFF disables all three effect slots.
//
//      * Memory Cue CALL, MEMORY and DELETE (CUE/LOOP CALL arrows)
//      * Toggle quantize (Shift + channel cue)
//
//      * RELOOP/EXIT starts a 4 beat loop when no loop has been made yet
//
//      * SMART CFX: as on rekordbox. Turns Smart CFX on or off for every
//                   deck: the FILTER knobs play the Smart CFX preset (quiet
//                   at the centre) instead of each deck's own CFX. SHIFT +
//                   SMART CFX steps to the next preset. Lit while on.
//
//  Not implemented (after discussion and trial attempts):
//      * Loop Section:
//        * -4BEAT auto loop (hacky---prefer a clean way to set a 4 beat loop
//                            from a previous position on long press)
//
//
//      * Secondary pad modes (trial attempts complex and too experimental)
//        * Keyboard mode
//        * Pad FX1
//        * Pad FX2
//        * Keyshift mode
//
//  Not implemented yet (but might be in the future):
//      * Smart fader

var PioneerDDJFLX4 = {};

PioneerDDJFLX4.lights = {
    smartCfx: {
        status: 0x96,
        data1: 0x00,
    },
    beatFx: {
        status: 0x94,
        data1: 0x47,
    },
    shiftBeatFx: {
        status: 0x94,
        data1: 0x43,
    },
    deck1: {
        vuMeter: {
            status: 0xB0,
            data1: 0x02,
        },
        playPause: {
            status: 0x90,
            data1: 0x0B,
        },
        shiftPlayPause: {
            status: 0x90,
            data1: 0x47,
        },
        cue: {
            status: 0x90,
            data1: 0x0C,
        },
        shiftCue: {
            status: 0x90,
            data1: 0x48,
        },
        hotcueMode: {
            status: 0x90,
            data1: 0x1B,
        },
        keyboardMode: {
            status: 0x90,
            data1: 0x69,
        },
        padFX1Mode: {
            status: 0x90,
            data1: 0x1E,
        },
        padFX2Mode: {
            status: 0x90,
            data1: 0x6B,
        },
        beatJumpMode: {
            status: 0x90,
            data1: 0x20,
        },
        beatLoopMode: {
            status: 0x90,
            data1: 0x6D,
        },
        samplerMode: {
            status: 0x90,
            data1: 0x22,
        },
        keyShiftMode: {
            status: 0x90,
            data1: 0x6F,
        },
    },
    deck2: {
        vuMeter: {
            status: 0xB0,
            data1: 0x02,
        },
        playPause: {
            status: 0x91,
            data1: 0x0B,
        },
        shiftPlayPause: {
            status: 0x91,
            data1: 0x47,
        },
        cue: {
            status: 0x91,
            data1: 0x0C,
        },
        shiftCue: {
            status: 0x91,
            data1: 0x48,
        },
        hotcueMode: {
            status: 0x91,
            data1: 0x1B,
        },
        keyboardMode: {
            status: 0x91,
            data1: 0x69,
        },
        padFX1Mode: {
            status: 0x91,
            data1: 0x1E,
        },
        padFX2Mode: {
            status: 0x91,
            data1: 0x6B,
        },
        beatJumpMode: {
            status: 0x91,
            data1: 0x20,
        },
        beatLoopMode: {
            status: 0x91,
            data1: 0x6D,
        },
        samplerMode: {
            status: 0x91,
            data1: 0x22,
        },
        keyShiftMode: {
            status: 0x91,
            data1: 0x6F,
        },
    },
};

// Store timer IDs
PioneerDDJFLX4.timers = {};

// Keep alive timer
PioneerDDJFLX4.sendKeepAlive = function() {
    midi.sendSysexMsg([0xF0, 0x00, 0x40, 0x05, 0x00, 0x00, 0x04, 0x05, 0x00, 0x50, 0x02, 0xf7], 12); // This was reverse engineered with Wireshark
};

// Jog wheel constants
PioneerDDJFLX4.vinylMode = true;
PioneerDDJFLX4.alpha = 1.0/8;
PioneerDDJFLX4.beta = PioneerDDJFLX4.alpha/32;

// Multiplier for fast seek through track using SHIFT+JOGWHEEL
PioneerDDJFLX4.fastSeekScale = 150;
PioneerDDJFLX4.bendScale = 0.8;

PioneerDDJFLX4.tempoRanges = [0.08, 0.10, 0.25, 0.50, 1.00];

PioneerDDJFLX4.shiftButtonDown = [false, false];

// Jog wheel loop adjust
PioneerDDJFLX4.loopAdjustIn = [false, false];
PioneerDDJFLX4.loopAdjustOut = [false, false];
PioneerDDJFLX4.loopAdjustMultiply = 50;

// Beat jump pads are the engine's pad slots, beatjump_pad1..8 on each deck:
// the amount each one jumps (beatjump_padN_size, signed: odd pads jump back,
// even pads forward) is shown and set on screen, and kept across reboots.
// The defaults are what this table used to hard-code: -1, +1, -2, +2, -4,
// +4, -8, +8. 0x20..0x27 are pads 1..8.
PioneerDDJFLX4.beatjumpPadCount = 8;
PioneerDDJFLX4.beatjumpPadForControl = function(control) {
    return control - 0x20 + 1;
};

PioneerDDJFLX4.quickJumpSize = 32;

// Used for tempo slider
PioneerDDJFLX4.highResMSB = {
    "[Channel1]": {},
    "[Channel2]": {}
};

PioneerDDJFLX4.trackLoadedLED = function(value, group, _control) {
    midi.sendShortMsg(
        0x9F,
        group.match(script.channelRegEx)[1] - 1,
        value > 0 ? 0x7F : 0x00
    );
};

PioneerDDJFLX4.toggleLight = function(midiIn, active) {
    midi.sendShortMsg(midiIn.status, midiIn.data1, active ? 0x7F : 0);
};

//
// Init
//

PioneerDDJFLX4.init = function() {
    engine.setValue("[EffectRack1_EffectUnit1]", "show_focus", 1);

    engine.makeConnection("[Channel1]", "vu_meter", PioneerDDJFLX4.vuMeterUpdate);
    engine.makeConnection("[Channel2]", "vu_meter", PioneerDDJFLX4.vuMeterUpdate);

    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.deck1.vuMeter, false);
    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.deck2.vuMeter, false);

    engine.softTakeover("[Channel1]", "rate", true);
    engine.softTakeover("[Channel2]", "rate", true);
    engine.softTakeover("[EffectRack1_EffectUnit1_Effect1]", "meta", true);
    engine.softTakeover("[EffectRack1_EffectUnit1_Effect2]", "meta", true);
    engine.softTakeover("[EffectRack1_EffectUnit1_Effect3]", "meta", true);
    engine.softTakeover("[EffectRack1_EffectUnit1]", "mix", true);

    const samplerCount = 16;
    if (engine.getValue("[App]", "num_samplers") < samplerCount) {
        engine.setValue("[App]", "num_samplers", samplerCount);
    }
    for (let i = 1; i <= samplerCount; ++i) {
        engine.makeConnection("[Sampler" + i + "]", "play", PioneerDDJFLX4.samplerPlayOutputCallbackFunction);
    }

    engine.makeConnection("[Channel1]", "track_loaded", PioneerDDJFLX4.trackLoadedLED);
    engine.makeConnection("[Channel2]", "track_loaded", PioneerDDJFLX4.trackLoadedLED);

    // play the "track loaded" animation on both decks at startup
    midi.sendShortMsg(0x9F, 0x00, 0x7F);
    midi.sendShortMsg(0x9F, 0x01, 0x7F);

    PioneerDDJFLX4.setLoopButtonLights(0x90, 0x7F);
    PioneerDDJFLX4.setLoopButtonLights(0x91, 0x7F);

    engine.makeConnection("[Channel1]", "loop_enabled", PioneerDDJFLX4.loopToggle);
    engine.makeConnection("[Channel2]", "loop_enabled", PioneerDDJFLX4.loopToggle);

    engine.makeConnection("[Channel1]", "loop_start_position", PioneerDDJFLX4.loopInPending);
    engine.makeConnection("[Channel2]", "loop_start_position", PioneerDDJFLX4.loopInPending);
    engine.makeConnection("[Channel1]", "loop_end_position", PioneerDDJFLX4.loopInPending);
    engine.makeConnection("[Channel2]", "loop_end_position", PioneerDDJFLX4.loopInPending);

    for (i = 1; i <= 3; i++) {
        engine.makeConnection("[EffectRack1_EffectUnit1_Effect" + i +"]", "enabled", PioneerDDJFLX4.toggleFxLight);
    }

    // SMART CFX LED follows Smart CFX, on or off.
    const smartCfxConnection = engine.makeConnection(
        "[SmartCFX]", "enabled", PioneerDDJFLX4.smartCfxLight);
    if (smartCfxConnection) {
        smartCfxConnection.trigger();
    }

    // Bite DJ: jog mode is chosen in the in-skin General settings tab via the
    // [BiteDJ],vinyl_mode CO (1 = Vinyl/scratch, 0 = CDJ/pitch-bend). Subscribe
    // so the choice applies live, and trigger() once to seed the current value.
    // On an unpatched Mixxx the CO does not exist, makeConnection returns nothing,
    // and we keep the hard-coded default above.
    const vinylModeConnection = engine.makeConnection(
        "[BiteDJ]", "vinyl_mode", PioneerDDJFLX4.setVinylMode);
    if (vinylModeConnection) {
        vinylModeConnection.trigger();
    }

    PioneerDDJFLX4.keepAliveTimer = engine.beginTimer(200, PioneerDDJFLX4.sendKeepAlive);
    PioneerDDJFLX4.sendKeepAlive();

    PioneerDDJFLX4.requestControlPositions();
};

//
// Control positions at startup
//
// The FLX4 sends the position of every knob and fader once it is asked with
// the SysEx below (the keep-alive does not ask). Soft takeover drops the first
// value each control sends, so the mapping applies these reported positions
// itself. Then no knob has to be swept before it responds. It does this only
// while no deck is playing: after a reconnect mid-set, a deck's tempo may have
// been changed by sync and must not jump to the slider.
//

// [status, MSB control number, group, key] of the soft-takeover controls the
// FLX4 reports; each LSB is the MSB number + 0x20.
PioneerDDJFLX4.reportedControls = [
    [0xB0, 0x04, "[Channel1]", "pregain"],
    [0xB1, 0x04, "[Channel2]", "pregain"],
    [0xB0, 0x07, "[EqualizerRack1_[Channel1]_Effect1]", "parameter3"],
    [0xB1, 0x07, "[EqualizerRack1_[Channel2]_Effect1]", "parameter3"],
    [0xB0, 0x0B, "[EqualizerRack1_[Channel1]_Effect1]", "parameter2"],
    [0xB1, 0x0B, "[EqualizerRack1_[Channel2]_Effect1]", "parameter2"],
    [0xB0, 0x0F, "[EqualizerRack1_[Channel1]_Effect1]", "parameter1"],
    [0xB1, 0x0F, "[EqualizerRack1_[Channel2]_Effect1]", "parameter1"],
    [0xB0, 0x13, "[Channel1]", "volume"],
    [0xB1, 0x13, "[Channel2]", "volume"],
    [0xB6, 0x17, "[QuickEffectRack1_[Channel1]]", "super1"],
    [0xB6, 0x18, "[QuickEffectRack1_[Channel2]]", "super1"],
    [0xB6, 0x1F, "[Master]", "crossfader"],
];

// The controller answers within about 0.1 s; stop listening after this.
PioneerDDJFLX4.reportWindowMs = 1000;

PioneerDDJFLX4.anyDeckPlaying = function() {
    const deckCount = engine.getValue("[App]", "num_decks") || 2;
    for (let deck = 1; deck <= deckCount; deck++) {
        if (engine.getValue(`[Channel${deck}]`, "play")) {
            return true;
        }
    }
    return false;
};

// A 14-bit controller value as a parameter, the way Mixxx converts MIDI for
// a potmeter (64/0 is exactly the centre).
PioneerDDJFLX4.fourteenBitToParameter = function(msb, lsb) {
    const midiValue = Math.min(((msb << 7) | lsb) / 128, 127);
    return midiValue > 64 ? (midiValue - 1) / 126 : midiValue / 128;
};

PioneerDDJFLX4.requestControlPositions = function() {
    // With four decks, a reconnect may find a side on deck 3 or 4. The script
    // then has no name for decks 1 and 2 (DeckLayer remaps [Channel1] and
    // [Channel2] to the sides' decks), so it cannot tell whether they play:
    // leave every control to soft takeover. Each launch starts on decks 1 and
    // 2, so this never applies at startup.
    if (!engine.getValue("[BiteDJ]", "deck_layer") && !PioneerDDJFLX4.anyDeckPlaying()) {
        PioneerDDJFLX4.applyReportedPositions();
    }

    midi.sendSysexMsg([0xF0, 0x00, 0x40, 0x05, 0x00, 0x00, 0x04, 0x05, 0x00, 0x03, 0x01, 0xF7], 12);
};

PioneerDDJFLX4.applyReportedPositions = function() {
    const handlers = [];
    let layerConnection;
    let finished = false;
    const finish = function() {
        if (finished) {
            return;
        }
        finished = true;
        handlers.forEach(function(handler) {
            handler.disconnect();
        });
        if (layerConnection) {
            layerConnection.disconnect();
        }
        engine.softTakeover("[Channel1]", "rate", true);
        engine.softTakeover("[Channel2]", "rate", true);
    };

    PioneerDDJFLX4.reportedControls.forEach(function(reported) {
        const [status, msbControl, group, key] = reported;
        let msb = 0;
        let applied = false;
        handlers.push(midi.makeInputHandler(status, msbControl, function(_channel, _control, value) {
            msb = value;
        }));
        handlers.push(midi.makeInputHandler(status, msbControl + 0x20, function(_channel, _control, lsb) {
            // Only the reported position: a knob turned after it goes through
            // soft takeover as usual.
            if (!applied) {
                applied = true;
                engine.setParameter(group, key, PioneerDDJFLX4.fourteenBitToParameter(msb, lsb));
            }
        }));
    });
    // The tempo sliders go through tempoSliderLSB; let their reported
    // positions through the script's soft takeover too.
    engine.softTakeover("[Channel1]", "rate", false);
    engine.softTakeover("[Channel2]", "rate", false);

    // A side switched to another deck: its knobs and faders stand where the
    // previous deck left them, so from then on soft takeover decides.
    layerConnection = engine.makeConnection("[BiteDJ]", "deck_layer", finish);
    engine.beginTimer(PioneerDDJFLX4.reportWindowMs, finish, true);
};

//
// Waveform zoom
//

PioneerDDJFLX4.waveformZoom = function(midichan, control, value, status, group) {
    if (value === 0x7f) {
        script.triggerControl(group, "waveform_zoom_up", 100);
    } else {
        script.triggerControl(group, "waveform_zoom_down", 100);
    }
};

// BROWSE rotate: zoom the waveform while the play screen ([Tab],current == 0)
// is active, otherwise scroll the library as usual.
PioneerDDJFLX4.browseRotate = function(midichan, control, value, status) {
    if (engine.getValue("[Tab]", "current") === 0) {
        PioneerDDJFLX4.waveformZoom(midichan, control, value, status, "[Channel1]");
    } else {
        engine.setValue("[Library]", "MoveVertical", value > 0x40 ? value - 0x80 : value);
    }
};

// From Play, BROWSE press opens the browser. On the browser and other screens
// it retains the mapping's existing focus-forward behavior.
PioneerDDJFLX4.browsePress = function(_midichan, _control, value) {
    if (value === 0) {
        return;
    }
    if (engine.getValue("[Tab]", "current") === 0) {
        engine.setValue("[Tab]", "current", 1);
        engine.setValue("[Tab]", "library", 1);
        return;
    }
    script.triggerControl("[Library]", "MoveFocusForward", 100);
};

// SHIFT + right LOAD toggles the Browser.
PioneerDDJFLX4.toggleBrowser = function(_midichan, _control, value) {
    if (value === 0) {
        return;
    }
    const browserOpen = engine.getValue("[Tab]", "current") === 1;
    engine.setValue("[Tab]", "current", browserOpen ? 0 : 1);
    engine.setValue("[Tab]", browserOpen ? "overview" : "library", 1);
};

//
// Channel level lights
//

PioneerDDJFLX4.vuMeterUpdate = function(value, group) {
    const newVal = value * 127;

    switch (group) {
    case "[Channel1]":
        midi.sendShortMsg(0xB0, 0x02, newVal);
        break;

    case "[Channel2]":
        midi.sendShortMsg(0xB1, 0x02, newVal);
        break;
    }
};

//
// Effects
//

// Bite DJ skin only renders one effect slot (Effect1), so all BEAT FX
// controls operate on it directly rather than on Mixxx's per-chain
// "focused_effect" slot-cycling mechanism, which this mapping never
// drives (nothing calls engine.setValue(..., "focused_effect", ...)).
PioneerDDJFLX4.focusedFxGroup = function() {
    return "[EffectRack1_EffectUnit1_Effect1]";
};

PioneerDDJFLX4.toggleFxLight = function(_value, _group, _control) {
    const enabled = engine.getValue(PioneerDDJFLX4.focusedFxGroup(), "enabled");

    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.beatFx, enabled);
    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.shiftBeatFx, enabled);
};

PioneerDDJFLX4.beatFxLevelDepthRotate = function(_channel, _control, value) {
    if (PioneerDDJFLX4.shiftButtonDown[0] || PioneerDDJFLX4.shiftButtonDown[1]) {
        engine.softTakeoverIgnoreNextValue("[EffectRack1_EffectUnit1]", "mix");
        engine.setParameter(PioneerDDJFLX4.focusedFxGroup(), "meta", value / 0x7F);
    } else {
        engine.softTakeoverIgnoreNextValue(PioneerDDJFLX4.focusedFxGroup(), "meta");
        engine.setParameter("[EffectRack1_EffectUnit1]", "mix", value / 0x7F);
    }
};

PioneerDDJFLX4.beatFxSelectPressed = function(_channel, _control, value) {
    if (value === 0) { return; }

    engine.setValue(PioneerDDJFLX4.focusedFxGroup(), "next_effect", value);
};

PioneerDDJFLX4.beatFxSelectShiftPressed = function(_channel, _control, value) {
    if (value === 0) { return; }

    engine.setValue(PioneerDDJFLX4.focusedFxGroup(), "prev_effect", value);
};

// Bite DJ skin only renders one effect slot (Effect1), so the BEAT
// LEFT/RIGHT buttons step through the on-screen bucket grid of the
// loaded Beats-typed parameter instead of switching focused slot.
// Order matches the row template's reading order
// (⅛ → ¼ → ½ → 1 → 2 → 4), values are periods in beats. parameterN_beat_period
// converts them to each effect's native encoding (e.g. Tremolo's rate is in
// cycles per beat) and reports the value the effect actually clamped to.
PioneerDDJFLX4.beatFxBuckets = [0.125, 0.25, 0.5, 1, 2, 4];

PioneerDDJFLX4.findBeatsParameter = function(group) {
    for (let i = 1; i <= 16; i++) {
        if (engine.getValue(group, "parameter" + i + "_loaded") !== 1) {
            continue;
        }
        if (engine.getValue(group, "parameter" + i + "_units") === 1) {
            return i;
        }
    }
    return -1;
};

PioneerDDJFLX4.stepBeatFxBucket = function(direction) {
    const group = "[EffectRack1_EffectUnit1_Effect1]";
    const paramIndex = PioneerDDJFLX4.findBeatsParameter(group);
    if (paramIndex === -1) { return; }

    const buckets = PioneerDDJFLX4.beatFxBuckets;
    const valueKey = "parameter" + paramIndex + "_beat_period";
    const current = engine.getValue(group, valueKey);

    // Snap to nearest bucket, then step. Off-bucket values (rare —
    // bucket presses are the only writes — but possible via a MIDI
    // mapping that pokes a raw value) round to the closest match.
    let closest = 0;
    let bestDist = Math.abs(buckets[0] - current);
    for (let i = 1; i < buckets.length; i++) {
        const dist = Math.abs(buckets[i] - current);
        if (dist < bestDist) {
            bestDist = dist;
            closest = i;
        }
    }

    let next = closest + direction;
    if (next < 0) { next = 0; }
    if (next >= buckets.length) { next = buckets.length - 1; }
    if (next === closest) { return; }

    engine.setValue(group, valueKey, buckets[next]);
};

PioneerDDJFLX4.beatFxLeftPressed = function(_channel, _control, value) {
    if (value === 0) { return; }

    PioneerDDJFLX4.stepBeatFxBucket(-1);
};

PioneerDDJFLX4.beatFxRightPressed = function(_channel, _control, value) {
    if (value === 0) { return; }

    PioneerDDJFLX4.stepBeatFxBucket(1);
};

PioneerDDJFLX4.beatFxOnOffPressed = function(_channel, _control, value) {
    if (value === 0) { return; }

    const toggleEnabled = !engine.getValue(PioneerDDJFLX4.focusedFxGroup(), "enabled");
    engine.setValue(PioneerDDJFLX4.focusedFxGroup(), "enabled", toggleEnabled);
};

PioneerDDJFLX4.beatFxOnOffShiftPressed = function(_channel, _control, value) {
    if (value === 0) { return; }

    engine.setParameter("[EffectRack1_EffectUnit1]", "mix", 0);
    engine.softTakeoverIgnoreNextValue("[EffectRack1_EffectUnit1]", "mix");

    for (let i = 1; i <= 3; i++) {
        engine.setValue("[EffectRack1_EffectUnit1_Effect" + i + "]", "enabled", 0);
    }
    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.beatFx, false);
    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.shiftBeatFx, false);
};

// The BEAT FX CH SELECT switch has three positions: 1, 1&2 and 2. Unlike the
// DDJ-400, the FLX4 has no dedicated note for the middle position: it reports
// the two deck positions as separate switch inputs (CH1 on 0x94/0x10, CH2 on
// 0x95/0x11), so the position has to be derived from the state of both inputs
// rather than from a single message. Deciding from one message alone forces the
// other deck off while its switch input is still on, which leaves 1&2 selecting
// a single deck.
//
// 1&2 routes the FX to both decks. We enable the individual channels rather than
// group_[Master]_enable so the on-screen DECK ASSIGN buttons (bound to the
// per-channel enables) reflect the selection.
PioneerDDJFLX4.beatFxSwitchDeck = [false, false];

//
// Smart CFX
//

// Smart CFX is one switch for every deck ([SmartCFX], src/effects/smartcfx.h):
// on, both FILTER knobs play the Smart CFX preset; off, each deck's own CFX
// (Filter, Crush or Sweep, chosen on the screen) comes back. As on rekordbox,
// SMART CFX turns it on and off and SHIFT + SMART CFX picks the next preset.

PioneerDDJFLX4.smartCfxPressed = function(_channel, _control, value) {
    if (value === 0) { return; }

    script.toggleControl("[SmartCFX]", "enabled");
};

PioneerDDJFLX4.smartCfxShiftPressed = function(_channel, _control, value) {
    if (value === 0) { return; }

    script.triggerControl("[SmartCFX]", "next_preset");
};

PioneerDDJFLX4.smartCfxLight = function(value) {
    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.smartCfx, value > 0);
};

PioneerDDJFLX4.applyBeatFxChannel = function(group) {
    const deck1 = PioneerDDJFLX4.beatFxSwitchDeck[0],
        deck2 = PioneerDDJFLX4.beatFxSwitchDeck[1],
        // Both inputs on, or (for units that report the deck positions as
        // note on/off pairs) both off, means the switch sits in the middle.
        both = deck1 === deck2;

    engine.setValue(group, "group_[Channel1]_enable", both || deck1 ? 1 : 0);
    engine.setValue(group, "group_[Channel2]_enable", both || deck2 ? 1 : 0);
    engine.setValue(group, "group_[Master]_enable", 0);
};

PioneerDDJFLX4.beatFxChannel1 = function(_channel, _control, value, _status, group) {
    PioneerDDJFLX4.beatFxSwitchDeck[0] = value === 0x7f;
    PioneerDDJFLX4.applyBeatFxChannel(group);
};

PioneerDDJFLX4.beatFxChannel2 = function(_channel, _control, value, _status, group) {
    PioneerDDJFLX4.beatFxSwitchDeck[1] = value === 0x7f;
    PioneerDDJFLX4.applyBeatFxChannel(group);
};

//
// Loop IN/OUT ADJUST
//

PioneerDDJFLX4.toggleLoopAdjustIn = function(channel, _control, value, _status, group) {
    if (value === 0 || engine.getValue(group, "loop_enabled") === 0) {
        return;
    }
    PioneerDDJFLX4.loopAdjustIn[channel] = !PioneerDDJFLX4.loopAdjustIn[channel];
    PioneerDDJFLX4.loopAdjustOut[channel] = false;
};

PioneerDDJFLX4.toggleLoopAdjustOut = function(channel, _control, value, _status, group) {
    if (value === 0 || engine.getValue(group, "loop_enabled") === 0) {
        return;
    }
    PioneerDDJFLX4.loopAdjustOut[channel] = !PioneerDDJFLX4.loopAdjustOut[channel];
    PioneerDDJFLX4.loopAdjustIn[channel] = false;
};

// Two signals are sent here so that the light stays lit/unlit in its shift state too
PioneerDDJFLX4.setReloopLight = function(status, value) {
    midi.sendShortMsg(status, 0x4D, value);
    midi.sendShortMsg(status, 0x50, value);
};


PioneerDDJFLX4.setLoopButtonLights = function(status, value) {
    [0x10, 0x11, 0x4E, 0x4C].forEach(function(control) {
        midi.sendShortMsg(status, control, value);
    });
};

PioneerDDJFLX4.startLoopLightsBlink = function(channel, control, status, group) {
    let blink = 0x7F;

    PioneerDDJFLX4.stopLoopLightsBlink(group, control, status);

    PioneerDDJFLX4.timers[group][control] = engine.beginTimer(500, () => {
        blink = 0x7F - blink;

        // When adjusting the loop out position, turn the loop in light off
        if (PioneerDDJFLX4.loopAdjustOut[channel]) {
            midi.sendShortMsg(status, 0x10, 0x00);
            midi.sendShortMsg(status, 0x4C, 0x00);
        } else {
            midi.sendShortMsg(status, 0x10, blink);
            midi.sendShortMsg(status, 0x4C, blink);
        }

        // When adjusting the loop in position, turn the loop out light off
        if (PioneerDDJFLX4.loopAdjustIn[channel]) {
            midi.sendShortMsg(status, 0x11, 0x00);
            midi.sendShortMsg(status, 0x4E, 0x00);
        } else {
            midi.sendShortMsg(status, 0x11, blink);
            midi.sendShortMsg(status, 0x4E, blink);
        }
    });

};

PioneerDDJFLX4.stopLoopLightsBlink = function(group, control, status) {
    PioneerDDJFLX4.timers[group] = PioneerDDJFLX4.timers[group] || {};

    if (PioneerDDJFLX4.timers[group][control] !== undefined) {
        engine.stopTimer(PioneerDDJFLX4.timers[group][control]);
    }
    PioneerDDJFLX4.timers[group][control] = undefined;
    PioneerDDJFLX4.setLoopButtonLights(status, 0x7F);
};

// RELOOP/EXIT: exit an active loop, or jump back into the stored loop.
// With no stored loop (nothing made yet, a fresh track, or only a pending
// loop-in) reloop_toggle does nothing, so start a 4 beat loop here instead.
PioneerDDJFLX4.reloopExit = function(_channel, _control, value, _status, group) {
    if (!value) {
        return;
    }
    const start = engine.getValue(group, "loop_start_position");
    const end = engine.getValue(group, "loop_end_position");
    const hasStoredLoop = start >= 0 && end >= 0 && start <= end;
    if (engine.getValue(group, "loop_enabled") || hasStoredLoop) {
        script.triggerControl(group, "reloop_toggle");
    } else {
        script.triggerControl(group, "beatloop_4_activate");
    }
};

PioneerDDJFLX4.loopToggle = function(value, group, control) {
    const status = group === "[Channel1]" ? 0x90 : 0x91,
        channel = group === "[Channel1]" ? 0 : 1;

    PioneerDDJFLX4.setReloopLight(status, value ? 0x7F : 0x00);

    if (value) {
        PioneerDDJFLX4.stopLoopInPendingBlink(status, group);
        PioneerDDJFLX4.startLoopLightsBlink(channel, control, status, group);
    } else {
        PioneerDDJFLX4.stopLoopLightsBlink(group, control, status);
        PioneerDDJFLX4.loopAdjustIn[channel] = false;
        PioneerDDJFLX4.loopAdjustOut[channel] = false;
    }
};

// loop_enabled stays 0 until OUT is pressed, so we watch the position COs.
PioneerDDJFLX4.loopInPending = function(_value, group) {
    const status = group === "[Channel1]" ? 0x90 : 0x91;

    if (engine.getValue(group, "loop_enabled") > 0) {
        return;
    }

    const inSet = engine.getValue(group, "loop_start_position") >= 0;
    const outSet = engine.getValue(group, "loop_end_position") >= 0;

    if (inSet && !outSet) {
        PioneerDDJFLX4.startLoopInPendingBlink(status, group);
    } else {
        PioneerDDJFLX4.stopLoopInPendingBlink(status, group);
    }
};

PioneerDDJFLX4.startLoopInPendingBlink = function(status, group) {
    PioneerDDJFLX4.stopLoopInPendingBlink(status, group);

    let blink = 0x7F;
    PioneerDDJFLX4.timers[group] = PioneerDDJFLX4.timers[group] || {};
    PioneerDDJFLX4.timers[group]["loopInPending"] = engine.beginTimer(500, () => {
        blink = 0x7F - blink;
        midi.sendShortMsg(status, 0x10, blink);
        midi.sendShortMsg(status, 0x4C, blink);
    });
};

PioneerDDJFLX4.stopLoopInPendingBlink = function(status, group) {
    PioneerDDJFLX4.timers[group] = PioneerDDJFLX4.timers[group] || {};
    if (PioneerDDJFLX4.timers[group]["loopInPending"] !== undefined) {
        engine.stopTimer(PioneerDDJFLX4.timers[group]["loopInPending"]);
        PioneerDDJFLX4.timers[group]["loopInPending"] = undefined;
        midi.sendShortMsg(status, 0x10, 0x7F);
        midi.sendShortMsg(status, 0x4C, 0x7F);
    }
};

//
// CUE/LOOP CALL
//

PioneerDDJFLX4.cueLoopCallLeft = function(_channel, _control, value, _status, group) {
    if (value) {
        if (engine.getValue(group, "loop_enabled") > 0) {
            engine.setValue(group, "loop_scale", 0.5);
        } else {
            engine.setValue(group, "memorycue_prev", 1);
        }
    }
};

PioneerDDJFLX4.cueLoopCallRight = function(_channel, _control, value, _status, group) {
    if (value) {
        if (engine.getValue(group, "loop_enabled") > 0) {
            engine.setValue(group, "loop_scale", 2.0);
        } else {
            engine.setValue(group, "memorycue_next", 1);
        }
    }
};

PioneerDDJFLX4.memoryCueSet = function(_channel, _control, value, _status, group) {
    if (value) {
        engine.setValue(group, "memorycue_set", 1);
    }
};

PioneerDDJFLX4.memoryCueDelete = function(_channel, _control, value, _status, group) {
    if (value) {
        engine.setValue(group, "memorycue_delete", 1);
    }
};

//
// BEAT SYNC
//
// Note that the controller sends different signals for a short press and a long
// press of the same button.
//

PioneerDDJFLX4.syncPressed = function(channel, control, value, status, group) {
    if (engine.getValue(group, "sync_enabled") && value > 0) {
        engine.setValue(group, "sync_enabled", 0);
    } else {
        engine.setValue(group, "beatsync", value);
    }
};

PioneerDDJFLX4.syncLongPressed = function(channel, control, value, status, group) {
    if (value) {
        engine.setValue(group, "sync_enabled", 1);
    }
};

PioneerDDJFLX4.cycleTempoRange = function(_channel, _control, value, _status, group) {
    if (value === 0) { return; } // ignore release

    const currRange = engine.getValue(group, "rateRange");
    let idx = 0;

    for (let i = 0; i < this.tempoRanges.length; i++) {
        if (currRange === this.tempoRanges[i]) {
            // idx get the index of the value in tempoRanges following the currently configured one
            // or cycle back to 0 if the current is the last value of the list.
            idx = (i + 1) % this.tempoRanges.length;
            break;
        }
    }
    engine.setValue(group, "rateRange", this.tempoRanges[idx]);
};

//
// Jog wheels
//

PioneerDDJFLX4.jogTurn = function(channel, _control, value, _status, group) {
    const deckNum = channel + 1;
    // wheel center at 64; <64 rew >64 fwd
    let newVal = value - 64;

    // loop_in / out adjust
    const loopEnabled = engine.getValue(group, "loop_enabled");
    if (loopEnabled > 0) {
        if (PioneerDDJFLX4.loopAdjustIn[channel]) {
            newVal = newVal * PioneerDDJFLX4.loopAdjustMultiply + engine.getValue(group, "loop_start_position");
            engine.setValue(group, "loop_start_position", newVal);
            return;
        }
        if (PioneerDDJFLX4.loopAdjustOut[channel]) {
            newVal = newVal * PioneerDDJFLX4.loopAdjustMultiply + engine.getValue(group, "loop_end_position");
            engine.setValue(group, "loop_end_position", newVal);
            return;
        }
    }

    if (engine.isScratching(deckNum)) {
        engine.scratchTick(deckNum, newVal);
    } else { // fallback
        engine.setValue(group, "jog", newVal * this.bendScale);
    }
};


PioneerDDJFLX4.jogSearch = function(_channel, _control, value, _status, group) {
    const newVal = (value - 64) * PioneerDDJFLX4.fastSeekScale;
    engine.setValue(group, "jog", newVal);
};

// Connection callback for [BiteDJ],vinyl_mode. Maps the CO (1 = Vinyl,
// 0 = CDJ) onto the boolean jogTouch() checks before enabling scratching.
PioneerDDJFLX4.setVinylMode = function(value) {
    PioneerDDJFLX4.vinylMode = value !== 0;
    // Switching to CDJ mid-touch must not leave a deck scratching until the
    // next jog release.
    if (!PioneerDDJFLX4.vinylMode) {
        for (let deckNum = 1; deckNum <= 2; ++deckNum) {
            if (engine.isScratching(deckNum)) {
                engine.scratchDisable(deckNum);
            }
        }
    }
};

PioneerDDJFLX4.jogTouch = function(channel, _control, value) {
    const deckNum = channel + 1;

    // A release always ends the scratch. Loop adjust can be toggled on while
    // the platter is held, and skipping the release then left the deck in
    // scratch mode, held still by a platter nobody is touching.
    if (value === 0) {
        engine.scratchDisable(deckNum);
        return;
    }

    // skip while adjusting the loop points
    if (PioneerDDJFLX4.loopAdjustIn[channel] || PioneerDDJFLX4.loopAdjustOut[channel]) {
        return;
    }

    if (this.vinylMode) {
        engine.scratchEnable(deckNum, 720, 33+1/3, this.alpha, this.beta);
    }
};

//
// Shift button
//

PioneerDDJFLX4.shiftPressed = function(channel, _control, value, _status, _group) {
    PioneerDDJFLX4.shiftButtonDown[channel] = value === 0x7F;
};


//
// Tempo sliders
//
// The tempo option in Mixxx's deck preferences determine whether down/up
// increases/decreases the rate. Therefore it must be inverted here so that the
// UI and the control sliders always move in the same direction.
//

PioneerDDJFLX4.tempoSliderMSB = function(channel, control, value, status, group) {
    PioneerDDJFLX4.highResMSB[group].tempoSlider = value;
};

PioneerDDJFLX4.tempoSliderLSB = function(channel, control, value, status, group) {
    const fullValue = (PioneerDDJFLX4.highResMSB[group].tempoSlider << 7) + value;

    engine.setValue(
        group,
        "rate",
        1 - (fullValue / 0x2000)
    );
};

//
// Beat Jump mode
//
// Note that when we increase/decrease the sizes on the pad buttons, we use the
// value of pad 2 as an upper/lower limit beyond which we don't allow further
// increasing/decreasing of all the values. The scaled sizes are the pads'
// own, so the screen shows them and they survive a reboot like any other.
//

PioneerDDJFLX4.beatjumpPadPressed = function(_channel, control, value, _status, group) {
    if (value === 0) {
        return;
    }
    // The engine also sets beatjump_size to the pad's amount, as this did.
    script.triggerControl(group, "beatjump_pad" + PioneerDDJFLX4.beatjumpPadForControl(control) + "_activate");
};

PioneerDDJFLX4.scaleBeatjumpPads = function(group, factor) {
    for (let pad = 1; pad <= PioneerDDJFLX4.beatjumpPadCount; pad++) {
        const key = "beatjump_pad" + pad + "_size";
        engine.setValue(group, key, engine.getValue(group, key) * factor);
    }
    engine.setValue(group, "beatjump_size", Math.abs(engine.getValue(group, "beatjump_pad2_size")));
};

PioneerDDJFLX4.increaseBeatjumpSizes = function(_channel, control, value, _status, group) {
    if (value === 0 || Math.abs(engine.getValue(group, "beatjump_pad2_size")) * 16 > 16) {
        return;
    }
    PioneerDDJFLX4.scaleBeatjumpPads(group, 16);
};

PioneerDDJFLX4.decreaseBeatjumpSizes = function(_channel, control, value, _status, group) {
    if (value === 0 || Math.abs(engine.getValue(group, "beatjump_pad2_size")) / 16 < 1/16) {
        return;
    }
    PioneerDDJFLX4.scaleBeatjumpPads(group, 1 / 16);
};

//
// Sampler mode
//

PioneerDDJFLX4.samplerPlayOutputCallbackFunction = function(value, group, _control) {
    if (value === 1) {
        const curPad = group.match(script.samplerRegEx)[1];
        let deckIndex = 0;
        let padIndex = 0;

        if (curPad >=1 && curPad <= 4) {
            deckIndex = 0;
            padIndex = curPad - 1;
        } else if (curPad >=5 && curPad <= 8) {
            deckIndex = 2;
            padIndex = curPad - 5;
        } else if (curPad >=9 && curPad <= 12) {
            deckIndex = 0;
            padIndex = curPad - 5;
        } else if (curPad >=13 && curPad <= 16) {
            deckIndex = 2;
            padIndex = curPad - 9;
        }

        PioneerDDJFLX4.startSamplerBlink(
            0x97 + deckIndex,
            0x30 + padIndex,
            group);
    }
};

PioneerDDJFLX4.padModeKeyPressed = function(_channel, _control, value, _status, _group) {
    const deck = (_status === 0x90 ? PioneerDDJFLX4.lights.deck1 : PioneerDDJFLX4.lights.deck2);

    if (_control === 0x1B) {
        PioneerDDJFLX4.toggleLight(deck.hotcueMode, true);
    } else if (_control === 0x69) {
        PioneerDDJFLX4.toggleLight(deck.keyboardMode, true);
    } else if (_control === 0x1E) {
        PioneerDDJFLX4.toggleLight(deck.padFX1Mode, true);
    } else if (_control === 0x6B) {
        PioneerDDJFLX4.toggleLight(deck.padFX2Mode, true);
    } else if (_control === 0x20) {
        PioneerDDJFLX4.toggleLight(deck.beatJumpMode, true);
    } else if (_control === 0x6D) {
        PioneerDDJFLX4.toggleLight(deck.beatLoopMode, true);
    } else if (_control === 0x22) {
        PioneerDDJFLX4.toggleLight(deck.samplerMode, true);
    } else if (_control === 0x6F) {
        PioneerDDJFLX4.toggleLight(deck.keyShiftMode, true);
    }
};

PioneerDDJFLX4.samplerPadPressed = function(_channel, _control, value, _status, group) {
    if (engine.getValue(group, "track_loaded")) {
        engine.setValue(group, "cue_gotoandplay", value);
    } else {
        engine.setValue(group, "LoadSelectedTrack", value);
    }
};

PioneerDDJFLX4.samplerPadShiftPressed = function(_channel, _control, value, _status, group) {
    if (engine.getValue(group, "play")) {
        engine.setValue(group, "cue_gotoandstop", value);
    } else if (engine.getValue(group, "track_loaded")) {
        engine.setValue(group, "eject", value);
    }
};

PioneerDDJFLX4.startSamplerBlink = function(channel, control, group) {
    let val = 0x7f;

    PioneerDDJFLX4.stopSamplerBlink(channel, control);
    PioneerDDJFLX4.timers[channel][control] = engine.beginTimer(250, () => {
        val = 0x7f - val;

        // blink the appropriate pad
        midi.sendShortMsg(channel, control, val);
        // also blink the pad while SHIFT is pressed
        midi.sendShortMsg((channel+1), control, val);

        const isPlaying = engine.getValue(group, "play") === 1;

        if (!isPlaying) {
            // kill timer
            PioneerDDJFLX4.stopSamplerBlink(channel, control);
            // set the pad LED to ON
            midi.sendShortMsg(channel, control, 0x7f);
            // set the pad LED to ON while SHIFT is pressed
            midi.sendShortMsg((channel+1), control, 0x7f);
        }
    });
};

PioneerDDJFLX4.stopSamplerBlink = function(channel, control) {
    PioneerDDJFLX4.timers[channel] = PioneerDDJFLX4.timers[channel] || {};

    if (PioneerDDJFLX4.timers[channel][control] !== undefined) {
        engine.stopTimer(PioneerDDJFLX4.timers[channel][control]);
        PioneerDDJFLX4.timers[channel][control] = undefined;
    }
};


PioneerDDJFLX4.toggleQuantize = function(_channel, _control, value, _status, group) {
    if (value) {
        script.toggleControl(group, "quantize");
    }
};

PioneerDDJFLX4.quickJumpForward = function(_channel, _control, value, _status, group) {
    if (value) {
        engine.setValue(group, "beatjump", PioneerDDJFLX4.quickJumpSize);
    }
};

PioneerDDJFLX4.quickJumpBack = function(_channel, _control, value, _status, group) {
    if (value) {
        engine.setValue(group, "beatjump", -PioneerDDJFLX4.quickJumpSize);
    }
};

//
// Shutdown
//

PioneerDDJFLX4.shutdown = function() {
    // reset vumeter
    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.deck1.vuMeter, false);
    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.deck2.vuMeter, false);

    // housekeeping
    // turn off all Sampler LEDs
    for (var i = 0; i <= 7; ++i) {
        midi.sendShortMsg(0x97, 0x30 + i, 0x00);    // Deck 1 pads
        midi.sendShortMsg(0x98, 0x30 + i, 0x00);    // Deck 1 pads with SHIFT
        midi.sendShortMsg(0x99, 0x30 + i, 0x00);    // Deck 2 pads
        midi.sendShortMsg(0x9A, 0x30 + i, 0x00);    // Deck 2 pads with SHIFT
    }
    // turn off all Hotcue LEDs
    for (i = 0; i <= 7; ++i) {
        midi.sendShortMsg(0x97, 0x00 + i, 0x00);    // Deck 1 pads
        midi.sendShortMsg(0x98, 0x00 + i, 0x00);    // Deck 1 pads with SHIFT
        midi.sendShortMsg(0x99, 0x00 + i, 0x00);    // Deck 2 pads
        midi.sendShortMsg(0x9A, 0x00 + i, 0x00);    // Deck 2 pads with SHIFT
    }

    // turn off loop in and out lights
    PioneerDDJFLX4.setLoopButtonLights(0x90, 0x00);
    PioneerDDJFLX4.setLoopButtonLights(0x91, 0x00);

    // turn off reloop lights
    PioneerDDJFLX4.setReloopLight(0x90, 0x00);
    PioneerDDJFLX4.setReloopLight(0x91, 0x00);

    // stop any flashing lights
    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.beatFx, false);
    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.shiftBeatFx, false);
    PioneerDDJFLX4.toggleLight(PioneerDDJFLX4.lights.smartCfx, false);

    // stop the keepalive timer
    engine.stopTimer(PioneerDDJFLX4.keepAliveTimer);
};
