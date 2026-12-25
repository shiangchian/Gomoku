"use strict";

const VERSION = "1";
const N = 15, BLACK = 1, WHITE = 2, DRAW = 3, RIVAL = 11;
const $ = (s, el = document) => el.querySelector(s);
const view = $("#view");
const LETTERS = "ABCDEFGHIJKLMNO";
const nameOf = c => LETTERS[c % N] + (N - Math.floor(c / N));
const esc = s => String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
const cells = s => s ? s.split(",").map(Number) : [];
const sleep = ms => new Promise(r => setTimeout(r, ms));
const plural = (n, w) => `${n.toLocaleString("en")} ${w}${n === 1 ? "" : "s"}`;
const number = n => Number(n).toLocaleString("en");

const settings = {
  get(k, d) { try { const v = localStorage.getItem("gomoku-" + k); return v === null ? d : v; } catch (e) { return d; } },
  set(k, v) { try { localStorage.setItem("gomoku-" + k, v); } catch (e) { return; } }
};

let native = false, worker = null, waiting = new Map(), counter = 0, warned = false;

function post(message) {
  return new Promise((resolve, reject) => {
    const id = ++counter;
    waiting.set(id, { resolve, reject });
    worker.postMessage({ id, ...message });
  });
}
async function boot() {
  const bundle = window.GOMOKU_BUNDLE;
  if (!bundle && /^(localhost|127\.0\.0\.1)$/.test(location.hostname)) {
    try {
      const r = await fetch("/api/state", { method: "POST", headers: { "X-Gomoku": "1" } });
      if (r.ok) { native = true; return; }
    } catch (e) { native = false; }
  }
  const load = async name => {
    if (bundle) return bundle.file(name);
    const r = await fetch(`${name}?v=${VERSION}`);
    if (!r.ok) throw new Error("Could not load " + name + ". Check your connection and reload.");
    return r.arrayBuffer();
  };
  const [wasm, brain] = await Promise.all([load("gomoku.wasm"), load("brain.db")]);
  worker = bundle ? bundle.worker() : new Worker("worker.js");
  worker.onmessage = e => {
    const w = waiting.get(e.data.id);
    waiting.delete(e.data.id);
    if (e.data.error) w.reject(new Error(e.data.error)); else w.resolve(e.data.result);
  };
  worker.onerror = e => { for (const w of waiting.values()) w.reject(new Error(e.message || "The engine stopped.")); waiting.clear(); };
  await post({ kind: "boot", wasm, brain });
  if (!bundle && "serviceWorker" in navigator && location.protocol === "https:") navigator.serviceWorker.register("sw.js").catch(() => {});
  if (!bundle && navigator.storage && navigator.storage.persist) navigator.storage.persist().catch(() => {});
}
async function api(path, params = {}) {
  const query = Object.entries(params).map(([k, v]) => `${k}=${v}`).join("&");
  let r;
  if (native) r = await (await fetch(`/api/${path}?${query}`, { method: "POST", headers: { "X-Gomoku": "1" } })).json();
  else r = await post({ kind: "api", path, query });
  if (r.error) throw new Error(r.error);
  if (r.unsaved && !warned) { warned = true; toast("This browser is not letting the game save. Your progress will be lost when you close it."); }
  return r;
}

let toastTimer;
function toast(text) {
  const t = $("#toast");
  t.textContent = text;
  t.classList.add("on");
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => t.classList.remove("on"), 3600);
}
const speak = text => { $("#spoken").textContent = text; };

let audio;
function knock() {
  if (settings.get("sound", "on") !== "on") return;
  try {
    audio = audio || new (window.AudioContext || window.webkitAudioContext)();
    if (audio.state === "suspended") audio.resume();
    const t = audio.currentTime, o = audio.createOscillator(), g = audio.createGain();
    o.type = "triangle";
    o.frequency.setValueAtTime(1150, t);
    o.frequency.exponentialRampToValueAtTime(420, t + 0.05);
    g.gain.setValueAtTime(0.25, t);
    g.gain.exponentialRampToValueAtTime(0.001, t + 0.09);
    o.connect(g).connect(audio.destination);
    o.start(t);
    o.stop(t + 0.1);
  } catch (e) { audio = null; }
}

const EDGE = 32, STEP = 38.3;
const at = i => EDGE + i * STEP;
const xy = c => [at(c % N), at(Math.floor(c / N))];

