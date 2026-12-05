#include "geom.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <algorithm>

namespace {

void addDisc(MeshCPU& m, float r, float y, bool up, int ns = 64) {
    uint32_t c = (uint32_t)m.verts.size() / 8;
    m.vert({0, y, 0}, {0, up ? 1.0f : -1.0f, 0}, {0, 0});
    uint32_t first = c + 1;
    for (int i = 0; i <= ns; i++) {
        float a = 2.0f * (float)M_PI * (float)i / (float)ns;
        float ca = cosf(a), sa = sinf(a);
        m.vert({r * ca, y, r * sa}, {0, up ? 1.0f : -1.0f, 0}, {0, 0});
    }
    for (int i = 0; i < ns; i++) {
        if (up) m.tri(c, first + i + 1, first + i);
        else    m.tri(c, first + i, first + i + 1);
    }
}

// Cylinder side. inward=true flips normals+winding (for the window bore).
void addCylinderSide(MeshCPU& m, float r, float y0, float y1, int ns, bool inward) {
    uint32_t base = (uint32_t)m.verts.size() / 8;
    for (int j = 0; j <= 1; j++) {
        float y = j == 0 ? y0 : y1;
        for (int i = 0; i <= ns; i++) {
            float a = 2.0f * (float)M_PI * (float)i / (float)ns;
            float ca = cosf(a), sa = sinf(a);
            float nx = inward ? -ca : ca, nz = inward ? -sa : sa;
            m.vert({r * ca, y, r * sa}, {nx, 0, nz}, {0, 0});
        }
    }
    for (int i = 0; i < ns; i++) {
        uint32_t b0 = base + i, b1 = base + i + 1;
        uint32_t t0 = base + ns + 1 + i, t1 = base + ns + 1 + i + 1;
        if (inward) { m.tri(b0, t0, t1); m.tri(b0, t1, b1); }
        else        { m.tri(b0, t1, b1); m.tri(b0, t0, t1); }
    }
}

Vec3 vsub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 vcross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float vdot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 vnorm(const Vec3& a) {
    float l = sqrtf(vdot(a, a));
    return l > 1e-8f ? Vec3{a.x / l, a.y / l, a.z / l} : Vec3{0, 0, 0};
}

} // namespace

