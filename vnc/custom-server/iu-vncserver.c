/* iu-vncserver — custom instrumented VNC server (Instrumented Utilities
 * Programme, Phase 2b). Capture/differencing/input/protectors are ours;
 * the RFB wire protocol is LibVNCServer 0.9.15 (pinned, see PINS.md).
 * Events: one JSON object per line over a Unix stream socket
 * (env IU_EVENT_SOCK), header record first, hash-chained per the
 * programme common envelope (instrumented-utilities/event/v1).
 * Tile hash: FNV-1a 64-bit. Full-frame hash: SHA-256 (OpenSSL).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <signal.h>
#include <ctype.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/uio.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/XShm.h>
#include <sys/shm.h>

#include <rfb/rfb.h>
#include <rfb/rfbregion.h>
#include <openssl/sha.h>
#ifdef HAVE_PNG
#include <png.h>
#endif

/* Declared in libvncserver's main.c; prototype also in rfb.h on most
 * builds — redeclaration with identical signature is legal C. */
rfbBool rfbCheckPasswordByList(rfbClientPtr cl, const char *response, int len);

#define TOOL_VERSION "0.1.0"
#define LIBVNC_REF "LibVNCServer-0.9.15"
#define LIBVNC_SHA256 "62352c7795e231dfce044beb96156065a05a05c974e5de9e023d688d8ff675d7"

/* ---------------- config ---------------- */
static int cfg_port = 5900;
static int cfg_tile = 32;
static int cfg_pass_hz = 20;
static int cfg_rate_limit = 200;      /* input events / sec / session */
static int cfg_burst_refusals = 50;   /* refusals within window -> kill */
static int cfg_burst_window_sec = 2;
static char cfg_display[64] = ":0";

static int g_test_mode = 0;
static int g_read_only = 0;
static int g_sink_failed = 0;
static int g_sink_fail_streak = 0;
static volatile int g_running = 1;
static volatile int g_shutdown_req = 0;

/* ---------------- globals ---------------- */
static Display *dpy = NULL;
static Window root_win = 0;
static int W = 0, H = 0;
static XImage *shm_img = NULL;
static XShmSegmentInfo shm_info;
static int use_shm = 0;
static unsigned char *fb = NULL;      /* framebuffer handed to libvncserver */
static uint64_t *tile_hash = NULL;
static int tiles_x = 0, tiles_y = 0;
static long pass_seq = 0;
static rfbScreenInfoPtr screen = NULL;
static char session_boot_id[40];

/* ---------------- small utils ---------------- */
static long mono_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}
static uint64_t mono_ns(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
static void ts_utc(char *buf, size_t n) {
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tmv; gmtime_r(&ts.tv_sec, &tmv);
    snprintf(buf, n, "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
             tmv.tm_hour, tmv.tm_min, tmv.tm_sec, ts.tv_nsec / 1000000L);
}
static void make_uuid(char *buf, size_t n) {
    unsigned char b[16];
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) { ssize_t r = read(fd, b, 16); (void)r; close(fd); }
    else for (int i = 0; i < 16; i++) b[i] = (unsigned char)rand();
    b[6] = (b[6] & 0x0f) | 0x40; b[8] = (b[8] & 0x3f) | 0x80;
    snprintf(buf, n, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             b[0],b[1],b[2],b[3],b[4],b[5],b[6],b[7],b[8],b[9],b[10],b[11],b[12],b[13],b[14],b[15]);
}
static void sha256_hex(const unsigned char *data, size_t len, char out[65]) {
    unsigned char d[SHA256_DIGEST_LENGTH];
    SHA256(data, len, d);
    for (int i = 0; i < SHA256_DIGEST_LENGTH; i++) sprintf(out + i * 2, "%02x", d[i]);
    out[64] = 0;
}
static char *json_escape(const char *s) {
    size_t cap = strlen(s) * 6 + 1, o = 0;
    char *out = malloc(cap);
    for (size_t i = 0; s[i]; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = c; }
        else if (c < 0x20) o += sprintf(out + o, "\\u%04x", c);
        else out[o++] = c;
    }
    out[o] = 0; return out;
}

/* ---------------- event sink ---------------- */
static int ev_fd = -1;
static unsigned long long ev_seq = 0;
static char prev_hash[65] = "0000000000000000000000000000000000000000000000000000000000000000";

static int sink_write_line(const char *line) {
    if (ev_fd < 0) { g_sink_failed = 1; return -1; }
    size_t len = strlen(line), off = 0;
    while (off < len) {
        ssize_t w = write(ev_fd, line + off, len - off);
        if (w < 0) { if (errno == EINTR) continue; break; }
        off += (size_t)w;
    }
    if (off < len) {
        g_sink_fail_streak++;
        if (g_sink_fail_streak >= 3 && !g_sink_failed) {
            g_sink_failed = 1;
            fprintf(stderr, "iu-vncserver: event sink write failing persistently; input injection DISABLED (fail-closed)\n");
        }
        return -1;
    }
    g_sink_fail_streak = 0;
    return 0;
}

