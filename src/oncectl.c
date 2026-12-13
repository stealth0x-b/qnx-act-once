/* oncectl.c - operator CLI.  Exit: 0 = OK, 2 = refused, 1 = error. */
#include "proto.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

static int parse_id(const char *s, uint32_t *out)
{
    char *end;
    errno = 0;
    unsigned long v = strtoul(s, &end, 10);
    if (errno || *s == '\0' || *end != '\0' || v == 0 || v > 0xFFFFFFFFul)
        return -1;
    *out = (uint32_t)v;
    return 0;
}

static int usage(void)
{
    fprintf(stderr, "usage: oncectl status | dose N | reconcile N delivered|not_delivered\n");
    return 1;
}

int main(int argc, char **argv)
{
    req_t q = { 0, 0, 0 };
    if (argc == 2 && strcmp(argv[1], "status") == 0) {
        q.type = M_STATUS;
    } else if (argc == 3 && strcmp(argv[1], "dose") == 0 && parse_id(argv[2], &q.id) == 0) {
        q.type = M_DOSE;
    } else if (argc == 4 && strcmp(argv[1], "reconcile") == 0 && parse_id(argv[2], &q.id) == 0) {
        q.type = M_RECONCILE;
        if (strcmp(argv[3], "delivered") == 0)
            q.arg = 1;
        else if (strcmp(argv[3], "not_delivered") != 0)
            return usage();
    } else {
        return usage();
    }

    int coid = name_open(CTL_NAME, 0);
    if (coid < 0) {
        perror("name_open " CTL_NAME);
        return 1;
    }
    rep_t r;
    memset(&r, 0, sizeof r);
    if (MsgSend(coid, &q, sizeof q, &r, sizeof r) < 0) {
        perror("MsgSend");
        (void)name_close(coid);
        return 1;
    }
    (void)name_close(coid);

    if (q.type == M_STATUS) {
        if (r.in_doubt)
            printf("IN_DOUBT %u  last=%u  gate=%s\n", (unsigned)r.id, (unsigned)r.last,
                   r.gate_open ? "OPEN" : "CLOSED");
        else
            printf("CLEAN  last=%u  gate=%s\n", (unsigned)r.last, r.gate_open ? "OPEN" : "CLOSED");
        return 0;
    }
    switch (r.code) {
    case RC_OK:        puts("OK"); return 0;
    case RC_UNSTABLE:  puts("REFUSED_UNSTABLE"); return 2;
    case RC_IN_DOUBT:  printf("REFUSED_IN_DOUBT %u\n", (unsigned)r.id); return 2;
    case RC_DUPLICATE: puts("REFUSED_DUPLICATE"); return 2;
    case RC_INVALID:   puts("REFUSED_INVALID"); return 2;
    default:          puts("FAILED"); return 1;
    }
}
