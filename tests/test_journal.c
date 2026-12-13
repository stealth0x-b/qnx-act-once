/* test_journal.c - host unit tests for the journal (plain gcc, no QNX needed). */
#include "journal.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char *P = "test_journal.bin";

static void fresh(void) { (void)unlink(P); }

static void reopen(journal_t *j)
{
    journal_close(j);
    CHECK(journal_open(j, P) == 0);
}

int main(void)
{
    journal_t j;

    /* empty file */
    fresh();
    CHECK(journal_open(&j, P) == 0);
    CHECK(j.records == 0 && !j.in_doubt && j.last_id == 0 && !j.torn);

    /* append + recover */
    CHECK(journal_append(&j, J_BOOT, 0) == 0);
    CHECK(journal_append(&j, J_PENDING, 41) == 0);
    CHECK(journal_append(&j, J_DONE, 41) == 0);
    reopen(&j);
    CHECK(j.records == 3 && !j.in_doubt && j.last_id == 41 && j.next_seq == 4);

    /* PENDING without DONE = in doubt */
    CHECK(journal_append(&j, J_PENDING, 42) == 0);
    reopen(&j);
    CHECK(j.in_doubt && j.doubt_id == 42 && j.last_id == 41);

    /* reconcile = clean, and 42 is settled */
    CHECK(journal_append(&j, J_RECON_DELIVERED, 42) == 0);
    reopen(&j);
    CHECK(!j.in_doubt && j.last_id == 42);

    /* torn tail: half a record at the end is cut, the rest survives */
    off_t size = lseek(j.fd, 0, SEEK_END);
    CHECK(journal_append(&j, J_PENDING, 43) == 0);
    journal_close(&j);
    CHECK(truncate(P, size + 10) == 0);
    CHECK(journal_open(&j, P) == 0);
    CHECK(j.torn && !j.in_doubt && j.last_id == 42 && j.records == 5);
    CHECK(lseek(j.fd, 0, SEEK_END) == size);

    /* appending after a cut tail keeps seq monotonic */
    CHECK(journal_append(&j, J_PENDING, 43) == 0);
    reopen(&j);
    CHECK(!j.torn && j.in_doubt && j.doubt_id == 43);

    /* corrupt CRC in the last record: it is dropped */
    journal_close(&j);
    int fd = open(P, O_RDWR);
    CHECK(fd >= 0);
    off_t end = lseek(fd, 0, SEEK_END);
    unsigned char b;
    CHECK(pread(fd, &b, 1, end - 8) == 1);
    b ^= 0xFF;
    CHECK(pwrite(fd, &b, 1, end - 8) == 1);
    (void)close(fd);
    CHECK(journal_open(&j, P) == 0);
    CHECK(j.torn && !j.in_doubt && j.last_id == 42);

    journal_close(&j);
    fresh();
    if (fails) {
        printf("%d check(s) failed\n", fails);
        return 1;
    }
    puts("journal tests passed");
    return 0;
}