/* payload is a complete JSON object string. session_id NULL -> null. */
static int emit_event(const char *kind, const char *session_id, const char *payload) {
    char eid[40], ts[40];
    make_uuid(eid, sizeof eid); ts_utc(ts, sizeof ts);
    char sidbuf[48];
    if (session_id) snprintf(sidbuf, sizeof sidbuf, "\"%s\"", session_id);
    else snprintf(sidbuf, sizeof sidbuf, "null");
    size_t cap = strlen(payload) + 1024;
    char *base = malloc(cap);
    snprintf(base, cap,
        "{\"schema\":\"instrumented-utilities/event/v1\",\"seq\":%llu,"
        "\"event_id\":\"%s\",\"ts_utc\":\"%s\",\"ts_mono_ns\":%llu,"
        "\"session_id\":%s,"
        "\"tool\":{\"name\":\"iu-vncserver\",\"version\":\"%s\","
        "\"source\":{\"repo\":\"LibVNC/libvncserver\",\"ref\":\"%s\",\"sha256\":\"%s\"}},"
        "\"kind\":\"%s\",\"payload\":%s,\"prev_hash\":\"%s\"",
        ev_seq, eid, ts, (unsigned long long)mono_ns(), sidbuf,
        TOOL_VERSION, LIBVNC_REF, LIBVNC_SHA256, kind, payload, prev_hash);
    char h[65]; sha256_hex((const unsigned char *)base, strlen(base), h);
    size_t fcap = strlen(base) + 96;
    char *full = malloc(fcap);
    snprintf(full, fcap, "%s,\"hash\":\"%s\"}\n", base, h);
    int rc = sink_write_line(full);
    strcpy(prev_hash, h);
    ev_seq++;
    free(base); free(full);
    return rc;
}

/* ---------------- client context ---------------- */
typedef struct {
    char sid[40];
    char peer[96];
    long win_start_ms;
    int win_count;
    int refusals;
    long first_refusal_ms;
    int kill_pending;
    int last_button_mask;
} ClientCtx;

static void client_peer(rfbClientPtr cl, char *buf, size_t n) {
    struct sockaddr_in sa; socklen_t sl = sizeof sa;
    if (cl->sock >= 0 && getpeername(cl->sock, (struct sockaddr *)&sa, &sl) == 0) {
        char ip[64]; inet_ntop(AF_INET, &sa.sin_addr, ip, sizeof ip);
        snprintf(buf, n, "%s:%d", ip, ntohs(sa.sin_port));
    } else if (cl->host) snprintf(buf, n, "%s", cl->host);
    else snprintf(buf, n, "unknown");
}

static void emit_session_event(const char *kind, ClientCtx *ctx, const char *outcome) {
    char *peer = json_escape(ctx ? ctx->peer : "unknown");
    char payload[512];
    snprintf(payload, sizeof payload,
        "{\"peer\":\"%s\",\"auth\":\"vnc-password\",\"auth_outcome\":\"%s\","
        "\"view_only\":%s,\"read_only\":%s,\"test_mode\":%s}",
        peer, outcome, g_read_only ? "true" : "false",
        g_read_only ? "true" : "false", g_test_mode ? "true" : "false");
    emit_event(kind, ctx ? ctx->sid : NULL, payload);
    free(peer);
}

/* ---------------- framebuffer helpers ---------------- */
static void fb_full_hash(char out[65]) {
    sha256_hex(fb, (size_t)W * H * 4, out);
}
static void emit_full_frame(const char *session_id, const char *reason) {
    char h[65]; fb_full_hash(h);
    char payload[512];
    snprintf(payload, sizeof payload,
        "{\"sha256\":\"%s\",\"width\":%d,\"height\":%d,\"depth\":24,"
        "\"tile_size\":%d,\"pass_seq\":%ld,\"reason\":\"%s\"}",
        h, W, H, cfg_tile, pass_seq, reason);
    emit_event("fb.full_frame", session_id, payload);
}

/* ---------------- pending input ACKs ---------------- */
#define MAX_PENDING 512
typedef struct {
    int active;
    char kind[24];          /* input.pointer / input.key */
    char sid[40];
    char detail[256];       /* JSON fragment describing the received event */
    char injection[64];
    int tile_x, tile_y;     /* -1 => unobserved by construction */
    long inject_pass;
    long deadline_pass;
} PendingAck;
static PendingAck pending[MAX_PENDING];

static void queue_ack(const char *kind, ClientCtx *ctx, const char *detail,
                      const char *injection, int tx, int ty) {
    for (int i = 0; i < MAX_PENDING; i++) if (!pending[i].active) {
        PendingAck *p = &pending[i];
        memset(p, 0, sizeof *p); p->active = 1;
        snprintf(p->kind, sizeof p->kind, "%s", kind);
        snprintf(p->sid, sizeof p->sid, "%s", ctx->sid);
        snprintf(p->detail, sizeof p->detail, "%s", detail);
        snprintf(p->injection, sizeof p->injection, "%s", injection);
        p->tile_x = tx; p->tile_y = ty;
        p->inject_pass = pass_seq;
        p->deadline_pass = pass_seq + 15;   /* ~0.75s at 20 passes/s */
        return;
    }
    fprintf(stderr, "iu-vncserver: pending-ack table full, dropping ack tracking\n");
}
static void emit_ack(PendingAck *p, long first_pass, const char *effect) {
    char payload[768];
    snprintf(payload, sizeof payload,
        "{%s,\"protector_verdict\":\"allow\",\"injection_result\":\"%s\","
        "\"ack\":{\"first_fb_pass\":%ld,\"effect\":\"%s\",\"inject_pass\":%ld}}",
        p->detail, p->injection, first_pass, effect, p->inject_pass);
    emit_event(p->kind, p->sid, payload);
    p->active = 0;
}
static void resolve_acks(int *changed, int nchanged, long cur_pass) {
    for (int i = 0; i < MAX_PENDING; i++) {
        PendingAck *p = &pending[i];
        if (!p->active) continue;
        int observed = 0;
        if (p->tile_x >= 0) {
            for (int j = 0; j < nchanged; j++)
                if (changed[j * 2] == p->tile_x && changed[j * 2 + 1] == p->tile_y) { observed = 1; break; }
        }
        if (observed) emit_ack(p, cur_pass, "observed");
        else if (cur_pass >= p->deadline_pass)
            emit_ack(p, -1, p->tile_x < 0 ? "unobserved" : "none-within-15-passes");
    }
}
static void flush_acks(void) {
    for (int i = 0; i < MAX_PENDING; i++)
        if (pending[i].active) emit_ack(&pending[i], -1, pending[i].tile_x < 0 ? "unobserved" : "none-within-15-passes");
}