Icosahedron makeIcosahedron(float r) {
    Icosahedron ico;
    const float phi = (1.0f + sqrtf(5.0f)) / 2.0f;
    const float raw[12][3] = {
        {0, 1, phi}, {0, 1, -phi}, {0, -1, phi}, {0, -1, -phi},
        {1, phi, 0}, {1, -phi, 0}, {-1, phi, 0}, {-1, -phi, 0},
        {phi, 0, 1}, {-phi, 0, 1}, {phi, 0, -1}, {-phi, 0, -1},
    };
    const float s = r / sqrtf(1.0f + phi * phi);
    for (auto& p : raw) ico.v.push_back({p[0] * s, p[1] * s, p[2] * s});

    // Edge length = closest vertex-vertex distance.
    float edge = 1e9f;
    for (int i = 0; i < 12; i++)
        for (int j = i + 1; j < 12; j++) {
            float d = sqrtf(vdot(vsub(ico.v[i], ico.v[j]), vsub(ico.v[i], ico.v[j])));
            if (d < edge) edge = d;
        }
    ico.edge = edge;

    for (int i = 0; i < 12; i++)
        for (int j = i + 1; j < 12; j++)
            for (int k = j + 1; k < 12; k++) {
                auto d2 = [&](int a, int b) {
                    Vec3 e = vsub(ico.v[a], ico.v[b]);
                    return vdot(e, e);
                };
                float e2 = edge * edge;
                if (fabsf(d2(i, j) - e2) > 1e-4f * e2) continue;
                if (fabsf(d2(j, k) - e2) > 1e-4f * e2) continue;
                if (fabsf(d2(i, k) - e2) > 1e-4f * e2) continue;
                Icosahedron::Face f{i, j, k};
                Vec3 n = vnorm(vcross(vsub(ico.v[j], ico.v[i]), vsub(ico.v[k], ico.v[i])));
                if (vdot(n, ico.v[i]) < 0) { std::swap(f.b, f.c); n = vnorm(vcross(vsub(ico.v[f.b], ico.v[i]), vsub(ico.v[f.c], ico.v[i]))); }
                f.n[0] = n.x; f.n[1] = n.y; f.n[2] = n.z;
                ico.f.push_back(f);
            }

    // Text orientation: baseline parallel to one edge on every face, with the
    // orientation propagated across shared edges so the whole die shares a
    // single rule — docked at the window it reads upright, apex pointing down.
    int nf = (int)ico.f.size();
    std::vector<Vec3> cen(nf), upv(nf, Vec3{0, 0, 0});
    for (int i = 0; i < nf; i++) {
        const auto& f = ico.f[i];
        Vec3 a = ico.v[f.a], b = ico.v[f.b], c = ico.v[f.c];
        cen[i] = {(a.x + b.x + c.x) / 3.0f, (a.y + b.y + c.y) / 3.0f, (a.z + b.z + c.z) / 3.0f};
    }
    auto shares2 = [&](int p, int q) {
        const auto& A = ico.f[p]; const auto& B = ico.f[q];
        int pa[3] = {A.a, A.b, A.c}, pb[3] = {B.a, B.b, B.c};
        int n = 0;
        for (int x = 0; x < 3; x++)
            for (int y = 0; y < 3; y++)
                if (pa[x] == pb[y]) n++;
        return n >= 2; // shared edge
    };
    int seed = 0;
    for (int i = 1; i < nf; i++) if (ico.f[i].n[1] > ico.f[seed].n[1]) seed = i;
    {   // seed top edge: the edge whose midpoint lies most toward +Y.
        const auto& f = ico.f[seed];
        int pa[3] = {f.a, f.b, f.c};
        float best = -2; int bi = 0;
        for (int e = 0; e < 3; e++) {
            Vec3 m{(ico.v[pa[e]].x + ico.v[pa[(e + 1) % 3]].x) / 2,
                   (ico.v[pa[e]].y + ico.v[pa[(e + 1) % 3]].y) / 2,
                   (ico.v[pa[e]].z + ico.v[pa[(e + 1) % 3]].z) / 2};
            float d = m.y - cen[seed].y;
            if (d > best) { best = d; bi = e; }
        }
        Vec3 m{(ico.v[pa[bi]].x + ico.v[pa[(bi + 1) % 3]].x) / 2,
               (ico.v[pa[bi]].y + ico.v[pa[(bi + 1) % 3]].y) / 2,
               (ico.v[pa[bi]].z + ico.v[pa[(bi + 1) % 3]].z) / 2};
        upv[seed] = vnorm(vsub(m, cen[seed]));
    }
    std::vector<char> seen(nf, 0);
    std::vector<int> q{seed};
    seen[seed] = 1;
    for (size_t qi = 0; qi < q.size(); qi++) {
        int f = q[qi];
        Vec3 u = upv[f];
        for (int g = 0; g < nf; g++) {
            if (seen[g] || !shares2(f, g)) continue;
            const auto& gn = ico.f[g].n;
            Vec3 ung{gn[0], gn[1], gn[2]};
            float dn = vdot(u, ung);
            Vec3 pr{u.x - gn[0] * dn, u.y - gn[1] * dn, u.z - gn[2] * dn};
            float l = sqrtf(vdot(pr, pr));
            if (l > 1e-6f) {
                pr.x /= l; pr.y /= l; pr.z /= l;
            } else {
                pr = vnorm(Vec3{u.y - u.z, u.z - u.x, u.x - u.y});
            }
            // The up-tangent must be perpendicular to one of g's edges so the
            // baseline runs parallel to an edge (b = t x n); among the three
            // edge-perp tangents take the best-aligned with the parent's
            // projected up — continuity across shared edges, never a mirror.
            int pa[3] = {ico.f[g].a, ico.f[g].b, ico.f[g].c};
            float bestDot = -2.0f;
            Vec3 bestT{1, 0, 0};
            for (int e = 0; e < 3; e++) {
                Vec3 ev = vsub(ico.v[pa[(e + 1) % 3]], ico.v[pa[e]]);
                Vec3 te = vnorm(vcross(ung, ev)); // in-plane, perpendicular to edge e
                float d = vdot(pr, te);
                if (d > bestDot) { bestDot = d; bestT = te; }
            }
            upv[g] = bestT;
            seen[g] = 1;
            q.push_back(g);
        }
    }
    // Apex-down rule: docking yaws each face's stored up-tangent to a fixed
    // world direction, so the text always reads upright — but whether the
    // triangle shows apex-up or apex-down depends only on which side of its
    // baseline edge the up-tangent points. Force every face's up AWAY from the
    // vertex opposite its (edge-perpendicular) baseline, so the docked pose is
    // always apex-down. Flipping a face's sign cannot mirror its lettering:
    // the docking yaw re-aims whatever vector is stored.
    for (int i = 0; i < nf; i++) {
        int pa[3] = {ico.f[i].a, ico.f[i].b, ico.f[i].c};
        int bi = -1;
        float bestAbs = 2.0f;
        for (int e = 0; e < 3; e++) {
            Vec3 ev = vnorm(vsub(ico.v[pa[(e + 1) % 3]], ico.v[pa[e]]));
            float d = fabsf(vdot(upv[i], ev));
            if (d < bestAbs) { bestAbs = d; bi = e; } // the edge up is perpendicular to
        }
        int vo = -1; // vertex opposite baseline edge bi
        for (int k = 0; k < 3; k++) if (k != bi && k != (bi + 1) % 3) vo = k;
        if (vo >= 0) {
            float s = vdot(upv[i], vsub(ico.v[pa[vo]], cen[i]));
            if (s > 0) upv[i] = Vec3{-upv[i].x, -upv[i].y, -upv[i].z}; // flip
        }
    }
    for (int i = 0; i < nf; i++) {
        ico.f[i].up[0] = upv[i].x; ico.f[i].up[1] = upv[i].y; ico.f[i].up[2] = upv[i].z;
    }
    return ico;
}

