#ifndef GOMOKU_H
#define GOMOKU_H

#include <stdint.h>
#include <stddef.h>

enum { SIZE = 15, CELLS = 225, DIRS = 4, REACH = 4 };
enum { EMPTY = 0, BLACK = 1, WHITE = 2, DRAW = 3 };
enum { CODES = 6561, LINES = 3321, ROWS = LINES * 3 };
enum { WIDTH = 32, HIDDEN = 32 };

typedef struct {
    uint8_t cell[CELLS];
    uint8_t near[CELLS];
    uint16_t code[2][CELLS][DIRS];
    uint8_t five[2][CELLS];
    uint8_t four[2][CELLS];
    int nfive[2];
    int nfour[2];
    int turn;
    int ply;
    int winner;
    uint64_t hash;
    uint8_t moves[CELLS];
} Board;

typedef struct {
    float line[ROWS][WIDTH];
    float policy[WIDTH];
    float in[HIDDEN][WIDTH * 2];
    float in_bias[HIDDEN];
    float mid[HIDDEN][HIDDEN];
    float mid_bias[HIDDEN];
    float out[HIDDEN];
    float out_bias;
    float pad[6];
} Net;

typedef struct {
    float h[2][CELLS][WIDTH];
    float sum[2][WIDTH];
} Acc;

typedef struct {
    int sims;
    int ms;
    int vcf;
    int rules;
    int threads;
    float noise;
    float temperature;
    uint64_t seed;
} Limits;

typedef struct {
    int move;
    float value;
    int solved;
    int sims;
    int n;
    uint8_t cell[CELLS];
    float visit[CELLS];
    float q[CELLS];
} Result;

typedef struct Tree Tree;

void engine_init(void);
uint64_t rng_next(uint64_t *s);
double rng_unit(uint64_t *s);

void board_reset(Board *b);
void board_put(Board *b, int s);
void board_undo(Board *b);
int board_load(Board *b, const uint8_t *moves, int n);
int row_of(int center, int code);

int vcf_solve(Board *b, int depth, int *nodes, int *length);
int vcf_shortest(Board *b, int max_depth, int nodes, int *length);

void net_random(Net *n, uint64_t seed);
void acc_build(const Net *n, const Board *b, Acc *a);
float net_value(const Net *n, const Acc *a, int side);

Tree *tree_new(int nodes);
void tree_free(Tree *t);
void search(Tree *t, const Net *n, const Board *b, const Limits *l, Result *r);
void search_parallel(const Net *n, const Board *b, const Limits *l, Result *r);

double now_seconds(void);

typedef struct Trainer Trainer;
typedef struct {
    int generation;
    long games;
    long positions;
    double policy_loss;
    double value_loss;
    double seconds;
} TrainStats;

Trainer *trainer_new(const Net *start, int window, int threads, uint64_t seed);
void trainer_free(Trainer *t);
void trainer_selfplay(Trainer *t, int games, int sims, volatile int *stop, volatile long *progress);
void trainer_add_game(Trainer *t, const uint8_t *moves, int n, int winner, int sims);
void trainer_learn(Trainer *t, long samples, float rate, TrainStats *s, volatile int *stop);
const Net *trainer_net(Trainer *t);
int trainer_recent(Trainer *t, int back, uint8_t *moves, int *winner, int *opening);
double match(const Net *a, const Limits *la, const Net *b, const Limits *lb, int games, int threads, uint64_t seed, int *wins, int *draws);

typedef struct DB DB;
typedef struct Stmt Stmt;
DB *db_open(const char *path);
void db_close(DB *db);
int db_exec(DB *db, const char *sql);
Stmt *db_prepare(DB *db, const char *sql);
void bind_int(Stmt *s, int i, long v);
void bind_real(Stmt *s, int i, double v);
void bind_text(Stmt *s, int i, const char *v);
void bind_blob(Stmt *s, int i, const void *v, int n);
int db_step(Stmt *s);
void db_finish(Stmt *s);
long col_int(Stmt *s, int i);
double col_real(Stmt *s, int i);
const char *col_text(Stmt *s, int i);
const void *col_blob(Stmt *s, int i, int *n);
int col_count(Stmt *s);
const char *col_name(Stmt *s, int i);
int col_type(Stmt *s, int i);
long db_last_id(DB *db);
long db_int(DB *db, const char *sql);

int brain_schema(DB *db);
int player_schema(DB *db);
int db_attach(DB *db, const char *name, const char *path);
int db_import(DB *db, const char *name, const void *bytes, long n, int readonly);
void *db_export(DB *db, long *n);
void db_release(void *p);
void bind_net(Stmt *s, int i, const Net *n);
int col_net(Stmt *s, int i, Net *n);
int net_save(DB *db, int id, const Net *n, const TrainStats *s, double elo);
int net_load(DB *db, int id, Net *n);

void course_build(DB *db);
void course_rate(DB *db, int threads);
int course_check(DB *db);
int words_load(DB *db, const char *path);

void api_init(DB *db, int threads);
const char *api(const char *path, const char *query, int *changed);

int serve(const char *web, int port, int open_browser);

#endif
