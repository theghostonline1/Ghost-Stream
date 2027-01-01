/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * engine.c: the Ghost Stream console engine, the service the app drives.
 *
 *   :9962/tcp  HTTP control API for the app (status, config, start, stop, quit)
 *   :9961/udp  viewer HELLO / FEEDBACK / BYE / PING in; media slices, audio
 *              frames and PONG out to the viewer's address
 *   :9963/tcp  MPEG-TS over HTTP for OBS (video + AAC audio)
 *
 * The screen comes from the console's own capture service on its hardware
 * encoder (ps5s_avcap.h): H.264 or HEVC up to 4K60 plus the system audio. Each
 * access unit goes out the moment the service hands it over. The test pattern
 * is rendered here and encoded with x264, as a check that needs no capture.
 *
 * One engine at a time: a new one asks the running one to quit, then takes its
 * ports. Logs to /data/ps5stream/engine.log and klog.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/cpuset.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <ps5/klog.h>
#include <x264.h>

#include "../../proto/ps5stream_proto.h"
#include "../ps5s_packetize.h"
#include "../ps5s_mpegts.h"
#include "../ps5s_avcap.h"

#define ENGINE_VERSION "1.0.0"
#define PROCESS_NAME "ghoststream.elf"
#define API_PORT 9962
#define OBS_RING_BYTES (64u << 20)  /* 1 s of the top bitrate (400 Mbps) + slack */
#define OBS_PORT 9963    /* MPEG-TS over HTTP: OBS Media Source http://<ps5>:9963/stream.ts */
#ifndef DATA_DIR
#define DATA_DIR "/data/ps5stream"  /* a Mac test build can point it elsewhere */
#endif
#define LOG_PATH DATA_DIR "/engine.log"
#define LAST_VIEWER_PATH DATA_DIR "/last-viewer"

#define VIEWER_TIMEOUT_US 3000000ull  /* no HELLO for this long: viewer gone   */
#define FEEDBACK_FRESH_US 1500000ull  /* older feedback is not shown as live   */
#define STATS_WINDOW_US    500000ull
#define GIGABIT_MBPS 940.0            /* usable wired-gigabit throughput        */

/* ---- log ------------------------------------------------------------------ */

static FILE *g_log;
static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;

static uint64_t mono_us(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
}

