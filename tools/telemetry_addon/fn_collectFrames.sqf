if (!hasInterface) exitWith {};

[] spawn {
    waitUntil { !isNull player && {time > 3} };
    if (!isNil "A3PERF_heavyFrameHandler") exitWith {};

    A3PERF_heavyFrameTimes = [];
    A3PERF_heavyFrameClock = [];
    A3PERF_heavyFrameNumber = -1;
    A3PERF_heavyFrameHandler = addMissionEventHandler ["EachFrame", {
        private _now = systemTimeUTC;
        private _frame = diag_frameNo;
        private _deltaMs = diag_deltaTime * 1000;
        if (A3PERF_heavyFrameClock isEqualTo [] || {_frame != A3PERF_heavyFrameNumber + 1} || {_deltaMs <= 0}) then {
            A3PERF_heavyFrameTimes = [];
        } else {
            if (A3PERF_heavyFrameTimes isEqualTo []) then {
                // diag_deltaTime measures the frame that ended at this callback.
                A3PERF_heavyBatchStart = A3PERF_heavyFrameClock;
                A3PERF_heavyBatchStartTick = diag_tickTime - diag_deltaTime;
            };
            A3PERF_heavyFrameTimes pushBack (_deltaMs toFixed 3);
            if (count A3PERF_heavyFrameTimes >= 64 || {diag_tickTime - A3PERF_heavyBatchStartTick >= 0.5}) then {
                diag_log format [
                    "A3PERF_HEAVY_FRAMES: start=%1 end=%2 ms=%3",
                    A3PERF_heavyBatchStart joinString ",",
                    _now joinString ",",
                    A3PERF_heavyFrameTimes joinString ","
                ];
                A3PERF_heavyFrameTimes = [];
            };
        };
        A3PERF_heavyFrameClock = _now;
        A3PERF_heavyFrameNumber = _frame;
    }];

    diag_log "A3PERF_TELEMETRY_READY";
};
