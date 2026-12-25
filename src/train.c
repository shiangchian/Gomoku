#include "gomoku.h"
#include "threads.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { TOP = 20, MAX_THREADS = 16 };

typedef struct { uint8_t n; uint8_t cell[TOP]; uint16_t weight[TOP]; int8_t sure; float value; } Ply;
typedef struct { int n, opening, winner; uint8_t *moves; Ply *ply; } Game;

struct Trainer {
    Net net, m, v;
    Game *game;
    int window, count;
    long total;
    int threads;
    uint64_t seed;
    pthread_mutex_t lock;
    int todo;
    int sims;
    volatile int *stop;
    volatile long *progress;
    long samples;
    double policy_loss, value_loss;
    float rate;
    long step;
};

Trainer *trainer_new(const Net *start, int window, int threads, uint64_t seed) {
    Trainer *t = calloc(1, sizeof *t);
    t->net = *start;
    t->window = window;
    t->game = calloc(window, sizeof(Game));
    t->threads = threads < 1 ? 1 : threads > MAX_THREADS ? MAX_THREADS : threads;
    t->seed = seed;
    pthread_mutex_init(&t->lock, 0);
    return t;
}
void trainer_free(Trainer *t) {
    for (int i = 0; i < t->window; i++) { free(t->game[i].moves); free(t->game[i].ply); }
    free(t->game);
    free(t);
}
const Net *trainer_net(Trainer *t) { return &t->net; }

int trainer_recent(Trainer *t, int back, uint8_t *moves, int *winner, int *opening) {
    if (back >= t->count) return 0;
    Game *g = &t->game[(t->total - 1 - back) % t->window];
    memcpy(moves, g->moves, g->n);
    *winner = g->winner;
    *opening = g->opening;
    return g->n;
}

static void store(Trainer *t, Game g) {
    pthread_mutex_lock(&t->lock);
    Game *slot = &t->game[t->total % t->window];
    free(slot->moves);
    free(slot->ply);
    *slot = g;
    t->total++;
    if (t->count < t->window) t->count++;
    pthread_mutex_unlock(&t->lock);
}

static void record(Ply *y, const Result *r) {
    memset(y, 0, sizeof *y);
    y->value = r->value;
    y->sure = (int8_t)r->solved;
    char used[CELLS] = { 0 };
    for (int k = 0; k < TOP && k < r->n; k++) {
        int b = -1;
        for (int i = 0; i < r->n; i++) if (!used[i] && (b < 0 || r->visit[i] > r->visit[b])) b = i;
        if (r->visit[b] < 0.004f && k) break;
        used[b] = 1;
        y->cell[y->n] = r->cell[b];
        y->weight[y->n++] = (uint16_t)(r->visit[b] * 65535);
    }
}

static void random_opening(Board *b, uint64_t *seed) {
    static const int plies[8] = { 0, 1, 2, 3, 3, 4, 5, 6 };
    do {
        board_reset(b);
        int k = plies[rng_next(seed) & 7];
        for (int i = 0; i < k; i++) {
            int x, y;
            do {
                x = 7 + (int)((rng_unit(seed) + rng_unit(seed) - 1) * 5.5);
                y = 7 + (int)((rng_unit(seed) + rng_unit(seed) - 1) * 5.5);
            } while (b->cell[y * SIZE + x]);
            board_put(b, y * SIZE + x);
        }
    } while (b->nfour[0] > 2 || b->nfour[1] > 2);
}