/* ---------------- protector gate ---------------- */
/* returns 0 allow, 1 read_only, 2 rate_limit, 3 sink_failed */
static int gate_input(ClientCtx *ctx) {
    if (g_sink_failed) return 3;
    if (g_read_only) return 1;
    long now = mono_ms();
    if (now - ctx->win_start_ms >= 1000) { ctx->win_start_ms = now; ctx->win_count = 0; }
    ctx->win_count++;
    if (ctx->win_count > cfg_rate_limit) {
        if (ctx->refusals == 0 || now - ctx->first_refusal_ms > (long)cfg_burst_window_sec * 1000) {
            ctx->refusals = 0; ctx->first_refusal_ms = now;
        }
        ctx->refusals++;
        if (ctx->refusals >= cfg_burst_refusals) ctx->kill_pending = 1;
        return 2;
    }
    return 0;
}
static void emit_refusal(ClientCtx *ctx, const char *kind, const char *detail, int verdict) {
    const char *reason = verdict == 1 ? "read_only" : verdict == 2 ? "rate_limit" : "sink_failed";
    char payload[768];
    snprintf(payload, sizeof payload,
        "{%s,\"protector_verdict\":\"refused\",\"reason\":\"%s\",\"injection_result\":\"not_injected\"}",
        detail, reason);
    emit_event(kind, ctx->sid, payload);
    char p2[256];
    snprintf(p2, sizeof p2, "{\"reason\":\"%s\",\"event_kind\":\"%s\",\"refusals_in_window\":%d}",
             reason, kind, ctx->refusals);
    emit_event("protector.input_refused", ctx->sid, p2);
    if (verdict == 2 && ctx->kill_pending) {
        char p3[256];
        snprintf(p3, sizeof p3,
            "{\"reason\":\"rate_limit_burst\",\"refusals\":%d,\"burst_window_sec\":%d,\"burst_ceiling\":%d}",
            ctx->refusals, cfg_burst_window_sec, cfg_burst_refusals);
        emit_event("protector.session_killed", ctx->sid, p3);
    }
}

/* ---------------- libvncserver callbacks ---------------- */
static rfbBool our_password_check(rfbClientPtr cl, const char *response, int len) {
    rfbBool ok = rfbCheckPasswordByList(cl, response, len);
    if (!ok) {
        ClientCtx tmp; memset(&tmp, 0, sizeof tmp);
        make_uuid(tmp.sid, sizeof tmp.sid);
        client_peer(cl, tmp.peer, sizeof tmp.peer);
        emit_session_event("session.connect", &tmp, "failure");
    }
    return ok;
}

static void client_gone(rfbClientPtr cl) {
    ClientCtx *ctx = (ClientCtx *)cl->clientData;
    if (ctx) { emit_session_event("session.disconnect", ctx, "closed"); free(ctx); cl->clientData = NULL; }
}
static enum rfbNewClientAction new_client(rfbClientPtr cl) {
    ClientCtx *ctx = calloc(1, sizeof(ClientCtx));
    make_uuid(ctx->sid, sizeof ctx->sid);
    client_peer(cl, ctx->peer, sizeof ctx->peer);
    ctx->win_start_ms = mono_ms();
    cl->clientData = ctx;
    cl->clientGoneHook = client_gone;
    emit_session_event("session.connect", ctx, "success");
    emit_full_frame(ctx->sid, "client_connect");
    return RFB_CLIENT_ACCEPT;
}

static void ptr_event(int buttonMask, int x, int y, rfbClientPtr cl) {
    ClientCtx *ctx = (ClientCtx *)cl->clientData;
    if (!ctx) return;
    char detail[256];
    snprintf(detail, sizeof detail, "\"x\":%d,\"y\":%d,\"button_mask\":%d", x, y, buttonMask);
    int v = gate_input(ctx);
    if (v) { emit_refusal(ctx, "input.pointer", detail, v); return; }
    XTestFakeMotionEvent(dpy, -1, x, y, CurrentTime);
    for (int b = 0; b < 8; b++) {
        int was = (ctx->last_button_mask >> b) & 1, is = (buttonMask >> b) & 1;
        if (was != is) XTestFakeButtonEvent(dpy, b + 1, is ? True : False, CurrentTime);
    }
    ctx->last_button_mask = buttonMask;
    XFlush(dpy);
    queue_ack("input.pointer", ctx, detail, "injected", x / cfg_tile, y / cfg_tile);
}