class Board {
  constructor(onPlace) {
    this.onPlace = onPlace;
    this.state = { stones: [] };
    this.aim = -1;
    this.turn = 0;
    const el = this.el = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    el.setAttribute("viewBox", "0 0 600 600");
    el.setAttribute("class", "board");
    el.setAttribute("role", "application");
    el.setAttribute("aria-label", "Gomoku board. Use the arrow keys to aim and Enter to place a stone.");
    let grid = "";
    for (let i = 0; i < N; i++) grid += `<path class="grid" d="M${at(0)} ${at(i)}H${at(14)}M${at(i)} ${at(0)}V${at(14)}"/><text class="names" x="${at(i)}" y="589">${LETTERS[i]}</text><text class="names" x="11" y="${at(i)}">${N - i}</text>`;
    for (const s of [48, 56, 112, 168, 176]) { const [x, y] = xy(s); grid += `<circle class="star" cx="${x}" cy="${y}" r="4.5"/>`; }
    el.innerHTML = `<defs><radialGradient id="slate" cx=".35" cy=".3" r=".75"><stop offset="0" stop-color="#5b5f73"/><stop offset=".7" stop-color="#14151d"/></radialGradient><radialGradient id="shell" cx=".35" cy=".3" r=".8"><stop offset="0" stop-color="#fff"/><stop offset="1" stop-color="#d8d9cc"/></radialGradient></defs><rect class="wood" width="600" height="600" rx="6"/>${grid}<g class="layer"></g><g class="over"></g>`;
    this.layer = $(".layer", el);
    this.over = $(".over", el);
    el.addEventListener("pointerdown", e => this.down(e));
    el.addEventListener("pointermove", e => this.move(e));
    el.addEventListener("pointerup", e => this.up(e));
    el.addEventListener("pointerleave", e => { if (e.pointerType === "mouse") { this.aim = -1; this.drawAim(); } });
    el.addEventListener("pointercancel", () => { this.pressed = false; });
    el.addEventListener("keydown", e => this.key(e));
  }
  set(state) {
    const before = this.state.stones.length;
    this.state = state;
    this.turn = state.turn || 0;
    this.el.setAttribute("tabindex", this.turn ? "0" : "-1");
    this.taken = new Set(state.stones.map(s => s.cell));
    let html = "";
    state.stones.forEach((s, i) => {
      const [x, y] = xy(s.cell), fresh = i === state.stones.length - 1 && state.stones.length === before + 1 ? " fresh" : "";
      html += `<circle class="${s.color === BLACK ? "b" : "w"}${fresh}" cx="${x}" cy="${y}" r="17.4"/>`;
      if (s.label) html += `<text class="n" x="${x}" y="${y + 1}" fill="${s.color === BLACK ? "#fff" : "#17213f"}">${s.label}</text>`;
    });
    if (state.last >= 0 && state.last !== undefined && !(state.line && state.line.length)) { const [x, y] = xy(state.last); html += `<circle class="last" cx="${x}" cy="${y}" r="8"/>`; }
    for (const c of state.marks || []) { const [x, y] = xy(c); html += `<circle class="mark" cx="${x}" cy="${y}" r="7"/>`; }
    if (state.best >= 0 && state.best !== undefined) { const [x, y] = xy(state.best); html += `<circle class="best" cx="${x}" cy="${y}" r="15"/>`; }
    for (const c of state.line || []) { const [x, y] = xy(c); html += `<circle class="five" cx="${x}" cy="${y}" r="15.5"/>`; }
    this.layer.innerHTML = html;
    this.aim = -1;
    this.drawAim();
  }
  drawAim() {
    if (this.aim < 0 || !this.turn) { this.over.innerHTML = ""; if (this.onAim) this.onAim(-1); return; }
    const [x, y] = xy(this.aim);
    this.over.innerHTML = `<path class="aim" d="M${at(0)} ${y}H${at(14)}M${x} ${at(0)}V${at(14)}"/><circle class="${this.turn === BLACK ? "b" : "w"} ghost" cx="${x}" cy="${y}" r="17.4"/>`;
    if (this.onAim) this.onAim(this.aim);
  }
  locate(e) {
    const r = this.el.getBoundingClientRect(), k = 600 / r.width;
    const x = Math.round(((e.clientX - r.left) * k - EDGE) / STEP), y = Math.round(((e.clientY - r.top) * k - EDGE) / STEP);
    if (x < 0 || y < 0 || x >= N || y >= N) return -1;
    const c = y * N + x;
    return this.taken.has(c) ? -1 : c;
  }
  down(e) {
    if (!this.turn) return;
    this.pressed = true;
    this.held = this.aim;
    this.el.setPointerCapture(e.pointerId);
    this.aim = this.locate(e);
    this.drawAim();
  }
  move(e) {
    if (!this.turn || (e.pointerType !== "mouse" && !this.pressed)) return;
    const c = this.locate(e);
    if (c !== this.aim) { this.aim = c; this.drawAim(); }
  }
  up(e) {
    if (!this.pressed) return;
    this.pressed = false;
    if (this.aim < 0 || !this.turn) return;
    if (e.pointerType === "mouse" || this.held === this.aim || settings.get("confirm", "on") !== "on") this.commit();
  }
  commit() {
    if (this.aim < 0 || !this.turn) return;
    const c = this.aim;
    this.turn = 0;
    this.over.innerHTML = "";
    this.onPlace(c);
  }
  key(e) {
    const go = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] }[e.key];
    if (!this.turn) return;
    if (go) {
      e.preventDefault();
      const c = this.aim < 0 ? 112 : this.aim;
      const x = Math.min(14, Math.max(0, c % N + go[0])), y = Math.min(14, Math.max(0, Math.floor(c / N) + go[1]));
      this.aim = y * N + x;
      this.drawAim();
      speak(nameOf(this.aim) + (this.taken.has(this.aim) ? ", taken" : ""));
    } else if ((e.key === "Enter" || e.key === " ") && this.aim >= 0 && !this.taken.has(this.aim)) { e.preventDefault(); this.commit(); }
  }
}

const stonesOf = (moves, labels) => moves.map((c, i) => ({ cell: c, color: i % 2 ? WHITE : BLACK, label: labels ? i + 1 : 0 }));

let visit = 0;
const alive = v => v === visit;

function stage(onPlace, side) {
  const board = new Board(onPlace);
  const el = document.createElement("div");
  el.className = "stage";
  el.append(board.el);
  const s = document.createElement("div");
  s.className = "side";
  s.innerHTML = side;
  el.append(s);
  view.replaceChildren(el);
  return { board, side: s };
}
function placeButton(board, holder, needed) {
  const touch = matchMedia("(pointer: coarse)").matches && settings.get("confirm", "on") === "on";
  board.onAim = c => { holder.innerHTML = touch && needed() ? `<button class="main" data-place ${c < 0 ? "disabled" : ""}>${c < 0 ? "Tap the board to aim" : `Place at ${nameOf(c)}`}</button>` : ""; };
  holder.addEventListener("click", e => { if (e.target.closest("[data-place]")) board.commit(); });
}

