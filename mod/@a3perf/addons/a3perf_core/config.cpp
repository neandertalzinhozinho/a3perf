class CfgPatches {
    class a3perf_core {
        name = "A3Perf Core";
        units[] = {};
        weapons[] = {};
        requiredVersion = 2.0;
        requiredAddons[] = {
            "Intercept_Core"
        };
        author = "A3Perf";
        version = 1.0;
    };
};

class Intercept {
    class a3perf {
        class a3perf {
            pluginName = "a3perf";
        };
    };
};

class CfgFunctions {
    class A3Perf {
        class Core {
            file = "\a3perf\core";
            class runBenchmark {};
        };
    };
};
