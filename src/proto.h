/* proto.h - QNX message-passing protocol between oncectl, onced and act_out. */
#ifndef ACT_ONCE_PROTO_H
#define ACT_ONCE_PROTO_H

#include <stdint.h>
#include <sys/iomsg.h>

#define CTL_NAME "act_once_ctl"   /* onced, the controller  */
#define ACT_NAME "act_once_out"   /* act_out, the actuator   */

enum {                              /* above _IO_MAX: never clashes with I/O msgs */
    M_DOSE = _IO_MAX + 1,
    M_STATUS,
    M_RECONCILE,
    A_ARM,
    A_DISARM,
    A_DELIVER
};

enum { RC_OK = 0, RC_UNSTABLE, RC_IN_DOUBT, RC_DUPLICATE, RC_INVALID, RC_FAILED };

typedef struct {
    uint16_t type;      /* first field = message type, like every QNX message */
    uint16_t arg;       /* M_RECONCILE: 1 = delivered, 0 = not delivered       */
    uint32_t id;        /* command id                                         */
} req_t;

typedef struct {
    int32_t code;       /* R_*                                                 */
    uint32_t id;        /* M_STATUS: id in doubt (if any)                      */
    uint32_t last;      /* M_STATUS: highest settled id                        */
    uint8_t in_doubt;
    uint8_t gate_open;
    uint8_t pad[2];
} rep_t;

#endif