async function climb(v, pick) {
  const s = await api("state");
  if (!alive(v)) return;
  const now = s.levels[s.current - 1], finished = s.levels.every(l => l.passed);
  let selected = pick ? Number(pick) : s.current;
  const next = l => l.lesson ? l.solved < s.need ? { text: `Solve ${s.need - l.solved === s.need ? "three puzzles" : plural(s.need - l.solved, "more puzzle")}`, to: `#puzzles/${l.id}` } : { text: `Play ${l.name}`, to: `#match/${l.id}` } : { text: `Start lesson ${l.id}`, to: `#lesson/${l.id}` };
  const step = next(now);
  view.innerHTML = `<div class="climb"><section class="intro"><h1>Gomoku</h1>
    <p class="measure">${finished ? "You have beaten all ten levels. Dragon is always ready for another game." : `Five in a row wins. You are on level ${now.id} of 10, against ${esc(now.name)}.`}</p>
    <div class="row"><a class="button main" href="${s.unfinished ? `#game/${s.unfinished}` : finished ? "#match/10" : step.to}">${s.unfinished ? "Continue your game" : finished ? "Play Dragon" : step.text}</a></div></section>
    <div class="stack"><ol class="ladder" reversed></ol><section class="sheet" id="rival"></section></div></div>`;
  const list = $(".ladder");
  const draw = () => {
    list.innerHTML = [...s.levels].reverse().map(l => {
      const kind = l.passed ? "black" : l.open ? "white" : "none";
      const steps = l.id !== selected ? "" : `<div class="open-level"><p>${esc(l.about)}</p>${l.open ? `<ul class="steps">
        <li class="step"><div><h3>Learn</h3><p>${l.lesson ? '<span class="tick">Done.</span> ' : ""}${plural(l.steps, "short step")}: ${esc(l.skill.toLowerCase())}</p></div><a class="button${l.lesson ? "" : " main"}" href="#lesson/${l.id}">${l.lesson ? "Read again" : "Start"}</a></li>
        <li class="step"><div><h3>Solve</h3><p>${l.solved >= s.need ? '<span class="tick">Done.</span> ' : ""}${l.solved} of ${l.puzzles} puzzles solved${l.solved < s.need ? `, ${s.need} needed` : ""}</p></div><a class="button${l.lesson && l.solved < s.need ? " main" : ""}" href="#puzzles/${l.id}">Puzzles</a></li>
        <li class="step"><div><h3>Beat ${esc(l.name)}</h3><p>${l.passed ? '<span class="tick">Beaten.</span> ' : ""}${l.wins + l.losses ? `${plural(l.wins, "win")}, ${plural(l.losses, "loss").replace("losss", "losses")}` : `Rated ${l.elo}`}</p></div>${l.lesson && l.solved >= s.need ? `<a class="button${l.passed ? "" : " main"}" href="#match/${l.id}">Play</a>` : "<button disabled>Play</button>"}</li></ul>`
        : `<p class="soft">Beat ${esc(s.levels[l.id - 2].name)} to open this level.</p>`}</div>`;
      return `<li class="${l.open ? "" : "locked"}"><button class="rung" data-level="${l.id}" aria-expanded="${l.id === selected}"><span class="piece ${kind}">${l.id}</span><span class="who">${esc(l.name)}</span><span class="what">${esc(l.skill)}</span></button>${steps}</li>`;
    }).join("");
  };
  draw();
  list.addEventListener("click", e => { const b = e.target.closest("[data-level]"); if (!b) return; const id = Number(b.dataset.level); selected = selected === id ? 0 : id; draw(); const again = $(`[data-level="${id}"]`); if (again) again.focus(); });
  const r = s.rival;
  $("#rival").innerHTML = `<div><h2>Rival</h2><p class="measure">An opponent that starts as a beginner and studies the games you play against it. ${r.generation ? `It has studied ${plural(r.generation, "time")}. You lead ${r.wins} to ${r.losses}.`.replace("You lead", r.wins >= r.losses ? "Your score is" : "Your score is") : ""}</p></div><div class="row"><a class="button main" href="#match/11">Play Rival</a>${r.waiting ? `<a class="button" href="#study">Let it study ${plural(r.waiting, "new game")}</a>` : ""}</div>`;
}

async function lesson(v, level, index = "0") {
  const [l, s] = await Promise.all([api("lesson", { level }), api("state")]);
  if (!alive(v)) return;
  const info = s.levels[level - 1];
  let i = Number(index), answered = false;
  const { board, side } = stage(place, `<p class="soft"></p><h2></h2><p class="body"></p><div class="say" hidden></div><div class="place"></div><div class="row nav"></div>`);
  placeButton(board, $(".place", side), () => l.steps[i].answer && !answered);
  const last = () => i === l.steps.length - 1;
  function stones(extra) {
    const t = l.steps[i];
    return [...cells(t.black).map(c => ({ cell: c, color: BLACK })), ...cells(t.white).map(c => ({ cell: c, color: WHITE })), ...(extra || [])];
  }
  function show() {
    const t = l.steps[i], asks = !!t.answer;
    answered = false;
    $(".soft", side).textContent = `Level ${level}, ${info.name}. Step ${i + 1} of ${l.steps.length}`;
    $("h2", side).textContent = t.title;
    $(".body", side).textContent = t.body;
    const say = $(".say", side);
    say.hidden = !asks;
    say.className = "say";
    say.textContent = "Your move. You are Black.";
    board.el.style.display = t.black || t.white ? "" : "none";
    board.set({ stones: stones(), marks: cells(t.marks), turn: asks ? BLACK : 0 });
    controls(!asks);
  }
  function controls(ready) {
    $(".nav", side).innerHTML = `${i ? '<button data-go="-1">Back</button>' : ""}<button data-go="1" class="${ready ? "main" : ""}">${last() ? "Finish lesson" : ready ? "Next" : "Skip"}</button>`;
  }
  async function place(c) {
    const t = l.steps[i], good = cells(t.answer).includes(c), say = $(".say", side);
    knock();
    if (good) {
      answered = true;
      board.set({ stones: stones([{ cell: c, color: BLACK }]), last: c });
      say.className = "say good";
      say.textContent = t.reply;
      controls(true);
    } else {
      say.className = "say bad";
      say.textContent = `${nameOf(c)} does not do it. Look again.`;
      board.set({ stones: stones(), marks: cells(t.marks), turn: BLACK });
    }
    speak(say.textContent);
  }
  $(".nav", side).addEventListener("click", async e => {
    const b = e.target.closest("[data-go]");
    if (!b) return;
    if (b.dataset.go === "1" && last()) { await api("lesson_done", { level }); location.hash = info.solved >= s.need ? `#climb/${level}` : `#puzzles/${level}`; return; }
    i += Number(b.dataset.go);
    show();
  });
  show();
}