static void L(const char *fmt, ...) {
  char line[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  klog_printf("ps5stream: %s\n", line);
  pthread_mutex_lock(&g_log_lock);
  if (g_log) {
    fprintf(g_log, "%10.3f %s\n", mono_us() / 1e6, line);
    fflush(g_log);
  }
  pthread_mutex_unlock(&g_log_lock);
}

/* ---- engine state ----------------------------------------------------------- */

enum { STREAM_IDLE, STREAM_STARTING, STREAM_LIVE };
enum { POLICY_FIRST, POLICY_LAST };

#define CAPTURE_PATTERN 0
#define CAPTURE_SCREEN  1   /* the live composited screen (home menu + games) */

typedef struct {
  int width, height, fps, codec, kbps;
  int capture;              /* CAPTURE_PATTERN or CAPTURE_SCREEN */
  int audio;                /* the stream carries AAC audio */
  const char *encoder;
} stream_cfg_t;

typedef struct {
  double fps, send_fps, mbps, encode_ms, latency_ms;
  uint32_t frames, slices_lost, dropped, late;
  int have_latency;
} stream_stats_t;

typedef struct {
  pthread_mutex_t lock;
  int udp;

  /* the viewer we stream to */
  struct sockaddr_in viewer;
  int have_viewer;
  uint64_t viewer_seen_us;
  int policy;
  char last_viewer_ip[INET_ADDRSTRLEN];

  /* its latest feedback, plus the counters when the stream started */
  ps5s_feedback_t fb;
  int fb_extended;
  uint64_t fb_us;
  uint32_t base_lost, base_dropped;
  int have_base;
  atomic_int want_idr;

  /* the stream */
  int stream;
  stream_cfg_t cfg;
  uint64_t live_since_us;   /* when the stream went live (its time on air) */
  stream_stats_t stats;
  atomic_int stop;
  pthread_t thread;
  int thread_live;

  /* OBS MPEG-TS-over-HTTP sink: one connected OBS client at a time (obs_fd, -1
   * when nobody is watching). The stream thread muxes into a ring; the OBS thread
   * drains it to the socket, so a slow OBS never stalls the encoder. obs_lock
   * covers all of it. obs_fresh: a new client needs a fresh muxer + keyframe
   * (2 = waiting for it, also after OBS fell behind). obs_skips counts those.
   * obs_gone_us = when the last client left. */
  pthread_mutex_t obs_lock;
  pthread_cond_t obs_cond;
  int obs_fd;
  int obs_fresh;
  uint32_t obs_skips;
  ps5s_ts_t obs_ts;
  uint8_t *obs_ring;
  uint64_t obs_head, obs_tail;  /* bytes ever written / ever sent */
  _Atomic uint64_t obs_gone_us;

  /* last thing the app should tell the user about (toast) */
  uint32_t event_seq;
  char event[160];

  atomic_int quit;
} engine_t;

static engine_t g_engine;

static void post_event(engine_t *e, const char *text) {  /* caller holds e->lock */
  e->event_seq++;
  snprintf(e->event, sizeof e->event, "%s", text);
  L("event %u: %s", e->event_seq, text);
}

/* ---- test pattern (I420, BT.709 limited range) ------------------------------ */

typedef struct {
  int w, h;
  uint8_t *bg[3], *pic[3];
  int box_x, box_y, box_s;           /* where the box was drawn last frame       */
  int cnt_x, cnt_y, cnt_w, cnt_h;    /* the frame counter plate                  */
  int noise_x, noise_y;              /* moving grain to the bottom-right corner  */
  uint64_t seed;
} pattern_t;

static const uint8_t BARS[7][3] = {  /* 75% bars: white yellow cyan green magenta red blue */
  {180, 128, 128}, {168, 44, 136}, {145, 147, 44}, {133, 63, 52},
  {63, 193, 204}, {51, 109, 212}, {28, 212, 120},
};

static void fill(uint8_t **p, int w, int x, int y, int rw, int rh, uint8_t Y, uint8_t U, uint8_t V) {
  for (int r = 0; r < rh; r++) memset(p[0] + (size_t)(y + r) * w + x, Y, rw);
  for (int r = 0; r < rh / 2; r++) {
    memset(p[1] + (size_t)(y / 2 + r) * (w / 2) + x / 2, U, rw / 2);
    memset(p[2] + (size_t)(y / 2 + r) * (w / 2) + x / 2, V, rw / 2);
  }
}

static void restore(pattern_t *t, int x, int y, int rw, int rh) {
  for (int r = 0; r < rh; r++) {
    size_t o = (size_t)(y + r) * t->w + x;
    memcpy(t->pic[0] + o, t->bg[0] + o, rw);
  }
  for (int r = 0; r < rh / 2; r++) {
    size_t o = (size_t)(y / 2 + r) * (t->w / 2) + x / 2;
    memcpy(t->pic[1] + o, t->bg[1] + o, rw / 2);
    memcpy(t->pic[2] + o, t->bg[2] + o, rw / 2);
  }
}

static int pattern_open(pattern_t *t, int w, int h) {
  memset(t, 0, sizeof *t);
  t->w = w; t->h = h;
  size_t sizes[3] = {(size_t)w * h, (size_t)w * h / 4, (size_t)w * h / 4};
  for (int i = 0; i < 3; i++) {
    t->bg[i] = malloc(sizes[i]);
    t->pic[i] = malloc(sizes[i]);
    if (!t->bg[i] || !t->pic[i]) return -1;
  }
  int bars_h = (h * 2 / 3) & ~1;
  for (int b = 0; b < 7; b++) {
    int x0 = (w * b / 7) & ~1, x1 = (w * (b + 1) / 7) & ~1;
    fill(t->bg, w, x0, 0, x1 - x0, bars_h, BARS[b][0], BARS[b][1], BARS[b][2]);
  }
  for (int y = bars_h; y < h; y++)  /* luma ramp under the bars */
    for (int x = 0; x < w; x++) t->bg[0][(size_t)y * w + x] = (uint8_t)(16 + 219 * x / (w - 1));
  memset(t->bg[1] + (size_t)(bars_h / 2) * (w / 2), 128, (size_t)(h - bars_h) / 2 * (w / 2));
  memset(t->bg[2] + (size_t)(bars_h / 2) * (w / 2), 128, (size_t)(h - bars_h) / 2 * (w / 2));
  for (int i = 0; i < 3; i++) memcpy(t->pic[i], t->bg[i], sizes[i]);
  t->box_s = (h / 6) & ~1;
  t->box_y = ((bars_h - t->box_s) / 2) & ~1;
  t->box_x = -1;
  t->cnt_h = (h / 9) & ~1;
  t->cnt_w = (t->cnt_h * 6 * 3 / 5 + t->cnt_h / 2) & ~1;
  t->cnt_x = (w / 24) & ~1;
  t->cnt_y = (bars_h + (h - bars_h - t->cnt_h) / 2) & ~1;
  t->noise_x = (w / 2) & ~7;
  t->noise_y = bars_h;
  t->seed = 0x9e3779b97f4a7c15ull;
  return 0;
}

static void pattern_close(pattern_t *t) {
  for (int i = 0; i < 3; i++) { free(t->bg[i]); free(t->pic[i]); }
}

/* Seven-segment digit: segments a..g as rectangles in a dw x dh cell. */
static void digit(pattern_t *t, int x, int y, int dw, int dh, int d) {
  static const uint8_t SEG[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
  int s = (dh / 8) & ~1, half = (dh / 2) & ~1;
  if (s < 2) s = 2;
  const int rects[7][4] = {
    {x, y, dw, s}, {x + dw - s, y, s, half}, {x + dw - s, y + half, s, dh - half},
    {x, y + dh - s, dw, s}, {x, y + half, s, dh - half}, {x, y, s, half}, {x, y + half - s / 2, dw, s},
  };
  for (int i = 0; i < 7; i++)
    if (SEG[d] & (1 << i)) fill(t->pic, t->w, rects[i][0] & ~1, rects[i][1] & ~1, rects[i][2] & ~1, rects[i][3] & ~1, 235, 128, 128);
}

/* One frame: the box sweeps across the bars (one pass per 2 s at any rate) and
 * the counter shows the frame number, so a freeze or a skip is visible. */
static void pattern_draw(pattern_t *t, uint32_t frame, int fps) {
  if (t->box_x >= 0) restore(t, t->box_x, t->box_y, t->box_s, t->box_s);
  int span = t->w - t->box_s, period = fps * 2;
  int pos = (int)(frame % (uint32_t)(period * 2));
  int x = pos < period ? span * pos / period : span * (period * 2 - pos) / period;
  t->box_x = x & ~1;
  fill(t->pic, t->w, t->box_x, t->box_y, t->box_s, t->box_s, 235, 128, 128);

  fill(t->pic, t->w, t->cnt_x, t->cnt_y, t->cnt_w, t->cnt_h, 16, 128, 128);
  int pad = (t->cnt_h / 8) & ~1, dh = t->cnt_h - 2 * pad, dw = (dh * 3 / 5) & ~1;
  uint32_t n = frame % 1000000;
  for (int i = 5; i >= 0; i--, n /= 10)
    digit(t, t->cnt_x + pad + i * (dw + pad / 2), t->cnt_y + pad, dw, dh, (int)(n % 10));

  /* New grain every frame in the bottom-right sixth: detail a game would have,
   * so the encoder works and the bitrate means something. Luma 96..159. */
  uint64_t r = t->seed;
  for (int y = t->noise_y; y < t->h; y++) {
    uint64_t *row = (uint64_t *)(t->pic[0] + (size_t)y * t->w + t->noise_x);
    for (int x = 0; x < (t->w - t->noise_x) / 8; x++) {
      r ^= r << 13; r ^= r >> 7; r ^= r << 17;
      row[x] = (r & 0x3f3f3f3f3f3f3f3full) + 0x6060606060606060ull;
    }
  }
  t->seed = r;
}

/* ---- encoder: x264 ----------------------------------------------------------- */

typedef struct {
  x264_t *x;
  x264_picture_t in;
} encoder_t;

static void x264_log_cb(void *priv, int level, const char *fmt, va_list ap) {
  (void)priv;
  char line[256];
  vsnprintf(line, sizeof line, fmt, ap);
  line[strcspn(line, "\n")] = 0;
  if (level <= X264_LOG_WARNING || strstr(line, "cpu capabilities")) L("x264: %s", line);
}

/* x264 sizes its thread pool from the online CPU count; the payload's
 * affinity decides how many of those it really gets. Widen it to every CPU
 * the kernel lets us have. */
static int g_cpus;  /* CPUs this process may run on (logged; x264 picks its own count) */

static void widen_affinity(void) {
  long online = sysconf(_SC_NPROCESSORS_ONLN);
  /* The kernel's set size is smaller than the SDK's cpuset_t: find it. */
  static const size_t SIZES[] = {sizeof(uint64_t), 16, 32, 64, 128};
  for (size_t i = 0; i < sizeof SIZES / sizeof SIZES[0]; i++) {
    uint64_t mask[16] = {0};
    if (cpuset_getaffinity(CPU_LEVEL_WHICH, CPU_WHICH_PID, -1, SIZES[i], (cpuset_t *)mask) != 0) continue;
    uint64_t before = mask[0];
    mask[0] = online >= 64 ? ~0ull : (1ull << online) - 1;
    int rc = cpuset_setaffinity(CPU_LEVEL_WHICH, CPU_WHICH_PID, -1, SIZES[i], (cpuset_t *)mask);
    int err = rc ? errno : 0;
    mask[0] = 0;
    cpuset_getaffinity(CPU_LEVEL_WHICH, CPU_WHICH_PID, -1, SIZES[i], (cpuset_t *)mask);
    g_cpus = __builtin_popcountll(mask[0]);
    L("cpus: online=%ld setsize=%zu affinity %#llx -> %#llx (set rc=%d errno=%d)", online, SIZES[i],
      (unsigned long long)before, (unsigned long long)mask[0], rc, err);
    return;
  }
  L("cpus: online=%ld, affinity unreadable (errno %d)", online, errno);
}

static int encoder_open(encoder_t *enc, const stream_cfg_t *cfg, pattern_t *pat, char *err, size_t errlen) {
  x264_param_t p;
  if (x264_param_default_preset(&p, "ultrafast", "zerolatency") < 0) {
    snprintf(err, errlen, "x264 preset failed");
    return -1;
  }
  p.i_width = cfg->width;
  p.i_height = cfg->height;
  p.i_csp = X264_CSP_I420;
  p.i_fps_num = (uint32_t)cfg->fps;
  p.i_fps_den = 1;
  p.i_timebase_num = 1;
  p.i_timebase_den = (uint32_t)cfg->fps;
  p.i_threads = 0;  /* auto (16 sliced threads); one per allowed CPU measured slower */
  p.i_keyint_max = cfg->fps * 2;        /* a lost frame heals within 2 s anyway   */
  p.b_repeat_headers = 1;               /* SPS/PPS before every keyframe          */
  p.b_annexb = 1;
  p.rc.i_rc_method = X264_RC_ABR;
  p.rc.i_bitrate = cfg->kbps;
  p.rc.i_vbv_max_bitrate = cfg->kbps;
  p.rc.i_vbv_buffer_size = cfg->kbps * 3 / cfg->fps;  /* ~3 frames: short bursts */
  p.vui.i_colorprim = 1;                /* BT.709 */
  p.vui.i_transfer = 1;
  p.vui.i_colmatrix = 1;
  p.vui.b_fullrange = 0;
  p.pf_log = x264_log_cb;
  p.i_log_level = X264_LOG_INFO;  /* the callback keeps warnings + the cpu line */
  enc->x = x264_encoder_open(&p);
  if (!enc->x) {
    snprintf(err, errlen, "x264 could not open %dx%d", cfg->width, cfg->height);
    return -1;
  }
  x264_encoder_parameters(enc->x, &p);
  L("x264: %dx%d %d fps %d kbps threads=%d sliced=%d", p.i_width, p.i_height, cfg->fps,
    cfg->kbps, p.i_threads, p.b_sliced_threads);
  x264_picture_init(&enc->in);
  enc->in.img.i_csp = X264_CSP_I420;
  enc->in.img.i_plane = 3;
  for (int i = 0; i < 3; i++) {
    enc->in.img.plane[i] = pat->pic[i];
    enc->in.img.i_stride[i] = i ? cfg->width / 2 : cfg->width;
  }
  return 0;
}

/* Returns the access unit (contiguous: x264 lays a call's NALs out in order). */
static int encoder_encode(encoder_t *enc, int64_t pts, int force_idr, const uint8_t **au, int *is_key) {
  x264_nal_t *nals;
  int count;
  x264_picture_t out;
  enc->in.i_pts = pts;
  enc->in.i_type = force_idr ? X264_TYPE_IDR : X264_TYPE_AUTO;
  int bytes = x264_encoder_encode(enc->x, &nals, &count, &enc->in, &out);
  if (bytes <= 0 || count <= 0) return bytes;
  *au = nals[0].p_payload;
  *is_key = out.b_keyframe;
  return bytes;
}

static void encoder_close(encoder_t *enc) {
  if (enc->x) x264_encoder_close(enc->x);
  enc->x = NULL;
}

/* ---- delivery: each access unit to the viewer and to OBS ----------------------- */

typedef struct {
  engine_t *e;
  struct sockaddr_in to;
  uint64_t bytes;
  uint32_t send_failures;
} sender_t;

/* A keyframe goes out as a burst of slices; when the interface queue is full
 * (ENOBUFS) wait a moment and retry instead of losing the slice. */
static int send_slice(void *ctx, const void *buf, size_t len) {
  sender_t *s = ctx;
  for (int tries = 0; tries < 400; tries++) {
    if (sendto(s->e->udp, buf, len, 0, (struct sockaddr *)&s->to, sizeof s->to) == (ssize_t)len) {
      s->bytes += len;
      return 0;
    }
    if (errno != ENOBUFS && errno != EAGAIN) break;
    usleep(25);
  }
  s->send_failures++;
  return 0;  /* never stall the frame on one slice; the viewer conceals it */
}

/* TS write callback (stream thread, obs_lock held): append to the OBS ring. */
static int obs_ts_write(void *ctx, const void *buf, size_t len) {
  engine_t *e = ctx;
  if (OBS_RING_BYTES - (e->obs_head - e->obs_tail) < len) return -1;
  size_t at = e->obs_head % OBS_RING_BYTES, first = OBS_RING_BYTES - at;
  if (first > len) first = len;
  memcpy(e->obs_ring + at, buf, first);
  memcpy(e->obs_ring, (const uint8_t *)buf + first, len - first);
  e->obs_head += len;
  return 0;
}

typedef struct {
  engine_t *e;
  stream_cfg_t cfg;
  sender_t sender;
  ps5s_stream_cfg_t wire;
  uint64_t obs_limit;      /* OBS may lag the encoder by about a second of video */
  int has_audio;
  uint32_t audio_seq;
} out_t;

static void out_init(out_t *o, engine_t *e, const stream_cfg_t *cfg, int has_audio) {
  memset(o, 0, sizeof *o);
  o->e = e;
  o->cfg = *cfg;
  o->sender.e = e;
  o->wire = (ps5s_stream_cfg_t){.width = (uint16_t)cfg->width, .height = (uint16_t)cfg->height,
                                .fps = (uint8_t)cfg->fps, .codec = (uint8_t)cfg->codec};
  o->obs_limit = (uint64_t)cfg->kbps * 125;
  if (o->obs_limit < (4u << 20)) o->obs_limit = 4u << 20;
  if (o->obs_limit > OBS_RING_BYTES) o->obs_limit = OBS_RING_BYTES;
  o->has_audio = has_audio;
}

/* One access unit (parameter sets in front on a keyframe). Returns the bytes it
 * put on the viewer's wire, or the AU size for an OBS-only stream. */
static uint64_t out_video(out_t *o, const uint8_t *au, size_t bytes, int is_key, uint32_t frame,
                          uint32_t capture_us, uint64_t pts90) {
  engine_t *e = o->e;
  pthread_mutex_lock(&e->lock);
  o->sender.to = e->viewer;
  int to_viewer = e->have_viewer;  /* an OBS-only stream has no Mac viewer */
  pthread_mutex_unlock(&e->lock);
  uint64_t sent = bytes;
  if (to_viewer) {
    uint64_t before = o->sender.bytes;
    o->wire.frame_seq = frame;
    ps5s_send_frame(&o->wire, au, bytes, is_key, is_key, 0, capture_us, send_slice, &o->sender);
    sent = o->sender.bytes - before;
  }

  /* Feed the same AU to a connected OBS client as MPEG-TS. A just-connected
   * OBS needs a keyframe, so it asks the encoder for one and skips until then. */
  pthread_mutex_lock(&e->obs_lock);
  if (e->obs_fd >= 0) {
    if (e->obs_fresh == 1) {
      ps5s_ts_init(&e->obs_ts, o->cfg.codec == PS5STREAM_CODEC_HEVC, o->has_audio);
      if (!is_key) atomic_store(&e->want_idr, 1);
      e->obs_fresh = is_key ? 0 : 2;
    } else if (e->obs_fresh == 2 && is_key && e->obs_head - e->obs_tail < o->obs_limit / 2) {
      e->obs_fresh = 0;  /* resume once OBS has drained half its backlog */
    } else if (e->obs_fresh == 2 && is_key) {
      atomic_store(&e->want_idr, 1);
    }
    /* An OBS that can't keep up (slow link) skips to the next keyframe that
     * fits instead of being cut off: a short freeze, never a torn frame.
     * The size check is conservative (176 payload bytes per TS packet). */
    size_t need = (bytes / 176 + 4) * PS5S_TS_PKT;
    if (!e->obs_fresh && e->obs_head - e->obs_tail + need > o->obs_limit) {
      e->obs_fresh = 2;
      atomic_store(&e->want_idr, 1);
      e->obs_skips++;
    }
    if (!e->obs_fresh) {
      if (ps5s_ts_write_au(&e->obs_ts, au, bytes, is_key, pts90, obs_ts_write, e) != 0) e->obs_fresh = 2;
      pthread_cond_signal(&e->obs_cond);
    }
  }
  pthread_mutex_unlock(&e->obs_lock);
  return sent;
}

/* One AAC frame to the viewer (its own datagram) and into OBS's stream. */
static void out_audio(out_t *o, const uint8_t *aac, size_t bytes, uint32_t capture_us, uint64_t pts90) {
  engine_t *e = o->e;
  if (bytes > PS5STREAM_MTU_PAYLOAD) return;
  pthread_mutex_lock(&e->lock);
  struct sockaddr_in to = e->viewer;
  int to_viewer = e->have_viewer;
  pthread_mutex_unlock(&e->lock);
  if (to_viewer) {
    uint8_t pkt[sizeof(ps5s_audio_hdr_t) + PS5STREAM_MTU_PAYLOAD];
    ps5s_audio_hdr_t *h = (ps5s_audio_hdr_t *)pkt;
    memset(h, 0, sizeof *h);
    h->prefix = (ps5s_prefix_t){PS5STREAM_MAGIC, PS5STREAM_VERSION, PS5STREAM_PKT_AUDIO, 0};
    h->seq = o->audio_seq++;
    h->capture_us = capture_us;
    h->bytes = (uint16_t)bytes;
    h->codec = PS5STREAM_AUDIO_AAC;
    h->channels = 2;
    h->sample_rate = 48000;
    memcpy(pkt + sizeof *h, aac, bytes);
    sendto(e->udp, pkt, sizeof *h + bytes, 0, (struct sockaddr *)&to, sizeof to);
  }
  pthread_mutex_lock(&e->obs_lock);
  if (e->obs_fd >= 0 && !e->obs_fresh && o->has_audio) {
    if (ps5s_ts_write_aac(&e->obs_ts, aac, bytes, pts90, obs_ts_write, e) != 0) e->obs_fresh = 2;
    pthread_cond_signal(&e->obs_cond);
  }
  pthread_mutex_unlock(&e->obs_lock);
}

/* Ends a stream that never went live (or died): back to idle with a message. */
static void stream_end(engine_t *e, const char *text) {
  pthread_mutex_lock(&e->lock);
  e->stream = STREAM_IDLE;
  if (text) post_event(e, text);
  pthread_mutex_unlock(&e->lock);
}

static void stream_went_live(engine_t *e, const stream_cfg_t *cfg) {
  pthread_mutex_lock(&e->lock);
  e->cfg = *cfg;
  e->stream = STREAM_LIVE;
  e->live_since_us = mono_us();
  memset(&e->stats, 0, sizeof e->stats);
  e->have_base = 0;
  pthread_mutex_unlock(&e->lock);
  atomic_store(&e->want_idr, 1);
  pthread_mutex_lock(&e->obs_lock);
  if (e->obs_fd >= 0) e->obs_fresh = 1;  /* new size/codec: fresh PAT/PMT + keyframe */
  pthread_mutex_unlock(&e->obs_lock);
  L("stream live: %s %s %dx%d %d fps %d kbps", cfg->capture == CAPTURE_SCREEN ? "screen" : "pattern",
    cfg->encoder, cfg->width, cfg->height, cfg->fps, cfg->kbps);
}

/* Rolling stats for the Stats page (every STATS_WINDOW_US). */
typedef struct {
  uint64_t start, last_log, bytes, encode_us;
  uint32_t frames;
} window_t;

static void window_tick(engine_t *e, window_t *w, uint32_t frame, uint32_t late, const char *extra) {
  uint64_t now = mono_us();
  if (now - w->start < STATS_WINDOW_US) return;
  double secs = (now - w->start) / 1e6;
  pthread_mutex_lock(&e->lock);
  stream_stats_t *s = &e->stats;
  s->send_fps = w->frames / secs;
  s->mbps = w->bytes * 8.0 / secs / 1e6;
  s->encode_ms = w->frames ? w->encode_us / 1000.0 / w->frames : 0;
  s->frames = frame;
  s->late = late;
  pthread_mutex_unlock(&e->lock);
  if (now - w->last_log >= 5000000ull) {
    L("live: frame=%u send_fps=%.1f mbps=%.1f encode=%.1fms late=%u %s", frame, w->frames / secs,
      w->bytes * 8.0 / secs / 1e6, s->encode_ms, late, extra ? extra : "");
    w->last_log = now;
  }
  w->start = now;
  w->frames = 0;
  w->bytes = w->encode_us = 0;
}

/* ---- the test pattern on x264 -------------------------------------------------- */

static void *pattern_main(engine_t *e, stream_cfg_t cfg) {
  pattern_t pat;
  encoder_t enc = {0};
  char err[160] = "";
  cfg.encoder = "x264";
  cfg.codec = PS5STREAM_CODEC_H264;
  if (pattern_open(&pat, cfg.width, cfg.height) != 0) snprintf(err, sizeof err, "Out of memory for %dx%d", cfg.width, cfg.height);
  else encoder_open(&enc, &cfg, &pat, err, sizeof err);
  if (err[0]) {
    pattern_close(&pat);
    stream_end(e, err);
    return NULL;
  }
  stream_went_live(e, &cfg);

  out_t o;
  out_init(&o, e, &cfg, 0);
  const uint64_t period = 1000000ull / (uint64_t)cfg.fps;
  uint64_t next = mono_us();
  window_t w = {.start = next, .last_log = next};
  uint32_t frame = 0, late = 0;
  int judged = 0;  /* told the app whether this size holds its frame rate */
  /* OBS timestamps: an even frame grid from this stream's start, so they stay
   * regular and keep rising across restarts. */
  const uint64_t obs_epoch90 = mono_us() * PS5S_TS_PCR_HZ / 1000000ull;

  while (!atomic_load(&e->stop) && !atomic_load(&e->quit)) {
    uint64_t captured = mono_us();
    pattern_draw(&pat, frame, cfg.fps);
    const uint8_t *au = NULL;
    int is_key = 0;
    int bytes = encoder_encode(&enc, frame, atomic_exchange(&e->want_idr, 0), &au, &is_key);
    w.encode_us += mono_us() - captured;
    if (bytes > 0) {
      uint64_t pts90 = obs_epoch90 + (uint64_t)frame * PS5S_TS_PCR_HZ / (uint64_t)cfg.fps;
      w.bytes += out_video(&o, au, (size_t)bytes, is_key, frame, (uint32_t)captured, pts90);
    }
    if (frame < 3) L("frame %u: %d bytes key=%d sent=%llu fail=%u", frame, bytes, is_key,
                     (unsigned long long)o.sender.bytes, o.sender.send_failures);
    frame++;
    w.frames++;
    window_tick(e, &w, frame, late, NULL);

    /* A payload gets 5 of the console's CPUs; a size the software encoder
     * can't hold at the asked rate gets one line saying what it does hold. */
    if (!judged && frame >= (uint32_t)cfg.fps * 3) {
      judged = 1;
      pthread_mutex_lock(&e->lock);
      if (e->stats.send_fps < cfg.fps * 0.92) {
        char text[96];
        snprintf(text, sizeof text, "Encoder keeps %.0f of %d fps at this size", e->stats.send_fps, cfg.fps);
        post_event(e, text);
      }
      pthread_mutex_unlock(&e->lock);
    }

    /* Pace to the frame clock; if encoding ran over, skip the missed slots
     * (counted as late) rather than bunching frames up. */
    uint64_t now = mono_us();
    next += period;
    if (now > next + period) {
      late += (uint32_t)((now - next) / period);
      next = now;
    } else if (next > now) {
      usleep((useconds_t)(next - now));
    }
  }

  encoder_close(&enc);
  pattern_close(&pat);
  stream_end(e, NULL);
  L("stream stopped after %u frames", frame);
  return NULL;
}

/* ---- the screen on the console's hardware encoder ------------------------------ */

static int res_class(int height) {
  return height >= 2160 ? AVC_RES_2160P : height >= 1440 ? AVC_RES_1440P : height >= 1080 ? AVC_RES_1080P : AVC_RES_720P;
}

static void res_size(int res, int *w, int *h) {
  switch (res) {
    case AVC_RES_2160P: *w = 3840; *h = 2160; break;
    case AVC_RES_1440P: *w = 2560; *h = 1440; break;
    case AVC_RES_1080P: *w = 1920; *h = 1080; break;
    default:            *w = 1280; *h = 720; break;
  }
}

static uint64_t tsc_us(void) { return avc_tsc_now() * 1000000ull / AVC_CLOCK_HZ; }

/* Why the capture didn't open, in words for the app. */
static void open_failure(const avc_t *a, int rc, char *out, size_t cap) {
  const char *step = a->failed_step ? a->failed_step : "open";
  const char *vr = a->out_mode & AVC_MODE_VR ? " with PS VR2 in use" : "";
  if (!strcmp(step, "resource"))
    snprintf(out, cap, "Capture is busy (Remote Play or another streaming app?)%s (%#x)", vr, (unsigned)rc);
  else
    snprintf(out, cap, "Capture didn't start at %s%s (%#x)", step, vr, (unsigned)rc);
}

static void post_event_locked(engine_t *e, const char *text) {
  pthread_mutex_lock(&e->lock);
  post_event(e, text);
  pthread_mutex_unlock(&e->lock);
}

/* Open the capture at ac->res. A size above what the console puts out (a 1080p
 * TV, or the TV picture while PS VR2 is in use) falls back to 1080p. */
static int screen_open(engine_t *e, avc_t *a, avc_cfg_t *ac) {
  int rc = avc_open(a, ac);
  if (rc && ac->res > AVC_RES_1080P && a->failed_step && !strcmp(a->failed_step, "OpenVideo")) {
    int asked = ac->res, w, h;
    ac->res = AVC_RES_1080P;
    rc = avc_open(a, ac);
    if (rc) {
      ac->res = asked;
    } else {
      char text[96];
      res_size(asked, &w, &h);
      snprintf(text, sizeof text, "The console's output is under %dp, streaming 1080p", h);
      post_event_locked(e, text);
    }
  }
  return rc;
}

/* Tell the app when PS VR2 started or stopped holding the output across an open. */
static void post_vr_change(engine_t *e, int was_vr, const avc_t *a) {
  int vr = (a->out_mode & AVC_MODE_VR) != 0;
  if (vr && !was_vr) post_event_locked(e, "PS VR2 is in use: streaming the TV picture");
  if (!vr && was_vr) post_event_locked(e, "PS VR2 is off: streaming the screen");
}

static avc_t g_avc_session;  /* one stream thread at a time */

static void *screen_main(engine_t *e, stream_cfg_t cfg) {
  avc_t *a = &g_avc_session;
  if (avc_load(L) != 0) {
    stream_end(e, "The console's capture service didn't load");
    return NULL;
  }
  avc_cfg_t ac = {.res = res_class(cfg.height), .fps = cfg.fps >= 60 ? 60 : 30,
                  .hevc = cfg.codec == PS5STREAM_CODEC_HEVC, .kbps = (uint32_t)cfg.kbps, .audio = 1};
  char text[160];
  const int want_res = ac.res;  /* reopens try the asked size again */
  int rc = screen_open(e, a, &ac);
  if (!rc) post_vr_change(e, 0, a);
  if (rc) {
    open_failure(a, rc, text, sizeof text);
    stream_end(e, text);
    return NULL;
  }
  res_size(ac.res, &cfg.width, &cfg.height);
  cfg.fps = ac.fps;
  cfg.encoder = "hardware";
  cfg.audio = a->audio_started && a->audio_aac;
  stream_went_live(e, &cfg);

  out_t o;
  out_init(&o, e, &cfg, cfg.audio);
  const size_t PRE = 512, CAP = 8u << 20;
  uint8_t *buf = malloc(PRE + CAP);
  static uint8_t abuf[16384];
  if (!buf) {
    avc_close(a);
    stream_end(e, "Out of memory");
    return NULL;
  }
  uint64_t now = mono_us(), last_key_req = 0, last_mode_check = now;
  window_t w = {.start = now, .last_log = now};
  uint32_t frame = 0, keys = 0, audio_frames = 0, reopens = 0;
  uint64_t t0 = 0;           /* first frame's time: the TS clock starts there */
  int have_t0 = 0;
  /* TS timestamps keep rising across restarts and reopens. */
  uint64_t obs_epoch90 = mono_us() * PS5S_TS_PCR_HZ / 1000000ull;
  uint64_t last_pts90 = obs_epoch90;

  while (!atomic_load(&e->stop) && !atomic_load(&e->quit)) {
    int did = 0;
    now = mono_us();
    if (atomic_load(&e->want_idr) && now - last_key_req >= 250000ull) {
      atomic_store(&e->want_idr, 0);
      avc_request_key(a);
      last_key_req = now;
    }

    /* PS VR2 going on or off changes which picture the session must capture. */
    int mode_now = 0, flipped = 0;
    if (now - last_mode_check >= 1000000ull) {
      last_mode_check = now;
      flipped = avc_vr_flipped(a, &mode_now);
    }

    avc_frame_t f;
    int n = flipped ? -1 : avc_read_video(a, buf + PRE, CAP, &f);
    if (n < 0) {
      /* The session went away: a mode change, a title taking the output, or
       * the service restarting. Open it again a few times before giving up. */
      if (flipped)
        L("video out mode %#x -> %#x after %u frames; reopening", (unsigned)a->out_mode, (unsigned)mode_now, frame);
      else
        L("capture read rc=%#x after %u frames; reopening", (unsigned)n, frame);
      int was_vr = (a->out_mode & AVC_MODE_VR) != 0;
      avc_close(a);
      int ok = 0;
      for (int tries = 0; tries < 5 && !ok && !atomic_load(&e->stop) && !atomic_load(&e->quit); tries++) {
        usleep(tries ? 1000000 : 300000);
        ac.res = want_res;
        ok = screen_open(e, a, &ac) == 0;
      }
      if (!ok) {
        open_failure(a, (int)a->last_step_rc, text, sizeof text);
        free(buf);
        stream_end(e, atomic_load(&e->stop) ? NULL : text);
        L("stream ended after %u frames: %s", frame, text);
        return NULL;
      }
      reopens++;
      have_t0 = 0;
      post_vr_change(e, was_vr, a);
      int nw, nh;
      res_size(ac.res, &nw, &nh);
      if (nw != cfg.width || nh != cfg.height) {
        /* A new size (TV picture vs screen): the viewer rebuilds its decoder from
         * the size in each packet header, OBS from the fresh PAT/PMT below. */
        L("reopened at %dx%d (was %dx%d)", nw, nh, cfg.width, cfg.height);
        cfg.width = nw;
        cfg.height = nh;
        o.cfg.width = nw;
        o.cfg.height = nh;
        o.wire.width = (uint16_t)nw;
        o.wire.height = (uint16_t)nh;
        pthread_mutex_lock(&e->lock);
        e->cfg.width = nw;
        e->cfg.height = nh;
        pthread_mutex_unlock(&e->lock);
      }
      obs_epoch90 = last_pts90 + PS5S_TS_PCR_HZ / (uint64_t)cfg.fps;
      atomic_store(&e->want_idr, 1);
      pthread_mutex_lock(&e->obs_lock);
      if (e->obs_fd >= 0) e->obs_fresh = 1;
      pthread_mutex_unlock(&e->obs_lock);
      continue;
    }
    if (n > 0) {
      did = 1;
      uint8_t *au = buf + PRE;
      size_t len = (size_t)n;
      if (f.key) {  /* the service sends slices only: put the parameter sets in front */
        au -= a->params_len;
        memcpy(au, a->params, a->params_len);
        len += a->params_len;
        keys++;
      }
      uint64_t age = f.age_us;  /* capture -> handed to us: capture + encode */
      uint32_t capture_us = (uint32_t)(mono_us() - age);
      if (!have_t0) { t0 = f.pts_us; have_t0 = 1; }
      uint64_t pts90 = obs_epoch90 + (f.pts_us - t0) * 9 / 100;
      last_pts90 = pts90;
      w.bytes += out_video(&o, au, len, f.key, frame, capture_us, pts90);
      w.encode_us += age;
      if (frame < 2) L("frame %u: %zu bytes key=%d %ux%u age=%llu us", frame, len, f.key, f.width, f.height,
                       (unsigned long long)age);
      frame++;
      w.frames++;
    }

    uint64_t apts;
    int m = avc_read_audio(a, abuf, sizeof abuf, &apts);
    if (m > 0 && have_t0 && apts >= t0 && cfg.audio) {
      uint64_t age = tsc_us() - apts;
      if (age > 2000000ull) age = 0;
      out_audio(&o, abuf, (size_t)m, (uint32_t)(mono_us() - age), obs_epoch90 + (apts - t0) * 9 / 100);
      audio_frames++;
    }
    if (n > 0 || m > 0) {
      char extra[96];
      snprintf(extra, sizeof extra, "keys=%u audio=%u reopens=%u fail=%u", keys, audio_frames, reopens,
               o.sender.send_failures);
      window_tick(e, &w, frame, 0, extra);
    }
    if (!did && m <= 0) usleep(1000);
  }

  free(buf);
  avc_close(a);
  stream_end(e, NULL);
  L("stream stopped after %u frames (%u keys, %u audio frames, %u reopens)", frame, keys, audio_frames, reopens);
  return NULL;
}

static void *stream_main(void *arg) {
  engine_t *e = arg;
  pthread_mutex_lock(&e->lock);
  stream_cfg_t cfg = e->cfg;
  pthread_mutex_unlock(&e->lock);
  return cfg.capture == CAPTURE_SCREEN ? screen_main(e, cfg) : pattern_main(e, cfg);
}

/* Stops the stream thread and waits for it. Caller must NOT hold e->lock. */
static void stream_stop(engine_t *e) {
  pthread_mutex_lock(&e->lock);
  int live = e->thread_live;
  e->thread_live = 0;
  pthread_mutex_unlock(&e->lock);
  if (!live) return;
  atomic_store(&e->stop, 1);
  pthread_join(e->thread, NULL);
  atomic_store(&e->stop, 0);
}

/* ---- viewer control channel (UDP :9961) --------------------------------------- */

static void remember_viewer(engine_t *e, const char *ip) {  /* caller holds e->lock */
  if (!strcmp(ip, e->last_viewer_ip)) return;
  snprintf(e->last_viewer_ip, sizeof e->last_viewer_ip, "%s", ip);
  FILE *f = fopen(LAST_VIEWER_PATH, "w");
  if (f) { fputs(ip, f); fclose(f); }
}

static void on_hello(engine_t *e, const struct sockaddr_in *from) {
  char ip[INET_ADDRSTRLEN];
  inet_ntop(AF_INET, &from->sin_addr, ip, sizeof ip);
  uint64_t now = mono_us();
  pthread_mutex_lock(&e->lock);
  int same = e->have_viewer && e->viewer.sin_addr.s_addr == from->sin_addr.s_addr;
  int gone = !e->have_viewer || now - e->viewer_seen_us > VIEWER_TIMEOUT_US;
  int preferred = e->policy == POLICY_LAST && !strcmp(ip, e->last_viewer_ip);
  if (same || gone || preferred) {
    if (!same) {
      L("viewer %s (port %u)", ip, ntohs(from->sin_port));
      e->fb_us = 0;
      e->have_base = 0;
      if (e->stream == STREAM_LIVE) atomic_store(&e->want_idr, 1);
    }
    e->viewer = *from;
    e->have_viewer = 1;
    e->viewer_seen_us = now;
    remember_viewer(e, ip);
  }
  pthread_mutex_unlock(&e->lock);
}

static void on_feedback(engine_t *e, const struct sockaddr_in *from, const uint8_t *pkt, ssize_t n) {
  ps5s_feedback_t fb = {0};
  memcpy(&fb, pkt, (size_t)n < sizeof fb ? (size_t)n : sizeof fb);
  if (fb.request_idr) atomic_store(&e->want_idr, 1);
  pthread_mutex_lock(&e->lock);
  if (e->have_viewer && e->viewer.sin_addr.s_addr == from->sin_addr.s_addr) {
    e->fb = fb;
    e->fb_extended = n >= (ssize_t)sizeof(ps5s_feedback_t);
    e->fb_us = mono_us();
    /* The viewer's counters run from its own start; the Stats screen counts
     * from this stream's start, or from a viewer restart (counters went down). */
    if (e->stream == STREAM_LIVE && (!e->have_base || fb.slices_lost < e->base_lost || fb.frames_dropped < e->base_dropped)) {
      e->base_lost = fb.slices_lost;
      e->base_dropped = fb.frames_dropped;
      e->have_base = 1;
    }
  }
  pthread_mutex_unlock(&e->lock);
}

static void *ctrl_main(void *arg) {
  engine_t *e = arg;
  uint8_t pkt[256];
  while (!atomic_load(&e->quit)) {
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    ssize_t n = recvfrom(e->udp, pkt, sizeof pkt, 0, (struct sockaddr *)&from, &fl);
    if (n >= (ssize_t)sizeof(ps5s_prefix_t)) {
      const ps5s_prefix_t *p = (const ps5s_prefix_t *)pkt;
      if (p->magic == PS5STREAM_MAGIC && p->version == PS5STREAM_VERSION) {
        if (p->pkt_type == PS5STREAM_PKT_HELLO) {
          on_hello(e, &from);
        } else if (p->pkt_type == PS5STREAM_PKT_FEEDBACK && n >= PS5STREAM_FEEDBACK_V1_BYTES) {
          on_feedback(e, &from, pkt, n);
        } else if (p->pkt_type == PS5STREAM_PKT_PING && n >= (ssize_t)sizeof(ps5s_ping_t)) {
          ps5s_pong_t pong = {.prefix = {PS5STREAM_MAGIC, PS5STREAM_VERSION, PS5STREAM_PKT_PONG, 0}};
          pong.viewer_us = ((const ps5s_ping_t *)pkt)->viewer_us;
          pong.ps5_us = mono_us();
          sendto(e->udp, &pong, sizeof pong, 0, (struct sockaddr *)&from, sizeof from);
        } else if (p->pkt_type == PS5STREAM_PKT_BYE) {
          pthread_mutex_lock(&e->lock);
          if (e->have_viewer && e->viewer.sin_addr.s_addr == from.sin_addr.s_addr) e->viewer_seen_us = 0;
          pthread_mutex_unlock(&e->lock);
        }
      }
    }
    /* A viewer that went quiet is gone; a stream to it stops. */
    /* A viewer that went quiet is gone; a stream nobody watches (no viewer, no
     * OBS for a while) stops. */
    pthread_mutex_lock(&e->obs_lock);
    int obs = e->obs_fd >= 0;
    pthread_mutex_unlock(&e->obs_lock);
    uint64_t now = mono_us();
    int obs_recent = obs || now - atomic_load(&e->obs_gone_us) < VIEWER_TIMEOUT_US;
    pthread_mutex_lock(&e->lock);
    int lost = e->have_viewer && now - e->viewer_seen_us > VIEWER_TIMEOUT_US;
    if (lost) {
      e->have_viewer = 0;
      L("viewer gone");
    }
    int unwatched = e->stream != STREAM_IDLE && !e->have_viewer && !obs_recent;
    if (unwatched) post_event(e, lost ? "Viewer disconnected" : "OBS disconnected");
    pthread_mutex_unlock(&e->lock);
    if (unwatched) stream_stop(e);
  }
  return NULL;
}

/* ---- HTTP control API (:9962) -------------------------------------------------- */

static const char *query(const char *q, const char *key, char *out, size_t outlen) {
  size_t k = strlen(key);
  for (const char *p = q; p && *p;) {
    if (!strncmp(p, key, k) && p[k] == '=') {
      size_t i = 0;
      for (p += k + 1; *p && *p != '&' && i + 1 < outlen; p++) out[i++] = *p;
      out[i] = 0;
      return out;
    }
    p = strchr(p, '&');
    if (p) p++;
  }
  return NULL;
}

/* This console's LAN address (for the OBS URL): connect a UDP socket toward a
 * public address (nothing is sent) and read back the source address picked. */
static const char *local_ip(void) {
  static char ip[INET_ADDRSTRLEN] = "0.0.0.0";
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(0x08080808)};
  struct sockaddr_in me;
  socklen_t ml = sizeof me;
  if (s >= 0 && connect(s, (struct sockaddr *)&a, sizeof a) == 0 && getsockname(s, (struct sockaddr *)&me, &ml) == 0)
    inet_ntop(AF_INET, &me.sin_addr, ip, sizeof ip);
  if (s >= 0) close(s);
  return ip;
}

static const char *codec_name(int codec) { return codec == PS5STREAM_CODEC_HEVC ? "hevc" : "h264"; }

static int status_json(engine_t *e, char *out, size_t cap) {
  pthread_mutex_lock(&e->lock);
  uint64_t now = mono_us();
  pthread_mutex_lock(&e->obs_lock);
  int obs = e->obs_fd >= 0;
  pthread_mutex_unlock(&e->obs_lock);
  const char *phase = e->stream == STREAM_LIVE ? "live" : e->stream == STREAM_STARTING ? "starting"
                    : e->have_viewer || obs ? "ready" : "waiting";
  int n = snprintf(out, cap, "{\"version\":\"%s\",\"pid\":%d,\"phase\":\"%s\",\"policy\":\"%s\"", ENGINE_VERSION,
                   (int)getpid(), phase, e->policy == POLICY_LAST ? "last" : "auto");
  if (e->have_viewer) {
    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &e->viewer.sin_addr, ip, sizeof ip);
    n += snprintf(out + n, cap - n, ",\"viewer\":{\"ip\":\"%s\"}", ip);
  } else {
    n += snprintf(out + n, cap - n, ",\"viewer\":null");
  }
  n += snprintf(out + n, cap - n, ",\"obs\":%s,\"obsUrl\":\"http://%s:%d/stream.ts\"", obs ? "true" : "false",
                local_ip(), OBS_PORT);
  if (e->stream != STREAM_IDLE) {
    n += snprintf(out + n, cap - n,
                  ",\"stream\":{\"codec\":\"%s\",\"encoder\":\"%s\",\"capture\":\"%s\",\"width\":%d,\"height\":%d,"
                  "\"fps\":%d,\"bitrate\":%d,\"audio\":%s,\"liveSec\":%u}",
                  codec_name(e->cfg.codec), e->cfg.encoder, e->cfg.capture == CAPTURE_SCREEN ? "any" : "pattern",
                  e->cfg.width, e->cfg.height, e->cfg.fps, e->cfg.kbps / 1000, e->cfg.audio ? "true" : "false",
                  e->stream == STREAM_LIVE ? (unsigned)((now - e->live_since_us) / 1000000ull) : 0u);
  } else {
    n += snprintf(out + n, cap - n, ",\"stream\":null");
  }
  if (e->stream == STREAM_LIVE && e->stats.frames) {
    const stream_stats_t *s = &e->stats;
    int fresh = e->fb_us && now - e->fb_us < FEEDBACK_FRESH_US;
    int ext = fresh && e->fb_extended;
    double fps = ext && e->fb.decode_fps_x10 ? e->fb.decode_fps_x10 / 10.0 : s->send_fps;
    uint32_t lost = e->have_base && fresh ? e->fb.slices_lost - e->base_lost : 0;
    uint32_t dropped = s->late + (e->have_base && ext ? e->fb.frames_dropped - e->base_dropped : 0);
    char latency[16] = "null";  /* unknown until the viewer has synced clocks */
    if (ext && e->fb.latency_us) snprintf(latency, sizeof latency, "%.1f", e->fb.latency_us / 1000.0);
    n += snprintf(out + n, cap - n,
                  ",\"stats\":{\"fps\":%.1f,\"sendFps\":%.1f,\"latencyMs\":%s,\"mbps\":%.1f,\"linkPct\":%.1f,"
                  "\"slicesLost\":%u,\"dropped\":%u,\"frames\":%u,\"encodeMs\":%.1f,\"rttMs\":%.1f}",
                  fps, s->send_fps, latency, s->mbps, s->mbps / GIGABIT_MBPS * 100.0, lost, dropped, s->frames,
                  s->encode_ms, fresh ? e->fb.measured_rtt_us / 1000.0 : 0.0);
  } else {
    n += snprintf(out + n, cap - n, ",\"stats\":null");
  }
  n += snprintf(out + n, cap - n, ",\"event\":%u,\"eventText\":\"%s\"}", e->event_seq, e->event);
  pthread_mutex_unlock(&e->lock);
  return n;
}

