#include "gomoku.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *name, *skill, *about; int generation, sims, ms, vcf, rules; double temperature; } Level;
typedef struct { int level; const char *title, *body, *black, *white, *marks, *answer, *reply; } Lesson;

static const Level LEVELS[] = {
    { "Pebble", "Make five", "Knows the rules and nothing else. A good place to make your first five.", 0, 12, 0, 0, 0, 1.0 },
    { "Acorn", "Block in time", "Sees a line of four and blocks it. Easily distracted by everything else.", 1, 24, 0, 0, 1, 0.8 },
    { "Sparrow", "Open fours", "Has started to value threes. Leaves gaps when you attack in two places.", 2, 40, 0, 0, 1, 0.5 },
    { "Fox", "The four-three", "Builds threats of its own. Punishes slow moves.", 3, 80, 0, 0, 1, 0.3 },
    { "Heron", "Stop the three", "Patient on defense. You need two threats at once to get through.", 5, 160, 0, 0, 1, 0.15 },
    { "Otter", "Chain your fours", "Can read a short run of fours to the end.", 7, 300, 0, 20, 1, 0.1 },
    { "Crane", "Defend first", "Breaks up your shape before it becomes a threat.", 10, 700, 0, 60, 1, 0.05 },
    { "Wolf", "Longer chains", "Finds forced wins that take many moves.", 16, 2000, 0, 150, 1, 0 },
    { "Tiger", "Keep the lead", "Every move attacks or defends, and most do both.", 23, 8000, 0, 300, 1, 0 },
    { "Dragon", "Full strength", "The last generation, thinking as deeply as this device allows.", 29, 0, 4000, 600, 1, 0 },
};

