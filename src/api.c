#include "gomoku.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { RIVAL = 11, LAST_LEVEL = 10, NEED_PUZZLES = 3, RIVAL_SEED = 2, RIVAL_GAMES = 40 };

static DB *db;
static int threads;
static char *out;
static size_t used, space;
static const char *args;
static int dirty;
static Net *nets[128];
static uint64_t entropy;

static void put(const char *f, ...) {
    va_list a;
    for (;;) {
        va_start(a, f);
        int n = vsnprintf(out + used, space - used, f, a);
        va_end(a);
        if (used + n + 1 <= space) { used += n; return; }
        space = (space + n) * 2 + 4096;
        out = realloc(out, space);
    }
}
static void put_text(const char *s) {
    put("\"");
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') put("\\%c", *s);
        else if (*s == '\n') put("\\n");
        else if ((unsigned char)*s < 32) put(" ");
        else put("%c", *s);
    }
    put("\"");
}
static void fail(const char *why) {
    used = 0;
    put("{\"error\":");
    put_text(why);
    put("}");
}

static const char *arg(const char *name) {
    size_t n = strlen(name);
    for (const char *p = args; p && *p; ) {
        if (!strncmp(p, name, n) && p[n] == '=') return p + n + 1;
        p = strchr(p, '&');
        if (p) p++;
    }
    return 0;
}
static long num(const char *name, long otherwise) {
    const char *p = arg(name);
    return p ? strtol(p, 0, 10) : otherwise;
}

static int parse_cells(const char *s, uint8_t *cells) {
    int n = 0;
    while (s && *s && *s != '&' && n < CELLS) {
        char *end;
        long v = strtol(s, &end, 10);
        if (end == s || v < 0 || v >= CELLS) break;
        cells[n++] = (uint8_t)v;
        s = *end == ',' ? end + 1 : 0;
    }
    return n;
}

static void run(const char *sql, int n, ...) {
    Stmt *s = db_prepare(db, sql);
    va_list a;
    va_start(a, n);
    for (int i = 0; i < n; i++) bind_int(s, i + 1, va_arg(a, long));
    va_end(a);
    db_step(s);
    db_finish(s);
    dirty = 1;
}
static long ask(const char *sql, int n, ...) {
    Stmt *s = db_prepare(db, sql);
    va_list a;
    va_start(a, n);
    for (int i = 0; i < n; i++) bind_int(s, i + 1, va_arg(a, long));
    va_end(a);
    long v = db_step(s) ? col_int(s, 0) : 0;
    db_finish(s);
    return v;
}

static const Net *net_of(int generation) {
    if (generation < 0 || generation >= 128) return 0;
    if (!nets[generation]) {
        Net *n = aligned_alloc(64, (sizeof(Net) + 63) / 64 * 64);
        if (!net_load(db, generation, n)) { free(n); return 0; }
        nets[generation] = n;
    }
    return nets[generation];
}
static const Net *best_net(void) { return net_of((int)ask("SELECT generation FROM levels WHERE id = 10", 0)); }

static int rival_load(Net *n) {
    Stmt *s = db_prepare(db, "SELECT weights, generation FROM rival ORDER BY generation DESC LIMIT 1");
    int g = 0;
    if (db_step(s) && col_net(s, 0, n)) g = (int)col_int(s, 1);
    db_finish(s);
    if (!g) *n = *net_of(RIVAL_SEED);
    return g;
}

void api_init(DB *d, int t) {
    db = d;
    threads = t;
    entropy = (uint64_t)(now_seconds() * 1e6);
    player_schema(db);
    for (long i = 1; i <= LAST_LEVEL; i++) run("INSERT OR IGNORE INTO progress(level) VALUES(?)", 1, i);
    dirty = 0;
}

typedef struct { long id; int level, human, winner, hints, undos, free; char reason[24]; Board b; } Game;