/* POST /api/start?resolution=2160p&fps=60&codec=hevc&bitrate=40&capture=any
 * capture=any streams the screen on the console's hardware encoder (H.264 or
 * HEVC, 30 or 60 fps, with the system audio); capture=pattern is the x264 test
 * pattern (H.264, no audio). */
static int api_start(engine_t *e, const char *q, char *out, size_t cap, int *status) {
  char v[32];
  stream_cfg_t cfg = {.width = 3840, .height = 2160, .fps = 60, .codec = PS5STREAM_CODEC_HEVC, .kbps = 40000,
                      .capture = CAPTURE_SCREEN, .encoder = "hardware"};
  if (query(q, "resolution", v, sizeof v)) {
    if (!strcmp(v, "1440p")) { cfg.width = 2560; cfg.height = 1440; }
    else if (!strcmp(v, "1080p")) { cfg.width = 1920; cfg.height = 1080; }
    else if (!strcmp(v, "720p")) { cfg.width = 1280; cfg.height = 720; }
  }
  if (query(q, "fps", v, sizeof v) && atoi(v) == 30) cfg.fps = 30;
  if (query(q, "codec", v, sizeof v) && !strcmp(v, "h264")) cfg.codec = PS5STREAM_CODEC_H264;
  if (query(q, "bitrate", v, sizeof v)) {
    int mbps = atoi(v);
    if (mbps >= 2 && mbps <= 150) cfg.kbps = mbps * 1000;
  }
  if (query(q, "capture", v, sizeof v)) {
    if (!strcmp(v, "pattern")) cfg.capture = CAPTURE_PATTERN;
    else if (strcmp(v, "any")) {
      *status = 409;
      return snprintf(out, cap, "{\"error\":\"capture must be 'pattern' or 'any'\"}");
    }
  }
  const char *notice = "";
  if (cfg.capture == CAPTURE_PATTERN && cfg.codec == PS5STREAM_CODEC_HEVC) notice = "The test pattern is H.264";

  pthread_mutex_lock(&e->lock);
  pthread_mutex_lock(&e->obs_lock);
  int obs = e->obs_fd >= 0;
  pthread_mutex_unlock(&e->obs_lock);
  if (!e->have_viewer && !obs) {
    pthread_mutex_unlock(&e->lock);
    *status = 409;
    return snprintf(out, cap, "{\"error\":\"Open ps5stream-view on your Mac or add the OBS source first\"}");
  }
  int busy = e->stream != STREAM_IDLE;
  pthread_mutex_unlock(&e->lock);
  if (busy) stream_stop(e);

  pthread_mutex_lock(&e->lock);
  e->cfg = cfg;
  e->stream = STREAM_STARTING;
  e->thread_live = pthread_create(&e->thread, NULL, stream_main, e) == 0;
  if (!e->thread_live) e->stream = STREAM_IDLE;
  int ok = e->thread_live;
  pthread_mutex_unlock(&e->lock);
  if (!ok) {
    *status = 500;
    return snprintf(out, cap, "{\"error\":\"Could not start the stream thread\"}");
  }
  L("start: %s %dx%d %d fps %s %d kbps", cfg.capture == CAPTURE_SCREEN ? "screen" : "pattern", cfg.width, cfg.height,
    cfg.fps, codec_name(cfg.codec), cfg.kbps);
  return snprintf(out, cap, "{\"ok\":true,\"notice\":\"%s\"}", notice);
}

