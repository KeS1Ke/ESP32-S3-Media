#include "sim_vfs.h"

/* The build force-includes sim_vfs_prefix.h (#define fopen sim_fopen) for every
   translation unit, including this one: undefine it here or sim_fopen would
   call itself. Same for the fopen_s mapping below. */
#undef fopen
#undef fopen_s

#include "host/host_os.h"
#include <errno.h>
#include <string.h>

static char s_root[MAX_PATH];
#ifdef _WIN32
static __declspec(thread) char s_buf[MAX_PATH];
#else
static __thread char s_buf[MAX_PATH];
#endif

void sim_vfs_init(const char *root)
{
    snprintf(s_root, sizeof(s_root), "%s", root ? root : "");
}

const char *sim_vfs_root(void) { return s_root; }

bool sim_vfs_card_present(void)
{
    const DWORD attrs = GetFileAttributesA(s_root);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

const char *sim_vfs_host_path(const char *path)
{
    static const char prefix[] = "/sdcard";
    const size_t n = sizeof(prefix) - 1;
    if (!path) {
        snprintf(s_buf, sizeof(s_buf), "%s", s_root);
        return s_buf;
    }
    if (host_strncasecmp(path, prefix, n) == 0 && (path[n] == '\0' || path[n] == '/' || path[n] == '\\')) {
        snprintf(s_buf, sizeof(s_buf), "%s%s", s_root, path + n);
#ifdef _WIN32
    } else if (path[0] == '/' || path[0] == '\\') {
        /* Windows host paths are drive-letter based, so a leading slash is still a
           firmware-style path and stays inside the virtual card. */
        snprintf(s_buf, sizeof(s_buf), "%s%s", s_root, path);
#else
    } else if (path[0] == '/') {
        /* POSIX absolute path (e.g. frame.bin under the simulator dir): leave alone.
           Force-included fopen remapping must not prepend s_root to host paths. */
        snprintf(s_buf, sizeof(s_buf), "%s", path);
#endif
    } else {
        snprintf(s_buf, sizeof(s_buf), "%s", path);
    }
    return s_buf;
}

FILE *sim_fopen(const char *path, const char *mode)
{
    return fopen(sim_vfs_host_path(path), mode);
}

int sim_fopen_s(FILE **file, const char *path, const char *mode)
{
    if (!file) return EINVAL;
    *file = sim_fopen(path, mode);
    return *file ? 0 : errno;
}