static const Lesson LESSONS[] = {
    { 1, "Five in a row wins", "Black and White take turns placing a stone on a crossing. Stones never move. The first player to line up five wins. The line can run across, up and down, or along a diagonal.",
      "F8 G8 H8 I8 J8", "G9 H9 I7 H6", "F8 G8 H8 I8 J8", "", "" },
    { 1, "Finish the line", "Black has four in a row. The left end is blocked, but the right end is open. Place the winning stone.",
      "E8 F8 G8 H8", "D8 G9 H10", "", "I8", "Five in a row. That is the whole goal of the game." },
    { 1, "Gaps count too", "A line does not have to be built in order. Find the one point that completes this diagonal.",
      "F6 G7 I9 J10", "H9 G9 I7", "", "H8", "Look for lines with a hole in them. They are easy to miss, for you and for your opponent." },

    { 2, "A four must be answered", "White has four in a row and will win next turn. Nothing else on the board matters now. Block it.",
      "D8 G10 I10", "E8 F8 G8 H8", "", "I8", "Whenever your opponent makes a four, you have exactly one good move." },
    { 2, "An open four is too late", "Here both ends of the four are open. If you block one end, White plays the other. This position is already lost, so the danger has to be stopped one move earlier.",
      "G10 J6 I11", "F8 G8 H8 I8", "E8 J8", "", "" },
    { 2, "Stop the open three", "White has three in a row with space on both sides. If you ignore it, it becomes an open four. Block it now.",
      "G10 J6 I11", "G8 H8 I8", "", "F8 J8", "Right next to the three is the reliable place to block." },

    { 3, "The open four", "You have three in a row and both sides are free. Extend it so that White cannot stop both ends.",
      "G8 H8 I8", "H9 G6 J10", "", "F8 J8", "White can block one end only. You win on the other." },
    { 3, "The threat before the threat", "An open three is not a win yet, but it forces White to answer. That means you choose what happens next. A move that forces a reply is worth more than a move that only looks nice.",
      "G8 H8 I8", "H9 G6 J10", "F8 J8", "", "" },
    { 3, "The broken three", "This three has a gap. It is just as strong. Turn it into an open four.",
      "F8 G8 I8", "G9 I6 K9", "", "H8", "Filling the gap leaves both ends open. White cannot hold it." },

    { 4, "Two jobs, one stone", "White can block one threat each turn. If a single stone makes a four and an open three together, White must block the four, and your three becomes an open four. This is the most common way to win.",
      "E8 F8 G8 H8 H9 H10", "D8 I10 G11", "H8", "", "" },
    { 4, "Play the four-three", "The row is blocked on the left. The column is free on both ends. Find the point where they meet.",
      "E8 F8 G8 H9 H10", "D8 I10 G11", "", "H8", "White must answer the four. Then you turn the column into an open four." },
    { 4, "Look for crossings", "The best points sit where two of your lines cross. When you have two stones on one line and three on another, check the crossing first.",
      "E5 F6 G7 H10 H11", "D4 G9 I12", "", "H8", "A diagonal and a column, joined by one stone." },

    { 5, "Two open threes", "Two open threes at the same time are also too much to answer. White blocks one and you extend the other.",
      "H8 H9 H10 I8 J8", "G9 I10 K7", "H8", "", "" },
    { 5, "Make the double three", "Each line has two stones and room on both sides. Find the crossing.",
      "H9 H10 I8 J8", "G9 I10 K7", "", "H8", "Both lines are now open threes." },
    { 5, "Stop it one move early", "White has an open three. Blocking after it becomes a four is too late, so take one of the points next to it now.",
      "F9 I10 J7", "G7 H8 I9", "", "F6 J10", "Block a three as soon as you see it, unless you can win first." },

    { 6, "Fours keep the turn", "Every four forces one exact reply. As long as you keep making fours, your opponent never gets a free move. A chain of fours that ends in five is a forced win, no matter what else is on the board.",
      "", "", "", "*", "" },
    { 6, "Before you start a chain", "Each four you play also gives your opponent a stone. Read the chain to the end before the first move. If it does not reach a win, keep the fours in reserve. They are worth more as a threat.",
      "", "", "", "", "" },

    { 7, "Ask one question every turn", "Before you attack, ask: if I pass, can they win by force? If the answer is yes, you must defend, or attack with fours only.",
      "", "", "", "*", "" },
    { 7, "Defend with a purpose", "There is often more than one point that stops a threat. Choose the one that also builds a line of your own. A block that adds nothing gives the turn away.",
      "", "", "", "", "" },

    { 8, "Read a chain backwards", "Find the point that would win: a crossing where one stone makes two fours, or a four and an open three. Then look for the fours that put the missing stones in place.",
      "", "", "", "*", "" },
    { 8, "Order matters", "Two fours played in a different order can give your opponent a different stone. If a chain almost works, try the same moves in another order before giving up on it.",
      "", "", "", "", "" },

    { 9, "Keep the lead", "The player who makes the last forcing move decides where the game goes next. Between two similar moves, take the one that needs an answer.",
      "", "", "", "*", "" },
    { 9, "Shape comes first", "Stones one or two points apart support each other in several directions. Stones packed into a clump share the same lines. Spread out just enough that every new stone touches two lines.",
      "", "", "", "", "" },

    { 10, "Everything together", "Each turn, in this order: can I win by fours? Can they? If neither, which point helps me and hurts them most?",
      "", "", "", "*", "" },
    { 10, "Learn from every loss", "Dragon will beat you many times. After each game, open the review. It shows the exact move where the game turned, and what to play instead. Fix one kind of mistake at a time.",
      "", "", "", "", "" },
};

static int cell_named(const char *s) { return (15 - atoi(s + 1)) * SIZE + (s[0] - 'A'); }

static int parse_points(const char *s, int *cells) {
    int n = 0;
    while (*s) {
        if (*s >= 'A' && *s <= 'O') cells[n++] = cell_named(s);
        while (*s && *s != ' ') s++;
        while (*s == ' ') s++;
    }
    return n;
}
static char *list_cells(const int *cells, int n, char *out) {
    char *p = out;
    *p = 0;
    for (int i = 0; i < n; i++) p += sprintf(p, i ? ",%d" : "%d", cells[i]);
    return out;
}