static int load_game(long id, Game *g) {
    Stmt *s = db_prepare(db, "SELECT level, human, winner, hints, undos, coalesce(reason, ''), free FROM games WHERE id = ?");
    bind_int(s, 1, id);
    int ok = db_step(s);
    if (ok) {
        g->id = id;
        g->level = (int)col_int(s, 0);
        g->human = (int)col_int(s, 1);
        g->winner = (int)col_int(s, 2);
        g->hints = (int)col_int(s, 3);
        g->undos = (int)col_int(s, 4);
        snprintf(g->reason, sizeof g->reason, "%s", col_text(s, 5));
        g->free = (int)col_int(s, 6);
    }
    db_finish(s);
    if (!ok) return 0;
    board_reset(&g->b);
    s = db_prepare(db, "SELECT cell FROM moves WHERE game = ? ORDER BY ply");
    bind_int(s, 1, id);
    while (db_step(s)) board_put(&g->b, (int)col_int(s, 0));
    db_finish(s);
    return 1;
}

static void put_line(const Board *b) {
    put("[");
    if (b->winner == BLACK || b->winner == WHITE) {
        static const int dx[] = { 1, 0, 1, 1 }, dy[] = { 0, 1, 1, -1 };
        int s = b->moves[b->ply - 1], x = s % SIZE, y = s / SIZE;
        for (int d = 0; d < 4; d++) {
            int i = 0, j = 0;
            while (x + dx[d] * (i - 1) >= 0 && x + dx[d] * (i - 1) < SIZE && y + dy[d] * (i - 1) >= 0 && y + dy[d] * (i - 1) < SIZE && b->cell[(y + dy[d] * (i - 1)) * SIZE + x + dx[d] * (i - 1)] == b->winner) i--;
            while (x + dx[d] * (j + 1) >= 0 && x + dx[d] * (j + 1) < SIZE && y + dy[d] * (j + 1) >= 0 && y + dy[d] * (j + 1) < SIZE && b->cell[(y + dy[d] * (j + 1)) * SIZE + x + dx[d] * (j + 1)] == b->winner) j++;
            if (j - i < 4) continue;
            for (int k = i; k <= j; k++) put("%s%d", k == i ? "" : ",", (y + dy[d] * k) * SIZE + x + dx[d] * k);
            break;
        }
    }
    put("]");
}

static void put_game(const Game *g) {
    put("{\"id\":%ld,\"level\":%d,\"human\":%d,\"winner\":%d,\"reason\":\"%s\",\"turn\":%d,\"hints\":%d,\"undos\":%d,\"free\":%d,\"line\":", g->id, g->level, g->human, g->winner, g->reason, g->b.turn, g->hints, g->undos, g->free);
    put_line(&g->b);
    put(",\"moves\":[");
    for (int i = 0; i < g->b.ply; i++) put("%s%d", i ? "," : "", g->b.moves[i]);
    put("]}");
}

static void finish_game(Game *g, int winner, const char *reason) {
    g->winner = winner;
    snprintf(g->reason, sizeof g->reason, "%s", reason);
    Stmt *s = db_prepare(db, "UPDATE games SET winner = ?, reason = ?, ended_at = CURRENT_TIMESTAMP WHERE id = ?");
    bind_int(s, 1, winner);
    bind_text(s, 2, reason);
    bind_int(s, 3, g->id);
    db_step(s);
    db_finish(s);
    dirty = 1;
    if (g->level > LAST_LEVEL || g->free) return;
    if (winner == DRAW) run("UPDATE progress SET draws = draws + 1 WHERE level = ?", 1, (long)g->level);
    else if (winner != g->human) run("UPDATE progress SET losses = losses + 1 WHERE level = ?", 1, (long)g->level);
    else {
        run("UPDATE progress SET wins = wins + 1 WHERE level = ?", 1, (long)g->level);
        if (!g->hints && !g->undos) run("UPDATE progress SET passed_at = coalesce(passed_at, CURRENT_TIMESTAMP) WHERE level = ?", 1, (long)g->level);
    }
}

static void add_move(Game *g, int cell, int best, double value, int sims, int ms, int thought) {
    Stmt *s = db_prepare(db, "INSERT INTO moves(game, ply, cell, best, value, sims, ms) VALUES(?,?,?,?,?,?,?)");
    bind_int(s, 1, g->id);
    bind_int(s, 2, g->b.ply);
    bind_int(s, 3, cell);
    if (thought) { bind_int(s, 4, best); bind_real(s, 5, value); bind_int(s, 6, sims); bind_int(s, 7, ms); }
    db_step(s);
    db_finish(s);
    dirty = 1;
    board_put(&g->b, cell);
    if (g->b.winner) finish_game(g, g->b.winner, g->b.winner == DRAW ? "full board" : "five");
}

