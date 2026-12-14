// A3Perf Heavy Combat Autotest (Altis Airfield):
// 600 IA em combate ativo (60 grupos x10, West vs East) + 20 blindados com tripulacao + carga SQF realista.
// Unidades imortais com municao recarregada para manter carga constante e reproduzivel em testes A/B.
if (!isServer) exitWith {};

player allowDamage false;
player setCaptive true;
player setDir 0;

private _center = [14600, 16750, 0];
private _westGrpClasses = ["B_Soldier_F", "B_Soldier_AR_F", "B_Soldier_GL_F", "B_Soldier_AT_F"];
private _eastGrpClasses = ["O_Soldier_F", "O_Soldier_AR_F", "O_Soldier_GL_F", "O_Soldier_AT_F"];

// 20 grupos West (sul) vs 20 grupos East (norte) = 400 soldados em combate direto
for "_g" from 0 to 19 do {
    private _gxW = 14150 + (_g % 10) * 100;
    private _gyW = 16500 + (floor (_g / 10)) * 45;
    private _grpW = createGroup [west, true];
    for "_i" from 0 to 9 do {
        private _cls = _westGrpClasses select (_i % 4);
        private _u = _grpW createUnit [_cls, [_gxW + (_i % 5) * 4, _gyW + (floor (_i / 5)) * 4, 0], [], 0, "NONE"];
        _u allowDamage false;
        _u allowFleeing 0;
        _u setSkill 0.6;
    };
    _grpW setBehaviour "COMBAT";
    _grpW setCombatMode "RED";
    private _wpW = _grpW addWaypoint [[_gxW, 16950, 0], 40];
    _wpW setWaypointType "SAD";

    private _gxE = 14150 + (_g % 10) * 100;
    private _gyE = 16980 + (floor (_g / 10)) * 45;
    private _grpE = createGroup [east, true];
    for "_i" from 0 to 9 do {
        private _cls = _eastGrpClasses select (_i % 4);
        private _u = _grpE createUnit [_cls, [_gxE + (_i % 5) * 4, _gyE + (floor (_i / 5)) * 4, 0], [], 0, "NONE"];
        _u allowDamage false;
        _u allowFleeing 0;
        _u setSkill 0.6;
    };
    _grpE setBehaviour "COMBAT";
    _grpE setCombatMode "RED";
    private _wpE = _grpE addWaypoint [[_gxE, 16550, 0], 40];
    _wpE setWaypointType "SAD";
};

// 6 blindados West + 6 blindados East com tripulacao ativa (PhysX + armas pesadas)
private _wVehs = ["B_APC_Wheeled_01_cannon_F", "B_MBT_01_cannon_F"];
private _eVehs = ["O_APC_Wheeled_02_rcws_v2_F", "O_MBT_02_cannon_F"];
for "_v" from 0 to 5 do {
    private _vx = 14200 + _v * 90;
    private _vw = createVehicle [_wVehs select (_v % 2), [_vx, 16460, 0], [], 0, "NONE"];
    _vw allowDamage false;
    createVehicleCrew _vw;
    { _x allowDamage false; _x allowFleeing 0; } forEach crew _vw;
    (group driver _vw) setBehaviour "COMBAT";
    (group driver _vw) setCombatMode "RED";
    private _wpVW = (group driver _vw) addWaypoint [[_vx, 16920, 0], 30];
    _wpVW setWaypointType "SAD";

    private _ve = createVehicle [_eVehs select (_v % 2), [_vx, 17080, 0], [], 0, "NONE"];
    _ve allowDamage false;
    createVehicleCrew _ve;
    { _x allowDamage false; _x allowFleeing 0; } forEach crew _ve;
    (group driver _ve) setBehaviour "COMBAT";
    (group driver _ve) setCombatMode "RED";
    private _wpVE = (group driver _ve) addWaypoint [[_vx, 16580, 0], 30];
    _wpVE setWaypointType "SAD";
};

// Carga SQF realista (simula mods de IA/HUD/sensores)
for "_s" from 1 to 24 do {
    [_s] spawn {
        params ["_idx"];
        while {true} do {
            private _cnt = 0;
            {
                if ((_x distance2D [14600, 16750]) < 600) then { _cnt = _cnt + 1; };
            } forEach allUnits;
            sleep (0.15 + (_idx % 5) * 0.05);
        };
    };
};

// Recarrega municao a cada 15s para manter tiroteio continuo
[] spawn {
    while {true} do {
        sleep 15;
        { _x setVehicleAmmo 1; } forEach vehicles;
        {
            private _m = currentMagazine _x;
            if (_m != "") then { _x addMagazine _m; };
        } forEach allUnits;
    };
};

diag_log format ["A3PERF_HEAVY: init.sqf spawnou %1 unidades, %2 veiculos, %3 grupos", count allUnits, count vehicles, count allGroups];

[] spawn {
    waitUntil { time > 3 };
    diag_log format ["A3PERF_HEAVY_LIVE: time=%1 fps=%2 units=%3", time, diag_fps, count allUnits];
    if (isNil "A3PERF_heavyFrameHandler") then {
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
    };
    while {true} do {
        sleep 10;
        diag_log format ["A3PERF_HEAVY_TICK: time=%1 fps=%2 fpsMin=%3 units=%4", round time, round diag_fps, round diag_fpsMin, count allUnits];
    };
};
