#include "tabrender.h"

#include <algorithm>
#include <cmath>

namespace xpt {
namespace {

ImDrawVert lerpV(const ImDrawVert& a, const ImDrawVert& b, float t) {
    ImDrawVert o;
    o.pos = ImVec2(a.pos.x + (b.pos.x - a.pos.x) * t, a.pos.y + (b.pos.y - a.pos.y) * t);
    o.uv = ImVec2(a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t);
    ImU32 c = 0;
    for (int s = 0; s < 32; s += 8) {
        const float ca = (float)((a.col >> s) & 0xFF), cb = (float)((b.col >> s) & 0xFF);
        c |= (ImU32)std::lround(ca + (cb - ca) * t) << s;
    }
    o.col = c;
    return o;
}

// Sutherland-Hodgman against one edge. axis 0: x, 1: y. keepGreater: keep the side where the coordinate >= limit.
int clipEdge(const ImDrawVert* in, int n, ImDrawVert* out, int axis, float limit, bool keepGreater) {
    int m = 0;
    for (int i = 0; i < n; ++i) {
        const ImDrawVert& a = in[i];
        const ImDrawVert& b = in[(i + 1) % n];
        const float ca = axis ? a.pos.y : a.pos.x, cb = axis ? b.pos.y : b.pos.x;
        const bool ia = keepGreater ? ca >= limit : ca <= limit, ib = keepGreater ? cb >= limit : cb <= limit;
        if (ia) out[m++] = a;
        if (ia != ib) out[m++] = lerpV(a, b, (limit - ca) / (cb - ca));
    }
    return m;
}

} // namespace

void clipDrawData(const ImDrawData* dd, std::vector<Batch>& out) {
    // (the batches' vectors kept from frame to frame: their memory is reused, not made again for a million vertices)
    size_t used = 0;
    if (!dd) { out.clear(); return; }
    for (int n = 0; n < dd->CmdListsCount; ++n) {
        const ImDrawList* cl = dd->CmdLists[n];
        for (const ImDrawCmd& cmd : cl->CmdBuffer) {
            if (cmd.UserCallback || cmd.ElemCount < 3) continue;
            const float x0 = cmd.ClipRect.x, y0 = cmd.ClipRect.y, x1 = cmd.ClipRect.z, y1 = cmd.ClipRect.w;
            if (x1 <= x0 || y1 <= y0) continue;
            const ImDrawVert* vb = cl->VtxBuffer.Data + cmd.VtxOffset;
            const ImDrawIdx* ib = cl->IdxBuffer.Data + cmd.IdxOffset;
            const unsigned cnt = cmd.ElemCount / 3 * 3;
            // its corners' range (the indices, in order), then each corner inside its clip rectangle or not, and their extent: all
            // of it inside (most of the tablet) is copied straight
            unsigned lo = ~0u, hi = 0;
            for (unsigned e = 0; e < cnt; ++e) { const unsigned k = ib[e]; lo = std::min(lo, k); hi = std::max(hi, k); }
            static std::vector<unsigned char> inside;
            inside.resize(hi - lo + 1);
            float mnx = 1e30f, mny = 1e30f, mxx = -1e30f, mxy = -1e30f;
            bool allIn = true;
            for (unsigned k = lo; k <= hi; ++k) {
                const ImVec2 p = vb[k].pos;
                const bool in = p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1;
                inside[k - lo] = in; allIn &= in;
                mnx = std::min(mnx, p.x); mxx = std::max(mxx, p.x); mny = std::min(mny, p.y); mxy = std::max(mxy, p.y);
            }
            if (mxx <= x0 || mnx >= x1 || mxy <= y0 || mny >= y1) continue;   // (all of it outside)
            const ImTextureID tex = cmd.GetTexID();
            if (used == 0 || out[used - 1].tex != tex) {
                if (used == out.size()) out.emplace_back();
                out[used].tex = tex; out[used].v.clear(); out[used].i.clear(); ++used;
            }
            Batch& dst = out[used - 1];
            const unsigned base = (unsigned)dst.v.size();
            dst.v.insert(dst.v.end(), vb + lo, vb + hi + 1);
            const size_t at0 = dst.i.size();
            dst.i.resize(at0 + cnt);
            unsigned* w = dst.i.data() + at0;
            if (allIn) {
                for (unsigned e = 0; e < cnt; ++e) w[e] = base + ib[e] - lo;
                continue;
            }
            size_t at = at0;
            for (unsigned e = 0; e + 2 < cnt; e += 3) {
                const ImDrawVert& t0 = vb[ib[e]]; const ImDrawVert& t1 = vb[ib[e + 1]]; const ImDrawVert& t2 = vb[ib[e + 2]];
                if (inside[ib[e] - lo] & inside[ib[e + 1] - lo] & inside[ib[e + 2] - lo]) {
                    if (at + 3 > dst.i.size()) dst.i.resize(at + 3);
                    unsigned* q = dst.i.data() + at; q[0] = base + ib[e] - lo; q[1] = base + ib[e + 1] - lo; q[2] = base + ib[e + 2] - lo; at += 3;
                    continue;
                }
                const ImDrawVert tri[3] = {t0, t1, t2};
                const float tnx = std::min({t0.pos.x, t1.pos.x, t2.pos.x}), txx = std::max({t0.pos.x, t1.pos.x, t2.pos.x});
                const float tny = std::min({t0.pos.y, t1.pos.y, t2.pos.y}), txy = std::max({t0.pos.y, t1.pos.y, t2.pos.y});
                if (txx <= x0 || tnx >= x1 || txy <= y0 || tny >= y1) continue;   // wholly outside
                ImDrawVert a[8], b[8];   // a triangle cut by four edges has at most 7 corners
                int m = clipEdge(tri, 3, a, 0, x0, true);
                m = clipEdge(a, m, b, 0, x1, false);
                m = clipEdge(b, m, a, 1, y0, true);
                m = clipEdge(a, m, b, 1, y1, false);
                if (m < 3) continue;
                const unsigned nb = (unsigned)dst.v.size();
                dst.v.insert(dst.v.end(), b, b + m);
                for (int k = 1; k + 1 < m; ++k) {
                    if (at + 3 > dst.i.size()) dst.i.resize(std::max(at + 3, dst.i.size() * 2));
                    unsigned* q = dst.i.data() + at; q[0] = nb; q[1] = nb + (unsigned)k; q[2] = nb + (unsigned)k + 1; at += 3;
                }
            }
            dst.i.resize(at);
        }
    }
    out.resize(used);
}

void scaleColors(std::vector<Batch>& batches, float k) {
    if (k >= 0.999f) return;
    const unsigned m = (unsigned)(std::max(0.0f, k) * 256.0f + 0.5f);
    for (Batch& b : batches)
        for (ImDrawVert& v : b.v) {
            const ImU32 c = v.col;
            const unsigned r = ((c >> IM_COL32_R_SHIFT) & 0xFF) * m >> 8, g = ((c >> IM_COL32_G_SHIFT) & 0xFF) * m >> 8, bl = ((c >> IM_COL32_B_SHIFT) & 0xFF) * m >> 8;
            v.col = (c & IM_COL32_A_MASK) | (r << IM_COL32_R_SHIFT) | (g << IM_COL32_G_SHIFT) | (bl << IM_COL32_B_SHIFT);
        }
}

} // namespace xpt
