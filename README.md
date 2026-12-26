# Gomoku

Learn five in a row one level at a time, against an engine that taught itself to play.

**[Play it now](https://shiangchian.github.io/Gomoku/)** on a phone or computer. Nothing to install. On a phone, use *Add to Home Screen* to keep it as an app that also works offline.

![The Chinese edition, a word card, a match and a game review](screens.png)

## Play now

**Play now** on the first screen starts a game right away: no lessons, no puzzles. Win and the next opponent is one tap away, or use **Pick an opponent** to face any of the ten, up to Dragon. These games are saved and can be reviewed, but they do not change your level on the climb.

## The climb

There are ten levels. Each one has three steps:

1. **Learn:** a short lesson on the board
2. **Solve:** at least three puzzles, out of 24 per level
3. **Beat:** one game against that level's opponent, without hints or take-backs

The opponents are earlier and later versions of the same engine. Level 1 knows only the rules. Level 10 is the last generation at full strength.

There is also **Rival**, who starts as a beginner and studies the games you play against it.

## Two editions

Switch between them at the top of the climb.

- **Chinese:** the whole game in Traditional Chinese
- **English for learners:** press and hold any English word to see its Chinese meaning, pronunciation, a short explanation and an example sentence. Words inside the example can be looked up too, and every word you look up is saved to your list.

The dictionary has 465 entries and covers every English word in the game.

## Run it on a Mac

You need clang (Command Line Tools). SQLite is already part of macOS.

Open `main.c` in VS Code, press ▷ (Run C/C++ File) and pick clang. Or, in a terminal:

```
cc -o main main.c && ./main
```

It builds the game, starts it at `http://localhost:8642` and opens your browser. The desktop version uses several processor cores, so Dragon plays stronger there.

## The database

Everything is stored in SQLite.

| File | What is in it |
|---|---|
| `docs/brain.db` | The engine's trained weights, its rating history and practice games, the lessons, 240 puzzles and the dictionary |
| `gomoku.db` | Your progress, puzzle attempts, games, moves, reviews, looked-up words and Rival's memory |

In the browser version, your database is saved on your device. The Data page shows every table and lets you download the file.

## How the engine learns

It starts with the rules and random weights, plays against itself, learns from the results, and repeats. No human games and no opening book are used.

- **Network:** each point looks at the line patterns around it in four directions. The patterns share one learned table, so what it learns in one corner applies everywhere.
- **Search:** Monte Carlo tree search guided by the network, with an exact solver for wins by continuous fours
- **Training:** self-play, backpropagation and the Adam optimizer, all written in C

The puzzles come from its practice games. Every solution is checked by the solver.

## Files

| Path | Contents |
|---|---|
| `src/engine.c` | Rules, network, threat solver and search |
| `src/train.c` | Self-play and learning |
| `src/course.c` | Lessons, puzzles, levels and ratings |
| `src/api.c` | Game logic and database queries |
| `src/db.c` | SQLite access and tables |
| `src/words.txt`, `src/words.c` | The dictionary and its loader |
| `src/server.c`, `src/wasm.c` | Desktop server and browser build |
| `docs/` | The interface and the browser version. `zh.js` holds the Chinese text, `lookup.js` the word cards |

To train further, run `build/gomoku train docs/brain.db 40`, then `build/gomoku course`, `build/gomoku rate` and `build/gomoku pack`. After editing `src/words.txt`, run `build/gomoku words`.

## Credits

Written by [shiangchian](https://github.com/shiangchian). Uses [SQLite](https://sqlite.org) and the [Gabarito](https://github.com/naipefoundry/gabarito) typeface. Pronunciations are based on the [CMU Pronouncing Dictionary](http://www.speech.cs.cmu.edu/cgi-bin/cmudict).
