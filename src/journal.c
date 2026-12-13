/* journal.c - the only state that survives a power cut.
 *
 * Rule: a record exists only after write() AND fsync() returned success.
 * Recovery stops at the first record with a bad magic, a bad CRC, a wrong
 * sequence number or a short read, and cuts the file there (a torn tail).
 */
#include "journal.h"

#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define J_MAGIC 0x31434e4fu /* "ONC1" */

typedef struct {
    uint32_t magic;
    uint32_t type;
    uint64_t seq;
    uint32_t id;
    uint32_t crc;          /* CRC-32 of the 20 bytes above */
} record_t;

static uint32_t crc32(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

static void apply(journal_t *j, const record_t *r)
{
    switch (r->type) {
    case J_PENDING:
        j->in_doubt = 1;
        j->doubt_id = r->id;
        break;
    case J_DONE:
    case J_ABORTED:
    case J_RECON_DELIVERED:
        if (j->in_doubt && r->id == j->doubt_id)
            j->in_doubt = 0;
        if (r->id > j->last_id)
            j->last_id = r->id;
        break;
    default:
        break;
    }
}

static int fsync_parent_dir(const char *path)
{
    char buf[PATH_MAX];
    if (strlen(path) >= sizeof buf)
        return -1;
    strcpy(buf, path);
    int dfd = open(dirname(buf), O_RDONLY);
    if (dfd < 0)
        return -1;
    int rc = fsync(dfd);
    if (close(dfd) < 0)
        rc = -1;
    return rc;
}

int journal_open(journal_t *j, const char *path)
{
    memset(j, 0, sizeof *j);
    j->next_seq = 1;
    j->fd = open(path, O_RDWR | O_CREAT, 0600);
    if (j->fd < 0)
        return -1;
    if (fsync_parent_dir(path) < 0)           /* the file name itself is durable */
        return -1;

    off_t good = 0;
    record_t r;
    for (;;) {
        ssize_t n = pread(j->fd, &r, sizeof r, good);
        if (n == 0)
            break;                             /* clean end                      */
        if (n != (ssize_t)sizeof r || r.magic != J_MAGIC ||
            r.crc != crc32(&r, offsetof(record_t, crc)) || r.seq != j->next_seq) {
            j->torn = 1;                       /* torn or corrupt tail           */
            break;
        }
        apply(j, &r);
        j->records++;
        j->next_seq++;
        good += (off_t)sizeof r;
    }
    if (j->torn) {
        if (ftruncate(j->fd, good) < 0 || fsync(j->fd) < 0)
            return -1;
    }
    if (lseek(j->fd, good, SEEK_SET) < 0)
        return -1;
    return 0;
}

int journal_append(journal_t *j, uint32_t type, uint32_t id)
{
    record_t r;
    memset(&r, 0, sizeof r);
    r.magic = J_MAGIC;
    r.type = type;
    r.seq = j->next_seq;
    r.id = id;
    r.crc = crc32(&r, offsetof(record_t, crc));

    ssize_t n = write(j->fd, &r, sizeof r);
    if (n != (ssize_t)sizeof r) {
        if (n >= 0)
            errno = EIO;
        return -1;
    }
    if (fsync(j->fd) < 0)
        return -1;
    j->next_seq++;
    j->records++;
    apply(j, &r);
    return 0;
}

void journal_close(journal_t *j)
{
    if (j->fd >= 0)
        (void)close(j->fd);
    j->fd = -1;
}