static void focus_tile(int *tx, int *ty) {
    *tx = -1; *ty = -1;
    Window focus = 0; int rev = 0;
    XGetInputFocus(dpy, &focus, &rev);
    if (focus != 0 && focus != PointerRoot && focus != None) {
        int rx = 0, ry = 0; Window child = 0;
        if (XTranslateCoordinates(dpy, focus, root_win, 0, 0, &rx, &ry, &child)) {
            if (rx >= 0 && ry >= 0 && rx < W && ry < H) { *tx = rx / cfg_tile; *ty = ry / cfg_tile; }
        }
    }
}
static void kbd_event(rfbBool down, rfbKeySym key, rfbClientPtr cl) {
    ClientCtx *ctx = (ClientCtx *)cl->clientData;
    if (!ctx) return;
    char detail[256];
    snprintf(detail, sizeof detail, "\"keysym\":%u,\"down\":%s", (unsigned)key, down ? "true" : "false");
    int v = gate_input(ctx);
    if (v) { emit_refusal(ctx, "input.key", detail, v); return; }
    const char *inj = "injected";
    KeyCode kc = XKeysymToKeycode(dpy, (KeySym)key);
    if (kc == 0) inj = "no_keycode";
    else { XTestFakeKeyEvent(dpy, kc, down ? True : False, CurrentTime); XFlush(dpy); }
    int tx, ty; focus_tile(&tx, &ty);
    queue_ack("input.key", ctx, detail, inj, tx, ty);
}

/* ---------------- capture + differencing ---------------- */
static uint64_t fnv1a_tile(const unsigned char *img, int stride, int tx, int ty) {
    uint64_t h = 1469598103934665603ull;
    int x0 = tx * cfg_tile, y0 = ty * cfg_tile;
    int x1 = x0 + cfg_tile < W ? x0 + cfg_tile : W;
    int y1 = y0 + cfg_tile < H ? y0 + cfg_tile : H;
    for (int y = y0; y < y1; y++) {
        const unsigned char *row = img + (size_t)y * stride + (size_t)x0 * 4;
        for (int i = 0; i < (x1 - x0) * 4; i++) { h ^= row[i]; h *= 1099511628211ull; }
    }
    return h;
}

static void do_pass(void) {
    XImage *img = NULL; int transient = 0;
    if (use_shm) {
        if (!XShmGetImage(dpy, root_win, shm_img, 0, 0, AllPlanes)) return;
        img = shm_img;
    } else {
        img = XGetImage(dpy, root_win, 0, 0, W, H, AllPlanes, ZPixmap);
        if (!img) return; transient = 1;
    }
    const unsigned char *data = (const unsigned char *)img->data;
    int stride = img->bytes_per_line;
    for (int y = 0; y < H; y++)
        memcpy(fb + (size_t)y * W * 4, data + (size_t)y * stride, (size_t)W * 4);

    int max_tiles = tiles_x * tiles_y;
    int *changed = malloc(sizeof(int) * 2 * max_tiles);
    int n = 0, bx0 = W, by0 = H, bx1 = 0, by1 = 0;
    for (int ty = 0; ty < tiles_y; ty++) for (int tx = 0; tx < tiles_x; tx++) {
        uint64_t h = fnv1a_tile(data, stride, tx, ty);
        int idx = ty * tiles_x + tx;
        if (h != tile_hash[idx]) {
            tile_hash[idx] = h;
            changed[n * 2] = tx; changed[n * 2 + 1] = ty; n++;
            int px0 = tx * cfg_tile, py0 = ty * cfg_tile;
            int px1 = px0 + cfg_tile < W ? px0 + cfg_tile : W;
            int py1 = py0 + cfg_tile < H ? py0 + cfg_tile : H;
            if (px0 < bx0) bx0 = px0; if (py0 < by0) by0 = py0;
            if (px1 > bx1) bx1 = px1; if (py1 > by1) by1 = py1;
        }
    }
    pass_seq++;
    if (n > 0) {
        sraRegionPtr rgn = sraRgnCreateRect(bx0, by0, bx1, by1);
        rfbMarkRegionAsModified(screen, rgn);
        sraRgnDestroy(rgn);
        /* payload: capped tile list */
        int cap = n > 256 ? 256 : n;
        size_t pcap = 64 * 1024; size_t po = 0;
        char *payload = malloc(pcap);
        po += snprintf(payload + po, pcap - po,
            "{\"pass_seq\":%ld,\"fb_generation\":%ld,\"changed_tile_count\":%d,"
            "\"changed_pixel_estimate\":%d,\"truncated\":%s,"
            "\"union_bbox\":{\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d},\"changed_tiles\":[",
            pass_seq, pass_seq, n, n * cfg_tile * cfg_tile, n > 256 ? "true" : "false",
            bx0, by0, bx1 - bx0, by1 - by0);
        for (int i = 0; i < cap; i++)
            po += snprintf(payload + po, pcap - po, "%s[%d,%d]", i ? "," : "", changed[i * 2], changed[i * 2 + 1]);
        snprintf(payload + po, pcap - po, "]}");
        emit_event("fb.region_update", NULL, payload);
        free(payload);
    }
    resolve_acks(changed, n, pass_seq);
    free(changed);
    if (transient) XDestroyImage(img);
}

