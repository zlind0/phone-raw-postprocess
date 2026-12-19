// Run with Node 24: node --test tests/profiles.mjs
import test from "node:test";
import assert from "node:assert/strict";
import { matchKey } from "../desktop/src/profiles.ts";

const lens = "Find X7 Ultra|OPPO Find X7 Ultra tele camera 65mm f/2.6|15.38";
const card = lens + "|3072|4096";
const image = lens + "|6144|8192";

test("65 mm sensor modes share calibration, with exact mode preferred", () => {
  assert.equal(matchKey({ [card]: {} }, image), card);
  assert.equal(matchKey({ [card]: {}, [image]: {} }, image), image);
  assert.equal(matchKey({},image),undefined);
});

test("never match another phone, lens or focal length", () => {
  for (const other of [
    image.replace("X7","X8"),
    image.replace("65mm","135mm"),
    image.replace("15.38","22.36"),
  ]) assert.equal(matchKey({ [card]: {} }, other), undefined);
});
