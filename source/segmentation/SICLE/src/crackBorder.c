#include "crackBorder.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BC_OUTSIDE (-1)

// 0 = Leste, 1 = Sul, 2 = Oeste, 3 = Norte (y para baixo)
static const int DX[4] = { 1, 0, -1, 0 };
static const int DY[4] = { 0, 1, 0, -1 };

typedef struct {
    const iftImage *img;
    int W, H;
    unsigned char *visited;  /* por aresta */
    int *jid;                /* por canto: id da junção ou -1 */
} Ctx;

/* ---------- utilidades de grade ---------- */

static int lab(const iftImage *img, int x, int y) {
    if (x < 0 || y < 0 || x >= img->xsize || y >= img->ysize) return BC_OUTSIDE;
    return img->val[x + y * img->xsize];
}

/* Rótulos à esquerda (L) e à direita (R) da aresta que sai do canto (x,y)
 * na direção d, olhando no sentido do percurso (y para baixo). */
static void edgeSides(const iftImage *img, int x, int y, int d, int *L, int *R) {
    switch (d) {
        case 0:  
            *L = lab(img, x, y - 1); 
            *R = lab(img, x, y);     
        break; /* E */
        case 1:  
            *L = lab(img, x, y);     
            *R = lab(img, x - 1, y);     
        break; /* S */
        case 2:  
            *L = lab(img, x - 1, y);     
            *R = lab(img, x - 1, y - 1); 
        break; /* W */
        default: 
            *L = lab(img, x - 1, y - 1); 
            *R = lab(img, x,     y - 1); 
        break; /* N */
    }
}

/* Uma aresta de fronteira sempre está dentro da grade de cantos, pois fora
 * da imagem os dois lados valem -1 (iguais) e não contam. */
static bool isBoundary(const Ctx *c, int x, int y, int d) {
    int L, R;
    edgeSides(c->img, x, y, d, &L, &R);
    return L != R;
}

static int degree(const Ctx *c, int x, int y) {
    int deg = 0;
    for (int d = 0; d < 4; d++)
        if (isBoundary(c, x, y, d)) {
            deg++;
        }
    return deg;
}

/* Índice único da aresta: horizontais primeiro, depois verticais. */
static size_t edgeId(const Ctx *c, int x, int y, int d) {
    size_t W = (size_t)c->W, H = (size_t)c->H;
    switch (d) {
        case 0:  
            return (size_t)y * W + (size_t)x;
        case 2:  
            return (size_t)y * W + (size_t)(x - 1);
        case 1:  
            return (H + 1) * W + (size_t)y * (W + 1) + (size_t)x;
        default: 
            return (H + 1) * W + (size_t)(y - 1) * (W + 1) + (size_t)x;
    }
}

/* ---------- vetores dinâmicos ---------- */

static void pushCorner(BCCorner **a, int *n, int *cap, int x, int y) {
    if (*n >= *cap) {
        *cap = (*cap) ? (*cap) * 2 : 16;
        *a = (BCCorner *) realloc(*a, (size_t)(*cap) * sizeof(BCCorner));
    }
    (*a)[*n].x = x;
    (*a)[*n].y = y;
    (*n)++;
}

/* ---------- traçado de uma cadeia ---------- */

static BCChain traceChain(const Ctx *c, int sx, int sy, int d0) {
    BCChain ch;
    memset(&ch, 0, sizeof(ch));

    int cap = 0;
    edgeSides(c->img, sx, sy, d0, &ch.label_left, &ch.label_right);
    ch.start_junction = c->jid[sy * (c->W + 1) + sx];
    ch.end_junction = -1;

    int x = sx, y = sy, d = d0;
    pushCorner(&ch.pts, &ch.n, &cap, x, y);

    for (;;) {
        c->visited[edgeId(c, x, y, d)] = 1;
        x += DX[d];
        y += DY[d];
        pushCorner(&ch.pts, &ch.n, &cap, x, y);

        int j = c->jid[y * (c->W + 1) + x];
        if (j >= 0) { ch.end_junction = j; break; }
        if (x == sx && y == sy) { ch.closed = true; break; }

        /* canto de grau 2: segue pela outra aresta de fronteira */
        int nd = -1;
        for (int e = 0; e < 4; e++) {
            if (e != (d + 2) % 4 && isBoundary(c, x, y, e)) { nd = e; break; }
        }
        if (nd < 0) break;  /* não deveria acontecer */
        d = nd;
    }
    return ch;
}

