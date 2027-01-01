/* sfex2p-port: the notice of a new version. When the game opens, a thread asks GitHub for the
 * last release of this project (drafts and test ones are never the last). If it is newer than this one,
 * it is said on screen and in the F1 menu, which opens the page of the release in the browser.
 * Nothing is downloaded or changed. Without internet, or if GitHub says something else, nothing is said:
 * only the log has it. It is turned off in SYSTEM ("updates.check" in settings.toml). */
#include "sfex_update.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sfex_log.h"
#include "sfex_osd.h"
#include "sfex_sdl.h"

#define PAGE "https://github.com/LetramChi/sfex2p-port/releases/latest"
#define MOST (256 * 1024)

static char s_version[16];
static int s_there;             /* s_version is written: 1 */

/* "0.1.10": three numbers and nothing else */
static int number(const char* s, int* out)
{
    int a, b, c, n = 0;
    if (sscanf(s, "%3d.%3d.%3d%n", &a, &b, &c, &n) != 3 || s[n] || a < 0 || b < 0 || c < 0) return 0;
    *out = a * 1000000 + b * 1000 + c;
    return 1;
}

int sfex_update_read(const char* answer, const char* mine, char* out, int cap)
{
    const char* p = strstr(answer, "\"tag_name\"");
    int theirs, ours, n = 0;
    char tag[16];

    if (!p) return 0;
    for (p += 10; *p == ' ' || *p == ':'; p++) {}
    if (*p++ != '"' || *p++ != 'v') return 0;
    while (*p && *p != '"' && n < (int)sizeof tag - 1) tag[n++] = *p++;
    tag[n] = 0;
    if (*p != '"' || !number(tag, &theirs) || !number(mine, &ours) || theirs <= ours) return 0;
    snprintf(out, (size_t)cap, "%s", tag);
    return 1;
}

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>

/* The answer, to be freed; NULL if it did not come whole. */
static char* ask(int* status)
{
    const HMODULE lib = LoadLibraryA("winhttp.dll");
#define USES(name) __typeof__(name)* p##name = lib ? (void*)GetProcAddress(lib, #name) : NULL
    USES(WinHttpOpen); USES(WinHttpConnect); USES(WinHttpOpenRequest); USES(WinHttpSetTimeouts); USES(WinHttpSendRequest);
    USES(WinHttpReceiveResponse); USES(WinHttpQueryHeaders); USES(WinHttpReadData); USES(WinHttpCloseHandle);
    const char* const test = getenv("SFEX_UPDATE_PORT");        /* tests: a server in this PC */
    HINTERNET all, at = NULL, req = NULL;
    DWORD code = 0, size = sizeof code, got = 0;
    int n = 0, whole = 0;
    char* to = NULL;

    if (!pWinHttpOpen || !(all = pWinHttpOpen(L"sfex2plus", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0))) return NULL;
    pWinHttpSetTimeouts(all, 8000, 8000, 8000, 8000);
    if ((at = pWinHttpConnect(all, test ? L"127.0.0.1" : L"api.github.com", test ? (INTERNET_PORT)atoi(test) : 443, 0)) &&
        (req = pWinHttpOpenRequest(at, L"GET", L"/repos/LetramChi/sfex2p-port/releases/latest", NULL, NULL, NULL,
                                   test ? 0 : WINHTTP_FLAG_SECURE)) &&
        pWinHttpSendRequest(req, NULL, 0, NULL, 0, 0, 0) && pWinHttpReceiveResponse(req, NULL)) {
        pWinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &code, &size, NULL);
        if (code == 200 && (to = malloc(MOST)))
            while (n < MOST - 1 && pWinHttpReadData(req, to + n, (DWORD)(MOST - 1 - n), &got)) {
                if (!got) { whole = 1; break; }
                n += (int)got;
            }
        if (to) to[n] = 0;
    }
    if (req) pWinHttpCloseHandle(req);
    if (at) pWinHttpCloseHandle(at);
    pWinHttpCloseHandle(all);
    *status = (int)code;
    if (!whole) { free(to); to = NULL; }
    return to;
}

static DWORD WINAPI looks(void* unused)
{
    int status = 0;
    char version[16];
    char* const answer = ask(&status);

    (void)unused;
    if (!answer) sfex_logf("sfex: new versions: not known (answer %d)\n", status);
    else if (!sfex_update_read(answer, SFEX_VERSION, version, sizeof version)) sfex_logf("sfex: version %s, there is no newer one\n", SFEX_VERSION);
    else {
        sfex_logf("sfex: version %s, and %s is out\n", SFEX_VERSION, version);
        memcpy(s_version, version, sizeof s_version);
        __atomic_store_n(&s_there, 1, __ATOMIC_RELEASE);
    }
    free(answer);
    return 0;
}

void sfex_update_begin(void)
{
    static int once;
    HANDLE t;
    if (once++) return;
    if ((t = CreateThread(NULL, 1 << 18, looks, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL))) CloseHandle(t);
}
#else
void sfex_update_begin(void) {}             /* there are no releases for other systems yet */
#endif

const char* sfex_update_version(void) { return __atomic_load_n(&s_there, __ATOMIC_ACQUIRE) ? s_version : NULL; }

void sfex_update_frame(void)
{
    static int said;
    char text[80];
    if (said || !sfex_update_version()) return;
    said = 1;
    snprintf(text, sizeof text, "Version %s is out: press F1", s_version);
    host_osd_tell(text, 8000);
}

int sfex_update_open(void) { return SDL_OpenURL(PAGE); }
