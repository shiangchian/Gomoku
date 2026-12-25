#include "gomoku.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int cores(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n < 1 ? 1 : n > 16 ? 16 : (int)n;
}

static void keep_games(DB *db, Trainer *t, int generation) {
    uint8_t m[CELLS];
    char text[1200];
    int winner, opening;
    for (int i = 0; i < 40; i++) {
        int n = trainer_recent(t, i, m, &winner, &opening);
        if (!n) break;
        char *p = text;
        for (int k = 0; k < n; k++) p += sprintf(p, k ? ",%d" : "%d", m[k]);
        Stmt *s = db_prepare(db, "INSERT INTO selfplay(generation, opening, winner, moves) VALUES(?,?,?,?)");
        bind_int(s, 1, generation);
        bind_int(s, 2, opening);
        bind_int(s, 3, winner);
        bind_text(s, 4, text);
        db_step(s);
        db_finish(s);
    }
}

static void train(const char *path, int last) {
    static Net net, before;
    int threads = cores();
    DB *db = db_open(path);
    brain_schema(db);
    TrainStats s = { 0 };
    double elo = 0, begin = now_seconds(), earlier = 0;
    long old = 0;
    net_random(&net, 2026);
    if (!db_int(db, "SELECT count(*) FROM generations")) net_save(db, 0, &net, &s, 0);
    int from = (int)db_int(db, "SELECT max(id) FROM generations");
    net_load(db, from, &net);
    Stmt *q = db_prepare(db, "SELECT games, positions, seconds, elo FROM generations WHERE id = ?");
    bind_int(q, 1, from);
    if (db_step(q)) { old = col_int(q, 0); s.positions = col_int(q, 1); earlier = col_real(q, 2); elo = col_real(q, 3); }
    db_finish(q);
    Trainer *t = trainer_new(&net, 30000, threads, 77 + from);
    for (int g = from + 1; g <= last; g++) {
        before = *trainer_net(t);
        int games = g <= 2 ? 400 : g <= 5 ? 800 : g <= 12 ? 1600 : g <= 23 ? 2500 : 4000;
        int sims = g <= 2 ? 60 : g <= 6 ? 100 : g <= 14 ? 160 : g <= 23 ? 240 : 200;
        long samples = g <= 2 ? 30000 : g <= 5 ? 100000 : 300000;
        float rate = g <= 12 ? 0.001f : g <= 22 ? 0.0005f : g <= 27 ? 0.00025f : 0.0001f;
        trainer_selfplay(t, games, sims, 0, 0);
        trainer_learn(t, samples, rate, &s, 0);
        Limits l = { 100, 0, 60, 1, 1, 0, 0, 0 };
        double score = match(trainer_net(t), &l, &before, &l, 120, threads, g * 991, 0, 0);
        double p = score < 0.02 ? 0.02 : score > 0.98 ? 0.98 : score;
        elo += -400 * log10(1 / p - 1);
        s.generation = g;
        s.games += old;
        s.seconds = earlier + now_seconds() - begin;
        net_save(db, g, trainer_net(t), &s, elo);
        keep_games(db, t, g);
        printf("generation %d: %ld games, scored %.0f%% against generation %d\n", g, s.games, score * 100, g - 1);
        fflush(stdout);
    }
    trainer_free(t);
    db_close(db);
}

int main(int argc, char **argv) {
    engine_init();
    const char *what = argc > 1 ? argv[1] : "serve";
    if (!strcmp(what, "train")) { train(argc > 2 ? argv[2] : "docs/brain.db", argc > 3 ? atoi(argv[3]) : 29); return 0; }
    if (!strcmp(what, "course")) {
        DB *db = db_open(argc > 2 ? argv[2] : "docs/brain.db");
        course_build(db);
        int bad = course_check(db);
        db_close(db);
        return bad != 0;
    }
    if (!strcmp(what, "rate")) {
        DB *db = db_open(argc > 2 ? argv[2] : "docs/brain.db");
        course_rate(db, cores());
        db_close(db);
        return 0;
    }
    if (!strcmp(what, "pack")) {
        DB *db = db_open(argc > 2 ? argv[2] : "docs/brain.db");
        db_exec(db, "UPDATE generations SET weights = NULL WHERE id > 2 AND id NOT IN (SELECT generation FROM levels)"
                    " AND id < (SELECT max(id) FROM generations)");
        db_exec(db, "VACUUM");
        db_close(db);
        return 0;
    }
    if (!strcmp(what, "words")) {
        DB *db = db_open(argc > 2 ? argv[2] : "docs/brain.db");
        int n = words_load(db, argc > 3 ? argv[3] : "src/words.txt");
        printf("%d words\n", n);
        db_close(db);
        return n == 0;
    }
    if (!strcmp(what, "check")) {
        DB *db = db_open(argc > 2 ? argv[2] : "docs/brain.db");
        int bad = course_check(db);
        db_close(db);
        return bad != 0;
    }
    int quiet = argc > 2 && !strcmp(argv[2], "--no-browser");
    DB *db = db_open(getenv("GOMOKU_DB") ? getenv("GOMOKU_DB") : "gomoku.db");
    if (!db_attach(db, "brain", "docs/brain.db")) return 1;
    int n = cores() - 2;
    api_init(db, n < 1 ? 1 : n > 6 ? 6 : n);
    return serve("docs", 8642, !quiet);
}
