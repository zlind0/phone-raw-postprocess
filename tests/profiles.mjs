// Run with Node 24: node --test tests/profiles.mjs
import test from "node:test";
import assert from "node:assert/strict";
import { matchKey } from "../desktop/src/profiles.ts";

// Fictional body and lens names only. Keys keep the five-segment
// "model|lens|focal|width|height" format.
const model = "Veloria V9 Ultra";
const teleLens = `${model} periscope tele camera 70mm f/2.8`;
const wideLens = `${model} main wide camera 24mm f/1.6`;
const otherModel = "Veloria X8 Ultra";

const key = (model, lens, focal, width, height) =>
  [model, lens, focal, width, height].join("|");

const cardMode = key(model, teleLens, "15.38", 3072, 4096);
const longMode = key(model, teleLens, "15.38", 6144, 8192);

test("same model and lens name reuse calibration across dimensions and focal lengths", () => {
  const profiles = { [cardMode]: {} };
  assert.equal(matchKey(profiles, longMode), cardMode);
  assert.equal(matchKey(profiles, key(model, teleLens, "22.36", 6144, 8192)), cardMode);
  assert.equal(matchKey(profiles, key(model, teleLens, "22.36", 3072, 4096)), cardMode);
});

test("version 5 profile wins among matching candidates", () => {
  const profiles = { [cardMode]: {}, [longMode]: { version: 5 } };
  assert.equal(matchKey(profiles, longMode), longMode);
  assert.equal(matchKey(profiles, key(model, teleLens, "22.36", 3072, 4096)), longMode);
});

test("no candidates at all means no match", () => {
  assert.equal(matchKey({}, cardMode), undefined);
});

test("a different body or a different lens never matches", () => {
  const profiles = { [cardMode]: {} };
  for (const other of [
    key(otherModel, teleLens, "15.38", 6144, 8192),
    key(otherModel, wideLens, "15.38", 6144, 8192),
    key(model, wideLens, "15.38", 6144, 8192),
    key(model, wideLens, "22.36", 3072, 4096),
  ]) assert.equal(matchKey(profiles, other), undefined);
});

test("empty lens name only matches the same body and same actual focal length", () => {
  const profiles = { [key(model, "", "15.38", 3072, 4096)]: {} };
  // Dimensions may differ as long as model and focal length match.
  assert.equal(
    matchKey(profiles, key(model, "", "15.38", 6144, 8192)),
    key(model, "", "15.38", 3072, 4096),
  );
  // A different actual focal length never matches.
  assert.equal(matchKey(profiles, key(model, "", "22.36", 6144, 8192)), undefined);
  // A different body never matches either.
  assert.equal(matchKey(profiles, key(otherModel, "", "15.38", 6144, 8192)), undefined);
});