static void *selfplay_worker(void *arg) {
    Trainer *t = arg;
    pthread_mutex_lock(&t->lock);
    uint64_t seed = rng_next(&t->seed);
    pthread_mutex_unlock(&t->lock);
    Tree *tree = tree_new(t->sims * CELLS / 4 + 4000);
    Board b;
    Result r;
    Ply *ply = malloc(sizeof(Ply) * CELLS);
    for (;;) {
        pthread_mutex_lock(&t->lock);
        int go = t->todo > 0 && !(t->stop && *t->stop);
        t->todo--;
        pthread_mutex_unlock(&t->lock);
        if (!go) break;
        random_opening(&b, &seed);
        Game g = { 0, b.ply, 0, 0, 0 };
        int n = 0, sure = 0, warm = b.ply + 6 + (int)(rng_next(&seed) % 6);
        while (!b.winner && !sure) {
            Limits l = { t->sims, 0, 60, 1, 1, 0.25f, b.ply < warm ? 1.0f : 0.15f, rng_next(&seed) };
            search(tree, &t->net, &b, &l, &r);
            record(&ply[n++], &r);
            if (r.solved) sure = r.solved > 0 ? b.turn : 3 - b.turn;
            board_put(&b, r.move);
        }
        g.winner = sure ? sure : b.winner;
        g.n = b.ply;
        g.moves = malloc(b.ply);
        memcpy(g.moves, b.moves, b.ply);
        g.ply = malloc(sizeof(Ply) * n);
        memcpy(g.ply, ply, sizeof(Ply) * n);
        store(t, g);
        if (t->progress) __sync_fetch_and_add(t->progress, 1);
    }
    free(ply);
    tree_free(tree);
    return 0;
}

static void run_all(Trainer *t, void *(*f)(void *)) {
    pthread_t th[MAX_THREADS];
    for (int i = 1; i < t->threads; i++) pthread_create(&th[i], 0, f, t);
    f(t);
    for (int i = 1; i < t->threads; i++) pthread_join(th[i], 0);
}

void trainer_selfplay(Trainer *t, int games, int sims, volatile int *stop, volatile long *progress) {
    t->todo = games;
    t->sims = sims;
    t->stop = stop;
    t->progress = progress;
    run_all(t, selfplay_worker);
}

void trainer_add_game(Trainer *t, const uint8_t *moves, int n, int winner, int sims) {
    Board b;
    Result r;
    Tree *tree = tree_new(sims * CELLS / 4 + 4000);
    Ply *ply = malloc(sizeof(Ply) * (n + 1));
    int k = 0;
    board_reset(&b);
    for (int i = 0; i < n && !b.winner; i++) {
        Limits l = { sims, 0, 200, 1, 1, 0, 0, rng_next(&t->seed) };
        search(tree, &t->net, &b, &l, &r);
        record(&ply[k++], &r);
        board_put(&b, moves[i]);
    }
    Game g = { k, 0, winner, malloc(n + 1), ply };
    memcpy(g.moves, moves, n);
    store(t, g);
    tree_free(tree);
}

typedef struct {
    Net grad;
    uint8_t touched[ROWS];
    int list[ROWS];
    int ntouched;
} Scratch;

static void adam(float *w, float *m, float *v, float *g, int n, float rate) {
    for (int i = 0; i < n; i++) {
        m[i] = 0.9f * m[i] + 0.1f * g[i];
        v[i] = 0.999f * v[i] + 0.001f * g[i] * g[i];
        w[i] -= rate * m[i] / (sqrtf(v[i]) + 1e-6f);
        g[i] = 0;
    }
}