BCNetwork *bcExtractNetwork(const iftImage *img) {
    if (img == NULL) return NULL;

    Ctx c;
    c.img = img;
    c.W = img->xsize;
    c.H = img->ysize;

    size_t ncorners = (size_t)(c.W + 1) * (size_t)(c.H + 1);
    size_t nedges = (size_t)(c.H + 1) * c.W + (size_t)c.H * (c.W + 1);
    c.jid = (int *) malloc(ncorners * sizeof(int));
    c.visited = (unsigned char *) calloc(nedges, 1);

    BCNetwork *net = (BCNetwork *) calloc(1, sizeof(BCNetwork));
    if (!c.jid || !c.visited || !net) {
        free(c.jid); free(c.visited); free(net);
        return NULL;
    }
    net->width = c.W;
    net->height = c.H;

    int jcap = 0;
    for (int y = 0; y <= c.H; y++) {
        for (int x = 0; x <= c.W; x++) {
            int deg = degree(&c, x, y);
            if (deg > 0 && deg != 2) {
                c.jid[y * (c.W + 1) + x] = net->n_junctions;
                pushCorner(&net->junctions, &net->n_junctions, &jcap, x, y);
            } else {
                c.jid[y * (c.W + 1) + x] = -1;
            }
        }
    }

    int ccap = 0;
#define ADD_CHAIN(ch)                                                         \
    do {                                                                      \
        if (net->n_chains >= ccap) {                                          \
            ccap = ccap ? ccap * 2 : 64;                                      \
            net->chains = (BCChain *) realloc(net->chains,                    \
                                              (size_t)ccap * sizeof(BCChain));\
        }                                                                     \
        net->chains[net->n_chains++] = (ch);                                  \
    } while (0)

    /* 2) cadeias que partem de junções */
    for (int j = 0; j < net->n_junctions; j++) {
        int x = net->junctions[j].x, y = net->junctions[j].y;
        for (int d = 0; d < 4; d++) {
            if (isBoundary(&c, x, y, d) && !c.visited[edgeId(&c, x, y, d)]) {
                BCChain ch = traceChain(&c, x, y, d);
                ADD_CHAIN(ch);
            }
        }
    }

    /* 3) laços fechados sem junção */
    for (int y = 0; y <= c.H; y++) {
        for (int x = 0; x <= c.W; x++) {
            for (int d = 0; d < 4; d++) {
                if (isBoundary(&c, x, y, d) && !c.visited[edgeId(&c, x, y, d)]) {
                    BCChain ch = traceChain(&c, x, y, d);
                    ADD_CHAIN(ch);
                }
            }
        }
    }
#undef ADD_CHAIN

    free(c.jid);
    free(c.visited);
    return net;
}

void bcDestroyNetwork(BCNetwork **net) {
    if (net == NULL || *net == NULL) return;
    for (int i = 0; i < (*net)->n_chains; i++) free((*net)->chains[i].pts);
    free((*net)->chains);
    free((*net)->junctions);
    free(*net);
    *net = NULL;
}

/* ---------- contornos por região ---------- */

static int refStartJ(const BCNetwork *net, BCChainRef r) {
    const BCChain *ch = &net->chains[r.chain];
    return r.reversed ? ch->end_junction : ch->start_junction;
}
static int refEndJ(const BCNetwork *net, BCChainRef r) {
    const BCChain *ch = &net->chains[r.chain];
    return r.reversed ? ch->start_junction : ch->end_junction;
}

BCLoop *bcGetLabelLoops(const BCNetwork *net, int label, int *n_loops) {
    *n_loops = 0;
    if (net == NULL) return NULL;

    /* cadeias que tocam o rótulo */
    int m = 0, mcap = 16;
    BCChainRef *all = (BCChainRef *) malloc((size_t)mcap * sizeof(BCChainRef));
    for (int i = 0; i < net->n_chains; i++) {
        const BCChain *ch = &net->chains[i];
        for (int side = 0; side < 2; side++) {
            int l = side ? ch->label_right : ch->label_left;
            if (l != label) continue;
            if (m >= mcap) {
                mcap *= 2;
                all = (BCChainRef *) realloc(all, (size_t)mcap * sizeof(BCChainRef));
            }
            all[m].chain = i;
            all[m].reversed = (side == 1);
            m++;
        }
    }
    if (m == 0) { free(all); return NULL; }

    bool *used = (bool *) calloc((size_t)m, sizeof(bool));
    BCLoop *loops = NULL;
    int nl = 0, lcap = 0;

    for (int i = 0; i < m; i++) {
        if (used[i]) continue;
        used[i] = true;

        int rn = 0, rcap = 8;
        BCChainRef *refs = (BCChainRef *) malloc((size_t)rcap * sizeof(BCChainRef));
        refs[rn++] = all[i];

        if (!net->chains[all[i].chain].closed) {
            int startJ = refStartJ(net, all[i]);
            int cur = refEndJ(net, all[i]);
            while (cur != startJ) {
                int k = -1;
                for (int q = 0; q < m; q++) {
                    if (!used[q] && refStartJ(net, all[q]) == cur) { k = q; break; }
                }
                if (k < 0) break;  /* não deveria acontecer */
                used[k] = true;
                if (rn >= rcap) {
                    rcap *= 2;
                    refs = (BCChainRef *) realloc(refs, (size_t)rcap * sizeof(BCChainRef));
                }
                refs[rn++] = all[k];
                cur = refEndJ(net, all[k]);
            }
        }

        if (nl >= lcap) {
            lcap = lcap ? lcap * 2 : 4;
            loops = (BCLoop *) realloc(loops, (size_t)lcap * sizeof(BCLoop));
        }
        loops[nl].refs = refs;
        loops[nl].n = rn;
        nl++;
    }

    free(used);
    free(all);
    *n_loops = nl;
    return loops;
}

