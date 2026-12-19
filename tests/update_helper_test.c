#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "miniz.h"

int tv_install_update(const WCHAR *archive, int (*restart)(void));

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

static int starts;
static int restart(void) { ++starts; return 1; }
static int fail_restart(void) { ++starts; return 0; }

static int archive(const char *last)
{
    mz_zip_archive zip = {0};
    const char *names[] = {"velocitor.exe", "version.txt", "SDL3.dll", last};
    if (!mz_zip_writer_init_file(&zip, "vup1.tmp", 0)) return 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (!mz_zip_writer_add_mem(&zip, names[i], "new", 3, MZ_BEST_SPEED)) return 0;
    }
    return mz_zip_writer_finalize_archive(&zip) && mz_zip_writer_end(&zip);
}

static int matches(const char *path, const char *value)
{
    char bytes[4] = {0};
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(bytes, 1, sizeof(bytes), f);
    fclose(f);
    return n == 3 && !strcmp(bytes, value);
}

int main(void)
{
    WCHAR temp[MAX_PATH], dir[MAX_PATH];
    CHECK(GetTempPathW(MAX_PATH, temp) && GetTempFileNameW(temp, L"tvu", 0, dir));
    CHECK(DeleteFileW(dir) && CreateDirectoryW(dir, NULL) && SetCurrentDirectoryW(dir));
    FILE *f = fopen("velocitor.exe", "wb");
    CHECK(f && fwrite("old", 1, 3, f) == 3 && fclose(f) == 0);
    CHECK(CopyFileW(L"velocitor.exe", L"SDL3.dll", TRUE));
    CHECK(CopyFileW(L"velocitor.exe", L"save0.dat", TRUE));
    CHECK(archive("assets/../save0.dat"));
    CHECK(tv_install_update(L"vup1.tmp", restart) == 0 && !starts);
    CHECK(matches("save0.dat", "old") && matches("velocitor.exe", "old"));

    HANDLE lock = CreateFileW(L"SDL3.dll", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(lock != INVALID_HANDLE_VALUE);
    CHECK(archive("assets/test.bin"));
    CHECK(tv_install_update(L"vup1.tmp", restart) == 0 && !starts);
    CHECK(CloseHandle(lock));
    CHECK(matches("velocitor.exe", "old") && matches("SDL3.dll", "old"));
    CHECK(GetFileAttributesW(L"version.txt") == INVALID_FILE_ATTRIBUTES);

    CHECK(archive("assets/test.bin"));
    CHECK(tv_install_update(L"vup1.tmp", fail_restart) == 0 && starts == 1);
    CHECK(matches("velocitor.exe", "old") && matches("SDL3.dll", "old"));
    CHECK(archive("assets/test.bin"));
    CHECK(tv_install_update(L"vup1.tmp", restart) == 1 && starts == 2);
    CHECK(matches("velocitor.exe", "new") && matches("SDL3.dll", "new"));
    CHECK(matches("assets/test.bin", "new") && matches("save0.dat", "old"));
    CHECK(DeleteFileW(L"assets/test.bin") && RemoveDirectoryW(L"assets"));
    CHECK(DeleteFileW(L"save0.dat") && DeleteFileW(L"version.txt"));
    CHECK(DeleteFileW(L"SDL3.dll") && DeleteFileW(L"velocitor.exe"));
    CHECK(SetCurrentDirectoryW(temp) && RemoveDirectoryW(dir));
    puts("Windows update, locked DLL, rollback, path validation and save preservation passed.");
    return 0;
}
