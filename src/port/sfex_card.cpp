/* sfex2p-port: ver sfex_card.h */
#include "sfex_card.h"

#include <cstdio>
#include <cstring>

#ifdef _WIN32
#include <string>
#include <windows.h>

namespace {
const wchar_t kKey[] = L"Software\\Microsoft\\DirectX\\UserGpuPreferences";
const wchar_t kAgain[] = L"SFEX_CARD_REOPENED";

std::wstring program()
{
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), (DWORD)path.size()));
    return path;
}
}  // namespace

int sfex_card_set(const char* choice)
{
    const int want = choice && !std::strcmp(choice, "integrated") ? 1 : choice && !std::strcmp(choice, "dedicated") ? 2 : 0;
    const std::wstring name = program();
    HKEY key;
    if (name.empty() || RegCreateKeyExW(HKEY_CURRENT_USER, kKey, 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return 0;
    wchar_t now[64] = L"";
    DWORD size = sizeof now - sizeof now[0], type = 0;
    const bool had = RegQueryValueExW(key, name.c_str(), nullptr, &type, (BYTE*)now, &size) == ERROR_SUCCESS && type == REG_SZ;
    const wchar_t* const text = want == 1 ? L"GpuPreference=1;" : L"GpuPreference=2;";
    int changed = 0;
    if (!want) {
        /* Solo se quita lo que elige una tarjeta: "decide Windows" (0) queda como estaba. */
        if (had && (!std::wcscmp(now, L"GpuPreference=1;") || !std::wcscmp(now, L"GpuPreference=2;")))
            changed = RegDeleteValueW(key, name.c_str()) == ERROR_SUCCESS;
    } else if (!had || std::wcscmp(now, text)) {
        changed = RegSetValueExW(key, name.c_str(), 0, REG_SZ, (const BYTE*)text, (DWORD)((std::wcslen(text) + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return changed;
}

int sfex_card_reopen(void)
{
    wchar_t seen[4];
    if (GetEnvironmentVariableW(kAgain, seen, 4)) return -1;       /* una vez basta */
    SetEnvironmentVariableW(kAgain, L"1");
    std::wstring line = GetCommandLineW();
    STARTUPINFOW start = {};
    PROCESS_INFORMATION child = {};
    start.cb = sizeof start;
    if (!CreateProcessW(program().c_str(), line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &start, &child)) return -1;
    DWORD code = 0;
    WaitForSingleObject(child.hProcess, INFINITE);
    GetExitCodeProcess(child.hProcess, &code);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return (int)code;
}
#else
int sfex_card_set(const char*) { return 0; }
int sfex_card_reopen(void) { return -1; }
#endif