static void respond(int fd, int status, const char *body, int len) {
  char head[256];
  const char *reason = status == 200 ? "OK" : status == 404 ? "Not Found" : status == 409 ? "Conflict" : "Error";
  int hl = snprintf(head, sizeof head,
                    "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %d\r\n"
                    "Access-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n", status, reason, len);
  send(fd, head, (size_t)hl, 0);
  if (len > 0) send(fd, body, (size_t)len, 0);
}

static void handle(engine_t *e, int fd) {
  char req[4096];
  size_t got = 0;
  while (got + 1 < sizeof req) {
    ssize_t n = recv(fd, req + got, sizeof req - 1 - got, 0);
    if (n <= 0) break;
    got += (size_t)n;
    req[got] = 0;
    if (strstr(req, "\r\n\r\n")) break;
  }
  req[got] = 0;
  char method[8] = "", target[2048] = "";
  if (sscanf(req, "%7s %2047s", method, target) != 2) return;
  char *q = strchr(target, '?');
  if (q) *q++ = 0;

  static char body[4096];
  int status = 200, len;
  if (!strcmp(target, "/api/status")) {
    len = status_json(e, body, sizeof body);
  } else if (!strcmp(target, "/api/start") && !strcmp(method, "POST")) {
    len = api_start(e, q ? q : "", body, sizeof body, &status);
  } else if (!strcmp(target, "/api/stop") && !strcmp(method, "POST")) {
    stream_stop(e);
    L("stop");
    len = snprintf(body, sizeof body, "{\"ok\":true}");
  } else if (!strcmp(target, "/api/config") && !strcmp(method, "POST")) {
    char v[16];
    pthread_mutex_lock(&e->lock);
    if (query(q ? q : "", "viewer", v, sizeof v)) e->policy = !strcmp(v, "last") ? POLICY_LAST : POLICY_FIRST;
    pthread_mutex_unlock(&e->lock);
    len = snprintf(body, sizeof body, "{\"ok\":true}");
  } else if (!strcmp(target, "/api/quit") && !strcmp(method, "POST")) {
    len = snprintf(body, sizeof body, "{\"ok\":true}");
    atomic_store(&e->quit, 1);
  } else if (!strcmp(target, "/")) {
    len = snprintf(body, sizeof body, "{\"engine\":\"ps5stream\",\"version\":\"%s\"}", ENGINE_VERSION);
  } else {
    status = 404;
    len = snprintf(body, sizeof body, "{\"error\":\"not found\"}");
  }
  respond(fd, status, body, len);
}