static int unlocked(int level) {
    return level == 1 || level == RIVAL || ask("SELECT passed_at IS NOT NULL FROM progress WHERE level = ?", 1, (long)level - 1);
}

static void state(void) {
    put("{\"need\":%d,\"levels\":[", NEED_PUZZLES);
    Stmt *s = db_prepare(db,
        "SELECT l.id, l.name, l.skill, l.about, l.elo, l.generation, p.lesson, p.wins, p.losses, p.passed_at IS NOT NULL,"
        " (SELECT count(DISTINCT puzzle) FROM attempts WHERE level = l.id AND ok = 1),"
        " (SELECT count(*) FROM puzzles WHERE level = l.id), (SELECT count(*) FROM lessons WHERE level = l.id)"
        " FROM levels l JOIN progress p ON p.level = l.id ORDER BY l.id");
    int open = 1, first = 1;
    while (db_step(s)) {
        put("%s{\"id\":%ld,\"name\":", first ? "" : ",", col_int(s, 0));
        put_text(col_text(s, 1));
        put(",\"skill\":");
        put_text(col_text(s, 2));
        put(",\"about\":");
        put_text(col_text(s, 3));
        put(",\"elo\":%.0f,\"generation\":%ld,\"lesson\":%ld,\"wins\":%ld,\"losses\":%ld,\"passed\":%ld,\"solved\":%ld,\"puzzles\":%ld,\"steps\":%ld,\"open\":%d}",
            col_real(s, 4), col_int(s, 5), col_int(s, 6), col_int(s, 7), col_int(s, 8), col_int(s, 9), col_int(s, 10), col_int(s, 11), col_int(s, 12), open);
        open = (int)col_int(s, 9);
        first = 0;
    }
    db_finish(s);
    put("],\"rival\":{\"generation\":%ld,\"games\":%ld,\"wins\":%ld,\"losses\":%ld,\"waiting\":%ld}",
        ask("SELECT coalesce(max(generation), 0) FROM rival", 0),
        ask("SELECT count(*) FROM games WHERE level = 11 AND ended_at IS NOT NULL", 0),
        ask("SELECT count(*) FROM games WHERE level = 11 AND winner = human", 0),
        ask("SELECT count(*) FROM games WHERE level = 11 AND winner = 3 - human", 0),
        ask("SELECT count(*) FROM games WHERE level = 11 AND ended_at IS NOT NULL AND learned = 0", 0));
    long current = ask("SELECT coalesce(min(level), 10) FROM progress WHERE passed_at IS NULL", 0);
    put(",\"current\":%ld,\"next\":%ld,\"unfinished\":%ld}", current,
        ask("SELECT coalesce((SELECT min(level + (winner = human), 10) FROM games WHERE free = 1 AND ended_at IS NOT NULL ORDER BY id DESC LIMIT 1), ?)", 1, current),
        ask("SELECT coalesce(max(id), 0) FROM games WHERE ended_at IS NULL AND id = (SELECT max(id) FROM games)", 0));
}

static void lesson(void) {
    long level = num("level", 1);
    Stmt *s = db_prepare(db, "SELECT title, body, black, white, marks, answer, reply FROM lessons WHERE level = ? ORDER BY step");
    bind_int(s, 1, level);
    put("{\"level\":%ld,\"steps\":[", level);
    static const char *keys[] = { "title", "body", "black", "white", "marks", "answer", "reply" };
    for (int first = 1; db_step(s); first = 0) {
        put(first ? "{" : ",{");
        for (int i = 0; i < 7; i++) {
            put("%s\"%s\":", i ? "," : "", keys[i]);
            put_text(col_text(s, i));
        }
        put("}");
    }
    db_finish(s);
    put("]}");
}

static void lesson_done(void) {
    long level = num("level", 0);
    if (level < 1 || level > LAST_LEVEL || !unlocked((int)level)) { fail("This level is still locked."); return; }
    run("UPDATE progress SET lesson = 1 WHERE level = ?", 1, level);
    put("{\"ok\":1}");
}