static void set_position(Board *b, const int *black, int nb, const int *white, int nw, int turn) {
    board_reset(b);
    for (int i = 0; i < nb; i++) { b->turn = BLACK; board_put(b, black[i]); }
    for (int i = 0; i < nw; i++) { b->turn = WHITE; board_put(b, white[i]); }
    b->turn = turn;
}

static int wins_by_fours(Board *b) {
    int nodes = 60000;
    return vcf_solve(b, 16, &nodes, 0) >= 0;
}

static int solve_wins(Board *b, int *cells) {
    int n = 0, me = b->turn - 1, you = 2 - b->turn;
    for (int c = 0; c < CELLS; c++) {
        if (b->cell[c]) continue;
        if (b->nfive[me]) { if (b->five[me][c]) cells[n++] = c; continue; }
        if (!b->four[me][c]) continue;
        board_put(b, c);
        if (!b->nfive[you] && b->nfive[me]) {
            int r = 0;
            while (!b->five[me][r] || b->cell[r]) r++;
            board_put(b, r);
            if (wins_by_fours(b)) cells[n++] = c;
            board_undo(b);
        }
        board_undo(b);
    }
    return n;
}

static int solve_blocks(Board *b, int *cells) {
    int n = 0;
    for (int c = 0; c < CELLS; c++) {
        if (b->cell[c] || !b->near[c]) continue;
        board_put(b, c);
        if (!wins_by_fours(b)) cells[n++] = c;
        board_undo(b);
    }
    return n;
}

static int solve_double(Board *b, int *cells) {
    int n = 0;
    for (int c = 0; c < CELLS; c++) {
        if (b->cell[c] || !b->near[c]) continue;
        board_put(b, c);
        int good = !wins_by_fours(b);
        for (int r = 0; r < CELLS && good; r++) {
            if (b->cell[r]) continue;
            board_put(b, r);
            good = wins_by_fours(b);
            board_undo(b);
        }
        if (good) cells[n++] = c;
        board_undo(b);
    }
    return n;
}

static int level_for(int block, int length) {
    if (block) return length == 1 ? 2 : length <= 3 ? 5 : length <= 7 ? 7 : 0;
    if (length <= 1) return 1;
    if (length == 2) return 3;
    if (length == 3) return 4;
    if (length == 4) return 6;
    if (length == 5) return 8;
    if (length == 6) return 9;
    return 10;
}

enum { PER_LEVEL = 24 };

static int counts[12];

static void keep_puzzle(DB *db, const Board *b, int block, int length, const int *cells, int n) {
    int level = level_for(block, length);
    int m[CELLS];
    char a[1200], c[1200];
    for (int i = 0; i < b->ply; i++) m[i] = b->moves[i];
    Stmt *s = db_prepare(db, "INSERT INTO puzzles(level, kind, length, solution, moves) VALUES(?,?,?,?,?)");
    bind_int(s, 1, level);
    bind_text(s, 2, block ? "block" : "win");
    bind_int(s, 3, length);
    bind_text(s, 4, list_cells(cells, n, a));
    bind_text(s, 5, list_cells(m, b->ply, c));
    db_step(s);
    db_finish(s);
    counts[level]++;
}

static int loose_game(Tree *tree, const Net *net, uint64_t *seed, uint8_t *moves) {
    Board b;
    Result r;
    board_reset(&b);
    int k = 2 + (int)(rng_next(seed) % 4);
    while (b.ply < k) {
        int c = (4 + (int)(rng_next(seed) % 7)) * SIZE + 4 + (int)(rng_next(seed) % 7);
        if (!b.cell[c]) board_put(&b, c);
    }
    while (!b.winner) {
        Limits l = { 50, 0, 0, 1, 1, 0, b.ply < 10 ? 0.8f : 0.2f, rng_next(seed) };
        search(tree, net, &b, &l, &r);
        board_put(&b, r.move);
    }
    memcpy(moves, b.moves, b.ply);
    return b.ply;
}