/* Binds :9962, asking an engine that already holds it to quit first. */
static int bind_api(void) {
  for (int attempt = 0; attempt < 50; attempt++) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(API_PORT), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (bind(s, (struct sockaddr *)&a, sizeof a) == 0 && listen(s, 8) == 0) return s;
    int err = errno;
    close(s);
    if (attempt == 0) {
      L("port %d busy (errno %d): asking the running engine to quit", API_PORT, err);
      int c = socket(AF_INET, SOCK_STREAM, 0);
      struct sockaddr_in lo = {.sin_family = AF_INET, .sin_port = htons(API_PORT), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
      if (connect(c, (struct sockaddr *)&lo, sizeof lo) == 0) {
        const char *r = "POST /api/quit HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n";
        send(c, r, strlen(r), 0);
        char sink[256];
        recv(c, sink, sizeof sink, 0);
      }
      close(c);
    }
    usleep(100000);
  }
  return -1;
}

/* ---- OBS source (MPEG-TS over HTTP, :9963) --------------------------------------
 * OBS: Sources > Media Source, untick "Local File", Input = http://<ps5>:9963/stream.ts.
 * Any GET gets the live stream; a new client replaces the old one. */
static void *obs_main(void *arg) {
  engine_t *e = arg;
  int s = socket(AF_INET, SOCK_STREAM, 0);
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(OBS_PORT), .sin_addr.s_addr = htonl(INADDR_ANY)};
  int bound = 0;
  for (int attempt = 0; attempt < 50 && !bound; attempt++) {
    bound = bind(s, (struct sockaddr *)&a, sizeof a) == 0 && listen(s, 4) == 0;
    if (!bound) usleep(100000);
  }
  if (!bound) { L("obs: could not bind :%d", OBS_PORT); close(s); return NULL; }
  L("obs: listening :%d", OBS_PORT);

  while (!atomic_load(&e->quit)) {
    struct pollfd pfd = {.fd = s, .events = POLLIN};  /* no client here: the drain loop below owns it */
    if (poll(&pfd, 1, 250) <= 0) continue;
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    int fd = accept(s, (struct sockaddr *)&from, &fl);
    if (fd < 0) continue;
    struct timeval rt = {.tv_sec = 2, .tv_usec = 0}, st = {.tv_sec = 5, .tv_usec = 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof rt);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &st, sizeof st);
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
    int sb = 4 * 1024 * 1024;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sb, sizeof sb);

    char req[2048];
    size_t got = 0;
    while (got < sizeof req - 1) {  /* read the request head; its content does not matter */
      ssize_t n = recv(fd, req + got, sizeof req - 1 - got, 0);
      if (n <= 0) break;
      got += (size_t)n;
      req[got] = 0;
      if (strstr(req, "\r\n\r\n")) break;
    }
    const char *head = "HTTP/1.1 200 OK\r\nContent-Type: video/mp2t\r\nCache-Control: no-cache\r\n"
                       "Connection: close\r\n\r\n";
    if (got == 0 || strncmp(req, "GET ", 4) || send(fd, head, strlen(head), MSG_NOSIGNAL) < 0) {
      close(fd);
      continue;
    }
    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);
    pthread_mutex_lock(&e->obs_lock);
    e->obs_fd = fd;
    e->obs_fresh = 1;
    e->obs_head = e->obs_tail = 0;
    e->obs_skips = 0;
    pthread_mutex_unlock(&e->obs_lock);
    L("obs: client %s", ip);
    pthread_mutex_lock(&e->lock);
    post_event(e, "OBS connected");
    pthread_mutex_unlock(&e->lock);

    /* Drain the ring to OBS until it hangs up, falls too far behind, or a new
     * OBS connection replaces it. */
    for (;;) {
      pthread_mutex_lock(&e->obs_lock);
      if (e->obs_head == e->obs_tail) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 250000000;
        if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
        pthread_cond_timedwait(&e->obs_cond, &e->obs_lock, &ts);
      }
      size_t at = e->obs_tail % OBS_RING_BYTES, len = (size_t)(e->obs_head - e->obs_tail);
      if (len > OBS_RING_BYTES - at) len = OBS_RING_BYTES - at;
      if (len > 256 * 1024) len = 256 * 1024;
      pthread_mutex_unlock(&e->obs_lock);
      if (atomic_load(&e->quit)) break;

      struct pollfd w[2] = {{.fd = fd, .events = POLLIN}, {.fd = s, .events = POLLIN}};
      poll(w, 2, 0);
      if (w[0].revents & (POLLIN | POLLHUP | POLLERR)) {  /* OBS never sends after the request: EOF */
        char sink[512];
        if (recv(fd, sink, sizeof sink, MSG_DONTWAIT) <= 0) break;
      }
      if (w[1].revents & POLLIN) break;  /* a new OBS connection takes over */

      size_t off = 0;
      while (off < len) {
        ssize_t n = send(fd, e->obs_ring + at + off, len - off, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        off += (size_t)n;
      }
      if (off < len) break;
      pthread_mutex_lock(&e->obs_lock);
      e->obs_tail += len;
      pthread_mutex_unlock(&e->obs_lock);
    }

    pthread_mutex_lock(&e->obs_lock);
    e->obs_fd = -1;
    pthread_mutex_unlock(&e->obs_lock);
    close(fd);
    atomic_store(&e->obs_gone_us, mono_us());
    L("obs: client %s gone (%u catch-up skips)", ip, e->obs_skips);
  }

  close(s);
  return NULL;
}