static void puzzles(void) {
    Stmt *s = db_prepare(db, "SELECT id, kind, length, EXISTS(SELECT 1 FROM attempts a WHERE a.puzzle = p.id AND a.ok = 1) FROM puzzles p WHERE level = ? ORDER BY id");
    bind_int(s, 1, num("level", 1));
    put("[");
    for (int first = 1; db_step(s); first = 0)
        put("%s{\"id\":%ld,\"kind\":\"%s\",\"length\":%ld,\"done\":%ld}", first ? "" : ",", col_int(s, 0), col_text(s, 1), col_int(s, 2), col_int(s, 3));
    db_finish(s);
    put("]");
}

typedef struct { long id; int level, length, block; char solution[256]; Board b; } Puzzle;

static int load_puzzle(long id, Puzzle *p) {
    uint8_t m[CELLS];
    Stmt *s = db_prepare(db, "SELECT level, kind, length, solution, moves FROM puzzles WHERE id = ?");
    bind_int(s, 1, id);
    int ok = db_step(s);
    if (ok) {
        p->id = id;
        p->level = (int)col_int(s, 0);
        p->block = !strcmp(col_text(s, 1), "block");
        p->length = (int)col_int(s, 2);
        snprintf(p->solution, sizeof p->solution, "%s", col_text(s, 3));
        ok = board_load(&p->b, m, parse_cells(col_text(s, 4), m));
    }
    db_finish(s);
    return ok;
}

static void puzzle(void) {
    Puzzle p;
    if (!load_puzzle(num("id", 0), &p)) { fail("That puzzle does not exist."); return; }
    put("{\"id\":%ld,\"level\":%d,\"kind\":\"%s\",\"length\":%d,\"turn\":%d,\"moves\":[", p.id, p.level, p.block ? "block" : "win", p.length, p.b.turn);
    for (int i = 0; i < p.b.ply; i++) put("%s%d", i ? "," : "", p.b.moves[i]);
    put("],\"solution\":[%s]}", p.solution);
}

static void puzzle_move(void) {
    Puzzle p;
    uint8_t m[CELLS];
    int cell = (int)num("cell", -1), length = 0, reply = -1, good, done;
    if (!load_puzzle(num("id", 0), &p)) { fail("That puzzle does not exist."); return; }
    int n = parse_cells(arg("line"), m);
    for (int i = 0; i < n; i++) if (!p.b.winner && !p.b.cell[m[i]]) board_put(&p.b, m[i]);
    if (cell < 0 || cell >= CELLS || p.b.cell[cell] || p.b.winner) { fail("That point is taken."); return; }
    board_put(&p.b, cell);
    if (p.block) {
        int nodes = 60000;
        reply = vcf_solve(&p.b, 16, &nodes, &length);
        good = reply < 0;
        done = 1;
    } else if (p.b.winner) {
        good = done = 1;
    } else {
        int me = 2 - p.b.turn, you = p.b.turn - 1;
        good = done = 0;
        if (!p.b.nfive[you] && p.b.nfive[me]) {
            for (int c = 0; c < CELLS; c++) if (p.b.five[me][c] && !p.b.cell[c]) { reply = c; break; }
            board_put(&p.b, reply);
            good = vcf_shortest(&p.b, 20, 60000, &length) >= 0;
        } else if (p.b.nfive[you]) {
            for (int c = 0; c < CELLS; c++) if (p.b.five[you][c] && !p.b.cell[c]) { reply = c; break; }
        }
        done = !good;
    }
    if (done) run("INSERT INTO attempts(puzzle, level, ok) VALUES(?,?,?)", 3, p.id, (long)p.level, (long)good);
    put("{\"good\":%d,\"done\":%d,\"reply\":%d,\"left\":%d,\"line\":", good, done, reply, length);
    put_line(&p.b);
    put(",\"solved\":%ld}", ask("SELECT count(DISTINCT puzzle) FROM attempts WHERE level = ? AND ok = 1", 1, (long)p.level));
}