async function puzzles(v, level) {
  const [list, s] = await Promise.all([api("puzzles", { level }), api("state")]);
  if (!alive(v)) return;
  const l = s.levels[level - 1], next = list.find(p => !p.done) || list[0];
  view.innerHTML = `<div class="stack"><section class="intro"><h2>Level ${level} puzzles</h2>
    <p class="measure">Every position comes from a real game and has been checked by the solver. ${l.solved < s.need ? `Solve ${s.need - l.solved} to face ${esc(l.name)}.` : `You can face ${esc(l.name)} now, or keep solving.`}</p>
    <div class="row"><a class="button main" href="#puzzle/${next.id}">${l.solved ? "Next puzzle" : "First puzzle"}</a>${l.solved >= s.need && l.lesson ? `<a class="button" href="#match/${level}">Play ${esc(l.name)}</a>` : ""}<a class="button" href="#climb/${level}">Back to the climb</a></div></section>
    <div class="grid-list">${list.map((p, i) => `<button class="${p.done ? "done" : ""}" data-id="${p.id}">${i + 1}<small>${p.done ? "Solved" : p.kind === "block" ? "Defend" : p.length === 1 ? "Win now" : `Win in ${p.length}`}</small></button>`).join("")}</div></div>`;
  $(".grid-list").addEventListener("click", e => { const b = e.target.closest("[data-id]"); if (b) location.hash = `#puzzle/${b.dataset.id}`; });
}

async function puzzle(v, id) {
  const p = await api("puzzle", { id });
  const list = await api("puzzles", { level: p.level });
  if (!alive(v)) return;
  const me = p.turn, color = me === BLACK ? "Black" : "White";
  let line = [], over = false;
  const { board, side } = stage(place, `<p class="soft">Level ${p.level}, puzzle ${list.findIndex(x => x.id === p.id) + 1} of ${list.length}</p>
    <h2>${p.kind === "block" ? `${color} to defend` : p.length === 1 ? `${color} to win now` : `${color} to win in ${p.length}`}</h2>
    <p>${p.kind === "block" ? "Your opponent has a forced win coming. Find the move that stops it." : p.length === 1 ? "Complete five in a row." : "Every move must make a four, until you complete five."}</p>
    <div class="say">Your move. You are ${color}.</div><div class="place"></div><div class="row nav"></div>`);
  placeButton(board, $(".place", side), () => !over);
  const say = $(".say", side), nav = $(".nav", side);
  const all = () => [...p.moves, ...line];
  const show = extra => board.set({ stones: stonesOf(all()), last: all()[all().length - 1], ...extra });
  const buttons = (done, good) => {
    const i = list.findIndex(x => x.id === p.id), next = list.slice(i + 1).concat(list.slice(0, i)).find(x => !x.done) || list[(i + 1) % list.length];
    nav.innerHTML = done ? `${good ? "" : '<button class="main" data-do="again">Try again</button>'}<a class="button ${good ? "main" : ""}" href="#puzzle/${next.id}">Next puzzle</a><a class="button" href="#puzzles/${p.level}">All puzzles</a>` : `<button data-do="hint">Show the first move</button><a class="button" href="#puzzles/${p.level}">All puzzles</a>`;
  };
  function restart() { line = []; over = false; say.className = "say"; say.textContent = `Your move. You are ${color}.`; show({ turn: me }); buttons(false); }
  async function place(c) {
    knock();
    const before = line.slice();
    line.push(c);
    show();
    let r;
    try { r = await api("puzzle_move", { id: p.id, line: before.join(","), cell: c }); }
    catch (e) { line = before; show({ turn: me }); toast(e.message); return; }
    if (!alive(v)) return;
    over = !!r.done;
    if (r.reply >= 0 && !(p.kind === "block" && r.good)) { await sleep(320); if (!alive(v)) return; line.push(r.reply); knock(); show(); }
    if (!r.done) { say.className = "say good"; say.textContent = r.left <= 1 ? "Forced. Now finish it." : "Forced. Keep the fours coming."; show({ turn: me }); buttons(false); }
    else if (r.good) {
      const entry = list.find(x => x.id === p.id);
      entry.done = 1;
      say.className = "say good";
      say.textContent = r.solved === 3 ? "Solved. That is three, so the match is open." : "Solved.";
      show({ line: r.line });
      buttons(true, true);
      if (r.solved >= 3 && r.solved < 4) nav.insertAdjacentHTML("afterbegin", `<a class="button main" href="#match/${p.level}">Play the match</a>`);
    } else {
      say.className = "say bad";
      say.textContent = p.kind === "block" ? `That does not stop it. Your opponent starts with ${nameOf(r.reply)}.` : r.reply >= 0 ? `Your opponent answers at ${nameOf(r.reply)} and the win is gone.` : "That move does not force a reply, so the win is gone.";
      show();
      buttons(true, false);
    }
    speak(say.textContent);
  }
  nav.addEventListener("click", e => {
    const b = e.target.closest("[data-do]");
    if (!b) return;
    if (b.dataset.do === "again") restart();
    else if (!line.length) { show({ turn: me, best: p.solution[0] }); say.textContent = `Start at ${nameOf(p.solution[0])}.`; }
    else toast("The first move is already played. Try again to see it.");
  });
  restart();
}