void bcFreeLoops(BCLoop *loops, int n_loops) {
    if (loops == NULL) return;
    for (int i = 0; i < n_loops; i++) free(loops[i].refs);
    free(loops);
}

/* ---------- SVG de depuração ---------- */

/* definida em VILLI.c */
extern iftColor computeMeanColor(iftImage *orig, iftImage *label_img, int label);

/* PolyFit-inspired boundary fitting.  The crack network remains the shared
 * topology; each chain is first reduced to an intermediate polyline, then
 * smooth spans are emitted as cubic Beziers.  Keeping this operation on the
 * shared chain (rather than on each region) makes both sides use identical
 * geometry and prevents cracks/overlaps between adjacent regions. */
#define BC_POLYLINE_TOLERANCE 0.85
#define BC_CORNER_TURN_DEGREES 55.0

typedef struct { double x, y; } BCPointD;

static double pointSegmentDistance(BCCorner p, BCCorner a, BCCorner b) {
    double dx = (double)b.x - a.x, dy = (double)b.y - a.y;
    double denom = dx * dx + dy * dy;
    double t = denom > 0.0 ? (((double)p.x-a.x)*dx + ((double)p.y-a.y)*dy) / denom : 0.0;
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    double ex = p.x - (a.x + t * dx), ey = p.y - (a.y + t * dy);
    return ex * ex + ey * ey;
}

/* Iterative Ramer-Douglas-Peucker: accuracy controls the intermediate
 * polygon while the sharp-corner test below preserves visible C0 turns. */
static int *simplifyChain(const BCChain *ch, int *n_out) {
    *n_out = 0;
    if (ch->n <= 0) return NULL;
    int *indices = (int *)malloc((size_t)ch->n * sizeof(int));
    if (indices == NULL) return NULL;
    if (ch->closed || ch->n <= 2) {
        for (int i = 0; i < ch->n; i++) indices[(*n_out)++] = i;
        return indices;
    }

    unsigned char *keep = (unsigned char *)calloc((size_t)ch->n, 1);
    int *stack = (int *)malloc((size_t)ch->n * 2 * sizeof(int));
    if (keep == NULL || stack == NULL) {
        free(keep); free(stack);
        for (int i = 0; i < ch->n; i++) indices[(*n_out)++] = i;
        return indices;
    }
    int top = 0;
    keep[0] = keep[ch->n - 1] = 1;
    stack[top++] = 0; stack[top++] = ch->n - 1;
    const double tol2 = BC_POLYLINE_TOLERANCE * BC_POLYLINE_TOLERANCE;
    while (top >= 2) {
        int last = stack[--top], first = stack[--top], far = -1;
        double maxd = tol2;
        for (int i = first + 1; i < last; i++) {
            double d = pointSegmentDistance(ch->pts[i], ch->pts[first], ch->pts[last]);
            if (d > maxd) { maxd = d; far = i; }
        }
        if (far >= 0) {
            keep[far] = 1;
            stack[top++] = first; stack[top++] = far;
            stack[top++] = far; stack[top++] = last;
        }
    }
    for (int i = 0; i < ch->n; i++) if (keep[i]) indices[(*n_out)++] = i;
    free(keep); free(stack);
    return indices;
}

static bool isSharpCorner(const BCCorner *p, int n, int i) {
    if (i <= 0 || i >= n - 1) return false;
    double ax = p[i].x - p[i-1].x, ay = p[i].y - p[i-1].y;
    double bx = p[i+1].x - p[i].x, by = p[i+1].y - p[i].y;
    double al = sqrt(ax*ax + ay*ay), bl = sqrt(bx*bx + by*by);
    if (al == 0.0 || bl == 0.0) return true;
    double cosine = (ax*bx + ay*by) / (al*bl);
    if (cosine < -1.0) cosine = -1.0;
    if (cosine > 1.0) cosine = 1.0;
    return acos(cosine) * (180.0 / 3.14159265358979323846) > BC_CORNER_TURN_DEGREES;
}

