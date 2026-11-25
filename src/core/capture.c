/* Capture engine core: frame ring buffer and frame assembler. */
#include "capture.h"

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct rs_ring {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    unsigned slots, head, count;
    size_t frame_size;
    uint8_t **buf;
    rs_frame_info *info;
    bool writing;
    uint64_t seq, dropped;
};

uint64_t rs_monotonic_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

rs_ring *rs_ring_create(unsigned slots, size_t frame_size)
{
    if (slots < 2 || frame_size == 0) return NULL;
    rs_ring *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->slots = slots;
    r->frame_size = frame_size;
    r->buf = calloc(slots, sizeof *r->buf);
    r->info = calloc(slots, sizeof *r->info);
    if (!r->buf || !r->info) goto fail;
    for (unsigned i = 0; i < slots; i++)
        if (!(r->buf[i] = malloc(frame_size))) goto fail;
    pthread_mutex_init(&r->mu, NULL);
    pthread_cond_init(&r->cv, NULL);
    return r;
fail:
    if (r->buf)
        for (unsigned i = 0; i < slots; i++) free(r->buf[i]);
    free(r->buf);
    free(r->info);
    free(r);
    return NULL;
}

void rs_ring_destroy(rs_ring *r)
{
    if (!r) return;
    for (unsigned i = 0; i < r->slots; i++) free(r->buf[i]);
    free(r->buf);
    free(r->info);
    pthread_cond_destroy(&r->cv);
    pthread_mutex_destroy(&r->mu);
    free(r);
}

uint8_t *rs_ring_begin(rs_ring *r)
{
    pthread_mutex_lock(&r->mu);
    if (r->count == r->slots) { /* full: drop the oldest frame, never block */
        r->head = (r->head + 1) % r->slots;
        r->count--;
        r->dropped++;
    }
    r->writing = true;
    uint8_t *s = r->buf[(r->head + r->count) % r->slots];
    pthread_mutex_unlock(&r->mu);
    return s;
}

void rs_ring_commit(rs_ring *r, size_t len, uint8_t id, uint64_t t_ns) { rs_ring_commit_span(r, len, id, t_ns, t_ns); }

void rs_ring_commit_span(rs_ring *r, size_t len, uint8_t id, uint64_t t_start_ns, uint64_t t_ns)
{
    pthread_mutex_lock(&r->mu);
    if (r->writing) {
        rs_frame_info *fi = &r->info[(r->head + r->count) % r->slots];
        fi->len = len > r->frame_size ? r->frame_size : len;
        fi->id = id;
        fi->seq = r->seq++;
        fi->t_ns = t_ns;
        fi->t_start_ns = t_start_ns;
        r->count++;
        r->writing = false;
        pthread_cond_signal(&r->cv);
    }
    pthread_mutex_unlock(&r->mu);
}

void rs_ring_abort(rs_ring *r)
{
    pthread_mutex_lock(&r->mu);
    r->writing = false;
    pthread_mutex_unlock(&r->mu);
}

static void wait_frame(rs_ring *r, unsigned timeout_ms)
{
    if (r->count == 0 && timeout_ms > 0) {
        struct timespec dl;
        clock_gettime(CLOCK_REALTIME, &dl);
        dl.tv_sec += timeout_ms / 1000;
        dl.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
        if (dl.tv_nsec >= 1000000000L) { dl.tv_sec++; dl.tv_nsec -= 1000000000L; }
        while (r->count == 0)
            if (pthread_cond_timedwait(&r->cv, &r->mu, &dl) == ETIMEDOUT) break;
    }
}

bool rs_ring_pop_swap(rs_ring *r, uint8_t **buf, rs_frame_info *info, unsigned timeout_ms)
{
    if (!buf || !*buf) return false;
    pthread_mutex_lock(&r->mu);
    wait_frame(r, timeout_ms);
    bool ok = false;
    if (r->count > 0) {
        uint8_t *mine = *buf;
        *buf = r->buf[r->head];
        r->buf[r->head] = mine; /* the writer never touches the slot being handed out */
        if (info) *info = r->info[r->head];
        r->head = (r->head + 1) % r->slots;
        r->count--;
        ok = true;
    }
    pthread_mutex_unlock(&r->mu);
    return ok;
}

bool rs_ring_pop(rs_ring *r, uint8_t *buf, size_t cap, rs_frame_info *info, unsigned timeout_ms)
{
    pthread_mutex_lock(&r->mu);
    if (r->count == 0 && timeout_ms > 0) {
        struct timespec dl;
        clock_gettime(CLOCK_REALTIME, &dl);
        dl.tv_sec += timeout_ms / 1000;
        dl.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
        if (dl.tv_nsec >= 1000000000L) { dl.tv_sec++; dl.tv_nsec -= 1000000000L; }
        while (r->count == 0)
            if (pthread_cond_timedwait(&r->cv, &r->mu, &dl) == ETIMEDOUT) break;
    }
    bool ok = false;
    if (r->count > 0 && cap >= r->info[r->head].len) {
        rs_frame_info fi = r->info[r->head];
        memcpy(buf, r->buf[r->head], fi.len);
        if (info) *info = fi;
        r->head = (r->head + 1) % r->slots;
        r->count--;
        ok = true;
    }
    pthread_mutex_unlock(&r->mu);
    return ok;
}

uint64_t rs_ring_dropped(rs_ring *r)
{
    pthread_mutex_lock(&r->mu);
    uint64_t d = r->dropped;
    pthread_mutex_unlock(&r->mu);
    return d;
}