DieBuild buildDie(const std::vector<std::string>& answers, const std::string& fontPath) {
    DieBuild db;
    db.ico = makeIcosahedron(m8b::kDieR);
    const Icosahedron& ico = db.ico;

    // --- atlas layout: 5 cols x 5 rows of 256px cells (cell 20 = "8" decal) ---
    const int cell = 256, cols = 5, rows = 5;
    db.aw = cell * cols;
    db.ah = cell * rows;
    db.amips = 11; // 1280x1024 -> 1x1
    db.atlas.assign((size_t)db.aw * db.ah * 4, 0);
    // Mip storage is appended below by bakeMips.

    // --- font ---
    std::ifstream fs(fontPath, std::ios::binary);
    std::vector<char> fontData((std::istreambuf_iterator<char>(fs)), std::istreambuf_iterator<char>());
    if (fontData.empty()) {
        fprintf(stderr, "[m8b] cannot open font %s\n", fontPath.c_str());
        return db;
    }
    stbtt_fontinfo font;
    stbtt_InitFont(&font, (const unsigned char*)fontData.data(), 0);

    const int MG = 768;             // raster grid per face (px per edge unit)
    const float S = (float)MG;
    // Text is fitted per face against the face's real triangle edges with a
    // >= 1 em perpendicular margin (see fits() in the loop below). The margin
    // also keeps ink clear of shared edges: adjacent faces slope away at
    // 41.8 deg and their letter prisms stand hExt proud of their own face, so
    // ink hugging a shared edge would poke up past the docked face plane.

    // Greedy wrap at 11 chars.
    auto wrap = [](const std::string& s) {
        std::vector<std::string> lines;
        std::string cur;
        size_t i = 0;
        while (i < s.size()) {
            size_t j = s.find(' ', i);
            std::string w = s.substr(i, j == std::string::npos ? std::string::npos : j - i);
            if (cur.empty()) cur = w;
            else if (cur.size() + 1 + w.size() <= 11) cur += " " + w;
            else { lines.push_back(cur); cur = w; }
            if (j == std::string::npos) break;
            i = j + 1;
        }
        if (!cur.empty()) lines.push_back(cur);
        return lines;
    };

    // Ink extents are taken for the UPPERCASED codepoint, matching what the
    // rasterizer below actually draws. (Measuring lowercase advances while
    // rasterizing uppercase ones shifted every line right of the face's median
    // axis by up to ~0.5em — the "text runs off the right side" bug.)
    // True ink extent of a line relative to pen start x=0 (glyph boxes, not
    // advance widths), so placement can center the INK on the median axis.
    auto inkExtent = [&](const std::string& line, float scale, int& l, int& r) {
        float pen = 0;
        l = 1 << 20; r = -(1 << 20);
        for (char cc : line) {
            unsigned char c = (unsigned char)toupper(cc);
            int adv, lsb;
            stbtt_GetCodepointHMetrics(&font, c, &adv, &lsb);
            int x0 = 0, y0 = 0, x1 = 0, y1 = 0; // returns void; empty box for no-outline glyphs
            stbtt_GetCodepointBitmapBox(&font, c, scale, scale, &x0, &y0, &x1, &y1);
            if (x1 > x0) {
                l = std::min(l, (int)(pen + (float)x0));
                r = std::max(r, (int)(pen + (float)x1));
            }
            pen += (float)adv * scale;
        }
        if (l > r) { l = r = 0; }
    };

    std::vector<unsigned char> cov((size_t)MG * MG), bin((size_t)MG * MG), tmp((size_t)MG * MG);

    for (int fi = 0; fi < 20; fi++) {
        const auto& f = ico.f[fi];
        Vec3 n{f.n[0], f.n[1], f.n[2]};
        Vec3 t{f.up[0], f.up[1], f.up[2]};
        Vec3 b = vcross(t, n); // (b, t, n) right-handed -> text reads correctly from outside

        // Face centroid in (b, t) space, normalized by edge; mask px mapping.
        Vec3 verts3[3] = {ico.v[f.a], ico.v[f.b], ico.v[f.c]};
        float uc = 0, wc = 0;
        for (int k = 0; k < 3; k++) {
            uc += vdot(verts3[k], b) / ico.edge / 3.0f;
            wc += vdot(verts3[k], t) / ico.edge / 3.0f;
        }
        float ccx = MG / 2.0f + uc * S; // face centroid in mask px
        float ccy = MG / 2.0f - wc * S;

        // --- fit + rasterize text into the cell ---
        std::vector<std::string> lines = wrap(answers[fi]);

        // The face triangle projected into mask px (py grows downward), plus a
        // signed perpendicular distance to each edge (>0 inside). Fitting is
        // done against these REAL edges: every corner of every line's ink box
        // must sit >= 1 em away from all three edges. Distance to an edge is
        // linear in (x,y), so checking the four corners of an axis-aligned ink
        // box is exact, not approximate.
        float vpx[3], vpy[3];
        for (int k = 0; k < 3; k++) {
            vpx[k] = ccx + vdot(verts3[k], b) / ico.edge * S;
            vpy[k] = ccy - vdot(verts3[k], t) / ico.edge * S;
        }
        auto edgeDist = [&](int e, float x, float y) {
            float ax = vpx[e], ay = vpy[e];
            float ex = vpx[(e + 1) % 3] - ax, ey = vpy[(e + 1) % 3] - ay;
            float len = sqrtf(ex * ex + ey * ey);
            float sgn = (ex * (ccy - ay) - ey * (ccx - ax)) >= 0 ? 1.0f : -1.0f;
            return (ex * (y - ay) - ey * (x - ax)) * sgn / len;
        };

        auto fits = [&](float size) {
            float scale = stbtt_ScaleForPixelHeight(&font, size);
            float lh = 1.16f * size;
            const float DR = 3.0f; // dilation slack (2px grow + rounding)
            float m = size;        // >= one em of perpendicular margin per edge
            for (int li = 0; li < (int)lines.size(); li++) {
                int il, ir;
                inkExtent(lines[li], scale, il, ir);
                float lw = (float)(ir - il);
                float dy = (li - ((float)lines.size() - 1) / 2.0f) * lh;
                // Ink rows of this line about its baseline (baseline = dy + .36em):
                // caps top ~ -0.40em, descender bottom ~ +0.62em above centroid ref.
                float yTop = ccy + dy - 0.40f * size - DR;
                float yBot = ccy + dy + 0.62f * size + DR;
                // Ink is placed centered on the median axis (pen shift below),
                // so its box spans ccx +/- lw/2.
                float xl = ccx - lw / 2.0f - DR, xr = ccx + lw / 2.0f + DR;
                for (int e = 0; e < 3; e++) {
                    if (edgeDist(e, xl, yTop) < m || edgeDist(e, xl, yBot) < m ||
                        edgeDist(e, xr, yTop) < m || edgeDist(e, xr, yBot) < m)
                        return false;
                }
            }
            return true;
        };
        // Descending scan (not bisection): the feasible set need not be an
        // interval once margins scale with size; take the largest fitting step.
        float size = 0.03f * S;
        for (float s = 0.45f * S; s >= 0.03f * S; s -= 0.002f * S) {
            if (fits(s)) { size = s; break; }
        }
        float scale = stbtt_ScaleForPixelHeight(&font, size);
        float lh = 1.16f * size;

        std::fill(cov.begin(), cov.end(), 0);
        for (int li = 0; li < (int)lines.size(); li++) {
            int il, ir;
            inkExtent(lines[li], scale, il, ir);
            float dy = (li - ((float)lines.size() - 1) / 2.0f) * lh;
            // Center the true ink extent (not the advance width) on the axis.
            float penX = ccx - (il + ir) / 2.0f;
            float baseY = ccy + dy + 0.36f * size;
            for (char cc : lines[li]) {
                unsigned char c = (unsigned char)toupper(cc); // reference toy: ALL CAPS
                int adv, lsb;
                stbtt_GetCodepointHMetrics(&font, c, &adv, &lsb);
                int gw, gh, gx, gy;
                unsigned char* bmp = stbtt_GetCodepointBitmap(&font, 0, scale, c, &gw, &gh, &gx, &gy);
                // Space (and any glyph without an outline) still advances the pen.
                if (!bmp) { penX += (float)adv * scale; continue; }
                for (int y = 0; y < gh; y++) {
                    int py = (int)lroundf(baseY + gy + y);
                    if (py < 0 || py >= MG) continue;
                    for (int x = 0; x < gw; x++) {
                        int px = (int)lroundf(penX + gx + x);
                        if (px < 0 || px >= MG) continue;
                        unsigned char cv = bmp[y * gw + x];
                        size_t mi = (size_t)py * MG + px;
                        if (cv > cov[mi]) cov[mi] = cv;
                    }
                }
                stbtt_FreeBitmap(bmp, nullptr);
                penX += (float)adv * scale;
            }
        }

        // Threshold, then dilate 2 px (separable max filter) for synthetic boldness.
        for (size_t i = 0; i < cov.size(); i++) bin[i] = cov[i] >= 64;
        const int DR = 2;
        for (int y = 0; y < MG; y++)
            for (int x = 0; x < MG; x++) {
                unsigned char v = 0;
                for (int k = -DR; k <= DR && !v; k++) {
                    int xx = x + k;
                    if (xx >= 0 && xx < MG && bin[(size_t)y * MG + xx]) v = 1;
                }
                tmp[(size_t)y * MG + x] = v;
            }
        for (int y = 0; y < MG; y++)
            for (int x = 0; x < MG; x++) {
                unsigned char v = 0;
                for (int k = -DR; k <= DR && !v; k++) {
                    int yy = y + k;
                    if (yy >= 0 && yy < MG && tmp[(size_t)yy * MG + x]) v = 1;
                }
                bin[(size_t)y * MG + x] = v;
            }

        // --- M8B_MEASURE: ground-truth ink stats vs the real triangle ---
        // Scans the final (thresholded+dilated) mask, groups ink rows into line
        // bands top-to-bottom, and reports per band: horizontal centering
        // offset from the face's median axis (ccx), and the minimum signed
        // perpendicular distance from any ink px to each of the three face
        // edges (>0 = inside). Negative margin = ink crosses that edge.
        if (getenv("M8B_MEASURE")) {
            // vpx/vpy: the same face-triangle projection fits() uses.
            struct Band { int y0, y1, x0, x1; };
            std::vector<Band> bands;
            auto rowHasInk = [&](int y) {
                for (int x = 0; x < MG; x++)
                    if (bin[(size_t)y * MG + x]) return true;
                return false;
            };
            for (int y = 0; y < MG; ) {
                if (!rowHasInk(y)) { y++; continue; }
                int y0 = y;
                while (y < MG && rowHasInk(y)) y++;
                Band bd{y0, y - 1, MG, -1};
                for (int yy = y0; yy < y; yy++)
                    for (int x = 0; x < MG; x++)
                        if (bin[(size_t)yy * MG + x]) {
                            bd.x0 = std::min(bd.x0, x);
                            bd.x1 = std::max(bd.x1, x);
                        }
                bands.push_back(bd);
            }
            const float mmPerUnit = 63.5f; // scene.h: 1.0 unit = 63.5mm
            int inkCount = 0;
            for (size_t i = 0; i < bin.size(); i++) inkCount += bin[i] ? 1 : 0;
            printf("[measure] face %2d \"%-24s\" lines=%zu em=%.1fpx cc=(%.1f,%.1f) bands=%zu ink=%d\n",
                   fi, answers[fi].c_str(), lines.size(), size, ccx, ccy, bands.size(), inkCount);
            for (size_t li = 0; li < bands.size(); li++) {
                const Band& bd = bands[li];
                if (bd.x1 < bd.x0) continue;
                float off = (bd.x0 + bd.x1) * 0.5f - ccx;
                float wpp = ico.edge / S * mmPerUnit; // mm per mask px
                const char* lbl = li < lines.size() ? lines[li].c_str() : "?";
                printf("[measure]   L%zu %-16s x=[%d,%d] y=[%d,%d] hcenter=%+.1fpx(%+.2fmm) off=%+.1fpx\n",
                       li, lbl, bd.x0, bd.x1, bd.y0, bd.y1,
                       (bd.x0 + bd.x1) * 0.5f, off * wpp, off);
                for (int e = 0; e < 3; e++) {
                    float ax = vpx[e], ay = vpy[e];
                    float ex = vpx[(e + 1) % 3] - ax, ey = vpy[(e + 1) % 3] - ay;
                    float len = sqrtf(ex * ex + ey * ey);
                    float sgn = (ex * (ccy - ay) - ey * (ccx - ax)) >= 0 ? 1.0f : -1.0f;
                    float best = 1e9f;
                    for (int yy = bd.y0; yy <= bd.y1; yy++)
                        for (int x = bd.x0; x <= bd.x1; x++) {
                            if (!bin[(size_t)yy * MG + x]) continue;
                            float cr = ex * ((float)yy - ay) - ey * ((float)x - ax);
                            best = std::min(best, cr * sgn / len);
                        }
                    printf("[measure]       edge%d min_margin=%7.1fpx (%6.2fmm) %5.2fem%s\n",
                           e, best, best * wpp, best / size, best < 0 ? "  <<< OVERFLOW" : "");
                }
            }
        }

        // --- extrude the lettering: merge each row's covered runs into rects,
        // then emit a prism per rect (top quad + walls on uncovered sides).
        // Height along the face normal ~= edge / 15. ---
        const float hExt = ico.edge / 30.0f;
        Vec3 cen{(verts3[0].x + verts3[1].x + verts3[2].x) / 3.0f,
                 (verts3[0].y + verts3[1].y + verts3[2].y) / 3.0f,
                 (verts3[0].z + verts3[1].z + verts3[2].z) / 3.0f};
        auto P = [&](float su, float sw, float h) {
            return Vec3{cen.x + b.x * su + t.x * sw + n.x * h,
                        cen.y + b.y * su + t.y * sw + n.y * h,
                        cen.z + b.z * su + t.z * sw + n.z * h};
        };
        auto suOf = [&](float px) { return (px - ccx) / S * ico.edge; };
        auto swOf = [&](float py) { return (ccy - py) / S * ico.edge; };
        std::array<float, 2> uv0 = {0, 0};
        // Wall quad from base edge A->B (at h=0) up to h=hExt; d = outward normal.
        auto wall = [&](const Vec3& A, const Vec3& B, const Vec3& d) {
            uint32_t v0 = (uint32_t)(db.text.verts.size() / 8);
            db.text.vert(A, d, uv0);
            db.text.vert(B, d, uv0);
            db.text.vert({B.x + n.x * hExt, B.y + n.y * hExt, B.z + n.z * hExt}, d, uv0);
            db.text.vert({A.x + n.x * hExt, A.y + n.y * hExt, A.z + n.z * hExt}, d, uv0);
            db.text.tri(v0, v0 + 1, v0 + 2);
            db.text.tri(v0, v0 + 2, v0 + 3);
        };
        auto covered = [&](int x, int y) {
            return x >= 0 && x < MG && y >= 0 && y < MG && bin[(size_t)y * MG + x];
        };
        for (int y = 0; y < MG; y++) {
            int x = 0;
            while (x < MG) {
                if (!covered(x, y)) { x++; continue; }
                int x1 = x;
                while (x1 < MG && covered(x1, y)) x1++;
                float suL = suOf((float)x), suR = suOf((float)x1);
                float swB = swOf((float)(y + 1)), swT = swOf((float)y);
                // Top quad at h=hExt (winding gives normal +n: b x t = n).
                uint32_t v0 = (uint32_t)(db.text.verts.size() / 8);
                db.text.vert(P(suL, swB, hExt), n, uv0);
                db.text.vert(P(suR, swB, hExt), n, uv0);
                db.text.vert(P(suR, swT, hExt), n, uv0);
                db.text.vert(P(suL, swT, hExt), n, uv0);
                db.text.tri(v0, v0 + 1, v0 + 2);
                db.text.tri(v0, v0 + 2, v0 + 3);
                // Side walls only where the neighbouring cell is uncovered.
                Vec3 nb{b.x, b.y, b.z}, nt{t.x, t.y, t.z};
                if (!covered(x - 1, y))
                    wall(P(suL, swT, 0), P(suL, swB, 0), {-nb.x, -nb.y, -nb.z});
                if (!covered(x1, y))
                    wall(P(suR, swB, 0), P(suR, swT, 0), nb);
                bool botOpen = false, topOpen = false;
                for (int xx = x; xx < x1; xx++) {
                    if (!covered(xx, y + 1)) botOpen = true;
                    if (!covered(xx, y - 1)) topOpen = true;
                }
                if (botOpen) wall(P(suL, swB, 0), P(suR, swB, 0), {-nt.x, -nt.y, -nt.z});
                if (topOpen) wall(P(suR, swT, 0), P(suL, swT, 0), nt);
                x = x1;
            }
        }

        // --- mesh: 3 unique vertices per face, flat normal ---
        uint32_t base = (uint32_t)(db.mesh.verts.size() / 8);
        for (int k = 0; k < 3; k++)
            db.mesh.vert(verts3[k], {f.n[0], f.n[1], f.n[2]}, uv0);
        db.mesh.tri(base, base + 1, base + 2);
    }

    // --- obverse decal: black "8" on a white disc, atlas cell 20 ---
    {
        const int dcol = 20 % cols, drow = 20 / cols;
        const float ox = (float)dcol * cell, oy = (float)drow * cell;
        const float Rd = 0.47f * cell; // white disc radius in px
        for (int y = 0; y < cell; y++)
            for (int x = 0; x < cell; x++) {
                float dx = x + 0.5f - cell / 2.0f, dy = y + 0.5f - cell / 2.0f;
                float a = std::clamp(Rd - sqrtf(dx * dx + dy * dy) + 0.5f, 0.0f, 1.0f);
                if (a <= 0.0f) continue;
                size_t o = ((size_t)(oy + y) * db.aw + (size_t)(ox + x)) * 4;
                db.atlas[o] = 255; db.atlas[o + 1] = 255; db.atlas[o + 2] = 255;
                db.atlas[o + 3] = (unsigned char)(a * 255.0f);
            }
        // Stamp the black glyph centered on the disc.
        const float gsize = 0.66f * cell;
        float scale = stbtt_ScaleForPixelHeight(&font, gsize);
        int adv, lsb;
        stbtt_GetCodepointHMetrics(&font, '8', &adv, &lsb);
        int gw, gh, gx, gy;
        unsigned char* bmp = stbtt_GetCodepointBitmap(&font, 0, scale, '8', &gw, &gh, &gx, &gy);
        if (bmp) {
            float penX = ox + cell / 2.0f - (float)adv * scale / 2.0f;
            float baseY = oy + cell / 2.0f + 0.36f * gsize;
            for (int y = 0; y < gh; y++) {
                int py = (int)lroundf(baseY + gy + y);
                if (py < (int)oy || py >= (int)oy + cell) continue;
                for (int x = 0; x < gw; x++) {
                    int px = (int)lroundf(penX + gx + x);
                    if (px < (int)ox || px >= (int)ox + cell) continue;
                    float f = bmp[y * gw + x] / 255.0f;
                    size_t o = ((size_t)py * db.aw + (size_t)px) * 4;
                    db.atlas[o]     = (unsigned char)(db.atlas[o]     * (1.0f - f));
                    db.atlas[o + 1] = (unsigned char)(db.atlas[o + 1] * (1.0f - f));
                    db.atlas[o + 2] = (unsigned char)(db.atlas[o + 2] * (1.0f - f));
                }
            }
            stbtt_FreeBitmap(bmp, nullptr);
        }

        // Conforming spherical patch at the south pole carrying cell-20 UVs.
        const float rDecal = 1.004f;
        const float hMax = 0.53f; // white-circle radius in ball units
        const float phiMax = asinf(hMax / rDecal);
        const int NJ = 24, NP = 64;
        auto uvo = [&](float hx, float hz) {
            std::array<float, 2> uv = {
                (ox + cell / 2.0f + (hx / hMax) * Rd) / db.aw,
                (oy + cell / 2.0f + (hz / hMax) * Rd) / db.ah};
            return uv;
        };
        uint32_t base = (uint32_t)(db.decal.verts.size() / 8);
        db.decal.vert({0, -rDecal, 0}, {0, -1, 0}, uvo(0, 0));
        for (int j = 1; j <= NJ; j++) {
            float phi = phiMax * (float)j / (float)NJ;
            float h = rDecal * sinf(phi), y = -rDecal * cosf(phi);
            for (int i = 0; i <= NP; i++) {
                float a = 2.0f * (float)M_PI * (float)i / (float)NP;
                float x = h * cosf(a), z = h * sinf(a);
                db.decal.vert({x, y, z}, {x, y, z}, uvo(x, z));
            }
        }
        auto ringV = [&](int j, int i) { return base + 1 + (j - 1) * (NP + 1) + i; };
        for (int i = 0; i < NP; i++)
            db.decal.tri(base, ringV(1, i), ringV(1, i + 1));
        for (int j = 0; j < NJ - 1; j++)
            for (int i = 0; i < NP; i++) {
                uint32_t v0 = ringV(j, i), v1 = ringV(j, i + 1);
                uint32_t v2 = ringV(j + 1, i), v3 = ringV(j + 1, i + 1);
                db.decal.tri(v0, v2, v1);
                db.decal.tri(v1, v2, v3);
            }
    }

    // --- CPU mip chain (box filter), appended after level 0 ---
    {
        int w = db.aw, h = db.ah;
        std::vector<unsigned char> cur = db.atlas;
        for (int m = 1; m < db.amips; m++) {
            int dw = std::max(1, w >> m), dh = std::max(1, h >> m);
            std::vector<unsigned char> nxt((size_t)dw * dh * 4, 0);
            for (int y = 0; y < dh; y++)
                for (int x = 0; x < dw; x++) {
                    // Average the 2x2 block of the previous level.
                    int pw = std::max(1, w >> (m - 1)), ph = std::max(1, h >> (m - 1));
                    unsigned int r = 0, g = 0, bl = 0, a = 0;
                    for (int sy = 0; sy < 2; sy++)
                        for (int sx = 0; sx < 2; sx++) {
                            int px = std::min(pw - 1, x * 2 + sx);
                            int py = std::min(ph - 1, y * 2 + sy);
                            size_t o = ((size_t)py * pw + px) * 4;
                            r += cur[o]; g += cur[o + 1]; bl += cur[o + 2]; a += cur[o + 3];
                        }
                    size_t o = ((size_t)y * dw + x) * 4;
                    nxt[o] = (unsigned char)(r / 4);
                    nxt[o + 1] = (unsigned char)(g / 4);
                    nxt[o + 2] = (unsigned char)(bl / 4);
                    nxt[o + 3] = (unsigned char)(a / 4);
                }
            db.atlas.insert(db.atlas.end(), nxt.begin(), nxt.end());
        }
    }
    return db;
}

