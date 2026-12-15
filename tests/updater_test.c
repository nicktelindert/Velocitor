#include "updater.h"

#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; \
} } while (0)

int main(void)
{
    /* Semver comparison tests. */
    CHECK(tv_version_is_newer("0.4.1", "0.4.2"));
    CHECK(tv_version_is_newer("0.4.1", "v0.5.0"));
    CHECK(tv_version_is_newer("0.4.1", "1.0.0"));
    CHECK(!tv_version_is_newer("0.4.1", "0.4.1"));
    CHECK(!tv_version_is_newer("0.4.1", "0.4.0"));
    CHECK(!tv_version_is_newer("1.0.0", "0.9.9"));
    CHECK(!tv_version_is_newer("0.4.1", ""));
    CHECK(!tv_version_is_newer("bad", "0.5.0"));

    /* GitHub Releases API JSON parsing (Linux AppImage + Windows zip). */
    const char *sample_json =
        "{"
        "  \"tag_name\": \"v0.5.0\","
        "  \"assets\": ["
        "    {\"name\": \"velocitor-050.appimage\","
        "     \"browser_download_url\": \"https://github.com/nicktelindert/Velocitor/releases/download/v0.5.0/velocitor-050.appimage\"},"
        "    {\"name\": \"velocitor-050-windows-x64.zip\","
        "     \"browser_download_url\": \"https://github.com/nicktelindert/Velocitor/releases/download/v0.5.0/velocitor-050-windows-x64.zip\"}"
        "  ]"
        "}";
    TvUpdateInfo info;
    CHECK(tv_updater_parse_release(sample_json, 0, &info));
    CHECK(!strcmp(info.version, "v0.5.0"));
    CHECK(!strcmp(info.download_url,
                  "https://github.com/nicktelindert/Velocitor/releases/download/v0.5.0/velocitor-050.appimage"));
    CHECK(tv_version_is_newer("0.4.1", info.version));

    CHECK(tv_updater_parse_release(sample_json, 1, &info));
    CHECK(!strcmp(info.version, "v0.5.0"));
    CHECK(!strcmp(info.download_url,
                  "https://github.com/nicktelindert/Velocitor/releases/download/v0.5.0/velocitor-050-windows-x64.zip"));

    /* Reject untrusted download hosts. */
    const char *evil_json =
        "{\"tag_name\": \"9.9.9\", \"assets\": ["
        "{\"browser_download_url\": \"https://evil.example.com/velocitor.appimage\"}]}";
    CHECK(!tv_updater_parse_release(evil_json, 0, &info));

    puts("Updater unit tests passed.");
    return 0;
}
