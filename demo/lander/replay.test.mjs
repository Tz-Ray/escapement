/* The controls of the page, with two short made-up flights, a clock that this test moves, and just enough of a browser. */
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";
import vm from "node:vm";

const END = 20_001; /* not a multiple of the slider's step, as in the real flights */
const row = (ms, faults) => [ms, 0, 100 - ms / 300, 0, -3, 0, 1, ms / 10, faults, 0, 0, 0];
const flight = (name, outcome) => ({ name, what: "", outcome, rows: [row(0, 0), row(10_000, 1), row(END, 1)] });
const DATA = { seed: 1, rate: 100, memory: 7168, tasks: ["supervisor", "attitude"], flights: [flight("Left", "crashed"), flight("Right", "landed")] };

class Element {
  constructor(name) { Object.assign(this, { name, attributes: {}, children: [], listeners: {}, textContent: "", clientWidth: 400, clientHeight: 300 }); }
  setAttribute(name, value) { this.attributes[name] = String(value); }
  append(...children) { this.children.push(...children); }
  addEventListener(event, listener) { this.listeners[event] = listener; }
  getContext() {
    const nothing = new Proxy(() => {}, { get: (_, name) => name === "width" ? 100 : nothing, apply: () => nothing, set: () => true });
    return nothing;
  }
  find(name) { return [...this.name === name ? [this] : [], ...this.children.flatMap(c => c instanceof Element ? c.find(name) : [])]; }
}

/* Its value is always on a step, as in a browser. */
class Slider extends Element {
  set value(v) { this.at = Math.min(Math.floor(this.max / this.step), Math.round(v / this.step)) * this.step; }
  get value() { return String(this.at); }
}

function open() {
  const html = readFileSync(new URL("replay.html", import.meta.url), "utf8");
  const script = html.match(/<script>(.*)<\/script>/s)[1].replace("/*DATA*/null", JSON.stringify(DATA));
  const ids = { time: new Slider("time") };
  for (const [, id, text] of html.matchAll(/ id="(\w+)"[^>]*>([^<]*)/g)) (ids[id] ??= new Element(id)).textContent = text;
  ids.time.step = Number(html.match(/id="time"[^>]* step="(\d+)"/)[1]);
  ids.speed.value = "3";
  const page = { ...ids, frames: [] };
  vm.runInNewContext(script, {
    document: { getElementById: id => ids[id], createElement: name => new Element(name), createElementNS: (_, name) => new Element(name) },
    window: {}, performance: { now: () => 1000 }, matchMedia: () => ({ matches: true }), addEventListener: () => {},
    requestAnimationFrame: step => page.frames.push(step),
  });
  page.frame = stamp => page.frames.splice(0).forEach(step => step(stamp));
  page.click = () => ids.play.listeners.click();
  page.drag = to => { ids.time.value = to; ids.time.listeners.input(); };
  page.shows = () => [ids.clock.textContent, ids.play.textContent];
  return page;
}

test("plays at the chosen speed", () => {
  const page = open();
  assert.deepEqual(page.shows(), ["0.0 s", "Play"]);
  page.click();
  assert.deepEqual(page.shows(), ["0.0 s", "Pause"]);
  for (let i = 1; i <= 10; i++) page.frame(1000 + 50 * i);
  assert.deepEqual(page.shows(), ["1.5 s", "Pause"]);
  page.click();
  page.frame(1600);
  assert.deepEqual(page.shows(), ["1.5 s", "Play"]);
});

test("does not run on while the page is hidden", () => {
  const page = open();
  page.click();
  page.frame(1050);
  page.frame(11_050);
  assert.ok(parseFloat(page.clock.textContent) <= 0.5, page.clock.textContent);
});

test("never shows a time before the start", () => {
  const page = open();
  page.click();
  page.frame(990);
  assert.equal(page.clock.textContent, "0.0 s");
});

test("the button says what a click does, wherever the slider is", () => {
  const page = open();
  page.drag(page.time.max);
  assert.deepEqual(page.shows(), ["20.0 s", "Again"]);
  page.drag(10_000);
  assert.deepEqual(page.shows(), ["10.0 s", "Play"]);
  page.click();
  for (let i = 1; i <= 100; i++) page.frame(1000 + 50 * i);
  assert.deepEqual(page.shows(), ["20.0 s", "Again"]);
  page.click();
  assert.deepEqual(page.shows(), ["0.0 s", "Pause"]);
});

test("one step of the slider changes the clock, the last one reaches the end, and a screen reader hears the time", () => {
  const page = open();
  page.drag(10_000);
  page.drag(Number(page.time.value) + page.time.step);
  assert.equal(page.clock.textContent, "10.1 s");
  assert.equal(page.time.attributes["aria-valuetext"], "10.1 s");
  page.drag(page.time.max);
  assert.deepEqual(page.shows(), ["20.0 s", "Again"]);
});

test("each strip has the name of its flight", () => {
  const labels = open().flights.find("svg").map(svg => svg.attributes["aria-label"]).filter(Boolean);
  assert.equal(labels.length, 2);
  assert.match(labels[0], /Left/);
  assert.match(labels[1], /Right/);
});
