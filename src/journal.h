/* journal.h - append-only, fsync'd, CRC-checked command journal (pure POSIX). */
#ifndef ACT_ONCE_JOURNAL_H
#define ACT_ONCE_JOURNAL_H

#include <stdint.h>

enum {
    J_BOOT = 1,              /* the controller started                          */
    J_PENDING = 2,           /* about to deliver command id (written BEFORE it) */
    J_DONE = 3,              /* command id delivered and confirmed              */
    J_ABORTED = 4,           /* command id known NOT delivered                  */
    J_RECON_DELIVERED = 5    /* operator: external witness shows it delivered   */
};

typedef struct {
    int fd;
    uint64_t next_seq;   /* seq number of the next record                     */
    uint32_t last_id;    /* highest command id that is settled                */
    uint32_t doubt_id;   /* command id whose outcome is unknown               */
    int in_doubt;        /* 1 = PENDING without DONE/ABORTED/RECONCILED       */
    uint32_t records;    /* valid records found by recovery                   */
    uint32_t torn;       /* 1 if a torn or corrupt tail was cut off           */
} journal_t;

/* Open (or create) the journal, replay it, cut any torn tail. 0 on success. */
int journal_open(journal_t *j, const char *path);
/* Append one record and fsync it. Returns 0 only when the record is durable. */
int journal_append(journal_t *j, uint32_t type, uint32_t id);
void journal_close(journal_t *j);

#endif
