/* actuator.c -> act_out: the "pump". Starts DISARMED.
 *
 * DELIVER n while armed writes ONE line "WITNESS DOSE n" to the serial port.
 * That line leaves the machine: the host counts it. It is the external witness,
 * the thing the controller can never see after a power cut.
 */
#include "proto.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <termios.h>
#include <unistd.h>

typedef union {
    uint16_t type;
    struct _pulse pulse;
    req_t req;
} inmsg_t;

int main(int argc, char **argv)
{
    const char *out = "/dev/ser1";
    int opt;
    while ((opt = getopt(argc, argv, "o:")) != -1) {
        if (opt == 'o')
            out = optarg;
        else {
            fprintf(stderr, "usage: act_out [-o device]\n");
            return 1;
        }
    }

    int fd = open(out, O_WRONLY | O_APPEND | O_CREAT, 0600);
    if (fd < 0) {
        perror("open witness");
        return 1;
    }
    name_attach_t *att = name_attach(NULL, ACT_NAME, 0);
    if (att == NULL) {
        perror("name_attach");
        (void)close(fd);
        return 1;
    }
    printf("act_out: ready, DISARMED, witness=%s\n", out);
    fflush(stdout);

    int armed = 0;
    for (;;) {
        inmsg_t m;
        int rcvid = MsgReceive(att->chid, &m, sizeof m, NULL);
        if (rcvid == -1) {
            if (errno == EINTR)
                continue;
            perror("MsgReceive");
            break;
        }
        if (rcvid == 0) {                        /* pulse */
            if (m.pulse.code == _PULSE_CODE_DISCONNECT)
                (void)ConnectDetach(m.pulse.scoid);
            continue;
        }
        if (m.type == _IO_CONNECT) {             /* name_open() handshake */
            (void)MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        switch (m.type) {
        case A_ARM:
            armed = 1;
            (void)MsgReply(rcvid, EOK, NULL, 0);
            break;
        case A_DISARM:
            armed = 0;
            (void)MsgReply(rcvid, EOK, NULL, 0);
            break;
        case A_DELIVER: {
            if (!armed) {                        /* output disabled: refuse */
                (void)MsgError(rcvid, EPERM);
                break;
            }
            char line[64];
            int len = snprintf(line, sizeof line, "WITNESS DOSE %u\r\n", (unsigned)m.req.id);
            if (write(fd, line, (size_t)len) != len) {
                (void)MsgError(rcvid, EIO);
                break;
            }
            if (isatty(fd))
                (void)tcdrain(fd);               /* the bytes left the UART */
            else
                (void)fsync(fd);
            (void)MsgReply(rcvid, EOK, NULL, 0);
            break;
        }
        default:
            (void)MsgError(rcvid, ENOSYS);
        }
    }
    (void)name_detach(att, 0);
    (void)close(fd);
    return 1;
}
