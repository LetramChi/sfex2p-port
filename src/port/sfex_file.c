/* sfex2p-port: guardar sin riesgo. Se escribe al lado, con otro nombre, se espera a que
 * este en el disco y recien ahi ocupa el lugar del anterior: un corte de luz deja el viejo
 * o el nuevo, nunca uno a medias. */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1
#endif
#include "sfex_file.h"

#include <stdint.h>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>

int sfex_write_file(const char* path, const void* data, size_t size)
{
    static volatile LONG serial;
    wchar_t to[1024], tmp[1100];
    const uint8_t* p = data;
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, to, 1024)) return 0;
    _snwprintf(tmp, 1100, L"%ls.%lu-%ld.tmp", to, GetCurrentProcessId(), InterlockedIncrement(&serial));
    const HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    int ok = 1;
    while (ok && size) {
        DWORD done = 0;
        const DWORD part = size > 1u << 20 ? 1u << 20 : (DWORD)size;
        ok = WriteFile(f, p, part, &done, NULL) && done == part;
        p += part;
        size -= part;
    }
    ok = ok && FlushFileBuffers(f);
    if (!CloseHandle(f)) ok = 0;
    /* Un antivirus o un respaldo pueden tener abierto el anterior un momento. */
    for (int i = 0; ok; i++) {
        if (MoveFileExW(tmp, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 1;
        const DWORD why = GetLastError();
        if (i == 10 || (why != ERROR_SHARING_VIOLATION && why != ERROR_ACCESS_DENIED)) break;
        Sleep(10);
    }
    DeleteFileW(tmp);
    return 0;
}
#else
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

int sfex_write_file(const char* path, const void* data, size_t size)
{
    static _Atomic unsigned serial;
    char tmp[1100];
    const uint8_t* p = data;
    if ((size_t)snprintf(tmp, sizeof tmp, "%s.%ld-%u.tmp", path, (long)getpid(), ++serial) >= sizeof tmp) return 0;
    const int f = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (f < 0) return 0;
    int ok = 1;
    while (ok && size) {
        const ssize_t n = write(f, p, size);
        if (n < 0 && errno == EINTR) continue;
        ok = n > 0;
        if (ok) { p += n; size -= (size_t)n; }
    }
    ok = ok && fsync(f) == 0;
    if (close(f) != 0) ok = 0;
    if (ok && rename(tmp, path) == 0) {
        /* Que el cambio de nombre tambien quede en el disco. */
        char* const slash = strrchr(tmp, '/');
        if (slash) slash[slash == tmp] = 0;
        const int d = open(slash ? tmp : ".", O_RDONLY | O_CLOEXEC);
        if (d >= 0) { (void)fsync(d); close(d); }
        return 1;
    }
    unlink(tmp);
    return 0;
}
#endif
