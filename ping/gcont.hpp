#ifndef GCONT_HPP
#define GCONT_HPP

#include "json.hpp"

#include <cstdbool>
#include <cstdint>
#include <cstdio>

typedef enum {
    GCONT_U32,
    GCONT_U64,
    GCONT_LL,
    GCONT_L,
    GCONT_U8,
    GCONT_PCHAR,
    GCONT_CHAR,
    GCONT_PVOID
} gcont_kind_t;

typedef struct {
    gcont_kind_t kind;
    union {
        uint32_t u32;
        uint64_t u64;
        long long ll;
        long l;
        uint8_t u8;
        char *pchar;
        char c;
        void *pvoid;
    };
} gcont_t;

/* --- Constructors --- */

static inline gcont_t gcont_from_u32(uint32_t v)   { gcont_t g; g.kind = GCONT_U32;   g.u32   = v; return g; }
static inline gcont_t gcont_from_u64(uint64_t v)   { gcont_t g; g.kind = GCONT_U64;   g.u64   = v; return g; }
static inline gcont_t gcont_from_ll(long long v)   { gcont_t g; g.kind = GCONT_LL;    g.ll    = v; return g; }
static inline gcont_t gcont_from_l(long v)         { gcont_t g; g.kind = GCONT_L;     g.l     = v; return g; }
static inline gcont_t gcont_from_u8(uint8_t v)     { gcont_t g; g.kind = GCONT_U8;    g.u8    = v; return g; }
static inline gcont_t gcont_from_pchar(char *v)    { gcont_t g; g.kind = GCONT_PCHAR; g.pchar = v; return g; }
static inline gcont_t gcont_from_char(char v)      { gcont_t g; g.kind = GCONT_CHAR;  g.c     = v; return g; }
static inline gcont_t gcont_from_pvoid(void *v)    { gcont_t g; g.kind = GCONT_PVOID; g.pvoid = v; return g; }

/* --- Getters --- */

static inline bool gcont_as_u32(const gcont_t *g, uint32_t *out) {
    if (!g || g->kind != GCONT_U32) return false;
    if (out) *out = g->u32;
    return true;
}

static inline bool gcont_as_u64(const gcont_t *g, uint64_t *out) {
    if (!g || g->kind != GCONT_U64) return false;
    if (out) *out = g->u64;
    return true;
}

static inline bool gcont_as_ll(const gcont_t *g, long long *out) {
    if (!g || g->kind != GCONT_LL) return false;
    if (out) *out = g->ll;
    return true;
}

static inline bool gcont_as_l(const gcont_t *g, long *out) {
    if (!g || g->kind != GCONT_L) return false;
    if (out) *out = g->l;
    return true;
}

static inline bool gcont_as_u8(const gcont_t *g, uint8_t *out) {
    if (!g || g->kind != GCONT_U8) return false;
    if (out) *out = g->u8;
    return true;
}

static inline bool gcont_as_pchar(const gcont_t *g, char **out) {
    if (!g || g->kind != GCONT_PCHAR) return false;
    if (out) *out = g->pchar;
    return true;
}

static inline bool gcont_as_char(const gcont_t *g, char *out) {
    if (!g || g->kind != GCONT_CHAR) return false;
    if (out) *out = g->c;
    return true;
}

static inline bool gcont_as_pvoid(const gcont_t *g, void **out) {
    if (!g || g->kind != GCONT_PVOID) return false;
    if (out) *out = g->pvoid;
    return true;
}

/* --- Utilities --- */

const char *gcont_kind_name(gcont_kind_t kind);
int gcont_fprint(FILE *stream, const gcont_t *g);
nlohmann::json gcont_to_json(const gcont_t *g);

#endif /* GCONT_HPP */