async function matchUp(v, level) {
  const s = await api("state");
  if (!alive(v)) return;
  const l = Number(level) === RIVAL ? { name: "Rival", about: s.rival.generation ? `Has studied your games ${plural(s.rival.generation, "time")}.` : "A beginner for now. It studies every game you play against it." } : s.levels[level - 1];
  view.innerHTML = `<div class="intro"><h1>${esc(l.name)}</h1><p class="measure">${esc(l.about)}</p>
    <p class="measure soft">Black moves first, which is an advantage. ${Number(level) === RIVAL ? "" : "A win counts if you play it without hints or take-backs."}</p>
    <div class="row"><button class="main" data-color="1">Play Black</button><button data-color="2">Play White</button><a class="button" href="#climb/${Math.min(level, 10)}">Back to the climb</a></div></div>`;
  view.addEventListener("click", async e => {
    const b = e.target.closest("[data-color]");
    if (!b || !alive(v)) return;
    b.disabled = true;
    try { const g = await api("new_game", { level, color: b.dataset.color }); location.hash = `#game/${g.id}`; }
    catch (err) { toast(err.message); b.disabled = false; }
  });
}

async function game(v, id) {
  const [first, s] = await Promise.all([api("game", { id }), api("state")]);
  if (!alive(v)) return;
  let g = first.game, thinking = false, quitting = false, tip = -1;
  const l = g.level === RIVAL ? { name: "Rival" } : s.levels[g.level - 1];
  const you = g.human === BLACK ? "b" : "w", they = g.human === BLACK ? "w" : "b";
  const { board, side } = stage(place, `<div class="versus"><div class="seat"><span class="dot ${they}"></span><h3>${esc(l.name)}</h3></div><div class="seat"><h3>You</h3><span class="dot ${you}"></span></div></div><div class="say"></div><div class="place"></div><div class="row nav"></div>`);
  placeButton(board, $(".place", side), () => !g.winner);
  const say = $(".say", side), nav = $(".nav", side);
  function show() {
    const mine = !g.winner && g.turn === g.human && !thinking;
    board.set({ stones: stonesOf(g.moves), last: g.moves.length ? g.moves[g.moves.length - 1] : -1, line: g.line, turn: mine ? g.human : 0, best: tip });
    say.className = "say" + (g.winner ? g.winner === g.human ? " good" : g.winner === DRAW ? "" : " bad" : "");
    if (g.winner) {
      const helped = g.hints || g.undos, last = g.level >= 10;
      say.textContent = g.winner === DRAW ? "The board is full. It is a draw." : g.winner === g.human ? g.level === RIVAL ? "You won. Rival can study this game now." : helped ? "You won with help. Win once without hints or take-backs to move up." : last ? "You beat Dragon. There is nobody above you here." : `You won. Level ${g.level + 1} is open.` : g.reason === "resigned" ? "You resigned." : `${l.name} made five.`;
      nav.innerHTML = `${g.winner === g.human && !helped && g.level < 10 ? `<a class="button main" href="#climb/${g.level + 1}">Go to level ${g.level + 1}</a>` : g.level === RIVAL ? '<a class="button main" href="#study">Let Rival study</a>' : ""}<a class="button" href="#match/${g.level}">Play again</a><a class="button" href="#review/${g.id}">Review the game</a>`;
    } else {
      say.textContent = tip >= 0 ? `Try ${nameOf(tip)}.` : mine ? g.moves.length ? "Your move." : "Your move. The center is a good start." : `${l.name} is thinking.`;
      nav.innerHTML = quitting ? '<button data-do="yes">Resign this game</button><button data-do="no">Keep playing</button>' : `<button data-do="hint" ${mine ? "" : "disabled"}>Hint</button><button data-do="undo" ${mine && g.moves.length > 1 ? "" : "disabled"}>Take back</button><button data-do="quit" ${mine ? "" : "disabled"}>Resign</button>`;
    }
  }
  async function answer() {
    if (g.winner || g.turn === g.human) return;
    thinking = true;
    show();
    const t = performance.now();
    const r = await api("reply", { id });
    const wait = 350 - (performance.now() - t);
    if (wait > 0) await sleep(wait);
    if (!alive(v)) return;
    g = r;
    thinking = false;
    knock();
    show();
    speak(`${l.name} plays ${nameOf(g.moves[g.moves.length - 1])}. ${say.textContent}`);
  }
  async function place(c) {
    tip = -1;
    quitting = false;
    knock();
    try { g = await api("play", { id, cell: c }); } catch (e) { toast(e.message); show(); return; }
    if (!alive(v)) return;
    show();
    await answer();
  }
  nav.addEventListener("click", async e => {
    const b = e.target.closest("[data-do]");
    if (!b || b.disabled) return;
    try {
      if (b.dataset.do === "quit") { quitting = true; show(); }
      else if (b.dataset.do === "no") { quitting = false; show(); }
      else if (b.dataset.do === "yes") { g = await api("resign", { id }); show(); }
      else if (b.dataset.do === "undo") { g = await api("undo", { id }); tip = -1; show(); }
      else if (b.dataset.do === "hint") { b.disabled = true; say.textContent = "Looking for a good move."; const h = await api("hint", { id }); if (!alive(v)) return; g.hints = h.hints; tip = h.cell; show(); }
    } catch (err) { toast(err.message); show(); }
  });
  show();
  await answer();
}

