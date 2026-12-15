/* The ISO9660 reader and the install flow (bug list feature 2): a tiny
   image is built at runtime, its TVINST tree is listed and extracted, and
   the folder source copies into a scratch data root. */
#define _POSIX_C_SOURCE 200809L
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include "../../src/TV/install.h"
#include "../../src/photex/resources/iso9660.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, SDL_GetError()); return 1; \
} } while (0)

#define SECTOR 2048

static unsigned char image[SECTOR * 64];

/* One directory record: 33 header bytes, the identifier with ";1" and the
   odd-byte padding. */
static size_t put_record(unsigned char *out, const char *name, Uint32 extent,
                         Uint32 size, int directory)
{
    size_t ident = strlen(name) + 2, pad = ident % 2, length = 33 + ident + pad, i;
    Uint32 zero = 0;
    out[0] = (unsigned char)length;
    memset(out + 1, 0, 32);
    memcpy(out + 2, &extent, 4);
    memcpy(out + 10, &size, 4);
    out[25] = directory ? 2 : 0;
    {
        Uint16 sequence = 1;
        memcpy(out + 28, &sequence, 2);
    }
    out[32] = (unsigned char)ident;
    memcpy(out + 33, name, strlen(name));
    out[33 + strlen(name)] = ';';
    out[34 + strlen(name)] = '1';
    (void)zero;
    for (i = 0; i < pad; ++i) out[33 + ident + i] = 0;
    return length;
}

/* The "." and ".." records every directory starts with. */
static size_t put_dot(unsigned char *out, unsigned name_length)
{
    memset(out, 0, 34);
    out[0] = 34;
    out[25] = 2;
    out[28] = 1;
    out[32] = (unsigned char)name_length;
    return 34;
}

static Uint32 put_file(Uint32 sector, const char *content)
{
    Uint32 blocks = (Uint32)((strlen(content) + SECTOR - 1) / SECTOR);
    memcpy(image + sector * SECTOR, content, strlen(content));
    return blocks;
}