/* ---------------- snapshot ---------------- */
static const char *snapshot_path(void) {
    const char *p = getenv("IU_SNAPSHOT_PATH");
    if (p && *p) return p;
#ifdef HAVE_PNG
    return "iu-snapshot.png";
#else
    return "iu-snapshot.ppm";
#endif
}
static int write_snapshot(char *fmt, size_t fmtn, char *hash_out) {
    const char *path = snapshot_path();
#ifdef HAVE_PNG
    FILE *f = fopen(path, "wb"); if (!f) return -1;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png_create_info_struct(png);
    if (!png || !info) { fclose(f); return -1; }
    if (setjmp(png_jmpbuf(png))) { fclose(f); return -1; }
    png_init_io(png, f);
    png_set_IHDR(png, info, W, H, 8, PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    unsigned char *row = malloc((size_t)W * 3);
    for (int y = 0; y < H; y++) {
        const unsigned char *src = fb + (size_t)y * W * 4;
        for (int x = 0; x < W; x++) { row[x*3] = src[x*4+2]; row[x*3+1] = src[x*4+1]; row[x*3+2] = src[x*4]; }
        png_write_row(png, row);
    }
    free(row); png_write_end(png, NULL); png_destroy_write_struct(&png, &info); fclose(f);
    snprintf(fmt, fmtn, "png");
#else
    FILE *f = fopen(path, "wb"); if (!f) return -1;
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) { fputc(fb[i*4+2], f); fputc(fb[i*4+1], f); fputc(fb[i*4], f); }
    fclose(f);
    snprintf(fmt, fmtn, "ppm");
#endif
    fb_full_hash(hash_out);
    return 0;
}

/* ---------------- control socket ---------------- */
static int ctl_listen = -1, ctl_conn = -1;
static char ctl_buf[8192]; static size_t ctl_len = 0;

