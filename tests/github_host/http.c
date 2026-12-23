/* One call of the GitHub client's HTTP, or several over one connection, for
 * run_http.py: http METHOD URL TOKEN ETAG MAX FLAGS BODY [URL...]
 * FLAGS: t tail, n no_follow, r raw. An answer per line, as JSON. */
#include <stdio.h>
#include <stdlib.h>

#include "gh_net.h"

static const char *dash(const char *s)
{
    return strcmp(s, "-") ? s : NULL;
}

int main(int argc, char **argv)
{
    if (argc < 8) return 2;
    gh_conn_t c = { 0 };
    const char *f = argv[6];
    for (int i = 0; i == 0 || i + 7 < argc; i++) {
        gh_req_t rq = { .method = argv[1], .url = i ? argv[7 + i] : argv[2], .token = dash(argv[3]), .etag = dash(argv[4]),
                        .max_body = (size_t)atol(argv[5]), .tail = strchr(f, 't'), .no_follow = strchr(f, 'n'),
                        .accept = strchr(f, 'r') ? "application/vnd.github.raw+json" : NULL, .body = dash(argv[7]), .timeout_s = 6 };
        gh_res_t rs;
        void *before = c.c;
        bool ok = gh_http(&c, &rq, &rs);
        gh_buf_t b = { 0 };
        gh_buf_printf(&b, "{\"ok\":%s,\"status\":%d,\"err\":%d,\"len\":%u,\"cut\":%s,\"hops\":%d,\"next\":%d,\"last\":%d,\"left\":%d,\"limit\":%d,"
                          "\"retry\":%d,\"auth\":%s,\"kept\":%s,\"why\":", ok ? "true" : "false", rs.status, rs.err, (unsigned)rs.len, rs.cut ? "true" : "false",
                      rs.hops, rs.next, rs.last, rs.rate.left, rs.rate.limit, rs.retry_after, rs.auth ? "true" : "false", before && before == c.c ? "true" : "false");
        gh_buf_json(&b, rs.why);
        gh_buf_str(&b, ",\"etag\":");
        gh_buf_json(&b, rs.etag);
        gh_buf_str(&b, ",\"location\":");
        gh_buf_json(&b, rs.location ? rs.location : "");
        gh_buf_str(&b, ",\"end\":");
        gh_buf_json(&b, rs.body ? rs.body + (rs.len > 40 ? rs.len - 40 : 0) : "");
        gh_buf_str(&b, "}");
        puts(b.p);
        gh_buf_free(&b);
        gh_res_free(&rs);
    }
    gh_http_close(&c);
    return 0;
}
