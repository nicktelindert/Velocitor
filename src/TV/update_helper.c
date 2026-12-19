/* Standalone Windows updater. No game DLLs may be loaded during replacement.
   The parent sets the installation directory as our working directory. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "miniz.h"

typedef struct {
    WCHAR path[MAX_PATH], staged[48], backup[48];
    int installed, backed_up;
} UpdateFile;

static int allowed_path(WCHAR *path)
{
    /* The release contains only root binaries, version.txt and assets/. */
    size_t len = wcslen(path);
    if (!len || wcspbrk(path, L"\\:*?\"<>|") || path[0] == L'/' || path[len-1] == L'.'
        || path[len-1] == L' ' || wcsstr(path, L"//")) return 0;
    if (!wcschr(path, L'/'))
        return !wcscmp(path, L"velocitor.exe") || !wcscmp(path, L"velocitor-update.exe")
            || !wcscmp(path, L"version.txt") || (len > 4 && !_wcsicmp(path + len - 4, L".dll"));
    if (wcsncmp(path, L"assets/", 7)) return 0;
    for (WCHAR *p = path; *p; ++p) {
        if (*p != L'/') continue;
        if (p[-1] == L'.' || p[-1] == L' ') return 0;
        *p = L'\\';
    }
    return 1;
}

static int ensure_parents(WCHAR *path)
{
    for (WCHAR *p = path; *p; ++p) {
        if (*p != L'\\') continue;
        *p = 0;
        CreateDirectoryW(path, NULL);
        DWORD attrs = GetFileAttributesW(path);
        *p = L'\\';
        if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)
            || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return 0;
    }
    return 1;
}

/* Extract to numbered files on the installation volume, checking every CRC
   before touching the current installation. */
static int stage(mz_zip_archive *zip, UpdateFile *files, unsigned count, const WCHAR *dir)
{
    int exe = 0, version = 0, sdl = 0;
    uint64_t remaining = 1024ull * 1024 * 1024;
    for (unsigned i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat;
        UpdateFile *f = &files[i];
        if (!mz_zip_reader_file_stat(zip, i, &stat)) return 0;
        if (stat.m_is_directory) continue;
        if (stat.m_uncomp_size > remaining || !stat.m_is_supported
            || mz_zip_reader_get_filename(zip, i, NULL, 0) != strlen(stat.m_filename) + 1
            || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, stat.m_filename, -1, f->path, MAX_PATH)
            || !allowed_path(f->path)) return 0;
        remaining -= stat.m_uncomp_size;
        for (unsigned j = 0; j < i; ++j)
            if (!_wcsicmp(files[j].path, f->path)) return 0;
        if (stat.m_uncomp_size) {
            exe |= !wcscmp(f->path, L"velocitor.exe");
            version |= !wcscmp(f->path, L"version.txt");
            sdl |= !_wcsicmp(f->path, L"SDL3.dll");
        }
        swprintf(f->staged, 48, L"%ls\\%u.new", dir, i);
        swprintf(f->backup, 48, L"%ls\\%u.old", dir, i);
        FILE *out = _wfopen(f->staged, L"wb");
        if (!out) return 0;
        int ok = mz_zip_reader_extract_to_cfile(zip, i, out, 0);
        if (fclose(out) || !ok) return 0;
    }
    return exe && version && sdl;
}

static int install_files(UpdateFile *files, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        UpdateFile *f = &files[i];
        if (!f->path[0]) continue;
        if (!ensure_parents(f->path)) return 0;
        DWORD attrs = GetFileAttributesW(f->path);
        if (attrs != INVALID_FILE_ATTRIBUTES) {
            if ((attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
                || !MoveFileW(f->path, f->backup)) return 0;
            f->backed_up = 1;
        }
        if (!MoveFileW(f->staged, f->path)) return 0;
        f->installed = 1;
    }
    return 1;
}

/* Return -1 if rollback itself failed and backups must be kept. */
int tv_install_update(const WCHAR *archive, int (*restart)(void))
{
    WCHAR dir[32];
    swprintf(dir, 32, L"%ls.stage", archive);
    mz_zip_archive zip = {0};
    UpdateFile *files = NULL;
    unsigned count = 0;
    int success = 0, restored = 1;
    int created = CreateDirectoryW(dir, NULL);
    FILE *input = created ? _wfopen(archive, L"rb") : NULL;
    if (input && mz_zip_reader_init_cfile(&zip, input, 0, 0)) {
        count = mz_zip_reader_get_num_files(&zip);
        if (count && count <= 8192) files = calloc(count, sizeof(*files));
        if (files && stage(&zip, files, count, dir))
            success = install_files(files, count) && restart();
        mz_zip_reader_end(&zip);
    }
    if (input) fclose(input);
    DeleteFileW(archive);
    for (unsigned i = count; files && i > 0; --i) {
        UpdateFile *f = &files[i-1];
        if (success) {
            if (f->backed_up) DeleteFileW(f->backup);
        } else {
            if (f->installed && !DeleteFileW(f->path)) restored = 0;
            if (f->backed_up && !MoveFileW(f->backup, f->path)) restored = 0;
        }
        if (f->staged[0] && !f->installed) DeleteFileW(f->staged);
    }
    free(files);
    if (created) RemoveDirectoryW(dir);
    return success ? 1 : restored ? 0 : -1;
}

#ifndef TV_UPDATE_HELPER_TEST
static int relaunch(void)
{
    STARTUPINFOW si = {.cb = sizeof(si)};
    PROCESS_INFORMATION pi;
    WCHAR command[] = L"velocitor.exe";
    if (!CreateProcessW(L".\\velocitor.exe", command, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        return 0;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}

int wmain(int argc, WCHAR **argv)
{
    if (argc != 3 || _wcsnicmp(argv[2], L"vup", 3)) return 1;
    size_t digits = wcsspn(argv[2] + 3, L"0123456789abcdefABCDEF");
    if (!digits || digits > 8 || _wcsicmp(argv[2] + 3 + digits, L".tmp")) return 1;
    HANDLE parent = (HANDLE)(uintptr_t)wcstoull(argv[1], NULL, 10);
    if (WaitForSingleObject(parent, 60000) != WAIT_OBJECT_0) {
        MessageBoxW(NULL, L"Velocitor did not exit. The update was cancelled.", L"Update failed", MB_ICONERROR);
        return 1;
    }
    CloseHandle(parent);
    int result = tv_install_update(argv[2], relaunch);
    if (result != 1) {
        MessageBoxW(NULL, result == 0 ? L"Cannot install the update. The previous version was preserved."
                                    : L"Rollback failed. Backups remain in the .stage folder.",
                    L"Velocitor update failed", MB_ICONERROR);
    }
    return result == 1 ? 0 : 1;
}
#endif