function lineChart(points, { height = 220, min, max, ticks, label, spots = [], onPick, tickText = t => t, xText = i => i }) {
  const W = Math.round(Math.min(640, Math.max(300, view.clientWidth - 64))), L = 46, R = 14, T = 14, B = 28;
  const x = i => L + (points.length < 2 ? 0 : i * (W - L - R) / (points.length - 1)), y = p => T + (max - p) * (height - T - B) / (max - min);
  const el = document.createElementNS("http://www.w3.org/2000/svg", "svg");
  el.setAttribute("viewBox", `0 0 ${W} ${height}`);
  el.setAttribute("class", "chart");
  el.setAttribute("role", "img");
  el.setAttribute("aria-label", label);
  const every = Math.max(1, Math.ceil(points.length / (W < 480 ? 6 : 10)));
  el.innerHTML = ticks.map(t => `<path class="axis" d="M${L} ${y(t)}H${W - R}"/><text x="${L - 8}" y="${y(t) + 4}" text-anchor="end">${tickText(t)}</text>`).join("")
    + points.map((p, i) => i % every ? "" : `<text x="${x(i)}" y="${height - 6}" text-anchor="middle">${xText(i)}</text>`).join("")
    + `<path class="line" d="${points.map((p, i) => `${i ? "L" : "M"}${x(i).toFixed(1)} ${y(p).toFixed(1)}`).join("")}"/>`
    + spots.map(i => `<circle class="wrong" cx="${x(i)}" cy="${y(points[i])}" r="5.5"/>`).join("") + '<g class="cursor"></g>';
  const cursor = $(".cursor", el);
  const point = i => { cursor.innerHTML = `<path class="hair" d="M${x(i)} ${T}V${height - B}"/><circle class="spot" cx="${x(i)}" cy="${y(points[i])}" r="6"/>`; };
  const pick = e => {
    const r = el.getBoundingClientRect(), px = (e.clientX - r.left) * W / r.width;
    const i = Math.max(0, Math.min(points.length - 1, Math.round((px - L) / ((W - L - R) / Math.max(1, points.length - 1)))));
    onPick(i);
  };
  el.addEventListener("pointermove", pick);
  el.addEventListener("pointerdown", pick);
  return { el, point };
}

async function review(v, id) {
  const [d, s] = await Promise.all([api("game", { id }), api("state")]);
  if (!alive(v)) return;
  const g = d.game, total = g.moves.length, name = g.level === RIVAL ? "Rival" : s.levels[g.level - 1].name;
  if (!total) { view.innerHTML = '<div class="intro"><h2>No moves were played</h2><p>There is nothing to review in this game.</p><a class="button" href="#games">Back to games</a></div>'; return; }
  let ply = total, done = !!d.reviewed;
  const { board, side } = stage(() => {}, `<h2>You against ${esc(name)}</h2><p class="soft">${g.winner === DRAW ? "A draw" : g.winner === g.human ? "You won" : "You lost"} in ${plural(total, "move")}</p><div class="work"></div><p class="reading"></p><input type="range" min="0" max="${total}" value="${total}" aria-label="Move"><div class="row"><button data-by="-1">Previous</button><button data-by="1">Next</button><a class="button" href="#games">All games</a></div><div class="faults"></div>`);
  const work = $(".work", side), range = $("input", side);
  let chart = null, chance = [], faults = [];
  const mine = i => (i % 2 ? WHITE : BLACK) === g.human;
  function build() {
    chance = d.value.map((x, i) => Math.round(50 + 50 * (mine(i) ? x : -x)));
    chance.push(g.winner === DRAW ? 50 : g.winner === g.human ? 100 : 0);
    faults = d.value.map((x, i) => i).filter(i => mine(i) && d.best[i] !== g.moves[i] && chance[i] - chance[i + 1] >= 20);
    chart = lineChart(chance, { height: 200, min: 0, max: 100, ticks: [0, 50, 100], tickText: t => t + "%", label: "Your chance of winning after each move", spots: faults, onPick: go });
    work.replaceChildren(chart.el);
    work.insertAdjacentHTML("afterbegin", "<h3>Your chance of winning</h3>");
    $(".faults", side).innerHTML = faults.length ? `<h3>Where it slipped</h3><p class="row">${faults.map(i => `<button data-ply="${i}">Move ${i + 1}</button>`).join("")}</p>` : `<p>${g.winner === g.human ? "No serious mistakes." : "No single move lost this game. The position slipped away a little at a time."}</p>`;
  }
  function go(i) {
    ply = Math.max(0, Math.min(total, i));
    range.value = ply;
    const better = done && ply < total && mine(ply) && faults.includes(ply) ? d.best[ply] : -1;
    board.set({ stones: stonesOf(g.moves.slice(0, ply), true), best: better, line: ply === total ? g.line : [] });
    if (chart) chart.point(ply);
    $(".reading", side).textContent = !done ? (ply ? `After move ${ply}, ${nameOf(g.moves[ply - 1])}` : "Start of the game") : better >= 0 ? `Move ${ply + 1}: you played ${nameOf(g.moves[ply])}. ${nameOf(better)} was better.` : `${ply ? `After move ${ply}` : "At the start"}: ${chance[ply]}% for you`;
  }
  range.addEventListener("input", () => go(Number(range.value)));
  side.addEventListener("click", e => { const b = e.target.closest("[data-by],[data-ply]"); if (!b) return; go(b.dataset.ply !== undefined ? Number(b.dataset.ply) : ply + Number(b.dataset.by)); });
  if (done) build();
  go(total);
  if (done) return;
  work.innerHTML = '<p>Checking every move.</p><div class="bar"><i style="width:0"></i></div>';
  for (let i = 0; i < total; i++) {
    const r = await api("review", { id, ply: i });
    if (!alive(v)) return;
    d.best[i] = r.best;
    d.value[i] = r.value;
    $(".bar i", side).style.width = `${(i + 1) * 100 / total}%`;
  }
  done = true;
  build();
  go(faults.length ? faults[0] : total);
}