static void mine_game(DB *db, const uint8_t *moves, int n, uint64_t *seed) {
    Board b;
    int cells[CELLS], length, used[12] = { 0 };
    board_load(&b, moves, n);
    if (b.winner) board_undo(&b);
    while (b.ply >= 8) {
        int me = b.turn - 1, you = 2 - b.turn;
        int nodes = 60000, c = vcf_solve(&b, 16, &nodes, &length);
        if (c >= 0) {
            vcf_shortest(&b, 16, 60000, &length);
            int level = level_for(0, length);
            if (counts[level] < PER_LEVEL && !used[level] && b.ply < 60) {
                int k = solve_wins(&b, cells);
                if (k >= 1 && k <= (length <= 2 ? 2 : 1)) { keep_puzzle(db, &b, 0, length, cells, k); used[level] = 1; }
            }
        } else if (!b.nfour[me] && (b.nfour[you] || b.nfive[you])) {
            b.turn = 3 - b.turn;
            nodes = 60000;
            int threat = vcf_solve(&b, 14, &nodes, &length);
            if (threat >= 0) vcf_shortest(&b, 14, 60000, &length);
            b.turn = 3 - b.turn;
            if (threat >= 0) {
                int level = level_for(1, length);
                if (level && counts[level] < PER_LEVEL && !used[level]) {
                    int k = solve_blocks(&b, cells);
                    if (k >= 1 && k <= 3) { keep_puzzle(db, &b, 1, length, cells, k); used[level] = 1; }
                }
            }
        }
        board_undo(&b);
        if (rng_next(seed) % 7 == 0 && b.ply > 12) board_undo(&b);
    }
}

static int all_full(void) {
    for (int i = 1; i <= 10; i++) if (counts[i] < PER_LEVEL) return 0;
    return 1;
}

static void save_lessons(DB *db) {
    int step = 0, last = 0;
    for (size_t i = 0; i < sizeof LESSONS / sizeof *LESSONS; i++) {
        const Lesson *l = &LESSONS[i];
        int black[CELLS], white[CELLS], marks[CELLS], answer[CELLS], nb, nw, nm, na;
        char t[4][1200], tip[200] = "";
        step = l->level == last ? step + 1 : 1;
        last = l->level;
        nb = parse_points(l->black, black);
        nw = parse_points(l->white, white);
        nm = parse_points(l->marks, marks);
        na = parse_points(l->answer, answer);
        snprintf(tip, sizeof tip, "%s", l->reply);
        if (l->answer[0] == '*') {
            Stmt *s = db_prepare(db, "SELECT moves, solution, kind, length FROM puzzles WHERE level = ? ORDER BY length(moves) LIMIT 1");
            bind_int(s, 1, l->level);
            nb = nw = na = 0;
            if (db_step(s)) {
                uint8_t m[CELLS];
                int n = 0;
                for (const char *p = col_text(s, 0); *p; ) { m[n++] = (uint8_t)strtol(p, (char **)&p, 10); if (*p == ',') p++; }
                for (int k = 0; k < n; k++) if ((n - k) % 2 == 0) black[nb++] = m[k]; else white[nw++] = m[k];
                for (const char *p = col_text(s, 1); *p; ) { answer[na++] = (int)strtol(p, (char **)&p, 10); if (*p == ',') p++; }
                if (!strcmp(col_text(s, 2), "block")) snprintf(tip, sizeof tip, "White had a forced win here. That point takes it away.");
                else snprintf(tip, sizeof tip, "That starts a forced win in %ld moves. You will play chains like this in the puzzles.", col_int(s, 3));
            }
            db_finish(s);
        }
        Stmt *s = db_prepare(db, "INSERT INTO lessons(level, step, title, body, black, white, marks, answer, reply) VALUES(?,?,?,?,?,?,?,?,?)");
        bind_int(s, 1, l->level);
        bind_int(s, 2, step);
        bind_text(s, 3, l->title);
        bind_text(s, 4, l->body);
        bind_text(s, 5, list_cells(black, nb, t[0]));
        bind_text(s, 6, list_cells(white, nw, t[1]));
        bind_text(s, 7, list_cells(marks, nm, t[2]));
        bind_text(s, 8, list_cells(answer, na, t[3]));
        bind_text(s, 9, tip);
        db_step(s);
        db_finish(s);
    }
}

