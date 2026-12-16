#include "updater.h"

#include <SDL3/SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static const char *const GITHUB_LATEST_URL =
    "https://api.github.com/repos/nicktelindert/Velocitor/releases/latest";
static const char *const GITHUB_DOWNLOAD_PREFIX =
    "https://github.com/nicktelindert/Velocitor/";

static int parse_semver(const char *s, int out[3])
{
    int parts[3] = {0, 0, 0};
    int count = 0;
    if (!s) return 0;
    while (*s && isspace((unsigned char)*s)) ++s;
    if (*s == 'v' || *s == 'V') ++s;
    if (!isdigit((unsigned char)*s)) return 0;
    while (*s && count < 3) {
        int val = 0;
        if (!isdigit((unsigned char)*s)) break;
        while (isdigit((unsigned char)*s)) {
            if (val < 1000000) val = val * 10 + (*s - '0');
            ++s;
        }
        parts[count++] = val;
        if (*s == '.') ++s;
        else break;
    }
    if (count == 0) return 0;
    out[0] = parts[0];
    out[1] = parts[1];
    out[2] = parts[2];
    return 1;
}

int tv_version_is_newer(const char *current, const char *candidate)
{
    int a[3], b[3];
    if (!parse_semver(current, a) || !parse_semver(candidate, b)) return 0;
    for (int i = 0; i < 3; ++i) {
        if (b[i] != a[i]) return b[i] > a[i];
    }
    return 0;
}

/* Extracts the JSON string value for `key` starting at or after `search`.
   Returns pointer past the closing quote, or NULL if not found. */
static const char *json_find_string(const char *search, const char *key,
                                    char *out, size_t out_size)
{
    char pattern[64];
    const char *p;
    size_t pos = 0;
    if (!search || !key || !out || !out_size) return NULL;
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    p = strstr(search, pattern);
    if (!p) return NULL;
    p += strlen(pattern);
    while (*p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ':')) ++p;
    if (*p != '"') return NULL;
    ++p;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            ++p;
            if (*p == '/' || *p == '"' || *p == '\\') {
                if (pos + 1 < out_size) out[pos++] = *p;
            }
        } else {
            if (pos + 1 < out_size) out[pos++] = *p;
        }
        ++p;
    }
    if (*p != '"') return NULL;
    out[pos] = '\0';
    return p + 1;
}

static int ends_with_ci(const char *str, const char *suffix)
{
    size_t slen = strlen(str), suflen = strlen(suffix);
    return slen >= suflen && SDL_strcasecmp(str + slen - suflen, suffix) == 0;
}

int tv_updater_parse_release(const char *json, int want_windows, TvUpdateInfo *out)
{
    char tag[32], url[512];
    const char *cursor;
    const char *want_ext = want_windows ? ".zip" : ".appimage";
    if (!json || !out) return 0;
    *out = (TvUpdateInfo){0};
    if (!json_find_string(json, "tag_name", tag, sizeof(tag)) || !tag[0]) return 0;
    cursor = strstr(json, "\"assets\"");
    if (!cursor) cursor = json;
    while ((cursor = json_find_string(cursor, "browser_download_url", url, sizeof(url))) != NULL) {
        if (strncmp(url, GITHUB_DOWNLOAD_PREFIX, strlen(GITHUB_DOWNLOAD_PREFIX)) == 0
            && ends_with_ci(url, want_ext)) {
            SDL_strlcpy(out->version, tag, sizeof(out->version));
            SDL_strlcpy(out->download_url, url, sizeof(out->download_url));
            return 1;
        }
    }
    return 0;
}

int tv_updater_can_self_update(void)
{
#ifdef _WIN32
    return 1;
#else
    const char *appimage = SDL_getenv("APPIMAGE");
    return appimage && appimage[0] != '\0';
#endif
}

#ifdef _WIN32
static int run_hidden_process(char *cmd)
{
    STARTUPINFOA si = {.cb = sizeof(si)};
    PROCESS_INFORMATION pi = {0};
    DWORD exit_code = 1;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
        return 0;
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return exit_code == 0;
}
#endif