static void new_game(void) {
    int level = (int)num("level", 1), human = (int)num("color", BLACK), direct = num("free", 0) == 1 && level <= LAST_LEVEL;
    if (level < 1 || level > RIVAL || (human != BLACK && human != WHITE)) { fail("Pick a level first."); return; }
    if (!direct && !unlocked(level)) { fail("Beat the level below to unlock this one."); return; }
    if (!direct && level <= LAST_LEVEL && !ask("SELECT lesson FROM progress WHERE level = ?", 1, (long)level)) { fail("Finish the lesson first."); return; }
    if (!direct && level <= LAST_LEVEL && ask("SELECT count(DISTINCT puzzle) FROM attempts WHERE level = ? AND ok = 1", 1, (long)level) < NEED_PUZZLES) { fail("Solve three puzzles first."); return; }
    run("DELETE FROM games WHERE ended_at IS NULL", 0);
    run("INSERT INTO games(level, human, free) VALUES(?,?,?)", 3, (long)level, (long)human, (long)direct);
    Game g;
    load_game(db_last_id(db), &g);
    put_game(&g);
}

static int open_game(Game *g) {
    if (!load_game(num("id", 0), g)) { fail("That game does not exist."); return 0; }
    if (g->winner) { fail("This game is over."); return 0; }
    return 1;
}

static void play(void) {
    Game g;
    int cell = (int)num("cell", -1);
    if (!open_game(&g)) return;
    if (g.b.turn != g.human) { fail("It is not your turn yet."); return; }
    if (cell < 0 || cell >= CELLS || g.b.cell[cell]) { fail("That point is taken."); return; }
    add_move(&g, cell, 0, 0, 0, 0, 0);
    put_game(&g);
}

static void level_limits(int level, Limits *l, int *generation) {
    memset(l, 0, sizeof *l);
    l->threads = 1;
    l->rules = 1;
    *generation = -1;
    if (level == RIVAL) { l->sims = 400; l->vcf = 40; return; }
    Stmt *s = db_prepare(db, "SELECT generation, sims, ms, vcf, rules, temperature FROM levels WHERE id = ?");
    bind_int(s, 1, level);
    if (db_step(s)) {
        *generation = (int)col_int(s, 0);
        l->sims = (int)col_int(s, 1);
        l->ms = (int)col_int(s, 2);
        l->vcf = (int)col_int(s, 3);
        l->rules = (int)col_int(s, 4);
        l->temperature = (float)col_real(s, 5);
        if (l->ms) l->threads = threads;
    }
    db_finish(s);
}

static void reply(void) {
    Game g;
    Limits l;
    Result r;
    int generation;
    if (!open_game(&g)) return;
    if (g.b.turn == g.human) { fail("It is your turn."); return; }
    level_limits(g.level, &l, &generation);
    l.seed = rng_next(&entropy);
    if (g.b.ply < 5 && l.temperature < 0.5f) l.temperature = 0.5f;
    Net *mine = 0;
    if (g.level == RIVAL) {
        mine = aligned_alloc(64, (sizeof(Net) + 63) / 64 * 64);
        rival_load(mine);
    }
    double t = now_seconds();
    search_parallel(mine ? mine : net_of(generation), &g.b, &l, &r);
    free(mine);
    if (r.move < 0) { fail("No move was found."); return; }
    add_move(&g, r.move, r.move, r.value, r.sims, (int)((now_seconds() - t) * 1000), 1);
    put_game(&g);
}

static void undo(void) {
    Game g;
    if (!open_game(&g)) return;
    int keep = g.b.ply - (g.b.turn == g.human ? 2 : 1);
    if (keep < 0 || (g.human == WHITE && keep < 1)) { fail("There is nothing to take back."); return; }
    run("DELETE FROM moves WHERE game = ? AND ply >= ?", 2, g.id, (long)keep);
    run("UPDATE games SET undos = undos + 1 WHERE id = ?", 1, g.id);
    load_game(g.id, &g);
    put_game(&g);
}

static void resign(void) {
    Game g;
    if (!open_game(&g)) return;
    finish_game(&g, 3 - g.human, "resigned");
    put_game(&g);
}

static void think(Board *b, int sims, Result *r) {
    Limits l = { sims, 0, 400, 1, 1, 0, 0, 1 };
    search_parallel(best_net(), b, &l, r);
}

static void hint(void) {
    Game g;
    Result r;
    if (!open_game(&g)) return;
    think(&g.b, 6000, &r);
    run("UPDATE games SET hints = hints + 1 WHERE id = ?", 1, g.id);
    put("{\"cell\":%d,\"value\":%.3f,\"solved\":%d,\"hints\":%d}", r.move, r.value, r.solved, g.hints + 1);
}