MeshCPU buildShell() {
    MeshCPU m;
    // Complete sphere with a single bore through the top: the band runs from
    // the south pole up to the circle where the sphere meets the window-radius
    // cylinder, so shell and bore share one exact seam (no plateau, no gap).
    const int NS = 96, NL = 64;
    const float yTop = sqrtf(1.0f - m8b::kWindowR * m8b::kWindowR);
    uint32_t base = 0;
    for (int j = 0; j <= NL; j++) {
        float y = -1.0f + (yTop + 1.0f) * (float)j / (float)NL;
        float r = sqrtf(fmaxf(0.0f, 1.0f - y * y));
        for (int i = 0; i <= NS; i++) {
            float a = 2.0f * (float)M_PI * (float)i / (float)NS;
            float x = r * cosf(a), z = r * sinf(a);
            m.vert({x, y, z}, {x, y, z}, {0, 0});
        }
    }
    for (int j = 0; j < NL; j++)
        for (int i = 0; i < NS; i++) {
            uint32_t v0 = base + j * (NS + 1) + i;
            uint32_t v1 = v0 + 1;
            uint32_t v2 = v0 + NS + 1;
            uint32_t v3 = v2 + 1;
            m.tri(v0, v3, v1);
            m.tri(v0, v2, v3);
        }
    // Window bore: cylindrical wall from the sphere seam down to the glass,
    // facing inward.
    addCylinderSide(m, m8b::kWindowR, yTop, m8b::kWindowY + 0.008f, 64, true);
    return m;
}