static void save_levels(DB *db) {
    long top = db_int(db, "SELECT max(id) FROM generations");
    for (int i = 0; i < 10; i++) {
        const Level *l = &LEVELS[i];
        Stmt *s = db_prepare(db, "INSERT INTO levels(id, name, skill, about, generation, sims, ms, vcf, rules, temperature, elo) VALUES(?,?,?,?,?,?,?,?,?,?,0)");
        bind_int(s, 1, i + 1);
        bind_text(s, 2, l->name);
        bind_text(s, 3, l->skill);
        bind_text(s, 4, l->about);
        bind_int(s, 5, l->generation > top ? top : l->generation);
        bind_int(s, 6, l->sims);
        bind_int(s, 7, l->ms);
        bind_int(s, 8, l->vcf);
        bind_int(s, 9, l->rules);
        bind_real(s, 10, l->temperature);
        db_step(s);
        db_finish(s);
    }
}

static void rate_generations(DB *db, int threads) {
    enum { MOST = 128, GAMES = 60 };
    static Net a, b;
    static double score[MOST][2], elo[MOST];
    static const int back[2] = { 1, 4 };
    int n = (int)db_int(db, "SELECT max(id) FROM generations") + 1;
    Limits l = { 160, 0, 60, 1, 1, 0, 0, 0 };
    for (int g = 1; g < n; g++) {
        net_load(db, g, &a);
        for (int k = 0; k < 2; k++) {
            if (g < back[k]) continue;
            net_load(db, g - back[k], &b);
            score[g][k] = (match(&a, &l, &b, &l, GAMES, threads, g * 100 + k, 0, 0) * GAMES + 0.5) / (GAMES + 1);
        }
    }
    for (int round = 0; round < 20000; round++) {
        double push[MOST] = { 0 };
        for (int g = 1; g < n; g++)
            for (int k = 0; k < 2; k++) {
                if (g < back[k]) continue;
                double p = 1 / (1 + pow(10, (elo[g - back[k]] - elo[g]) / 400));
                push[g] += score[g][k] - p;
                push[g - back[k]] -= score[g][k] - p;
            }
        for (int g = 1; g < n; g++) elo[g] += 30 * push[g];
    }
    for (int g = 0; g < n; g++) {
        Stmt *s = db_prepare(db, "UPDATE generations SET elo = ? WHERE id = ?");
        bind_real(s, 1, elo[g]);
        bind_int(s, 2, g);
        db_step(s);
        db_finish(s);
        printf("generation %d: %.0f\n", g, elo[g]);
    }
}

void course_rate(DB *db, int threads) {
    static Net net[2];
    Limits lim[2];
    double elo = 0;
    rate_generations(db, threads);
    for (int i = 1; i <= 10; i++) {
        net[0] = net[1];
        lim[0] = lim[1];
        Stmt *s = db_prepare(db, "SELECT generation, sims, vcf, rules, temperature FROM levels WHERE id = ?");
        bind_int(s, 1, i);
        db_step(s);
        int sims = (int)col_int(s, 1);
        net_load(db, (int)col_int(s, 0), &net[1]);
        lim[1] = (Limits){ sims ? sims : 24000, 0, (int)col_int(s, 2), (int)col_int(s, 3), 1, 0, (float)col_real(s, 4), 0 };
        db_finish(s);
        if (i > 1) {
            int games = i >= 9 ? 40 : 80;
            double score = match(&net[1], &lim[1], &net[0], &lim[0], games, threads, 5000 + i, 0, 0);
            double p = (score * games + 0.5) / (games + 1);
            elo += -400 * log10(1 / p - 1);
            printf("level %d beats level %d in %.0f%% of games\n", i, i - 1, score * 100);
            fflush(stdout);
        }
        s = db_prepare(db, "UPDATE levels SET elo = ? WHERE id = ?");
        bind_real(s, 1, elo);
        bind_int(s, 2, i);
        db_step(s);
        db_finish(s);
    }
}