static void learn_one(const Net *n, const Board *b, const Ply *y, float goal, Scratch *s, double *lp, double *lv) {
    static __thread Acc a;
    static __thread float back[CELLS][WIDTH];
    acc_build(n, b, &a);
    int p = b->turn - 1;
    float x[WIDTH * 2], u[HIDDEN], w[HIDDEN], raw = n->out_bias;
    for (int j = 0; j < WIDTH; j++) { x[j] = a.sum[p][j] * 0.125f; x[WIDTH + j] = a.sum[1 - p][j] * 0.125f; }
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
    for (int j = 0; j < HIDDEN; j++) raw += n->out[j] * w[j];
    float v = tanhf(raw);
    *lv += (v - goal) * (v - goal);

    float gw[HIDDEN], gu[HIDDEN] = { 0 }, gx[WIDTH * 2] = { 0 };
    float d = 0.5f * ((v + 1) * 0.5f - (goal + 1) * 0.5f) * 2;
    s->grad.out_bias += d;
    for (int j = 0; j < HIDDEN; j++) { s->grad.out[j] += d * w[j]; gw[j] = w[j] > 0 ? d * n->out[j] : 0; }
    for (int i = 0; i < HIDDEN; i++) if (gw[i] != 0) {
        for (int j = 0; j < HIDDEN; j++) { s->grad.mid[i][j] += gw[i] * u[j]; gu[j] += gw[i] * n->mid[i][j]; }
        s->grad.mid_bias[i] += gw[i];
    }
    for (int i = 0; i < HIDDEN; i++) if (u[i] > 0) {
        for (int j = 0; j < WIDTH * 2; j++) { s->grad.in[i][j] += gu[i] * x[j]; gx[j] += gu[i] * n->in[i][j]; }
        s->grad.in_bias[i] += gu[i];
    }

    int cells[CELLS], k = 0;
    float score[CELLS], target[CELLS] = { 0 }, top = -1e9f, total = 0, mass = 0;
    for (int i = 0; i < y->n; i++) { target[y->cell[i]] = y->weight[i]; mass += y->weight[i]; }
    for (int c = 0; c < CELLS; c++) {
        if (b->cell[c] != EMPTY || (!b->near[c] && target[c] == 0)) continue;
        float t = 0;
        for (int j = 0; j < WIDTH; j++) t += n->policy[j] * (a.h[p][c][j] > 0 ? a.h[p][c][j] : 0);
        score[k] = t;
        if (t > top) top = t;
        cells[k++] = c;
    }
    for (int i = 0; i < k; i++) total += score[i] = expf(score[i] - top);
    float pull[CELLS] = { 0 };
    for (int i = 0; i < k; i++) {
        float q = score[i] / total, g = target[cells[i]] / (mass + 1e-9f);
        pull[cells[i]] = q - g;
        if (g > 0) *lp -= g * logf(q + 1e-9f);
    }
    for (int side = 0; side < 2; side++) {
        const float *gs = side == p ? gx : gx + WIDTH;
        for (int c = 0; c < CELLS; c++) {
            const float *h = a.h[side][c];
            float *g = back[c], f = side == p ? pull[c] : 0;
            for (int j = 0; j < WIDTH; j++) {
                float on = h[j] > 0 ? 1.0f : 0.0f;
                g[j] = on * (gs[j] * 0.125f + f * n->policy[j]);
            }
            if (f != 0) for (int j = 0; j < WIDTH; j++) s->grad.policy[j] += f * (h[j] > 0 ? h[j] : 0);
            int center = b->cell[c] == EMPTY ? 0 : b->cell[c] == side + 1 ? 1 : 2;
            for (int dir = 0; dir < DIRS; dir++) {
                int row = row_of(center, b->code[side][c][dir]);
                if (!s->touched[row]) { s->touched[row] = 1; s->list[s->ntouched++] = row; }
                float *e = s->grad.line[row];
                for (int j = 0; j < WIDTH; j++) e[j] += g[j];
            }
        }
    }
}