/* Fetches URL body into a newly allocated NUL-terminated buffer (max 256 KB). */
static char *fetch_release_json(void)
{
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa = {.nLength = sizeof(sa), .bInheritHandle = TRUE};
    HANDLE read_pipe = NULL, write_pipe = NULL;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) return NULL;
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si = {
        .cb = sizeof(si),
        .dwFlags = STARTF_USESTDHANDLES,
        .hStdInput = INVALID_HANDLE_VALUE,
        .hStdOutput = write_pipe,
        .hStdError = INVALID_HANDLE_VALUE
    };
    PROCESS_INFORMATION pi = {0};
    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "curl.exe -fsSL --ssl-no-revoke --max-time 8 "
             "-H \"Accept: application/vnd.github+json\" "
             "-H \"User-Agent: Velocitor\" \"%s\"",
             GITHUB_LATEST_URL);
    BOOL started = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                                  NULL, NULL, &si, &pi);
    CloseHandle(write_pipe);
    if (!started) {
        CloseHandle(read_pipe);
        return NULL;
    }

    size_t cap = 16384, len = 0;
    char *buf = malloc(cap);
    if (!buf) {
        CloseHandle(read_pipe);
        WaitForSingleObject(pi.hProcess, 5000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return NULL;
    }
    for (;;) {
        if (len + 4096 >= cap) {
            if (cap >= 262144) break;
            cap *= 2;
            char *grown = realloc(buf, cap);
            if (!grown) {
                free(buf);
                buf = NULL;
                break;
            }
            buf = grown;
        }
        DWORD n = 0;
        if (!ReadFile(read_pipe, buf + len, (DWORD)(cap - len - 1), &n, NULL) || n == 0)
            break;
        len += (size_t)n;
    }
    CloseHandle(read_pipe);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (!buf || exit_code != 0 || len == 0) {
        free(buf);
        return NULL;
    }
    buf[len] = '\0';
    return buf;
#else
    int fds[2];
    if (pipe(fds) != 0) return NULL;
    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return NULL;
    }
    if (pid == 0) {
        close(fds[0]);
        dup2(fds[1], STDOUT_FILENO);
        close(fds[1]);
        FILE *devnull = fopen("/dev/null", "wb");
        if (devnull) { dup2(fileno(devnull), STDERR_FILENO); fclose(devnull); }
        execlp("curl", "curl", "-fsSL", "--max-time", "4",
               "-H", "Accept: application/vnd.github+json",
               "-H", "User-Agent: Velocitor",
               GITHUB_LATEST_URL, (char *)NULL);
        _exit(127);
    }
    close(fds[1]);
    size_t cap = 16384, len = 0;
    char *buf = malloc(cap);
    if (!buf) { close(fds[0]); waitpid(pid, NULL, 0); return NULL; }
    for (;;) {
        if (len + 4096 >= cap) {
            if (cap >= 262144) break;
            cap *= 2;
            char *grown = realloc(buf, cap);
            if (!grown) { free(buf); close(fds[0]); waitpid(pid, NULL, 0); return NULL; }
            buf = grown;
        }
        ssize_t n = read(fds[0], buf + len, cap - len - 1);
        if (n <= 0) break;
        len += (size_t)n;
    }
    close(fds[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || len == 0) {
        free(buf);
        return NULL;
    }
    buf[len] = '\0';
    return buf;
#endif
}

static struct {
    SDL_Thread *thread;
    SDL_Mutex *mutex;
    char current_version[32];
    TvUpdateInfo found;
    int ready;
    int consumed;
} updater_state;

static int SDLCALL check_thread_fn(void *userdata)
{
    (void)userdata;
    char *json = fetch_release_json();
    if (json) {
        TvUpdateInfo info;
#ifdef _WIN32
        int want_windows = 1;
#else
        int want_windows = 0;
#endif
        if (tv_updater_parse_release(json, want_windows, &info)
            && tv_version_is_newer(updater_state.current_version, info.version)) {
            SDL_LockMutex(updater_state.mutex);
            updater_state.found = info;
            updater_state.ready = 1;
            SDL_UnlockMutex(updater_state.mutex);
        }
        free(json);
    }
    return 0;
}

void tv_updater_start_check(const char *current_version)
{
    if (updater_state.thread || !current_version || !current_version[0]) return;
    if (!updater_state.mutex) {
        updater_state.mutex = SDL_CreateMutex();
        if (!updater_state.mutex) return;
    }
    SDL_strlcpy(updater_state.current_version, current_version,
                sizeof(updater_state.current_version));
    updater_state.ready = 0;
    updater_state.consumed = 0;
    updater_state.thread = SDL_CreateThread(check_thread_fn, "tv_updater", NULL);
}

int tv_updater_poll(TvUpdateInfo *out)
{
    int available = 0;
    if (!updater_state.mutex || !out) return 0;
    SDL_LockMutex(updater_state.mutex);
    if (updater_state.ready && !updater_state.consumed) {
        *out = updater_state.found;
        updater_state.consumed = 1;
        available = 1;
    }
    SDL_UnlockMutex(updater_state.mutex);
    return available;
}

