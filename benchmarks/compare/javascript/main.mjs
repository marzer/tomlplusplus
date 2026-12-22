// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

import { readFileSync } from "node:fs";

const [library, operation, path, seconds] = process.argv.slice(2);
if (seconds === undefined) {
	console.error("usage: main.mjs <library> parse|format <document> <seconds>");
	process.exit(1);
}

process.on("uncaughtException", (err) => {
	console.error(err.message);
	process.exit(1);
});

const { default: toml } = await import(library);
// without this option smol-toml rejects integers over 53 bits
const parse = (text) => toml.parse(text, { integersAsBigInt: "asNeeded" });

const text = readFileSync(path, "utf8");
const limit = Number(seconds) * 1000;
const document = parse(text);
const run = operation === "format" ? () => toml.stringify(document) : () => parse(text);

const samples = [];
const start = performance.now();
do {
	const before = performance.now();
	run();
	samples.push((performance.now() - before) / 1000);
} while (performance.now() - start < limit);

console.log(Object.keys(document).length);
console.log(samples.join("\n"));
