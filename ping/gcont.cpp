#include "gcont.hpp"

#include <cinttypes>
#include <string>

const char *gcont_kind_name(gcont_kind_t kind) {
    switch (kind) {
        case GCONT_U32:   return "u32";
        case GCONT_U64:   return "u64";
        case GCONT_LL:    return "ll";
        case GCONT_L:     return "l";
        case GCONT_U8:    return "u8";
        case GCONT_PCHAR: return "pchar";
        case GCONT_CHAR:  return "char";
        case GCONT_PVOID: return "pvoid";
        default:          return "unknown";
    }
}

int gcont_fprint(FILE *stream, const gcont_t *g) {
    if (!stream || !g) {
        return -1;
    }

    switch (g->kind) {
        case GCONT_U32:   return fprintf(stream, "%" PRIu32, g->u32);
        case GCONT_U64:   return fprintf(stream, "%" PRIu64, g->u64);
        case GCONT_LL:    return fprintf(stream, "%lld", g->ll);
        case GCONT_L:     return fprintf(stream, "%ld", g->l);
        case GCONT_U8:    return fprintf(stream, "%" PRIu8, g->u8);
        case GCONT_PCHAR: return fprintf(stream, "%s", g->pchar ? g->pchar : "(null)");
        case GCONT_CHAR:  return fprintf(stream, "%c", g->c);
        case GCONT_PVOID: return fprintf(stream, "%p", g->pvoid);
        default:          return fprintf(stream, "<invalid>");
    }
}

nlohmann::json gcont_to_json(const gcont_t *g)
{
    if (!g)
    {
        return nullptr;
    }

    switch (g->kind)
    {
        case GCONT_U32:   return g->u32;
        case GCONT_U64:   return g->u64;
        case GCONT_LL:    return g->ll;
        case GCONT_L:     return g->l;
        case GCONT_U8:    return g->u8;
        case GCONT_PCHAR: return g->pchar ? nlohmann::json(g->pchar) : nlohmann::json(nullptr);
        case GCONT_CHAR:  return std::string(1, g->c);
        case GCONT_PVOID:
        {
            char buf[32];
            snprintf(buf, sizeof(buf), "%p", g->pvoid);
            return std::string(buf);
        }
        default:          return nullptr;
    }
}
