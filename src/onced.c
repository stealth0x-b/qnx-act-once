/* onced.c - the controller. "Two blackouts, one dose."
 *
 *   DOSE n:  journal PENDING n (fsync)  ->  DELIVER n to act_out  ->  journal DONE n
 *
 * A power cut between PENDING and DONE leaves the outcome UNKNOWN. After reboot
 * the controller does not guess: it keeps the output disarmed and refuses n
 * (and every later command) until an operator reconciles n against the external
 * witness. A power-stability gate keeps the output disarmed after every boot.
 *
 * -U (unsafe) is a DELIBERATELY WRONG negative control: it resends the pending
 * command after reboot, like a naive retry loop. It exists only for comparison.
 */
#include "journal.h"
#include "proto.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef union {
    uint16_t type;
    struct _pulse pulse;
    req_t req;
} inmsg_t;

static journal_t J;
static int act = -1;              /* connection to act_out */
static int gate_open;
static int unsafe;
static unsigned hold_ms;

static uint64_t now_ms(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

/* Synchronous send to the actuator, bounded by a 1 s kernel timeout. */
static int send_act(uint16_t type, uint32_t id)
{
    req_t r = { type, 0, id };
    uint64_t ns = 1000000000ull;
    if (TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &ns, NULL) < 0)
        return -1;
    return MsgSend(act, &r, sizeof r, NULL, 0) < 0 ? -1 : 0;
}

static void say(const char *what, uint32_t id)
{
    printf("onced: %s %u\n", what, (unsigned)id);
    fflush(stdout);
}

/* Deliver n. Returns RC_OK, or RC_FAILED (with the journal telling the truth). */
static int deliver(uint32_t n)
{
    if (journal_append(&J, J_PENDING, n) < 0) {
        perror("journal PENDING");
        return RC_FAILED;                     /* nothing sent: nothing to doubt */
    }
    say("PENDING (durable)", n);
    if (send_act(A_DELIVER, n) < 0) {
        int e = errno;
        if (e == EPERM) {                    /* actuator refused: surely not delivered */
            (void)journal_append(&J, J_ABORTED, n);
            say("ABORTED (actuator disarmed)", n);
        } else {                             /* timeout / lost reply: truly unknown */
            say("IN DOUBT (no reply from actuator)", n);
        }
        return RC_FAILED;
    }
    if (hold_ms)                             /* demo knob: actuator confirmation latency */
        (void)usleep(hold_ms * 1000u);
    if (journal_append(&J, J_DONE, n) < 0) {
        perror("journal DONE");
        return RC_FAILED;
    }
    say("DONE", n);
    return RC_OK;
}

static void set_gate(int open, const char *why)
{
    if (open == gate_open)
        return;
    if (send_act(open ? A_ARM : A_DISARM, 0) < 0) {
        perror("arm/disarm");
        return;
    }
    gate_open = open;
    printf("onced: GATE %s%s%s\n", open ? "OPEN" : "CLOSED", why ? " reason=" : "", why ? why : "");
    fflush(stdout);
}

static void handle(int rcvid, const req_t *q)
{
    rep_t rep;
    memset(&rep, 0, sizeof rep);
    switch (q->type) {
    case M_STATUS:
        rep.code = RC_OK;
        rep.id = J.in_doubt ? J.doubt_id : 0;
        rep.last = J.last_id;
        rep.in_doubt = (uint8_t)J.in_doubt;
        rep.gate_open = (uint8_t)gate_open;
        break;
    case M_DOSE:
        if (J.in_doubt) {
            rep.code = RC_IN_DOUBT;
            rep.id = J.doubt_id;
            say("REFUSED: outcome unknown for", J.doubt_id);
        } else if (q->id <= J.last_id) {
            rep.code = RC_DUPLICATE;
            say("REFUSED: already settled", q->id);
        } else if (!gate_open) {
            rep.code = RC_UNSTABLE;
            say("REFUSED: power not stable yet for", q->id);
        } else {
            rep.code = deliver(q->id);
        }
        break;
    case M_RECONCILE:
        if (!J.in_doubt || q->id != J.doubt_id) {
            rep.code = RC_INVALID;
        } else if (journal_append(&J, q->arg ? J_RECON_DELIVERED : J_ABORTED, q->id) < 0) {
            perror("journal RECONCILE");
            rep.code = RC_FAILED;
        } else {
            rep.code = RC_OK;
            say(q->arg ? "RECONCILED as delivered" : "RECONCILED as not delivered", q->id);
        }
        break;
    default:
        (void)MsgError(rcvid, ENOSYS);
        return;
    }
    (void)MsgReply(rcvid, EOK, &rep, sizeof rep);
}

int main(int argc, char **argv)
{
    const char *path = "/data/act_once/journal.bin";
    unsigned stable_ms = 5000;
    int opt;
    while ((opt = getopt(argc, argv, "j:s:H:U")) != -1) {
        switch (opt) {
        case 'j': path = optarg; break;
        case 's': stable_ms = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'H': hold_ms = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'U': unsafe = 1; break;
        default:
            fprintf(stderr, "usage: onced [-j journal] [-s stable_ms] [-H hold_ms] [-U]\n");
            return 1;
        }
    }

    if (journal_open(&J, path) < 0 || journal_append(&J, J_BOOT, 0) < 0) {
        perror("journal");
        return 1;
    }
    printf("onced: boot, %u records, torn tail cut: %s, last=%u, %s%s\n",
           (unsigned)J.records, J.torn ? "yes" : "no", (unsigned)J.last_id,
           J.in_doubt ? "IN_DOUBT " : "CLEAN", unsafe ? " [UNSAFE MODE]" : "");
    if (J.in_doubt)
        say("outcome unknown for", J.doubt_id);
    fflush(stdout);

    for (int i = 0; i < 50 && (act = name_open(ACT_NAME, 0)) < 0; i++)
        (void)usleep(100000);
    if (act < 0) {
        perror("name_open " ACT_NAME);
        return 1;
    }
    gate_open = 1;
    set_gate(0, "boot");                      /* output disabled at every boot */

    name_attach_t *att = name_attach(NULL, CTL_NAME, 0);
    if (att == NULL) {
        perror("name_attach");
        return 1;
    }

    uint64_t t0 = now_ms();
    for (;;) {
        /* power-stability gate: continuous uptime AND no command in doubt */
        if (!gate_open && now_ms() - t0 >= stable_ms) {
            if (!J.in_doubt) {
                set_gate(1, NULL);
            } else if (unsafe) {
                set_gate(1, NULL);
                say("UNSAFE: resending pending command", J.doubt_id);
                uint32_t n = J.doubt_id;
                if (send_act(A_DELIVER, n) == 0 && journal_append(&J, J_DONE, n) == 0)
                    say("DONE", n);
            }
        }

        inmsg_t m;
        uint64_t ns = 100000000ull;           /* wake every 100 ms */
        (void)TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, NULL, &ns, NULL);
        int rcvid = MsgReceive(att->chid, &m, sizeof m, NULL);
        if (rcvid == -1) {
            if (errno == ETIMEDOUT || errno == EINTR)
                continue;
            perror("MsgReceive");
            break;
        }
        if (rcvid == 0) {
            if (m.pulse.code == _PULSE_CODE_DISCONNECT)
                (void)ConnectDetach(m.pulse.scoid);
            continue;
        }
        if (m.type == _IO_CONNECT) {
            (void)MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        handle(rcvid, &m.req);
        if (J.in_doubt && gate_open && !unsafe)
            set_gate(0, "in_doubt");
    }
    return 1;
}