unsigned rs_ring_count(rs_ring *r)
{
    pthread_mutex_lock(&r->mu);
    unsigned c = r->count;
    pthread_mutex_unlock(&r->mu);
    return c;
}

/* ---- assembler ---- */
static void asm_begin(void *c, const rs_unit_header *h)
{
    rs_assembler *a = c;
    if (a->slot) rs_ring_abort(a->ring);
    a->slot = rs_ring_begin(a->ring);
    a->fill = 0;
    a->overflow = false;
    a->id = h->id;
    a->slot_start_ns = a->clock_ns();
}

static void asm_data(void *c, const uint8_t *p, size_t n)
{
    rs_assembler *a = c;
    if (!a->slot) return;
    if (a->overflow || a->fill + n > a->frame_size) { a->overflow = true; return; }
    memcpy(a->slot + a->fill, p, n);
    a->fill += n;
}

rs_reject_kind rs_classify_fill(size_t fill, size_t frame_size, size_t line_bytes)
{
    if (fill > frame_size) return RS_REJ_LONG;
    size_t d = frame_size - fill;
    if (d == 0) return RS_REJ_OTHER;
    if (d % 16384u == 0) return RS_REJ_BLOCK16K;
    if (line_bytes && d % line_bytes == 0) return RS_REJ_LINES;
    return RS_REJ_OTHER;
}

unsigned rs_asm_bad_run(const rs_assembler *a) { return __atomic_load_n(&a->st.bad_run, __ATOMIC_RELAXED); }

unsigned rs_asm_take_bad_run_peak(rs_assembler *a)
{
    unsigned now = __atomic_load_n(&a->st.bad_run, __ATOMIC_RELAXED);
    unsigned peak = __atomic_exchange_n(&a->st.bad_run_peak, now, __ATOMIC_RELAXED);
    return peak > now ? peak : now;
}

uint64_t rs_asm_rejected(const rs_assembler *a) { return __atomic_load_n(&a->st.rejected, __ATOMIC_RELAXED); }

uint64_t rs_rej_window_count(rs_rej_window *w, uint64_t now_ns, uint64_t rej_total, uint64_t win_ns)
{
    if (!w->t0_ns || now_ns - w->t0_ns >= win_ns || rej_total < w->rej0) {
        w->t0_ns = now_ns ? now_ns : 1;
        w->rej0 = rej_total;
    }
    return rej_total - w->rej0;
}

static void asm_end(void *c, const rs_unit_trailer *t)
{
    rs_assembler *a = c;
    if (!a->slot) return;
    if (t->truncated) a->st.frames_truncated++;
    else if (!t->ok) a->st.frames_bad_trailer++;
    else if (a->overflow) { a->st.frames_oversize++; a->st.rej_long++; }
    else if (a->fill != a->frame_size) {
        a->st.frames_incomplete++;
        switch (rs_classify_fill(a->fill, a->frame_size, a->line_bytes)) {
        case RS_REJ_BLOCK16K: a->st.rej_block16k++; break;
        case RS_REJ_LINES: a->st.rej_lines++; break;
        case RS_REJ_LONG: a->st.rej_long++; break;
        default: a->st.rej_other++; break;
        }
    } else {
        rs_ring_commit_span(a->ring, a->fill, a->id, a->slot_start_ns, a->clock_ns());
        a->st.frames_ok++;
        __atomic_store_n(&a->st.bad_run, 0u, __ATOMIC_RELAXED);
        a->slot = NULL;
        return;
    }
    /* an oversize unit's fill stops at the frame size; record frame size + 1 so it reads as "long" */
    size_t rec = a->overflow ? a->frame_size + 1 : a->fill;
    a->st.bad_fills[a->st.bad_fill_count % RS_BAD_FILLS] = rec;
    a->st.bad_fill_count++;
    unsigned run = __atomic_load_n(&a->st.bad_run, __ATOMIC_RELAXED) + 1u;
    __atomic_store_n(&a->st.bad_run, run, __ATOMIC_RELAXED);
    if (run > __atomic_load_n(&a->st.bad_run_peak, __ATOMIC_RELAXED)) __atomic_store_n(&a->st.bad_run_peak, run, __ATOMIC_RELAXED);
    __atomic_fetch_add(&a->st.rejected, 1u, __ATOMIC_RELAXED);
    a->st.last_bad_fill = a->fill;
    rs_ring_abort(a->ring);
    a->slot = NULL;
}

static void asm_side(void *c, const uint8_t *p, size_t n)
{
    rs_assembler *a = c;
    a->st.side_bytes += n;
    if (a->side_cb) a->side_cb(a->side_ctx, p, n);
}

void rs_asm_init(rs_assembler *a, rs_ring *ring, size_t frame_size, uint64_t (*clock_ns)(void))
{
    memset(a, 0, sizeof *a);
    a->ring = ring;
    a->frame_size = frame_size;
    a->clock_ns = clock_ns ? clock_ns : rs_monotonic_ns;
    rs_parser_cb cb = {asm_begin, asm_data, asm_end, asm_side, a};
    rs_parser_init(&a->parser, &cb);
}

void rs_asm_feed(rs_assembler *a, const uint8_t *data, size_t len)
{
    rs_parser_feed(&a->parser, data, len);
}

unsigned rs_frame_id_gap(uint8_t prev, uint8_t next)
{
    int a = prev ? prev - 1 : 0, b = next ? next - 1 : 0; /* ids 1..255 -> 0..254 */
    int g = (b - a - 1) % 255;
    return (unsigned)(g < 0 ? g + 255 : g);
}