static void games(void) {
    Stmt *s = db_prepare(db,
        "SELECT g.id, g.level, g.human, g.winner, coalesce(g.reason, ''), g.hints, g.undos, g.reviewed, g.started_at,"
        " (SELECT count(*) FROM moves WHERE game = g.id) FROM games g WHERE g.ended_at IS NOT NULL ORDER BY g.id DESC LIMIT 200");
    put("[");
    for (int first = 1; db_step(s); first = 0)
        put("%s{\"id\":%ld,\"level\":%ld,\"human\":%ld,\"winner\":%ld,\"reason\":\"%s\",\"hints\":%ld,\"undos\":%ld,\"reviewed\":%ld,\"at\":\"%s\",\"moves\":%ld}",
            first ? "" : ",", col_int(s, 0), col_int(s, 1), col_int(s, 2), col_int(s, 3), col_text(s, 4), col_int(s, 5), col_int(s, 6), col_int(s, 7), col_text(s, 8), col_int(s, 9));
    db_finish(s);
    put("]");
}

static void game(void) {
    Game g;
    if (!load_game(num("id", 0), &g)) { fail("That game does not exist."); return; }
    put("{\"game\":");
    put_game(&g);
    put(",\"reviewed\":%ld,\"best\":[", ask("SELECT reviewed FROM games WHERE id = ?", 1, g.id));
    Stmt *s = db_prepare(db, "SELECT coalesce(best, -1), coalesce(value, 0) FROM moves WHERE game = ? ORDER BY ply");
    bind_int(s, 1, g.id);
    double value[CELLS];
    int n = 0;
    while (db_step(s)) { put("%s%ld", n ? "," : "", col_int(s, 0)); value[n++] = col_real(s, 1); }
    db_finish(s);
    put("],\"value\":[");
    for (int i = 0; i < n; i++) put("%s%.3f", i ? "," : "", value[i]);
    put("]}");
}

static void review(void) {
    Game g;
    Result r;
    int ply = (int)num("ply", 0);
    if (!load_game(num("id", 0), &g) || !g.winner) { fail("Finish the game before reviewing it."); return; }
    if (ply < 0 || ply >= g.b.ply) { fail("There is no such move."); return; }
    int total = g.b.ply;
    while (g.b.ply > ply) board_undo(&g.b);
    think(&g.b, 1500, &r);
    Stmt *s = db_prepare(db, "UPDATE moves SET best = ?, value = ? WHERE game = ? AND ply = ?");
    bind_int(s, 1, r.move);
    bind_real(s, 2, r.value);
    bind_int(s, 3, g.id);
    bind_int(s, 4, ply);
    db_step(s);
    db_finish(s);
    dirty = 1;
    if (ply == total - 1) run("UPDATE games SET reviewed = 1 WHERE id = ?", 1, g.id);
    put("{\"ply\":%d,\"best\":%d,\"value\":%.3f,\"total\":%d}", ply, r.move, r.value, total);
}

static void engine_history(void) {
    Stmt *s = db_prepare(db, "SELECT id, games, positions, seconds, elo, policy_loss FROM generations ORDER BY id");
    put("{\"generations\":[");
    for (int first = 1; db_step(s); first = 0)
        put("%s{\"id\":%ld,\"games\":%ld,\"positions\":%ld,\"seconds\":%.0f,\"elo\":%.0f,\"loss\":%.3f}", first ? "" : ",", col_int(s, 0), col_int(s, 1), col_int(s, 2), col_real(s, 3), col_real(s, 4), col_real(s, 5));
    db_finish(s);
    put("],\"rival\":[");
    s = db_prepare(db, "SELECT generation, games, score, at FROM rival ORDER BY generation");
    for (int first = 1; db_step(s); first = 0)
        put("%s{\"id\":%ld,\"games\":%ld,\"score\":%.2f,\"at\":\"%s\"}", first ? "" : ",", col_int(s, 0), col_int(s, 1), col_real(s, 2), col_text(s, 3));
    db_finish(s);
    put("]}");
}