void course_build(DB *db) {
    static Net n;
    uint8_t m[CELLS];
    uint64_t seed = 99;
    db_exec(db, "DROP TABLE IF EXISTS levels; DROP TABLE IF EXISTS lessons; DROP TABLE IF EXISTS puzzles");
    brain_schema(db);
    db_exec(db, "BEGIN");
    memset(counts, 0, sizeof counts);
    net_load(db, (int)db_int(db, "SELECT max(id) FROM generations"), &n);
    Tree *tree = tree_new(20000);
    for (int i = 0; i < 6000 && !all_full(); i++) mine_game(db, m, loose_game(tree, &n, &seed, m), &seed);
    tree_free(tree);
    for (int i = 1; i <= 10; i++) printf("level %d: %d puzzles\n", i, counts[i]);
    save_lessons(db);
    save_levels(db);
    db_exec(db, "COMMIT");
}

static int expect(int ok, const char *what, long id) {
    if (!ok) printf("FAILED: %s (%ld)\n", what, id);
    return !ok;
}

int course_check(DB *db) {
    int bad = 0, cells[CELLS], length, n = 0;
    Board b;
    Stmt *s = db_prepare(db, "SELECT id, level, kind, length, solution, moves FROM puzzles");
    while (db_step(s)) {
        uint8_t m[CELLS];
        int k = 0, want[CELLS], nw = 0, block = !strcmp(col_text(s, 2), "block");
        long id = col_int(s, 0);
        for (const char *p = col_text(s, 5); *p; ) { m[k++] = (uint8_t)strtol(p, (char **)&p, 10); if (*p == ',') p++; }
        for (const char *p = col_text(s, 4); *p; ) { want[nw++] = (int)strtol(p, (char **)&p, 10); if (*p == ',') p++; }
        bad += expect(board_load(&b, m, k), "puzzle position is legal", id);
        int got = block ? solve_blocks(&b, cells) : solve_wins(&b, cells);
        bad += expect(got == nw && !memcmp(got ? cells : want, want, sizeof(int) * nw), "puzzle solution matches the solver", id);
        if (!block) bad += expect(vcf_shortest(&b, 16, 60000, &length) >= 0 && length == col_int(s, 3), "puzzle length matches", id);
        n++;
    }
    db_finish(s);
    for (size_t i = 0; i < sizeof LESSONS / sizeof *LESSONS; i++) {
        const Lesson *l = &LESSONS[i];
        if (!l->answer[0] || l->answer[0] == '*') continue;
        int black[CELLS], white[CELLS], want[CELLS];
        int nb = parse_points(l->black, black), nw = parse_points(l->white, white), na = parse_points(l->answer, want);
        set_position(&b, black, nb, white, nw, BLACK);
        int me = 0, k;
        if (b.nfive[me] || wins_by_fours(&b)) k = solve_wins(&b, cells);
        else {
            b.turn = WHITE;
            int threat = wins_by_fours(&b);
            b.turn = BLACK;
            k = threat ? solve_blocks(&b, cells) : solve_double(&b, cells);
        }
        int same = k == na;
        for (int j = 0; j < na && same; j++) {
            int found = 0;
            for (int q = 0; q < k; q++) found |= cells[q] == want[j];
            same = found;
        }
        if (!same) {
            printf("FAILED: lesson %d \"%s\" solver says:", l->level, l->title);
            for (int q = 0; q < k; q++) printf(" %c%d", 'A' + cells[q] % SIZE, 15 - cells[q] / SIZE);
            printf("\n");
            bad++;
        }
    }
    printf("%d puzzles and all lessons checked, %d problems\n", n, bad);
    return bad;
}
