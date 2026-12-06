/*
    A3Perf Standardized Benchmark (200+ AI Combat, Fixed Camera, 60s)
    Usage in Debug Console (SP / Editor / Local Multi-Core Server):
        [] spawn A3Perf_fnc_runBenchmark;
*/
params [["_durationSec", 60, [0]], ["_groupsPerSide", 13, [0]]];

if (isServer) then {
    private _center = getPos player;
    if (_center isEqualTo [0,0,0]) then { _center = [14600, 16700, 0]; }; // Altis Airport default

    systemChat format ["[A3Perf Benchmark] Spawning %1 BLUFOR + %1 OPFOR groups (~%2 AI)...", _groupsPerSide, _groupsPerSide * 16];

    for "_i" from 0 to (_groupsPerSide - 1) do {
        private _angle = (_i / _groupsPerSide) * 360;
        private _pWest = _center getPos [320 + (_i mod 3) * 70, _angle];
        private _pEast = _center getPos [380 + (_i mod 3) * 70, _angle + 180];

        private _gW = [_pWest, west, 8] call BIS_fnc_spawnGroup;
        private _gE = [_pEast, east, 8] call BIS_fnc_spawnGroup;

        private _wpW = _gW addWaypoint [_center, 80];
        _wpW setWaypointType "SAD";
        _wpW setWaypointBehaviour "COMBAT";

        private _wpE = _gE addWaypoint [_center, 80];
        _wpE setWaypointType "SAD";
        _wpE setWaypointBehaviour "COMBAT";
    };
};

if (hasInterface) then {
    private _camPos = (getPosATL player) vectorAdd [0, -140, 65];
    private _cam = "camera" camCreate _camPos;
    _cam cameraEffect ["internal", "back"];
    _cam camSetTarget (getPosATL player);
    _cam camCommit 0;

    private _samples = [];
    private _tEnd = diag_tickTime + _durationSec;
    systemChat format ["[A3Perf Benchmark] Running for %1s (camera locked)...", _durationSec];

    while {diag_tickTime < _tEnd} do {
        private _fps = diag_fps;
        _samples pushBack _fps;
        private _rem = round (_tEnd - diag_tickTime);
        if (!isNil "a3perfStatus") then {
            private _st = a3perfStatus;
            hintSilent format [
                "A3Perf Benchmark (%1s restantes)\nFPS: %2 | Frame: %3 ms (p95: %4 ms)\nCPU: %5%% | Culled: %6/%7 | VD: %8m\nModo: %9",
                _rem,
                (_st select 0) toFixed 1,
                (_st select 1) toFixed 2,
                (_st select 2) toFixed 2,
                (_st select 3) toFixed 1,
                round (_st select 5),
                round (_st select 4),
                round (_st select 6),
                _st select 7
            ];
        } else {
            hintSilent format ["A3Perf Benchmark (%1s restantes)\nFPS: %2", _rem, _fps toFixed 1];
        };
        sleep 1;
    };

    _cam cameraEffect ["terminate", "back"];
    camDestroy _cam;

    private _sum = 0;
    private _min = 9999;
    { _sum = _sum + _x; if (_x < _min) then { _min = _x; }; } forEach _samples;
    private _avg = _sum / ((count _samples) max 1);

    private _report = format [
        "[A3Perf Benchmark DONE] Duration=%1s | AvgFPS=%2 | MinFPS=%3 | TotalUnits=%4",
        _durationSec, _avg toFixed 1, _min toFixed 1, count allUnits
    ];
    diag_log text _report;
    systemChat _report;
    hint _report;
};