static void selfplay(void) {
    long g = num("generation", 1), i = num("index", 0);
    long n = ask("SELECT count(*) FROM selfplay WHERE generation = ?", 1, g);
    if (!n) { fail("No games were kept from this generation."); return; }
    Stmt *s = db_prepare(db, "SELECT opening, winner, moves FROM selfplay WHERE generation = ? ORDER BY id LIMIT 1 OFFSET ?");
    bind_int(s, 1, g);
    bind_int(s, 2, i % n);
    db_step(s);
    put("{\"generation\":%ld,\"index\":%ld,\"count\":%ld,\"opening\":%ld,\"winner\":%ld,\"moves\":[%s]}", g, i % n, n, col_int(s, 0), col_int(s, 1), col_text(s, 2));
    db_finish(s);
}

static Trainer *lab;
static Net *lab_before;

static void rival_learn(void) {
    int step = (int)num("step", 0);
    enum { ROUNDS = 8 };
    if (step == 0) {
        if (lab) { trainer_free(lab); lab = 0; }
        if (!lab_before) lab_before = aligned_alloc(64, (sizeof(Net) + 63) / 64 * 64);
        rival_load(lab_before);
        lab = trainer_new(lab_before, 600, 1, rng_next(&entropy));
        long ids[12];
        int n = 0;
        Stmt *s = db_prepare(db, "SELECT id FROM games WHERE level = 11 AND ended_at IS NOT NULL ORDER BY id DESC LIMIT 12");
        while (db_step(s)) ids[n++] = col_int(s, 0);
        db_finish(s);
        for (int i = 0; i < n; i++) {
            Game g;
            load_game(ids[i], &g);
            if (g.b.ply > 4) trainer_add_game(lab, g.b.moves, g.b.ply, g.winner, 80);
        }
        put("{\"step\":1,\"of\":%d}", ROUNDS + 2);
        return;
    }
    if (!lab) { fail("Start the training again."); return; }
    if (step <= ROUNDS) {
        TrainStats t = { 0 };
        trainer_selfplay(lab, RIVAL_GAMES / ROUNDS, 80, 0, 0);
        trainer_learn(lab, 2000, 0.0006f, &t, 0);
        put("{\"step\":%d,\"of\":%d}", step + 1, ROUNDS + 2);
        return;
    }
    Limits l = { 80, 0, 40, 1, 1, 0, 0, 0 };
    double score = match(trainer_net(lab), &l, lab_before, &l, 10, 1, rng_next(&entropy), 0, 0);
    long generation = ask("SELECT coalesce(max(generation), 0) FROM rival", 0) + 1;
    Stmt *s = db_prepare(db, "INSERT INTO rival(generation, games, score, weights) VALUES(?,?,?,?)");
    bind_int(s, 1, generation);
    bind_int(s, 2, ask("SELECT count(*) FROM games WHERE level = 11 AND ended_at IS NOT NULL", 0));
    bind_real(s, 3, score);
    bind_net(s, 4, trainer_net(lab));
    db_step(s);
    db_finish(s);
    run("UPDATE rival SET weights = NULL WHERE generation < ?", 1, generation);
    run("UPDATE games SET learned = 1 WHERE level = 11 AND ended_at IS NOT NULL", 0);
    trainer_free(lab);
    lab = 0;
    put("{\"step\":%d,\"of\":%d,\"done\":1,\"generation\":%ld,\"score\":%.2f}", ROUNDS + 2, ROUNDS + 2, generation, score);
}

static const char *TABLES[] = { "progress", "attempts", "games", "moves", "rival", "vocabulary", "levels", "lessons", "puzzles", "generations", "selfplay", "dictionary" };
enum { TABLE_COUNT = sizeof TABLES / sizeof *TABLES, YOURS = 6 };

static void data(void) {
    put("[");
    for (int i = 0; i < TABLE_COUNT; i++) {
        char sql[80];
        snprintf(sql, sizeof sql, "SELECT count(*) FROM %s", TABLES[i]);
        put("%s{\"name\":\"%s\",\"rows\":%ld,\"yours\":%d}", i ? "," : "", TABLES[i], db_int(db, sql), i < YOURS);
    }
    put("]");
}