static int bind_udp(void) {
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  int one = 1, buf = 4 * 1024 * 1024;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  setsockopt(s, SOL_SOCKET, SO_SNDBUF, &buf, sizeof buf);
  struct timeval tv = {.tv_sec = 0, .tv_usec = 250000};
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PS5STREAM_CTRL_PORT), .sin_addr.s_addr = htonl(INADDR_ANY)};
  for (int attempt = 0; attempt < 30; attempt++) {
    if (bind(s, (struct sockaddr *)&a, sizeof a) == 0) return s;
    usleep(100000);
  }
  close(s);
  return -1;
}

int main(void) {
  /* The name in process lists, which is otherwise the loader's "payload.elf" (19 characters at most). */
  syscall(SYS_thr_set_name, -1, PROCESS_NAME);
  mkdir(DATA_DIR, 0777);
  g_log = fopen(LOG_PATH, "a");
  engine_t *e = &g_engine;
  pthread_mutex_init(&e->lock, NULL);
  pthread_mutex_init(&e->obs_lock, NULL);
  pthread_cond_init(&e->obs_cond, NULL);
  e->obs_fd = -1;
  e->obs_ring = malloc(OBS_RING_BYTES);
  L("ps5stream engine %s starting (pid %d)", ENGINE_VERSION, (int)getpid());
  widen_affinity();

  FILE *f = fopen(LAST_VIEWER_PATH, "r");
  if (f) {
    if (fgets(e->last_viewer_ip, sizeof e->last_viewer_ip, f)) e->last_viewer_ip[strcspn(e->last_viewer_ip, "\r\n")] = 0;
    fclose(f);
  }

  int api = bind_api();
  if (api < 0) { L("could not bind :%d, exiting", API_PORT); return 1; }
  e->udp = bind_udp();
  if (e->udp < 0) { L("could not bind udp :%d, exiting", PS5STREAM_CTRL_PORT); close(api); return 1; }
  L("listening: api :%d, viewer udp :%d", API_PORT, PS5STREAM_CTRL_PORT);

  pthread_t ctrl, obs;
  pthread_create(&ctrl, NULL, ctrl_main, e);
  int have_obs = e->obs_ring && pthread_create(&obs, NULL, obs_main, e) == 0;
  if (!have_obs) L("obs: no memory for the OBS ring, OBS source off");

  while (!atomic_load(&e->quit)) {
    struct pollfd pfd = {.fd = api, .events = POLLIN};
    if (poll(&pfd, 1, 250) <= 0) continue;
    int fd = accept(api, NULL, NULL);
    if (fd < 0) continue;
    struct timeval rt = {.tv_sec = 2, .tv_usec = 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rt, sizeof rt);
    handle(e, fd);
    close(fd);
  }

  L("quitting");
  close(api);
  stream_stop(e);
  pthread_join(ctrl, NULL);
  if (have_obs) pthread_join(obs, NULL);
  close(e->udp);
  L("bye");
  if (g_log) fclose(g_log);
  return 0;
}