static void *learn_worker(void *arg) {
    Trainer *t = arg;
    enum { BATCH = 64 };
    Scratch *s = aligned_alloc(64, (sizeof(Scratch) + 63) / 64 * 64);
    memset(s, 0, sizeof *s);
    pthread_mutex_lock(&t->lock);
    uint64_t seed = rng_next(&t->seed);
    pthread_mutex_unlock(&t->lock);
    double lp = 0, lv = 0;
    Board b;
    for (;;) {
        pthread_mutex_lock(&t->lock);
        int go = t->samples > 0 && !(t->stop && *t->stop);
        t->samples -= BATCH;
        pthread_mutex_unlock(&t->lock);
        if (!go) break;
        for (int i = 0; i < BATCH; i++) {
            const Game *g = &t->game[rng_next(&seed) % t->count];
            int k = g->n - g->opening;
            if (k <= 0) continue;
            int at = (int)(rng_next(&seed) % k);
            const Ply *y = &g->ply[at];
            board_load(&b, g->moves, g->opening + at);
            float z = g->winner == DRAW ? 0 : g->winner == b.turn ? 1.0f : -1.0f;
            float goal = y->sure ? (float)y->sure : 0.6f * z + 0.4f * y->value;
            learn_one(&t->net, &b, y, goal, s, &lp, &lv);
        }
        float scale = 1.0f / BATCH;
        for (int i = 0; i < s->ntouched; i++) {
            int r = s->list[i];
            for (int j = 0; j < WIDTH; j++) s->grad.line[r][j] *= scale;
            adam(t->net.line[r], t->m.line[r], t->v.line[r], s->grad.line[r], WIDTH, t->rate);
            s->touched[r] = 0;
        }
        s->ntouched = 0;
        float *w = t->net.policy, *m = t->m.policy, *v = t->v.policy, *g = s->grad.policy;
        int n = (int)((float *)(&t->net + 1) - w) - 6;
        for (int i = 0; i < n; i++) g[i] *= scale;
        adam(w, m, v, g, n, t->rate);
    }
    pthread_mutex_lock(&t->lock);
    t->policy_loss += lp;
    t->value_loss += lv;
    pthread_mutex_unlock(&t->lock);
    free(s);
    return 0;
}

void trainer_learn(Trainer *t, long samples, float rate, TrainStats *s, volatile int *stop) {
    t->samples = samples;
    t->rate = rate;
    t->stop = stop;
    t->policy_loss = t->value_loss = 0;
    if (t->count) run_all(t, learn_worker);
    s->positions += samples;
    s->policy_loss = t->policy_loss / samples;
    s->value_loss = t->value_loss / samples;
    s->games = t->total;
}

typedef struct {
    const Net *net[2];
    const Limits *lim[2];
    int todo, games;
    uint64_t seed;
    pthread_mutex_t lock;
    double score;
    int wins, draws;
} Match;

static void *match_worker(void *arg) {
    Match *m = arg;
    int cap = 4000;
    for (int i = 0; i < 2; i++) if (m->lim[i]->sims * 41 + 4000 > cap) cap = m->lim[i]->sims * 41 + 4000;
    Tree *tree = tree_new(cap);
    Result r;
    for (;;) {
        pthread_mutex_lock(&m->lock);
        int id = m->todo++;
        pthread_mutex_unlock(&m->lock);
        if (id >= m->games) break;
        uint64_t seed = m->seed + (uint64_t)(id / 2) * 7919;
        Board b;
        random_opening(&b, &seed);
        int first = id & 1;
        seed += id * 104729;
        while (!b.winner) {
            int who = (b.turn == BLACK ? 0 : 1) ^ first;
            Limits l = *m->lim[who];
            l.seed = rng_next(&seed);
            search(tree, m->net[who], &b, &l, &r);
            board_put(&b, r.move);
        }
        pthread_mutex_lock(&m->lock);
        if (b.winner == DRAW) { m->score += 0.5; m->draws++; }
        else if (((b.winner == BLACK ? 0 : 1) ^ first) == 0) { m->score += 1; m->wins++; }
        pthread_mutex_unlock(&m->lock);
    }
    tree_free(tree);
    return 0;
}

double match(const Net *a, const Limits *la, const Net *b, const Limits *lb, int games, int threads, uint64_t seed, int *wins, int *draws) {
    Match m = { { a, b }, { la, lb }, 0, games, seed, PTHREAD_MUTEX_INITIALIZER, 0, 0, 0 };
    pthread_t th[MAX_THREADS];
    if (threads > MAX_THREADS) threads = MAX_THREADS;
    for (int i = 1; i < threads; i++) pthread_create(&th[i], 0, match_worker, &m);
    match_worker(&m);
    for (int i = 1; i < threads; i++) pthread_join(th[i], 0);
    if (wins) *wins = m.wins;
    if (draws) *draws = m.draws;
    return m.score / games;
}