static void rows(void) {
    int t = (int)num("table", 0);
    long from = num("from", 0);
    if (t < 0 || t >= TABLE_COUNT || from < 0) { fail("There is no such table."); return; }
    char sql[160];
    snprintf(sql, sizeof sql, "SELECT * FROM %s ORDER BY rowid %s LIMIT 25 OFFSET ?", TABLES[t], t >= 1 && t < YOURS ? "DESC" : "");
    Stmt *s = db_prepare(db, sql);
    bind_int(s, 1, from);
    int n = col_count(s);
    put("{\"columns\":[");
    for (int i = 0; i < n; i++) put("%s\"%s\"", i ? "," : "", col_name(s, i));
    put("],\"rows\":[");
    for (int first = 1; db_step(s); first = 0) {
        put(first ? "[" : ",[");
        for (int i = 0; i < n; i++) {
            int type = col_type(s, i), len;
            if (i) put(",");
            if (type == 1) put("%ld", col_int(s, i));
            else if (type == 2) put("%.4g", col_real(s, i));
            else if (type == 3) put_text(col_text(s, i));
            else if (type == 4) { col_blob(s, i, &len); put("\"%d KB of weights\"", len / 1024); }
            else put("null");
        }
        put("]");
    }
    db_finish(s);
    put("]}");
}

static void dictionary(void) {
    Stmt *s = db_prepare(db, "SELECT word, sound, part, meaning, note, example, translation, forms FROM dictionary ORDER BY word");
    put("[");
    for (int first = 1; db_step(s); first = 0) {
        put(first ? "[" : ",[");
        for (int i = 0; i < 8; i++) { if (i) put(","); put_text(col_text(s, i)); }
        put("]");
    }
    db_finish(s);
    put("]");
}

static void vocabulary(void) {
    Stmt *s = db_prepare(db, "SELECT word, times FROM vocabulary ORDER BY at DESC, rowid DESC");
    put("[");
    for (int first = 1; db_step(s); first = 0) {
        put(first ? "{\"word\":" : ",{\"word\":");
        put_text(col_text(s, 0));
        put(",\"times\":%ld}", col_int(s, 1));
    }
    db_finish(s);
    put("]");
}

static void look_up(void) {
    char word[40];
    const char *p = arg("word");
    size_t n = 0;
    while (p && *p >= 'a' && *p <= 'z' && n < sizeof word - 1) word[n++] = *p++;
    word[n] = 0;
    Stmt *s = db_prepare(db, "SELECT 1 FROM dictionary WHERE word = ?");
    bind_text(s, 1, word);
    int known = db_step(s);
    db_finish(s);
    if (!known) { fail("That word is not in the dictionary."); return; }
    s = db_prepare(db, "INSERT INTO vocabulary(word) VALUES(?) ON CONFLICT(word) DO UPDATE SET times = times + 1, at = CURRENT_TIMESTAMP");
    bind_text(s, 1, word);
    db_step(s);
    db_finish(s);
    dirty = 1;
    put("{\"ok\":1}");
}

static void reset(void) {
    db_exec(db, "DELETE FROM moves; DELETE FROM games; DELETE FROM attempts; DELETE FROM rival; DELETE FROM vocabulary;"
                "UPDATE progress SET lesson = 0, solved = 0, wins = 0, losses = 0, draws = 0, passed_at = NULL");
    dirty = 1;
    put("{\"ok\":1}");
}

const char *api(const char *path, const char *query, int *changed) {
    static const struct { const char *name; void (*f)(void); } routes[] = {
        { "state", state }, { "lesson", lesson }, { "lesson_done", lesson_done }, { "puzzles", puzzles }, { "puzzle", puzzle },
        { "puzzle_move", puzzle_move }, { "new_game", new_game }, { "play", play }, { "reply", reply }, { "undo", undo },
        { "resign", resign }, { "hint", hint }, { "games", games }, { "game", game }, { "review", review },
        { "engine", engine_history }, { "selfplay", selfplay }, { "rival_learn", rival_learn }, { "data", data }, { "rows", rows },
        { "dictionary", dictionary }, { "vocabulary", vocabulary }, { "look_up", look_up }, { "reset", reset },
    };
    used = 0;
    dirty = 0;
    args = query ? query : "";
    if (!out) { space = 1 << 16; out = malloc(space); }
    out[0] = 0;
    size_t i = 0, n = sizeof routes / sizeof *routes;
    while (i < n && strcmp(routes[i].name, path)) i++;
    if (i < n) routes[i].f(); else fail("Unknown request.");
    if (changed) *changed = dirty;
    return out;
}