static int json_get_str(const char *s, const char *key, char *out, size_t n) {
    char pat[64]; snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(s, pat); if (!p) return 0;
    p = strchr(p + strlen(pat), ':'); if (!p) return 0; p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '"') return 0; p++;
    size_t o = 0; while (*p && *p != '"' && o + 1 < n) out[o++] = *p++;
    out[o] = 0; return 1;
}
static int json_get_int(const char *s, const char *key, long *out) {
    char pat[64]; snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(s, pat); if (!p) return 0;
    p = strchr(p + strlen(pat), ':'); if (!p) return 0; p++;
    *out = strtol(p, NULL, 10); return 1;
}
static int json_get_bool(const char *s, const char *key, int *out) {
    char pat[64]; snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(s, pat); if (!p) return 0;
    p = strchr(p + strlen(pat), ':'); if (!p) return 0; p++;
    while (*p == ' ' || *p == '\t') p++;
    if (strncmp(p, "true", 4) == 0) { *out = 1; return 1; }
    if (strncmp(p, "false", 5) == 0) { *out = 0; return 1; }
    return 0;
}
static int count_clients(void) {
    int c = 0; rfbClientIteratorPtr it = rfbGetClientIterator(screen);
    rfbClientPtr cl; while ((cl = rfbClientIteratorNext(it)) != NULL) c++;
    rfbReleaseClientIterator(it); return c;
}
static void ctl_reply(const char *json) {
    if (ctl_conn < 0) return;
    size_t len = strlen(json), off = 0;
    while (off < len) { ssize_t w = write(ctl_conn, json + off, len - off); if (w <= 0) break; off += (size_t)w; }
}
static void handle_ctl_line(char *line) {
    char cmd[64] = "";
    json_get_str(line, "command", cmd, sizeof cmd);
    char reply[1024]; char outcome[64] = "ok";
    if (strcmp(cmd, "status") == 0) {
        snprintf(reply, sizeof reply,
            "{\"ok\":true,\"command\":\"status\",\"read_only\":%s,\"rate_limit\":%d,"
            "\"clients\":%d,\"pass_seq\":%ld,\"sink_failed\":%s,\"test_mode\":%s}\n",
            g_read_only ? "true" : "false", cfg_rate_limit, count_clients(), pass_seq,
            g_sink_failed ? "true" : "false", g_test_mode ? "true" : "false");
    } else if (strcmp(cmd, "snapshot") == 0) {
        char fmt[8] = "", h[65] = "";
        if (write_snapshot(fmt, sizeof fmt, h) == 0) {
            emit_full_frame(NULL, "control_snapshot");
            snprintf(reply, sizeof reply,
                "{\"ok\":true,\"command\":\"snapshot\",\"format\":\"%s\",\"path\":\"%s\",\"sha256\":\"%s\"}\n",
                fmt, snapshot_path(), h);
        } else { snprintf(outcome, sizeof outcome, "error"); snprintf(reply, sizeof reply, "{\"ok\":false,\"command\":\"snapshot\",\"error\":\"write_failed\"}\n"); }
    } else if (strcmp(cmd, "set_read_only") == 0) {
        int v = 0; if (json_get_bool(line, "value", &v)) g_read_only = v;
        snprintf(reply, sizeof reply, "{\"ok\":true,\"command\":\"set_read_only\",\"read_only\":%s}\n", g_read_only ? "true" : "false");
    } else if (strcmp(cmd, "set_rate_limit") == 0) {
        long v = 0; if (json_get_int(line, "value", &v) && v > 0) cfg_rate_limit = (int)v;
        snprintf(reply, sizeof reply, "{\"ok\":true,\"command\":\"set_rate_limit\",\"rate_limit\":%d}\n", cfg_rate_limit);
    } else if (strcmp(cmd, "kill_session") == 0) {
        char sid[64] = ""; json_get_str(line, "session_id", sid, sizeof sid);
        rfbClientPtr to_close[64]; int tc = 0;
        rfbClientIteratorPtr it = rfbGetClientIterator(screen); rfbClientPtr cl;
        while ((cl = rfbClientIteratorNext(it)) != NULL) {
            ClientCtx *ctx = (ClientCtx *)cl->clientData;
            if (sid[0] == 0 || (ctx && strcmp(ctx->sid, sid) == 0)) { if (tc < 64) to_close[tc++] = cl; }
        }
        rfbReleaseClientIterator(it);
        for (int i = 0; i < tc; i++) rfbCloseClient(to_close[i]);
        snprintf(reply, sizeof reply, "{\"ok\":true,\"command\":\"kill_session\",\"killed\":%d}\n", tc);
    } else if (strcmp(cmd, "shutdown") == 0) {
        snprintf(reply, sizeof reply, "{\"ok\":true,\"command\":\"shutdown\"}\n");
        g_shutdown_req = 1;
    } else {
        snprintf(outcome, sizeof outcome, "unknown_command");
        snprintf(reply, sizeof reply, "{\"ok\":false,\"command\":\"%s\",\"error\":\"unknown_command\"}\n", cmd);
    }
    /* control.command event record for every command */
    char *ecmd = json_escape(cmd);
    char payload[512];
    snprintf(payload, sizeof payload, "{\"command\":\"%s\",\"outcome\":\"%s\"}", ecmd, outcome);
    free(ecmd);
    emit_event("control.command", NULL, payload);
    ctl_reply(reply);
}
static void ctl_poll(void) {
    fd_set rf; FD_ZERO(&rf);
    int maxfd = -1;
    if (ctl_listen >= 0) { FD_SET(ctl_listen, &rf); maxfd = ctl_listen; }
    if (ctl_conn >= 0) { FD_SET(ctl_conn, &rf); if (ctl_conn > maxfd) maxfd = ctl_conn; }
    if (maxfd < 0) return;
    struct timeval tv = {0, 0};
    if (select(maxfd + 1, &rf, NULL, NULL, &tv) <= 0) return;
    if (ctl_listen >= 0 && FD_ISSET(ctl_listen, &rf)) {
        int c = accept(ctl_listen, NULL, NULL);
        if (c >= 0) {
            struct ucred uc; socklen_t ul = sizeof uc;
            if (getsockopt(c, SOL_SOCKET, SO_PEERCRED, &uc, &ul) == 0 && uc.uid == getuid()) {
                if (ctl_conn >= 0) close(ctl_conn);
                ctl_conn = c; ctl_len = 0;
            } else { fprintf(stderr, "iu-vncserver: control connection refused (peer uid mismatch)\n"); close(c); }
        }
    }
    if (ctl_conn >= 0 && FD_ISSET(ctl_conn, &rf)) {
        ssize_t r = read(ctl_conn, ctl_buf + ctl_len, sizeof ctl_buf - ctl_len - 1);
        if (r <= 0) { close(ctl_conn); ctl_conn = -1; ctl_len = 0; return; }
        ctl_len += (size_t)r; ctl_buf[ctl_len] = 0;
        char *start = ctl_buf, *nl;
        while ((nl = strchr(start, '\n')) != NULL) {
            *nl = 0; if (*start) handle_ctl_line(start);
            start = nl + 1;
            if (g_shutdown_req) break;
        }
        size_t rem = strlen(start);
        memmove(ctl_buf, start, rem); ctl_len = rem;
    }
}

/* ---------------- config ---------------- */
static char cfg_sha[65] = "";
static int cfg_newly_pinned = 0;
static void load_config(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "iu-vncserver: cannot open config %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = malloc(sz + 1); size_t rd = fread(buf, 1, sz, f); fclose(f);
    buf[rd] = 0;
    sha256_hex((const unsigned char *)buf, rd, cfg_sha);
    /* pin check (TOFU) */
    char pinpath[1024]; snprintf(pinpath, sizeof pinpath, "%s.pin", path);
    FILE *pf = fopen(pinpath, "r");
    if (pf) {
        char pinned[128] = ""; size_t pr = fread(pinned, 1, 127, pf); fclose(pf);
        pinned[pr] = 0; pinned[strcspn(pinned, " \r\n")] = 0;
        if (strcmp(pinned, cfg_sha) != 0) {
            fprintf(stderr, "iu-vncserver: CONFIG HASH MISMATCH (pinned %s, current %s) — refusing startup (fail-closed)\n", pinned, cfg_sha);
            exit(3);
        }
    } else {
        pf = fopen(pinpath, "w");
        if (pf) { fprintf(pf, "%s\n", cfg_sha); fclose(pf); cfg_newly_pinned = 1; }
    }
    /* parse key=value */
    char *save = NULL, *line = strtok_r(buf, "\n", &save);
    while (line) {
        char *eq = strchr(line, '=');
        if (eq) {
            *eq = 0; char *k = line, *v = eq + 1;
            while (isspace((unsigned char)*k)) k++;
            while (isspace((unsigned char)*v)) v++;
            if (!strcmp(k, "port")) cfg_port = atoi(v);
            else if (!strcmp(k, "tile_size")) cfg_tile = atoi(v);
            else if (!strcmp(k, "pass_hz")) cfg_pass_hz = atoi(v);
            else if (!strcmp(k, "rate_limit")) cfg_rate_limit = atoi(v);
            else if (!strcmp(k, "burst_refusals")) cfg_burst_refusals = atoi(v);
            else if (!strcmp(k, "burst_window_sec")) cfg_burst_window_sec = atoi(v);
            else if (!strcmp(k, "display")) snprintf(cfg_display, sizeof cfg_display, "%s", v);
        }
        line = strtok_r(NULL, "\n", &save);
    }
    free(buf);
    if (cfg_tile <= 0) cfg_tile = 32;
    if (cfg_pass_hz <= 0) cfg_pass_hz = 20;
}

