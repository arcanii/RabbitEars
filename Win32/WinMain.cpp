// SPDX-License-Identifier: GPL-3.0-or-later
// RabbitEars — Win32 GUI entry point. Trivial: all real work is in runApp().
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdlib>
#include <cwchar>
#include <filesystem>

#include "ui/MainWindow.h"

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR lpCmdLine, int nCmdShow) {
    // The ONLY command-line flag: the Windows Scheduled Task registered by
    // platform/WakeScheduler passes --scheduled-wake when it wakes the machine for a
    // recording. It tells runApp this launch is unattended (don't steal focus, don't sit
    // at a modal Terms re-prompt). A plain substring test is enough — the flag is ours and
    // the app takes no other arguments.
    const bool scheduledWake = lpCmdLine && wcsstr(lpCmdLine, L"--scheduled-wake") != nullptr;
    // --restart marks a self-relaunch: it tells runApp to WAIT for the outgoing instance to release
    // the single-instance mutex instead of bouncing. No feature launches it today (the language
    // switch now applies live, no restart), but the facility is kept for any future self-restart.
    const bool restart = lpCmdLine && wcsstr(lpCmdLine, L"--restart") != nullptr;
    // A relative RABBITEARS_DATA_DIR (a development profile) would be read against whatever folder the app is
    // in when it is next read — and Open File moves that. Pin it before anything reads it.
    if (const wchar_t* dd = _wgetenv(L"RABBITEARS_DATA_DIR"); dd && *dd && std::filesystem::path(dd).is_relative()) {
        std::error_code ec;
        const std::wstring abs = std::filesystem::absolute(dd, ec).wstring();
        if (!ec) _wputenv_s(L"RABBITEARS_DATA_DIR", abs.c_str());
    }
    return rabbitears::runApp(hInst, nCmdShow, scheduledWake, restart);
}
