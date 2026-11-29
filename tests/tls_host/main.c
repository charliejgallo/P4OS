/*
 * aos_tls.c's STARTTLS and the server's certificate, and aos_hal_ping, on
 * the Mac against tools/fake_mail.py (its SMTP submission port, which
 * offers STARTTLS with a throwaway authority the test trusts through
 * P4_SIM_EXTRA_CA).
 *
 *   tests/tls_host/run.sh
 */
#include "aos_tls.h"
#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int s_fail;
static void check(const char *what, bool ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

/* one SMTP reply, whole (the last line has a space after the code) */
static int reply(aos_tls_t *c, char *buf, int max)
{
    int n = 0;
    while (n < max - 1) {
        int r = aos_tls_recv(c, buf + n, max - 1 - n, 3000);
        if (r <= 0) return -1;
        n += r;
        buf[n] = 0;
        char *last = buf, *p;
        while ((p = strstr(last, "\r\n")) && p[2]) last = p + 2;
        if (strlen(last) >= 4 && last[3] == ' ' && strstr(last, "\r\n")) return atoi(last);
    }
    return -1;
}

static bool say(aos_tls_t *c, const char *line)
{
    return aos_tls_send(c, line, (int)strlen(line), 3000);
}

int main(int argc, char **argv)
{
    int port = argc > 1 ? atoi(argv[1]) : 10587;
    char why[160], buf[2048];

    aos_tls_t *c = aos_tls_new();
    int rc = aos_tls_open(c, "127.0.0.1", port, 0, 3000, why, sizeof why);
    check("open in the clear", rc == 0);
    check("the greeting", reply(c, buf, sizeof buf) == 220);
    say(c, "EHLO test\r\n");
    check("EHLO offers STARTTLS", reply(c, buf, sizeof buf) == 250 && strstr(buf, "STARTTLS"));
    check("no certificate in the clear", aos_tls_peer_cert(c, NULL) == 0);
    say(c, "STARTTLS\r\n");
    check("the server is ready for TLS", reply(c, buf, sizeof buf) == 220);
    rc = aos_tls_starttls(c, "127.0.0.1", 5000, why, sizeof why);
    printf("     starttls: %d %s\n", rc, why);
    check("STARTTLS verified and negotiated", rc == 0);
    say(c, "EHLO test\r\n");
    check("EHLO again, over TLS", reply(c, buf, sizeof buf) == 250 && strstr(buf, "AUTH"));
    const uint8_t *der = NULL;
    int n = aos_tls_peer_cert(c, &der);
    check("the server's certificate, DER", n > 100 && der && der[0] == 0x30);
    int64_t na = aos_tls_peer_not_after(c);
    int64_t now = (int64_t)time(NULL);
    printf("     not after: %lld (%lld days from now)\n", (long long)na, (long long)((na - now) / 86400));
    check("it expires in the future, within ten years", na > now && na < now + 3650LL * 86400);
    check("STARTTLS twice is refused", aos_tls_starttls(c, "127.0.0.1", 1000, why, sizeof why) != 0);
    aos_tls_free(c);

    /* a certificate for another name does not connect, and nothing goes on in the clear */
    c = aos_tls_new();
    aos_tls_open(c, "127.0.0.1", port, 0, 3000, NULL, 0);
    reply(c, buf, sizeof buf);
    say(c, "EHLO test\r\nSTARTTLS\r\n");
    reply(c, buf, sizeof buf);
    reply(c, buf, sizeof buf);
    rc = aos_tls_starttls(c, "mail.example.com", 5000, why, sizeof why);
    printf("     wrong name: %d %s\n", rc, why);
    check("another name: refused", rc != 0);
    check("and the connection closed", c->fd < 0);
    aos_tls_free(c);

    int ms = aos_hal_ping("127.0.0.1", 1000);
    printf("     ping 127.0.0.1: %d\n", ms);
    check("ping the Mac itself", ms >= 0 && ms < 1000);
    check("ping a name that does not exist", aos_hal_ping("no-such-host.invalid", 1000) == AOS_TCP_ERR_DNS);

    printf(s_fail ? "%d FAILED\n" : "all good\n", s_fail);
    return s_fail ? 1 : 0;
}