MeshCPU buildCapsuleSolid() {
    MeshCPU m;
    addDisc(m, m8b::kCapsuleInnerR, m8b::kFloorY, true);   // inner floor
    addDisc(m, m8b::kCapsuleOuterR, m8b::kCapsuleBotY, false); // outer bottom
    // Top rim annulus.
    uint32_t base = (uint32_t)(m.verts.size() / 8);
    const int NS = 64;
    for (int j = 0; j <= 1; j++) {
        float r = j == 0 ? m8b::kCapsuleInnerR : m8b::kCapsuleOuterR;
        for (int i = 0; i <= NS; i++) {
            float a = 2.0f * (float)M_PI * (float)i / (float)NS;
            m.vert({r * cosf(a), m8b::kRimY, r * sinf(a)}, {0, 1, 0}, {0, 0});
        }
    }
    for (int i = 0; i < NS; i++) {
        uint32_t v0 = base + i, v1 = v0 + 1;
        uint32_t v2 = base + NS + 1 + i, v3 = v2 + 1;
        m.tri(v0, v1, v2);
        m.tri(v1, v3, v2);
    }
    return m;
}

MeshCPU buildFluidVolume() {
    MeshCPU m;
    // Wall stops at the capsule rim: above ~0.9165 the sphere cross-section
    // narrows inside the fluid radius and the wall would poke through the shell.
    addCylinderSide(m, m8b::kCapsuleInnerR, m8b::kFloorY, m8b::kRimY, 64, false);
    return m;
}

MeshCPU buildGlass() {
    MeshCPU m;
    addCylinderSide(m, m8b::kCapsuleOuterR, m8b::kCapsuleBotY, m8b::kRimY, 64, false);
    addDisc(m, m8b::kWindowR, m8b::kWindowY + 0.004f, true, 64);
    return m;
}