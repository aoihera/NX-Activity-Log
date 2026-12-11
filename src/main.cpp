#include "app.h"
extern "C" {
u32 __nx_fs_num_sessions = 1;
}
int main() {
    Result rc = accountInitialize(AccountServiceType_System);
    if (R_FAILED(rc))
        rc = accountInitialize(AccountServiceType_Application);
    int result = 0;
    {
        lean::App app;
        if (app.init())
            app.run();
        else {
            consoleInit(nullptr);
            printf(
                "NX Activity Log Lean could not initialize the display or system fonts.\nPress + to exit.\n");
            PadState pad;
            padConfigureInput(1, HidNpadStyleSet_NpadStandard);
            padInitializeDefault(&pad);
            while (appletMainLoop()) {
                padUpdate(&pad);
                if (padGetButtonsDown(&pad) & HidNpadButton_Plus)
                    break;
                consoleUpdate(nullptr);
            }
            consoleExit(nullptr);
            result = 1;
        }
    }
    if (R_SUCCEEDED(rc))
        accountExit();
    return result;
}