int main(void)
{
    /* Layout: PVD at 16, terminator at 17, the root records at 18/19,
       TVINST at 20/21, the files from 24. */
    Uint32 cdrom_sector = 24, startup_sector;
    unsigned char *pvd;
    size_t root_size, tvinst_size;
    char directory[1024], work[1024];
    SDL_IOStream *io;
    int i;

    /* The two data files the presence check needs. */
    {
        char cdrom[900];
        memset(cdrom, 'L', sizeof(cdrom));
        cdrom_sector = 24;
        startup_sector = cdrom_sector + put_file(cdrom_sector, cdrom);
        {
            char startup[900];
            memset(startup, 'S', sizeof(startup));
            put_file(startup_sector, startup);
        }
    }

    /* The TVINST directory records. */
    {
        unsigned char *tvinst = image + 20 * SECTOR;
        size_t used = put_dot(tvinst, 0) + put_dot(tvinst + 34, 1);
        used += put_record(tvinst + used, "CDROM.POD", cdrom_sector, 900, 0);
        used += put_record(tvinst + used, "STARTUP.POD", startup_sector, 900, 0);
        tvinst_size = used;
        memcpy(image + 21 * SECTOR, tvinst, used);
    }
    /* The root records: TVINST with the flag set. */
    {
        unsigned char root[SECTOR];
        size_t used = put_dot(root, 0) + put_dot(root + 34, 1);
        used += put_record(root + used, "TVINST", 20, (Uint32)tvinst_size, 1);
        root_size = used;
        memcpy(image + 18 * SECTOR, root, used);
        memcpy(image + 19 * SECTOR, root, used);
    }
    /* The PVD and the terminator. */
    pvd = image + 16 * SECTOR;
    pvd[0] = 1;
    memcpy(pvd + 1, "CD001", 5);
    pvd[6] = 1;
    {
        Uint16 block = SECTOR;
        memcpy(pvd + 128, &block, 2);
    }
    /* The root record: a nameless 34-byte record pointing at the root
       directory records, with the directory flag set. */
    memset(pvd + 156, 0, 34);
    pvd[156] = 34;
    pvd[156 + 25] = 2;
    pvd[156 + 28] = 1;
    pvd[156 + 32] = 0;
    {
        Uint32 root_extent = 18, root_bytes = (Uint32)root_size;
        memcpy(pvd + 156 + 2, &root_extent, 4);
        memcpy(pvd + 156 + 10, &root_bytes, 4);
    }
    image[17 * SECTOR] = (unsigned char)255;
    memcpy(image + 17 * SECTOR + 1, "CD001", 5);

    /* Write the image to a scratch directory. */
    snprintf(work, sizeof(work), "/tmp/velocitor-iso-install-test-XXXXXX");
    CHECK(mkdtemp(work));
    snprintf(directory, sizeof(directory), "%s/test.iso", work);
    io = SDL_IOFromFile(directory, "wb");
    CHECK(io);
    CHECK(SDL_WriteIO(io, image, sizeof(image)) == sizeof(image));
    CHECK(SDL_CloseIO(io));

    /* --- The reader: the volume descriptor and the TVINST listing. --- */
    {
        TvIso *iso = tv_iso_open(directory);
        TvIsoDirectory list = {0};
        CHECK(iso);
        CHECK(tv_iso_read_directory(iso, "TVINST", &list));
        CHECK(list.count == 2);
        CHECK(!SDL_strcasecmp(list.entries[0].name, "CDROM.POD"));
        CHECK(!SDL_strcasecmp(list.entries[1].name, "STARTUP.POD"));
        for (i = 0; i < 2; ++i) {
            size_t size = 0;
            char *data = tv_iso_read_file(iso, &list.entries[i], &size);
            CHECK(data && size == 900);
            SDL_free(data);
        }
        tv_iso_directory_free(&list);
        tv_iso_close(iso);
    }

    /* --- 1. ISO extraction into data_root via tv_install_from_iso --- */
    {
        char data_root[1024], marker[1024];
        snprintf(data_root, sizeof(data_root), "%s/data-iso", work);
        CHECK(SDL_CreateDirectory(data_root));
        setenv("TV_DATA_OVERRIDE", data_root, 1);
        CHECK(!tv_install_data_at(data_root));
        CHECK(tv_install_from_iso(directory, data_root));
        CHECK(tv_install_data_at(data_root));
        CHECK(tv_install_data_present());
        snprintf(marker, sizeof(marker), "%s/CDROM.POD", data_root);
        io = SDL_IOFromFile(marker, "rb");
        CHECK(io);
        {
            char content[901];
            CHECK(SDL_ReadIO(io, content, 900) == 900);
            content[900] = 0;
            CHECK(content[0] == 'L' && content[899] == 'L');
        }
        CHECK(SDL_CloseIO(io));
    }

    /* --- 2. Recursive folder install (nested lowercase DOS + VOX + TVI) --- */
    {
        char src_root[1024], nested[1024], nested_tvi[1024], file_path[1024], dst[1024];
        SDL_PathInfo info;
        snprintf(src_root, sizeof(src_root), "%s/dos-parent", work);
        snprintf(nested, sizeof(nested), "%s/Games/TV", src_root);
        snprintf(nested_tvi, sizeof(nested_tvi), "%s/tvi", nested);
        snprintf(dst, sizeof(dst), "%s/data-dos", work);
        CHECK(SDL_CreateDirectory(nested_tvi));
        snprintf(file_path, sizeof(file_path), "%s/cdrom.pod", nested);
        io = SDL_IOFromFile(file_path, "wb"); CHECK(io && SDL_WriteIO(io, "CDROM", 5) == 5 && SDL_CloseIO(io));
        snprintf(file_path, sizeof(file_path), "%s/startup.pod", nested);
        io = SDL_IOFromFile(file_path, "wb"); CHECK(io && SDL_WriteIO(io, "START", 5) == 5 && SDL_CloseIO(io));
        snprintf(file_path, sizeof(file_path), "%s/geiger.vox", nested);
        io = SDL_IOFromFile(file_path, "wb"); CHECK(io && SDL_WriteIO(io, "VOX", 3) == 3 && SDL_CloseIO(io));
        snprintf(file_path, sizeof(file_path), "%s/lvar.tvi", nested_tvi);
        io = SDL_IOFromFile(file_path, "wb"); CHECK(io && SDL_WriteIO(io, "TVI", 3) == 3 && SDL_CloseIO(io));

        CHECK(tv_install_from_folder(src_root, dst));
        CHECK(tv_install_data_at(dst));
        snprintf(file_path, sizeof(file_path), "%s/GEIGER.VOX", dst);
        CHECK(SDL_GetPathInfo(file_path, &info) && info.type == SDL_PATHTYPE_FILE);
        snprintf(file_path, sizeof(file_path), "%s/TVI/LVAR.TVI", dst);
        CHECK(SDL_GetPathInfo(file_path, &info) && info.type == SDL_PATHTYPE_FILE);
    }

    /* --- 3. Recursive Boosted Edition POD5 (COMMON.POD) extraction --- */
    {
        char src_root[1024], nested[1024], pod5_path[1024], dst[1024], check_path[1024];
        SDL_PathInfo info;
        unsigned char hdr[288];
        static const char *names[4] = {
            "data\\cdrom.pod", "data\\startup.pod", "data\\geiger.vox", "data\\lvar.tvi"
        };
        static const char *payloads[4] = { "BOOSTCD", "BOOSTST", "VOX!", "TVI!" };
        char names_blob[256];
        Uint32 name_offs[4], data_offs[4], data_sizes[4];
        size_t npos = 0, dpos = 288;

        for (int k = 0; k < 4; ++k) {
            name_offs[k] = (Uint32)npos;
            size_t len = strlen(names[k]) + 1;
            memcpy(names_blob + npos, names[k], len);
            npos += len;
            data_offs[k] = (Uint32)dpos;
            data_sizes[k] = (Uint32)strlen(payloads[k]);
            dpos += data_sizes[k];
        }
        memset(hdr, 0, sizeof(hdr));
        memcpy(hdr, "POD5", 4);
        {
            Uint32 cnt = 4, dir_off = (Uint32)dpos, names_sz = (Uint32)npos;
            memcpy(hdr + 88, &cnt, 4);
            memcpy(hdr + 264, &dir_off, 4);
            memcpy(hdr + 272, &names_sz, 4);
        }

        snprintf(src_root, sizeof(src_root), "%s/boosted-parent", work);
        snprintf(nested, sizeof(nested), "%s/Steam/TVBoosted", src_root);
        snprintf(dst, sizeof(dst), "%s/data-boosted", work);
        CHECK(SDL_CreateDirectory(nested));
        snprintf(pod5_path, sizeof(pod5_path), "%s/common.pod", nested);
        io = SDL_IOFromFile(pod5_path, "wb");
        CHECK(io);
        CHECK(SDL_WriteIO(io, hdr, sizeof(hdr)) == sizeof(hdr));
        for (int k = 0; k < 4; ++k)
            CHECK(SDL_WriteIO(io, payloads[k], data_sizes[k]) == data_sizes[k]);
        for (int k = 0; k < 4; ++k) {
            Uint32 rec[7] = { name_offs[k], data_sizes[k], data_offs[k], data_sizes[k], 0, 0, 0 };
            CHECK(SDL_WriteIO(io, rec, sizeof(rec)) == sizeof(rec));
        }
        CHECK(SDL_WriteIO(io, names_blob, npos) == npos);
        CHECK(SDL_CloseIO(io));

        CHECK(tv_install_from_folder(src_root, dst));
        CHECK(tv_install_data_at(dst));
        snprintf(check_path, sizeof(check_path), "%s/GEIGER.VOX", dst);
        CHECK(SDL_GetPathInfo(check_path, &info) && info.type == SDL_PATHTYPE_FILE);
        snprintf(check_path, sizeof(check_path), "%s/TVI/LVAR.TVI", dst);
        CHECK(SDL_GetPathInfo(check_path, &info) && info.type == SDL_PATHTYPE_FILE);
    }

    /* --- 4. Empty folder cleanly rejected --- */
    {
        char empty_src[1024], empty_dst[1024];
        snprintf(empty_src, sizeof(empty_src), "%s/empty-src", work);
        snprintf(empty_dst, sizeof(empty_dst), "%s/empty-dst", work);
        CHECK(SDL_CreateDirectory(empty_src));
        CHECK(!tv_install_from_folder(empty_src, empty_dst));
    }

    puts("ISO reader, recursive DOS/Boosted folder install checks passed.");
    return 0;
}