/* ---------------- main ---------------- */
static void on_signal(int s) { (void)s; g_running = 0; }

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_signal); signal(SIGTERM, on_signal);
    const char *cfg_path = getenv("IU_CONFIG");
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--config") && i + 1 < argc) cfg_path = argv[++i];
    if (cfg_path) load_config(cfg_path);
    const char *disp_env = getenv("DISPLAY");
    if (disp_env && *disp_env) snprintf(cfg_display, sizeof cfg_display, "%s", disp_env);

    const char *password = getenv("IU_VNC_PASSWORD");
    const char *tl = getenv("IU_TEST_LOOPBACK");
    if (tl && !strcmp(tl, "1")) g_test_mode = 1;
    if (!password || !*password) {
        if (!g_test_mode) {
            fprintf(stderr, "iu-vncserver: IU_VNC_PASSWORD not set and IU_TEST_LOOPBACK!=1 — refusing startup (security type None not allowed)\n");
            return 2;
        }
        password = NULL;
    }

    /* event sink */
    const char *evsock = getenv("IU_EVENT_SOCK");
    if (evsock && *evsock) {
        ev_fd = socket(AF_UNIX, SOCK_STREAM, 0);
        struct sockaddr_un un; memset(&un, 0, sizeof un);
        un.sun_family = AF_UNIX; snprintf(un.sun_path, sizeof un.sun_path, "%s", evsock);
        int tries = 0;
        while (connect(ev_fd, (struct sockaddr *)&un, sizeof un) != 0) {
            if (++tries > 50) { fprintf(stderr, "iu-vncserver: cannot connect event socket %s\n", evsock); return 2; }
            usleep(100000);
        }
    } else {
        const char *evfile = getenv("IU_EVENT_FILE");
        if (evfile) ev_fd = open(evfile, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (ev_fd < 0) { fprintf(stderr, "iu-vncserver: no event sink (IU_EVENT_SOCK/IU_EVENT_FILE)\n"); return 2; }
    }

    /* X display + capture */
    dpy = XOpenDisplay(cfg_display);
    if (!dpy) { fprintf(stderr, "iu-vncserver: cannot open display %s\n", cfg_display); return 2; }
    root_win = DefaultRootWindow(dpy);
    XWindowAttributes attrs; XGetWindowAttributes(dpy, root_win, &attrs);
    W = attrs.width; H = attrs.height;
    int xtest_major, xtest_minor, evb, erb;
    if (!XTestQueryExtension(dpy, &evb, &erb, &xtest_major, &xtest_minor)) {
        fprintf(stderr, "iu-vncserver: XTEST extension missing\n"); return 2;
    }
    tiles_x = (W + cfg_tile - 1) / cfg_tile; tiles_y = (H + cfg_tile - 1) / cfg_tile;
    tile_hash = calloc((size_t)tiles_x * tiles_y, sizeof(uint64_t));
    fb = calloc((size_t)W * H, 4);
    /* XShm capture (polling fallback: XGetImage) */
    if (XShmQueryExtension(dpy)) {
        shm_img = XShmCreateImage(dpy, attrs.visual, attrs.depth, ZPixmap, NULL, &shm_info, W, H);
        if (shm_img) {
            shm_info.shmid = shmget(IPC_PRIVATE, shm_img->bytes_per_line * shm_img->height, IPC_CREAT | 0600);
            if (shm_info.shmid >= 0) {
                shm_info.shmaddr = shm_img->data = shmat(shm_info.shmid, NULL, 0);
                shm_info.readOnly = False;
                if (XShmAttach(dpy, &shm_info)) { use_shm = 1; XSync(dpy, False); }
                else { shmdt(shm_info.shmaddr); shmctl(shm_info.shmid, IPC_RMID, NULL); }
            }
        }
    }
    fprintf(stderr, "iu-vncserver: display %s %dx%d capture=%s tile=%d pass_hz=%d\n",
            cfg_display, W, H, use_shm ? "XShm" : "XGetImage-fallback", cfg_tile, cfg_pass_hz);

    /* header record (first on the sink) */
    make_uuid(session_boot_id, sizeof session_boot_id);
    {
        char payload[1024];
        snprintf(payload, sizeof payload,
            "{\"tool_name\":\"iu-vncserver\",\"tool_version\":\"%s\",\"boot_id\":\"%s\","
            "\"libvncserver\":{\"repo\":\"LibVNC/libvncserver\",\"ref\":\"%s\",\"sha256\":\"%s\"},"
            "\"tile_hash\":\"FNV-1a-64\",\"tile_size\":%d,\"pass_hz\":%d,\"port\":%d,"
            "\"capture\":\"%s\",\"test_mode\":%s,\"config_sha256\":\"%s\"}",
            TOOL_VERSION, session_boot_id, LIBVNC_REF, LIBVNC_SHA256,
            cfg_tile, cfg_pass_hz, cfg_port, use_shm ? "XShm" : "XGetImage",
            g_test_mode ? "true" : "false", cfg_sha);
        emit_event("tool.header", NULL, payload);
    }
    if (cfg_newly_pinned) {
        char payload[256];
        snprintf(payload, sizeof payload, "{\"config_sha256\":\"%s\",\"pin\":\"first_run_tofu\"}", cfg_sha);
        emit_event("protector.config_pinned", NULL, payload);
    }

    /* libvncserver screen */
    char portstr[16]; snprintf(portstr, sizeof portstr, "%d", cfg_port);
    char *rargv[8]; int rargc = 0;
    rargv[rargc++] = (char *)"iu-vncserver";
    rargv[rargc++] = (char *)"-rfbport"; rargv[rargc++] = portstr;
    if (g_test_mode) rargv[rargc++] = (char *)"-localhost";
    rargv[rargc] = NULL;
    screen = rfbGetScreen(&rargc, rargv, W, H, 8, 3, 4);
    if (!screen) { fprintf(stderr, "iu-vncserver: rfbGetScreen failed\n"); return 2; }
    screen->frameBuffer = (char *)fb;
    screen->desktopName = "iu-vncserver";
    screen->serverFormat.bitsPerPixel = 32;
    screen->serverFormat.depth = 24;
    screen->serverFormat.trueColour = TRUE;
    screen->serverFormat.redMax = 255; screen->serverFormat.greenMax = 255; screen->serverFormat.blueMax = 255;
    screen->serverFormat.redShift = 16; screen->serverFormat.greenShift = 8; screen->serverFormat.blueShift = 0;
    screen->alwaysShared = TRUE;
    screen->ptrAddEvent = ptr_event;
    screen->kbdAddEvent = kbd_event;
    screen->newClientHook = new_client;
    if (password) {
        char **pwlist = malloc(2 * sizeof(char *));
        pwlist[0] = (char *)password; pwlist[1] = NULL;
        screen->authPasswdData = pwlist;
        screen->passwordCheck = our_password_check;
    }
    rfbInitServer(screen);

    /* control socket */
    const char *ctlsock = getenv("IU_CTL_SOCK");
    if (ctlsock && *ctlsock) {
        ctl_listen = socket(AF_UNIX, SOCK_STREAM, 0);
        struct sockaddr_un un; memset(&un, 0, sizeof un);
        un.sun_family = AF_UNIX; snprintf(un.sun_path, sizeof un.sun_path, "%s", ctlsock);
        unlink(ctlsock);
        if (bind(ctl_listen, (struct sockaddr *)&un, sizeof un) == 0) listen(ctl_listen, 4);
        else { fprintf(stderr, "iu-vncserver: control socket bind failed: %s\n", strerror(errno)); ctl_listen = -1; }
    }

    do_pass(); /* prime framebuffer + hashes */
    fprintf(stderr, "iu-vncserver: listening on port %d (test_mode=%d)\n", cfg_port, g_test_mode);

    long interval_ms = 1000 / cfg_pass_hz;
    long next_pass = mono_ms();
    while (g_running && !g_shutdown_req) {
        rfbProcessEvents(screen, 2000);
        ctl_poll();
        /* pending session kills (deferred from callbacks) */
        {
            rfbClientPtr to_close[64]; int tc = 0;
            rfbClientIteratorPtr it = rfbGetClientIterator(screen); rfbClientPtr cl;
            while ((cl = rfbClientIteratorNext(it)) != NULL) {
                ClientCtx *ctx = (ClientCtx *)cl->clientData;
                if (ctx && ctx->kill_pending && tc < 64) to_close[tc++] = cl;
            }
            rfbReleaseClientIterator(it);
            for (int i = 0; i < tc; i++) rfbCloseClient(to_close[i]);
        }
        long now = mono_ms();
        if (now >= next_pass) { do_pass(); next_pass = now + interval_ms; }
    }

    /* shutdown: final records, drop clients */
    flush_acks();
    {
        rfbClientPtr to_close[64]; int tc = 0;
        rfbClientIteratorPtr it = rfbGetClientIterator(screen); rfbClientPtr cl;
        while ((cl = rfbClientIteratorNext(it)) != NULL && tc < 64) to_close[tc++] = cl;
        rfbReleaseClientIterator(it);
        for (int i = 0; i < tc; i++) rfbCloseClient(to_close[i]);
    }
    rfbProcessEvents(screen, 100000);
    if (ctl_conn >= 0) close(ctl_conn);
    if (ctl_listen >= 0) close(ctl_listen);
    if (ctlsock && *ctlsock) unlink(ctlsock);
    rfbScreenCleanup(screen);
    if (ev_fd >= 0) close(ev_fd);
    fprintf(stderr, "iu-vncserver: shutdown complete, passes=%ld events=%llu\n", pass_seq, ev_seq);
    return 0;
}
