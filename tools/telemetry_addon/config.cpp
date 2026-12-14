class CfgPatches {
    class A3Perf_Telemetry {
        name = "A3Perf Frame Telemetry";
        requiredVersion = 2.00;
        requiredAddons[] = {"A3_Functions_F"};
        units[] = {};
        weapons[] = {};
    };
};

class CfgFunctions {
    class A3Perf {
        class Telemetry {
            file = "\a3perf_telemetry";
            class collectFrames {
                postInit = 1;
            };
        };
    };
};