async function games(v) {
  const [list, s] = await Promise.all([api("games"), api("state")]);
  if (!alive(v)) return;
  const name = l => l === RIVAL ? "Rival" : s.levels[l - 1].name;
  view.innerHTML = `<div class="stack"><section class="intro"><h2>Your games</h2><p class="measure">${list.length ? "Every game is saved with all its moves. Open one to see where it was decided." : "Games you finish are saved here, ready to replay and review."}</p>${list.length ? "" : '<a class="button main" href="#climb">Go to the climb</a>'}</section>
    ${list.length ? `<div class="sheet"><table><thead><tr><th>Opponent</th><th>Result</th><th class="right">Moves</th></tr></thead><tbody>${list.map(g => `<tr><td><a class="link" href="#review/${g.id}">${esc(name(g.level))}</a><br><span class="soft">${esc(g.at.slice(0, 10))}</span></td><td>${g.winner === DRAW ? "Draw" : g.winner === g.human ? "Won" : g.reason === "resigned" ? "Resigned" : "Lost"}${g.hints || g.undos ? '<br><span class="soft">with help</span>' : ""}</td><td class="right">${g.moves}</td></tr>`).join("")}</tbody></table></div>` : ""}</div>`;
}

async function engine(v) {
  const [d, s] = await Promise.all([api("engine"), api("state")]);
  if (!alive(v)) return;
  const list = d.generations, end = list[list.length - 1], top = Math.ceil(Math.max(...list.map(g => g.elo)) / 500) * 500;
  view.innerHTML = `<div class="stack"><section class="intro"><h2>How the engine learned</h2><p class="measure">Nobody showed it how to play. It began with the rules and random numbers, then played ${number(end.games)} games against itself. After each round it adjusted itself to play more like the winning side. Each round is one generation.</p></section>
    <section class="sheet"><h3>Rating by generation</h3><div class="plot"></div><p class="reading"></p><div class="row"><button class="main" data-watch>Watch this generation play</button></div></section>
    <section class="sheet"><h3>Who you meet on the climb</h3><table><thead><tr><th>Level</th><th>Opponent</th><th class="right">Generation</th><th class="right">Rating</th></tr></thead><tbody>${s.levels.map(l => `<tr><td>${l.id}</td><td>${esc(l.name)}</td><td class="right">${l.generation}</td><td class="right">${number(l.elo)}</td></tr>`).join("")}</tbody></table><p class="soft measure">Later levels use later generations and also think longer, so their rating rises faster than the chart above.</p></section>
    <section class="sheet"><h3>Rival's notebook</h3>${d.rival.length ? `<table><thead><tr><th>Study</th><th class="right">Your games</th><th class="right">Score against its old self</th></tr></thead><tbody>${d.rival.map(r => `<tr><td>${r.id}</td><td class="right">${r.games}</td><td class="right">${Math.round(r.score * 100)}%</td></tr>`).join("")}</tbody></table>` : "<p>Rival has not studied yet. Play it once, then let it study the game.</p>"}</section></div>`;
  let at = list.length - 1;
  const ticks = [];
  for (let t = 0; t <= top; t += 500) ticks.push(t);
  const chart = lineChart(list.map(g => g.elo), { height: 260, min: 0, max: top, ticks, tickText: number, xText: i => list[i].id, label: "Engine rating for each generation of self-play", onPick: go });
  $(".plot").replaceChildren(chart.el);
  function go(i) {
    at = i;
    chart.point(i);
    const g = list[i];
    $(".reading").textContent = g.id ? `Generation ${g.id}: rating ${number(g.elo)} after ${number(g.games)} games` : "Generation 0: random numbers, no games played";
    $("[data-watch]").disabled = !g.id;
  }
  go(at);
  $("[data-watch]").addEventListener("click", () => { location.hash = `#watch/${list[at].id}/0`; });
}

async function watch(v, generation, index) {
  const g = await api("selfplay", { generation, index });
  if (!alive(v)) return;
  let shown = g.opening, playing = true;
  const { board, side } = stage(() => {}, `<h2>Generation ${g.generation} against itself</h2><p>The first ${plural(g.opening, "stone")} were placed at random, so that every practice game is different.</p><p class="reading"></p><div class="row"><button data-do="pause">Pause</button><button data-do="next" class="main">Another game</button><a class="button" href="#engine">Back to the chart</a></div>`);
  if (!g.opening) $("p", side).remove();
  const show = () => {
    board.set({ stones: stonesOf(g.moves.slice(0, shown), true) });
    $(".reading", side).textContent = shown < g.moves.length ? `Move ${shown} of ${g.moves.length}` : `${g.winner === DRAW ? "A draw" : `${g.winner === BLACK ? "Black" : "White"} has a forced win here`}, after ${plural(g.moves.length, "move")}.`;
  };
  side.addEventListener("click", e => {
    const b = e.target.closest("[data-do]");
    if (!b) return;
    if (b.dataset.do === "next") location.hash = `#watch/${generation}/${g.index + 1}`;
    else { playing = !playing; b.textContent = playing ? "Pause" : "Play"; if (playing && shown >= g.moves.length) shown = g.opening; }
  });
  show();
  while (alive(v)) {
    await sleep(650);
    if (!alive(v)) return;
    if (playing && shown < g.moves.length) { shown++; knock(); show(); }
    else if (playing) { playing = false; $("[data-do=pause]", side).textContent = "Play again"; }
  }
}