static BCPointD chainPoint(const BCChain *ch, const int *ids, int n, int i, bool rev) {
    int k = ids[rev ? n - 1 - i : i];
    BCPointD p = { ch->pts[k].x, ch->pts[k].y };
    return p;
}

static void writeFittedChain(FILE *f, const BCChain *ch, bool rev, bool move) {
    int n = 0;
    int *ids = simplifyChain(ch, &n);
    if (ids == NULL || n == 0) { free(ids); return; }
    BCCorner *p = (BCCorner *)malloc((size_t)n * sizeof(BCCorner));
    if (p == NULL) { free(ids); return; }
    for (int i = 0; i < n; i++) {
        BCPointD q = chainPoint(ch, ids, n, i, rev);
        p[i].x = (int)q.x; p[i].y = (int)q.y;
    }
    if (move) fprintf(f, "M%d %d ", p[0].x, p[0].y);
    for (int i = 0; i + 1 < n; i++) {
        BCPointD p0 = {p[i].x, p[i].y}, p3 = {p[i+1].x, p[i+1].y};
        bool hard0 = isSharpCorner(p, n, i), hard1 = isSharpCorner(p, n, i+1);
        if (hard0 || hard1 || n < 3) {
            fprintf(f, "L%d %d ", p[i+1].x, p[i+1].y);
            continue;
        }
        BCPointD before = i > 0 ? (BCPointD){p[i-1].x,p[i-1].y} : p0;
        BCPointD after = i + 2 < n ? (BCPointD){p[i+2].x,p[i+2].y} : p3;
        double c1x = p0.x + (p3.x - before.x) / 6.0;
        double c1y = p0.y + (p3.y - before.y) / 6.0;
        double c2x = p3.x - (after.x - p0.x) / 6.0;
        double c2y = p3.y - (after.y - p0.y) / 6.0;
        /* Limit handles to avoid loops and overshoot on short spans. */
        double dx = p3.x-p0.x, dy = p3.y-p0.y, len = sqrt(dx*dx+dy*dy);
        double h1x = c1x-p0.x, h1y = c1y-p0.y, h2x = c2x-p3.x, h2y = c2y-p3.y;
        double h1 = sqrt(h1x*h1x+h1y*h1y), h2 = sqrt(h2x*h2x+h2y*h2y), limit = len * 0.45;
        if (h1 > limit && h1 > 0) { c1x=p0.x+h1x*limit/h1; c1y=p0.y+h1y*limit/h1; }
        if (h2 > limit && h2 > 0) { c2x=p3.x+h2x*limit/h2; c2y=p3.y+h2y*limit/h2; }
        fprintf(f, "C%.3f %.3f %.3f %.3f %d %d ", c1x,c1y,c2x,c2y,p[i+1].x,p[i+1].y);
    }
    free(p); 
    free(ids);
}

int bcWriteSVG(const BCNetwork *net, const iftImage *orig, const iftImage *label_img, const char *path) {
    if (net == NULL) return 1;
    FILE *f = fopen(path, "w");
    if (f == NULL) {
        fprintf(stderr, "bcWriteSVG: nao foi possivel abrir %s\n", path);
        return 1;
    }

    fprintf(f, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%d\" height=\"%d\" "
               "viewBox=\"0 0 %d %d\">\n", net->width, net->height,
               net->width, net->height);

    int mn, mx;
    iftMinMaxValues((iftImage *) label_img, &mn, &mx);
    if (mn < 0) mn = 0;

    for (int label = mn; label <= mx; label++) {
        int nl = 0;
        BCLoop *loops = bcGetLabelLoops(net, label, &nl);
        if (nl == 0) continue;

        iftColor col = computeMeanColor((iftImage *) orig, (iftImage *) label_img, label);

        fprintf(f, "<path fill-rule=\"evenodd\" fill=\"rgb(%d,%d,%d)\" "
                   "stroke=\"rgb(%d,%d,%d)\" stroke-width=\"0.2\" d=\"",
                col.val[0], col.val[1], col.val[2],
                col.val[0], col.val[1], col.val[2]);

        for (int li = 0; li < nl; li++) {
            bool first = true;
            for (int ri = 0; ri < loops[li].n; ri++) {
                const BCChain *ch = &net->chains[loops[li].refs[ri].chain];
                bool rev = loops[li].refs[ri].reversed;
                writeFittedChain(f, ch, rev, first);
                first = false;
            }
            fprintf(f, "Z ");
        }
        fprintf(f, "\"/>\n");
        bcFreeLoops(loops, nl);
    }

    fprintf(f, "</svg>\n");
    fclose(f);
    return 0;
}
