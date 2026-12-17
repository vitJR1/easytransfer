// Runs all registered tests. Usage: easytransfer_tests [name-substring]
#include <windows.h>

#include <cstdio>
#include <cstring>

#include "check.h"
#include "core/util.h"
#include "net/socket.h"

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    et::NetInit net;
    int passed = 0, failed = 0;
    for (const check::TestCase& tc : check::Registry()) {
        if (argc > 1 && !strstr(tc.name, argv[1])) continue;
        const double t0 = et::NowSeconds();
        try {
            tc.fn();
            ++passed;
            printf("  ok    %-48s %6.2f s\n", tc.name, et::NowSeconds() - t0);
        } catch (const std::exception& e) {
            ++failed;
            printf("  FAIL  %s\n        %s\n", tc.name, e.what());
        }
        fflush(stdout);
    }
    printf("\n%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