async function study(v) {
  view.innerHTML = '<div class="intro"><h1>Rival is studying</h1><p class="measure">It replays your games, plays practice games against itself, and adjusts. This takes a few seconds.</p><div class="bar" style="width:min(100%,420px)"><i style="width:0"></i></div></div>';
  let r = { step: 0 };
  do {
    r = await api("rival_learn", { step: r.step });
    if (!alive(v)) return;
    $(".bar i").style.width = `${r.step * 100 / r.of}%`;
  } while (!r.done);
  view.innerHTML = `<div class="intro"><h1>Rival is ready</h1><p class="measure">Study ${r.generation} is finished. The new Rival scored ${Math.round(r.score * 100)}% against its old self${r.score > 0.55 ? ". Expect a harder game." : r.score < 0.45 ? ", so this one may be off form. It will keep learning." : ", so it plays about as well as before."}</p><div class="row"><a class="button main" href="#match/11">Play Rival</a><a class="button" href="#climb">Back to the climb</a></div></div>`;
}

async function data(v) {
  const list = await api("data");
  if (!alive(v)) return;
  const part = (title, text, yours) => `<section class="sheet"><h3>${title}</h3><p class="soft">${text}</p><table><tbody>${list.map((t, i) => t.yours === yours ? `<tr><td><button class="link" data-table="${i}">${t.name}</button></td><td class="right">${plural(t.rows, "row")}</td></tr>` : "").join("")}</tbody></table></section>`;
  view.innerHTML = `<div class="stack"><section class="intro"><h2>The database</h2><p class="measure">Everything in this game lives in SQLite. Open a table to see what is stored.</p></section>
    <div class="stack two">${part("Yours", native ? "Saved in gomoku.db, next to the game." : "Saved on this device only.", 1)}${part("The engine's", "Its lessons, puzzles, practice games and trained weights.", 0)}</div>
    <section class="sheet"><h3>Settings</h3><div class="row"><button data-set="confirm"></button><button data-set="sound"></button></div><div class="row">${native ? "" : '<button data-do="download">Download my database</button>'}<button data-do="reset">Erase my progress</button></div></section></div>`;
  const label = () => {
    $('[data-set="confirm"]').textContent = settings.get("confirm", "on") === "on" ? "Touch: tap twice to place" : "Touch: tap once to place";
    $('[data-set="sound"]').textContent = settings.get("sound", "on") === "on" ? "Sound is on" : "Sound is off";
  };
  label();
  view.onclick = async e => {
    const b = e.target.closest("button");
    if (!b || !alive(v)) return;
    if (b.dataset.table) location.hash = `#table/${b.dataset.table}/0`;
    if (b.dataset.set) { settings.set(b.dataset.set, settings.get(b.dataset.set, "on") === "on" ? "off" : "on"); label(); }
    if (b.dataset.do === "download") {
      const file = await post({ kind: "export" }), a = document.createElement("a");
      a.href = URL.createObjectURL(new Blob([file], { type: "application/vnd.sqlite3" }));
      a.download = "gomoku.sqlite";
      a.click();
    }
    if (b.dataset.do === "reset") {
      if (b.dataset.sure) { await api("reset"); toast("Your progress was erased."); location.hash = "#climb"; }
      else { b.dataset.sure = 1; b.textContent = "Tap again to erase everything"; }
    }
  };
}

async function table(v, index, from) {
  const [d, list] = await Promise.all([api("rows", { table: index, from }), api("data")]);
  if (!alive(v)) return;
  const t = list[index], start = Number(from);
  view.innerHTML = `<div class="stack"><section class="intro"><h2>${t.name}</h2><p>${t.rows ? `Rows ${start + 1} to ${start + d.rows.length} of ${number(t.rows)}` : "This table is empty. It fills up as you play."}</p></section>
    ${d.rows.length ? `<div class="sheet"><div class="scroll" tabindex="0"><table><thead><tr>${d.columns.map(c => `<th>${c}</th>`).join("")}</tr></thead><tbody>${d.rows.map(r => `<tr>${r.map(c => `<td>${c === null ? "" : esc(c)}</td>`).join("")}</tr>`).join("")}</tbody></table></div></div>` : ""}
    <div class="row">${start ? `<a class="button" href="#table/${index}/${Math.max(0, start - 25)}">Earlier rows</a>` : ""}${start + d.rows.length < t.rows ? `<a class="button" href="#table/${index}/${start + 25}">More rows</a>` : ""}<a class="button" href="#data">All tables</a></div></div>`;
}

const pages = { climb, lesson, puzzles, puzzle, match: matchUp, game, review, games, engine, watch, study, data, table };
const tabs = { games: "games", review: "games", engine: "engine", watch: "engine", data: "data", table: "data" };

async function route() {
  const [page, ...rest] = (location.hash.slice(1) || "climb").split("/");
  const v = ++visit;
  view.onclick = null;
  document.querySelectorAll("#nav a").forEach(a => { if (a.hash === "#" + (tabs[page] || "climb")) a.setAttribute("aria-current", "page"); else a.removeAttribute("aria-current"); });
  try {
    await (pages[page] || climb)(v, ...rest);
    if (alive(v)) return;
  } catch (e) {
    if (!alive(v)) return;
    view.innerHTML = `<div class="intro"><h2>That did not work</h2><p class="measure">${esc(e.message)}</p><a class="button main" href="#climb">Back to the climb</a></div>`;
  }
}
window.addEventListener("hashchange", () => { scrollTo(0, 0); route(); });
boot().then(route, e => { view.innerHTML = `<div class="intro"><h2>The game could not start</h2><p class="measure">${esc(e.message)}</p><button onclick="location.reload()">Reload</button></div>`; });
