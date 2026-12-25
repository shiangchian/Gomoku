#include "gomoku.h"
#include "threads.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const int DX[DIRS] = { 1, 0, 1, 1 };
static const int DY[DIRS] = { 0, 1, 1, -1 };
static const int POW3[8] = { 1, 3, 9, 27, 81, 243, 729, 2187 };

typedef struct { uint8_t cell, dir, slot, pad; } Link;

static Link links[CELLS][DIRS * REACH * 2];
static int nlinks[CELLS];
static uint8_t zone[CELLS][24];
static int nzone[CELLS];
static uint8_t makes_five[CODES];
static uint8_t makes_four[CODES];
static uint16_t line_id[CODES];
static uint16_t empty_code[CELLS][DIRS];
static uint64_t zobrist[2][CELLS];

double now_seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

uint64_t rng_next(uint64_t *s) {
    uint64_t z = (*s += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}
double rng_unit(uint64_t *s) { return (rng_next(s) >> 11) * 0x1.0p-53; }

static double rng_normal(uint64_t *s) {
    double u = rng_unit(s), v = rng_unit(s);
    return sqrt(-2 * log(u + 1e-300)) * cos(6.283185307179586 * v);
}
static double rng_gamma(uint64_t *s, double k) {
    if (k < 1) return rng_gamma(s, k + 1) * pow(rng_unit(s) + 1e-300, 1 / k);
    double d = k - 1.0 / 3, c = 1 / sqrt(9 * d);
    for (;;) {
        double x = rng_normal(s), v = 1 + c * x;
        if (v <= 0) continue;
        v = v * v * v;
        if (log(rng_unit(s) + 1e-300) < 0.5 * x * x + d - d * v + d * log(v)) return d * v;
    }
}

static int run_through_center(const int *a) {
    int n = 1;
    for (int i = 5; i < 9 && a[i] == 1; i++) n++;
    for (int i = 3; i >= 0 && a[i] == 1; i--) n++;
    return n;
}

void engine_init(void) {
    static int ready;
    if (ready) return;
    ready = 1;
    for (int code = 0; code < CODES; code++) {
        int a[9], c = code;
        for (int i = 0; i < 8; i++) { a[i < 4 ? i : i + 1] = c % 3; c /= 3; }
        a[4] = 1;
        makes_five[code] = run_through_center(a) >= 5;
        if (!makes_five[code])
            for (int i = 0; i < 9; i++) if (a[i] == 0) {
                a[i] = 1;
                if (run_through_center(a) >= 5) makes_four[code] = 1;
                a[i] = 0;
            }
    }
    int next = 0;
    for (int code = 0; code < CODES; code++) {
        int c = code, back = 0;
        for (int i = 0; i < 8; i++) { back = back * 3 + c % 3; c /= 3; }
        if (back >= code) line_id[code] = (uint16_t)next++;
        else line_id[code] = line_id[back];
    }
    uint64_t seed = 20261225;
    for (int s = 0; s < CELLS; s++) {
        int x = s % SIZE, y = s / SIZE;
        zobrist[0][s] = rng_next(&seed);
        zobrist[1][s] = rng_next(&seed);
        for (int d = 0; d < DIRS; d++)
            for (int k = -REACH; k <= REACH; k++) {
                if (!k) continue;
                int slot = k < 0 ? k + 4 : k + 3;
                int cx = x + DX[d] * k, cy = y + DY[d] * k;
                if (cx < 0 || cy < 0 || cx >= SIZE || cy >= SIZE) { empty_code[s][d] += 2 * POW3[slot]; continue; }
                int mirror = -k < 0 ? -k + 4 : -k + 3;
                links[s][nlinks[s]++] = (Link){ (uint8_t)(cy * SIZE + cx), (uint8_t)d, (uint8_t)mirror, 0 };
            }
        for (int dy = -2; dy <= 2; dy++)
            for (int dx = -2; dx <= 2; dx++) {
                int cx = x + dx, cy = y + dy;
                if ((dx || dy) && cx >= 0 && cy >= 0 && cx < SIZE && cy < SIZE) zone[s][nzone[s]++] = (uint8_t)(cy * SIZE + cx);
            }
    }
}

int row_of(int center, int code) { return center * LINES + line_id[code]; }

void board_reset(Board *b) {
    memset(b, 0, sizeof *b);
    b->turn = BLACK;
    for (int s = 0; s < CELLS; s++)
        for (int d = 0; d < DIRS; d++) b->code[0][s][d] = b->code[1][s][d] = empty_code[s][d];
}

static inline void shift_code(Board *b, int p, int c, int d, int delta) {
    int old = b->code[p][c][d], now = old + delta;
    b->code[p][c][d] = (uint16_t)now;
    int f5 = makes_five[now] - makes_five[old], f4 = makes_four[now] - makes_four[old];
    if (f5) {
        int was = b->five[p][c] != 0;
        b->five[p][c] = (uint8_t)(b->five[p][c] + f5);
        if (b->cell[c] == EMPTY) b->nfive[p] += (b->five[p][c] != 0) - was;
    }
    if (f4) {
        int was = b->four[p][c] != 0;
        b->four[p][c] = (uint8_t)(b->four[p][c] + f4);
        if (b->cell[c] == EMPTY) b->nfour[p] += (b->four[p][c] != 0) - was;
    }
}

static inline void place(Board *b, int s, int color) {
    for (int p = 0; p < 2; p++) {
        b->nfive[p] -= b->five[p][s] != 0;
        b->nfour[p] -= b->four[p][s] != 0;
    }
    b->cell[s] = (uint8_t)color;
    for (int i = 0; i < nlinks[s]; i++) {
        Link l = links[s][i];
        shift_code(b, 0, l.cell, l.dir, POW3[l.slot] * (color == BLACK ? 1 : 2));
        shift_code(b, 1, l.cell, l.dir, POW3[l.slot] * (color == WHITE ? 1 : 2));
    }
}
static inline void lift(Board *b, int s) {
    int color = b->cell[s];
    for (int i = 0; i < nlinks[s]; i++) {
        Link l = links[s][i];
        shift_code(b, 0, l.cell, l.dir, -POW3[l.slot] * (color == BLACK ? 1 : 2));
        shift_code(b, 1, l.cell, l.dir, -POW3[l.slot] * (color == WHITE ? 1 : 2));
    }
    b->cell[s] = EMPTY;
    for (int p = 0; p < 2; p++) {
        b->nfive[p] += b->five[p][s] != 0;
        b->nfour[p] += b->four[p][s] != 0;
    }
}

void board_put(Board *b, int s) {
    int c = b->turn;
    if (b->five[c - 1][s]) b->winner = c;
    place(b, s, c);
    for (int i = 0; i < nzone[s]; i++) b->near[zone[s][i]]++;
    b->hash ^= zobrist[c - 1][s];
    b->moves[b->ply++] = (uint8_t)s;
    b->turn = 3 - c;
    if (!b->winner && b->ply == CELLS) b->winner = DRAW;
}
void board_undo(Board *b) {
    int s = b->moves[--b->ply];
    b->turn = 3 - b->turn;
    lift(b, s);
    for (int i = 0; i < nzone[s]; i++) b->near[zone[s][i]]--;
    b->hash ^= zobrist[b->turn - 1][s];
    b->winner = EMPTY;
}
int board_load(Board *b, const uint8_t *moves, int n) {
    board_reset(b);
    for (int i = 0; i < n; i++) {
        if (b->winner || moves[i] >= CELLS || b->cell[moves[i]]) return 0;
        board_put(b, moves[i]);
    }
    return 1;
}

static inline int next_mark(const uint8_t *a, int c) {
    while (c + 8 <= CELLS) {
        uint64_t w;
        memcpy(&w, a + c, 8);
        if (w) return c + (__builtin_ctzll(w) >> 3);
        c += 8;
    }
    while (c < CELLS && !a[c]) c++;
    return c;
}
static int find_five(const Board *b, int p) {
    for (int c = next_mark(b->five[p], 0); c < CELLS; c = next_mark(b->five[p], c + 1)) if (b->cell[c] == EMPTY) return c;
    return -1;
}

typedef struct { uint64_t key[1024]; } Seen;

static int vcf_rec(Board *b, int p, int depth, int *nodes, int *length, Seen *seen) {
    int o = 1 - p;
    if (b->nfive[p]) { *length = 1; return find_five(b, p); }
    if (depth <= 0 || !b->nfour[p] || b->nfive[o] > 1 || --*nodes < 0) return -1;
    uint64_t key = b->hash * 0x9E3779B97F4A7C15ULL + (uint64_t)depth;
    if (seen->key[key >> 54] == key) return -1;
    int must = b->nfive[o] ? find_five(b, o) : -1;
    if (must >= 0 && !b->four[p][must]) return -1;
    int win = -1;
    for (int c = must >= 0 ? must : next_mark(b->four[p], 0); c < CELLS && win < 0; c = next_mark(b->four[p], c + 1)) {
        if (b->cell[c] != EMPTY) continue;
        place(b, c, p + 1);
        b->hash ^= zobrist[p][c];
        if (b->nfive[o] == 0) {
            if (b->nfive[p] >= 2) { win = c; *length = 2; }
            else if (b->nfive[p] == 1) {
                int r = find_five(b, p), sub = 0;
                place(b, r, o + 1);
                b->hash ^= zobrist[o][r];
                if (vcf_rec(b, p, depth - 1, nodes, &sub, seen) >= 0) { win = c; *length = sub + 1; }
                b->hash ^= zobrist[o][r];
                lift(b, r);
            }
        }
        b->hash ^= zobrist[p][c];
        lift(b, c);
        if (must >= 0) break;
    }
    if (win < 0 && *nodes >= 0) seen->key[key >> 54] = key;
    return win;
}

int vcf_solve(Board *b, int depth, int *nodes, int *length) {
    int p = b->turn - 1, len = 0;
    if (b->nfive[p]) { if (length) *length = 1; return find_five(b, p); }
    if (!b->nfour[p]) return -1;
    Seen seen;
    memset(&seen, 0, sizeof seen);
    int r = vcf_rec(b, p, depth, nodes, &len, &seen);
    if (length) *length = len;
    return r;
}
int vcf_shortest(Board *b, int max_depth, int nodes, int *length) {
    for (int d = 0; d <= max_depth; d++) {
        int n = nodes;
        int r = vcf_solve(b, d, &n, length);
        if (r >= 0) return r;
    }
    return -1;
}

void net_random(Net *n, uint64_t seed) {
    memset(n, 0, sizeof *n);
    for (int r = 0; r < ROWS; r++) for (int j = 0; j < WIDTH; j++) n->line[r][j] = (float)(rng_normal(&seed) * 0.08);
    for (int j = 0; j < WIDTH; j++) n->policy[j] = (float)(rng_normal(&seed) * 0.1);
    for (int i = 0; i < HIDDEN; i++) {
        for (int j = 0; j < WIDTH * 2; j++) n->in[i][j] = (float)(rng_normal(&seed) * 0.12);
        for (int j = 0; j < HIDDEN; j++) n->mid[i][j] = (float)(rng_normal(&seed) * 0.2);
        n->out[i] = (float)(rng_normal(&seed) * 0.1);
    }
}

static inline int relative(int cell, int p) { return cell == EMPTY ? 0 : cell == p + 1 ? 1 : 2; }

static inline void cell_hidden(const Net *n, const Board *b, int p, int c, float *h) {
    int center = relative(b->cell[c], p);
    const uint16_t *k = b->code[p][c];
    const float *e0 = n->line[row_of(center, k[0])], *e1 = n->line[row_of(center, k[1])];
    const float *e2 = n->line[row_of(center, k[2])], *e3 = n->line[row_of(center, k[3])];
    for (int j = 0; j < WIDTH; j++) h[j] = e0[j] + e1[j] + e2[j] + e3[j];
}

void acc_build(const Net *n, const Board *b, Acc *a) {
    memset(a->sum, 0, sizeof a->sum);
    for (int p = 0; p < 2; p++)
        for (int c = 0; c < CELLS; c++) {
            float *h = a->h[p][c];
            cell_hidden(n, b, p, c, h);
            for (int j = 0; j < WIDTH; j++) a->sum[p][j] += h[j] > 0 ? h[j] : 0;
        }
}

typedef struct {
    float sum[2][WIDTH];
    float h[2][DIRS * REACH * 2 + 1][WIDTH];
} Saved;

static void play(const Net *n, Board *b, Acc *a, Saved *v, int s) {
    uint16_t old[2][DIRS * REACH * 2];
    int k = nlinks[s];
    memcpy(v->sum, a->sum, sizeof v->sum);
    for (int p = 0; p < 2; p++) for (int i = 0; i < k; i++) old[p][i] = b->code[p][links[s][i].cell][links[s][i].dir];
    board_put(b, s);
    for (int p = 0; p < 2; p++) {
        float *sum = a->sum[p];
        for (int i = 0; i < k; i++) {
            int c = links[s][i].cell;
            int center = relative(b->cell[c], p);
            const float *from = n->line[row_of(center, old[p][i])];
            const float *to = n->line[row_of(center, b->code[p][c][links[s][i].dir])];
            float *h = a->h[p][c], *keep = v->h[p][i];
            for (int j = 0; j < WIDTH; j++) {
                float x = h[j], y = x + to[j] - from[j];
                keep[j] = x;
                h[j] = y;
                sum[j] += (y > 0 ? y : 0) - (x > 0 ? x : 0);
            }
        }
        float *h = a->h[p][s], *keep = v->h[p][k];
        memcpy(keep, h, sizeof v->h[p][k]);
        cell_hidden(n, b, p, s, h);
        for (int j = 0; j < WIDTH; j++) sum[j] += (h[j] > 0 ? h[j] : 0) - (keep[j] > 0 ? keep[j] : 0);
    }
}
static void unplay(Board *b, Acc *a, const Saved *v) {
    board_undo(b);
    int s = b->moves[b->ply], k = nlinks[s];
    memcpy(a->sum, v->sum, sizeof v->sum);
    for (int p = 0; p < 2; p++) {
        for (int i = 0; i < k; i++) memcpy(a->h[p][links[s][i].cell], v->h[p][i], sizeof v->h[p][i]);
        memcpy(a->h[p][s], v->h[p][k], sizeof v->h[p][k]);
    }
}

float net_value(const Net *n, const Acc *a, int side) {
    float x[WIDTH * 2], u[HIDDEN], w[HIDDEN], out = n->out_bias;
    for (int j = 0; j < WIDTH; j++) { x[j] = a->sum[side][j] * 0.125f; x[WIDTH + j] = a->sum[1 - side][j] * 0.125f; }
    for (int i = 0; i < HIDDEN; i++) {
        float t = 0;
        for (int j = 0; j < WIDTH * 2; j++) t += n->in[i][j] * x[j];
        t += n->in_bias[i];
        u[i] = t > 0 ? t : 0;
    }
    for (int i = 0; i < HIDDEN; i++) {
        float t = 0;
        for (int j = 0; j < HIDDEN; j++) t += n->mid[i][j] * u[j];
        t += n->mid_bias[i];
        w[i] = t > 0 ? t : 0;
    }
    for (int j = 0; j < HIDDEN; j++) out += n->out[j] * w[j];
    return tanhf(out);
}

typedef struct {
    float prior;
    float total;
    int visits;
    int first;
    int16_t count;
    uint8_t move;
    int8_t solved;
} Node;

struct Tree {
    Node *node;
    int cap, used;
    Acc acc;
    Board board;
    Saved saved[CELLS + 1];
};

Tree *tree_new(int nodes) {
    Tree *t = aligned_alloc(64, (sizeof(Tree) + 63) / 64 * 64);
    t->node = malloc(sizeof(Node) * nodes);
    t->cap = nodes;
    t->used = 0;
    return t;
}
void tree_free(Tree *t) { free(t->node); free(t); }

enum { KEEP = 40 };

static float expand(Tree *t, const Net *n, Node *leaf, const Limits *l) {
    Board *b = &t->board;
    int p = b->turn - 1, o = 1 - p, only = -1;
    if (b->winner) { leaf->solved = b->winner == DRAW ? 0 : 1; return b->winner == DRAW ? 0 : -1; }
    if (l->rules) {
        if (b->nfive[p]) { leaf->solved = -1; return 1; }
        if (b->nfive[o] > 1) { leaf->solved = 1; return -1; }
        if (b->nfive[o]) only = find_five(b, o);
        if (l->vcf && b->nfour[p]) {
            int nodes = l->vcf;
            if (vcf_solve(b, 24, &nodes, 0) >= 0) { leaf->solved = -1; return 1; }
        }
    }
    float v = net_value(n, &t->acc, p);
    int cells[CELLS], k = 0;
    float score[CELLS];
    if (only >= 0) { cells[0] = only; score[0] = 0; k = 1; }
    else if (b->ply == 0) { cells[0] = CELLS / 2; score[0] = 0; k = 1; }
    else for (int c = 0; c < CELLS; c++) {
        if (!b->near[c] || b->cell[c] != EMPTY) continue;
        const float *h = t->acc.h[p][c];
        float s = 0;
        for (int j = 0; j < WIDTH; j++) s += n->policy[j] * (h[j] > 0 ? h[j] : 0);
        score[k] = s;
        cells[k++] = c;
    }
    if (!k) for (int c = 0; c < CELLS; c++) if (b->cell[c] == EMPTY) { cells[k] = c; score[k++] = 0; }
    if (k > KEEP) {
        for (int i = 0; i < KEEP; i++) {
            int m = i;
            for (int j = i + 1; j < k; j++) if (score[j] > score[m]) m = j;
            float s = score[i]; score[i] = score[m]; score[m] = s;
            int c = cells[i]; cells[i] = cells[m]; cells[m] = c;
        }
        k = KEEP;
    }
    if (t->used + k > t->cap) return v;
    float top = score[0], total = 0;
    for (int i = 1; i < k; i++) if (score[i] > top) top = score[i];
    for (int i = 0; i < k; i++) total += score[i] = expf(score[i] - top);
    leaf->first = t->used;
    leaf->count = (int16_t)k;
    for (int i = 0; i < k; i++) t->node[t->used++] = (Node){ score[i] / total, 0, 0, 0, 0, (uint8_t)cells[i], 0 };
    return v;
}

static int choose(const Tree *t, const Node *parent) {
    float scale = 1.6f * sqrtf((float)parent->visits), best = -1e9f;
    float base = parent->visits ? -parent->total / parent->visits - 0.15f : 0;
    int pick = -1;
    for (int i = 0; i < parent->count; i++) {
        const Node *c = &t->node[parent->first + i];
        if (c->solved < 0) continue;
        float q = c->visits ? c->total / c->visits : base;
        float s = q + scale * c->prior / (1 + c->visits);
        if (s > best) { best = s; pick = i; }
    }
    return pick;
}

static void settle(Tree *t, Node *n) {
    int lost = 0;
    for (int i = 0; i < n->count; i++) {
        int s = t->node[n->first + i].solved;
        if (s > 0) { n->solved = -1; return; }
        lost += s < 0;
    }
    if (n->count && lost == n->count) n->solved = 1;
}

void search(Tree *t, const Net *n, const Board *b, const Limits *l, Result *r) {
    uint64_t seed = l->seed ? l->seed : 1;
    double end = l->ms ? now_seconds() + l->ms * 1e-3 : 0;
    memset(r, 0, sizeof *r);
    t->board = *b;
    t->used = 1;
    Node *root = &t->node[0];
    *root = (Node){ 1, 0, 0, 0, 0, 0, 0 };
    acc_build(n, b, &t->acc);
    r->move = -1;
    if (b->winner) return;
    int p = b->turn - 1;
    if (l->rules) {
        int nodes = l->vcf ? 20000 : 0, len, m = -1;
        if (b->nfive[p]) m = find_five(b, p);
        else if (l->vcf) m = vcf_solve(&t->board, 40, &nodes, &len);
        if (m >= 0) {
            r->move = m; r->value = 1; r->solved = 1; r->n = 1; r->cell[0] = (uint8_t)m; r->visit[0] = 1; r->q[0] = 1; r->sims = 1;
            return;
        }
    }
    Limits first = *l;
    if (l->rules && b->nfive[1 - p] > 1) first.rules = 0;
    float v = expand(t, n, root, &first);
    root->solved = 0;
    root->total = -v;
    root->visits = 1;
    if (l->noise > 0 && root->count > 1) {
        double g[CELLS], sum = 0;
        for (int i = 0; i < root->count; i++) sum += g[i] = rng_gamma(&seed, 0.15);
        for (int i = 0; i < root->count; i++) {
            Node *c = &t->node[root->first + i];
            c->prior = (float)(c->prior * (1 - l->noise) + l->noise * g[i] / sum);
        }
    }
    int limit = l->sims ? l->sims : 1 << 30, done = 1;
    int path[CELLS + 2];
    for (; done < limit && !root->solved; done++) {
        if (end && (done & 63) == 0 && now_seconds() > end) break;
        if (t->used + KEEP >= t->cap) break;
        int depth = 0;
        Node *at = root;
        path[0] = 0;
        while (at->count && !at->solved) {
            int i = choose(t, at);
            if (i < 0) break;
            int id = at->first + i;
            at = &t->node[id];
            play(n, &t->board, &t->acc, &t->saved[depth], at->move);
            path[++depth] = id;
        }
        float value;
        if (at->solved) value = at->solved > 0 ? -1.0f : 1.0f;
        else value = expand(t, n, at, l);
        for (int d = depth; d >= 0; d--) {
            Node *x = &t->node[path[d]];
            if (!x->solved && x->count) settle(t, x);
            if (x->solved) value = x->solved > 0 ? -1.0f : 1.0f;
            x->total -= value;
            x->visits++;
            value = -value;
            if (d) unplay(&t->board, &t->acc, &t->saved[d - 1]);
        }
    }
    int best = -1;
    double sum = 0, weight[CELLS];
    for (int i = 0; i < root->count; i++) {
        const Node *c = &t->node[root->first + i];
        double w = c->visits;
        if (c->solved > 0) w = 1e9;
        else if (c->solved < 0) w *= 1e-6;
        r->cell[i] = c->move;
        r->q[i] = c->solved ? c->solved : c->visits ? c->total / c->visits : -1;
        weight[i] = w;
        sum += w;
        if (best < 0 || w > weight[best] || (w == weight[best] && c->prior > t->node[root->first + best].prior)) best = i;
    }
    r->n = root->count;
    r->sims = done;
    if (best < 0) return;
    for (int i = 0; i < r->n; i++) r->visit[i] = sum > 0 ? (float)(weight[i] / sum) : 1.0f / r->n;
    r->solved = root->solved ? -root->solved : 0;
    r->value = root->solved ? (float)-root->solved : t->node[root->first + best].visits ? t->node[root->first + best].total / t->node[root->first + best].visits : v;
    if (l->temperature > 0 && !root->solved) {
        double z = 0, pick, w[CELLS];
        for (int i = 0; i < r->n; i++) z += w[i] = pow(r->visit[i], 1 / l->temperature);
        pick = rng_unit(&seed) * z;
        for (int i = 0; i < r->n; i++) { pick -= w[i]; if (pick <= 0 && w[i] > 0) { best = i; break; } }
    }
    r->move = r->cell[best];
}

typedef struct { const Net *n; const Board *b; Limits l; Result r; } Job;

#ifdef __wasm__
enum { MAX_NODES = 5 << 19 };
#else
enum { MAX_NODES = 1 << 23 };
#endif

static void *run_job(void *arg) {
    Job *j = arg;
    int nodes = j->l.sims ? j->l.sims * KEEP + 1000 : MAX_NODES;
    if (nodes > MAX_NODES) nodes = MAX_NODES;
    Tree *t = tree_new(nodes);
    search(t, j->n, j->b, &j->l, &j->r);
    tree_free(t);
    return 0;
}

void search_parallel(const Net *n, const Board *b, const Limits *l, Result *r) {
    int k = l->threads < 1 ? 1 : l->threads > 16 ? 16 : l->threads;
    Job job[16];
    pthread_t th[16];
    for (int i = 0; i < k; i++) {
        job[i] = (Job){ n, b, *l, { 0 } };
        job[i].l.seed = l->seed * 31 + i + 1;
        if (k > 1 && !l->noise) job[i].l.noise = i ? 0.08f : 0;
        if (k > 1 && l->sims) job[i].l.sims = (l->sims + k - 1) / k;
        if (k > 1) job[i].l.temperature = 0;
        if (i) pthread_create(&th[i], 0, run_job, &job[i]);
    }
    run_job(&job[0]);
    for (int i = 1; i < k; i++) pthread_join(th[i], 0);
    *r = job[0].r;
    if (k == 1) return;
    double visits[CELLS] = { 0 }, value[CELLS] = { 0 };
    int sims = 0;
    for (int i = 0; i < k; i++) {
        if (job[i].r.solved) { int s = sims; *r = job[i].r; r->sims += s; return; }
        sims += job[i].r.sims;
        for (int m = 0; m < job[i].r.n; m++) {
            double w = job[i].r.visit[m] * job[i].r.sims;
            visits[job[i].r.cell[m]] += w;
            value[job[i].r.cell[m]] += w * job[i].r.q[m];
        }
    }
    int best = -1;
    r->n = 0;
    for (int c = 0; c < CELLS; c++) if (visits[c] > 0) {
        r->cell[r->n] = (uint8_t)c;
        r->visit[r->n] = (float)(visits[c] / sims);
        r->q[r->n++] = (float)(value[c] / visits[c]);
        if (best < 0 || visits[c] > visits[best]) best = c;
    }
    r->move = best;
    r->value = best >= 0 ? (float)(value[best] / visits[best]) : 0;
    r->sims = sims;
}
