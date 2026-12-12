// A3Perf autotest (Altis): spawna 240 IA em 24 grupos (3 lados) em alerta, frente a frente.
// Objetivo: exercitar WorldUpdateSens/AiBrainUpdSens (EXP-1) sem intervencao humana.
if (!isServer) exitWith {};
private _sides = [west, east, independent];
private _classes = ["B_Soldier_F", "O_Soldier_F", "I_Soldier_F"];
for "_g" from 1 to 24 do {
    private _side = _sides select (_g % 3);
    private _cls = _classes select (_g % 3);
    private _grp = createGroup _side;
    private _cx = 13500 + ((_g % 6) - 2.5) * 140;
    private _cy = 18000 + (floor (_g / 6) - 1.5) * 180;
    for "_i" from 1 to 10 do {
        private _wx = _cx + (_i - 5) * 3;
        private _wy = _cy + (_i % 3) * 2;
        private _u = _grp createUnit [_cls, [_wx, _wy, getTerrainHeight [_wx, _wy]], [], 0, "NONE"];
        _u allowFleeing 0;
        _u setBehaviour "AWARE";
    };
    _grp setBehaviour "AWARE";
};
player allowDamage false;
player setCaptive true;
diag_log format ["A3PERF_AUTOTEST: init.sqf spawnou %1 unidades (24 grupos x10)", count allUnits];