void tv_updater_shutdown(void)
{
    if (updater_state.thread) {
        SDL_WaitThread(updater_state.thread, NULL);
        updater_state.thread = NULL;
    }
    if (updater_state.mutex) {
        SDL_DestroyMutex(updater_state.mutex);
        updater_state.mutex = NULL;
    }
}

int tv_updater_apply(const TvUpdateInfo *info, char *error_out, size_t error_size)
{
    if (!info || !info->download_url[0]
        || strncmp(info->download_url, GITHUB_DOWNLOAD_PREFIX, strlen(GITHUB_DOWNLOAD_PREFIX)) != 0) {
        if (error_out && error_size)
            SDL_strlcpy(error_out, "Invalid update download URL.", error_size);
        return 0;
    }
#ifdef _WIN32
    {
        char temp_dir[MAX_PATH], zip_path[MAX_PATH], script_path[MAX_PATH], exe_path[MAX_PATH], install_dir[MAX_PATH];
        char cmd[2048];
        if (!GetTempPathA(sizeof(temp_dir), temp_dir)
            || !GetModuleFileNameA(NULL, exe_path, sizeof(exe_path))) {
            if (error_out && error_size) SDL_strlcpy(error_out, "Cannot resolve executable path.", error_size);
            return 0;
        }
        SDL_strlcpy(install_dir, exe_path, sizeof(install_dir));
        char *slash = strrchr(install_dir, '\\');
        if (slash) *slash = '\0';
        snprintf(zip_path, sizeof(zip_path), "%svelocitor-update.zip", temp_dir);
        snprintf(script_path, sizeof(script_path), "%svelocitor-update.ps1", temp_dir);
        snprintf(cmd, sizeof(cmd),
                 "curl.exe -fL --ssl-no-revoke --max-time 120 -o \"%s\" \"%s\"",
                 zip_path, info->download_url);
        if (!run_hidden_process(cmd)) {
            remove(zip_path);
            if (error_out && error_size) SDL_strlcpy(error_out, "Failed to download update archive.", error_size);
            return 0;
        }
        FILE *fp = fopen(script_path, "wb");
        if (!fp) {
            remove(zip_path);
            if (error_out && error_size) SDL_strlcpy(error_out, "Cannot create update script.", error_size);
            return 0;
        }
        fprintf(fp,
                "Wait-Process -Id %lu -ErrorAction SilentlyContinue\r\n"
                "Expand-Archive -LiteralPath '%s' -DestinationPath '%s' -Force\r\n"
                "Remove-Item -LiteralPath '%s' -Force -ErrorAction SilentlyContinue\r\n"
                "Start-Process -FilePath '%s'\r\n",
                (unsigned long)GetCurrentProcessId(), zip_path, install_dir, zip_path, exe_path);
        fclose(fp);
        snprintf(cmd, sizeof(cmd),
                 "powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"%s\"",
                 script_path);
        STARTUPINFOA si = {.cb = sizeof(si)};
        PROCESS_INFORMATION pi = {0};
        if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            remove(zip_path);
            remove(script_path);
            if (error_out && error_size) SDL_strlcpy(error_out, "Cannot launch updater script.", error_size);
            return 0;
        }
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return 1;
    }
#else
    {
        const char *appimage = SDL_getenv("APPIMAGE");
        char tmp_path[1024];
        struct stat st;
        if (!appimage || !appimage[0]) {
            if (error_out && error_size)
                SDL_strlcpy(error_out, "Not running from an AppImage.", error_size);
            return 0;
        }
        snprintf(tmp_path, sizeof(tmp_path), "%s.update", appimage);
        pid_t pid = fork();
        if (pid < 0) {
            if (error_out && error_size) SDL_strlcpy(error_out, "Cannot start curl process.", error_size);
            return 0;
        }
        if (pid == 0) {
            execlp("curl", "curl", "-fL", "--max-time", "120",
                   "-o", tmp_path, info->download_url, (char *)NULL);
            _exit(127);
        }
        int status = 0;
        waitpid(pid, &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0
            || stat(tmp_path, &st) != 0 || st.st_size < 1024 * 1024) {
            unlink(tmp_path);
            if (error_out && error_size)
                SDL_strlcpy(error_out, "Failed to download the new AppImage.", error_size);
            return 0;
        }
        if (chmod(tmp_path, 0755) != 0 || rename(tmp_path, appimage) != 0) {
            unlink(tmp_path);
            if (error_out && error_size)
                SDL_strlcpy(error_out, "Cannot replace the AppImage file (check permissions).", error_size);
            return 0;
        }
        execl(appimage, appimage, (char *)NULL);
        if (error_out && error_size)
            SDL_strlcpy(error_out, "Updated successfully, but failed to relaunch.", error_size);
        return 0;
    }
#endif
}
