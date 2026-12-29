// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

(async () => {
	"use strict";

	const root = document.getElementById("benchmarks");
	const operationNames = { parse: "Parsing", format: "Formatting" };
	const groupNames = { small: "Small documents", large: "Large documents" };

	function element(tag, className, ...children) {
		const result = document.createElement(tag);
		if (className) result.className = className;
		result.append(...children);
		return result;
	}

	const formatSize = (bytes) => (bytes < 1e6 ? `${Math.round(bytes / 1e3)} KB` : `${Math.round(bytes / 1e6)} MB`);
	const formatNumber = (value) => value.toFixed(value < 10 ? 1 : 0);
	const formatRatio = (value) => `${value.toFixed(2)}x`;
	const formatDuration = (seconds) =>
		seconds < 1e-3 ? `${(seconds * 1e6).toFixed(0)} \u00b5s` : `${(seconds * 1e3).toFixed(seconds < 1e-2 ? 1 : 0)} ms`;

	const key = (doc) => `${doc.group}/${doc.name}`;
	const fullName = (implementation) => `${implementation.name} ${implementation.version}`;

	function speed(implementation, operation, doc) {
		const seconds = implementation[operation].seconds[key(doc)];
		return seconds ? doc.bytes / 1e6 / seconds : null;
	}

	// a null doc selects the average of the group
	function getRows(data, { operation, group, doc }) {
		return data.implementations
			.filter((implementation) => implementation[operation])
			.map((implementation) => ({
				implementation,
				value: doc ? speed(implementation, operation, doc) : implementation[operation].relative[group],
			}))
			.sort((a, b) => (b.value ?? 0) - (a.value ?? 0));
	}

	function makeTooltip(data, { operation, doc }, { implementation, value }) {
		const result = element("div", "benchmarks-tooltip");
		if (doc && value) {
			const seconds = implementation[operation].seconds[key(doc)];
			const baseline = data.implementations[0];
			const baselineSeconds = baseline[operation]?.seconds[key(doc)];
			result.append(element("strong", "", `${formatDuration(seconds)} per run`));
			if (baselineSeconds && implementation !== baseline) {
				result.append(element("div", "", `${formatRatio(baselineSeconds / seconds)} the speed of ${fullName(baseline)}`));
			}
		}
		result.append(element("div", "", `${implementation.language}, ${implementation.toolchain}`));
		return result;
	}

	function makeChart(data, view, rows) {
		const longest = Math.max(...rows.map((row) => row.value ?? 0));
		const chart = element("ul", "benchmarks-chart");
		for (const row of rows) {
			const { implementation, value } = row;
			const bar = element("div", "benchmarks-bar");
			bar.style.width = `${(100 * (value ?? 0)) / longest}%`;

			let text = "failed";
			if (value) text = view.doc ? `${formatNumber(value)} MB/s` : formatRatio(value);

			const item = element(
				"li",
				"",
				element(
					"div",
					"benchmarks-label",
					element("strong", "", implementation.name),
					` ${implementation.version}`,
					element("div", "benchmarks-muted", implementation.language),
				),
				element("div", "benchmarks-track", bar, element("div", "benchmarks-value", text)),
				makeTooltip(data, view, row),
			);
			item.tabIndex = 0;
			if (implementation === data.implementations[0]) item.classList.add("benchmarks-current");
			else if (implementation.name === data.implementations[0].name) item.classList.add("benchmarks-older");
			chart.append(item);
		}
		return chart;
	}

	function makeTable(data, { operation, group }, rows) {
		const docs = data.documents.filter((doc) => doc.group === group);
		const headings = ["MB/s", ...docs.map((doc) => doc.name), "average"];
		const table = element(
			"table",
			"m-table",
			element("thead", "", element("tr", "", ...headings.map((heading) => element("th", "", heading)))),
		);
		const body = element("tbody", "");
		for (const { implementation } of rows) {
			const speeds = docs.map((doc) => speed(implementation, operation, doc));
			const relative = implementation[operation].relative[group];
			body.append(
				element(
					"tr",
					"",
					element("th", "", fullName(implementation)),
					...speeds.map((value) => element("td", "", value ? formatNumber(value) : "failed")),
					element("td", "", relative ? formatRatio(relative) : "-"),
				),
			);
		}
		table.append(body);
		return element("div", "m-scroll benchmarks-table", table);
	}

	function makeCaption(data, { operation, group, doc }) {
		const baseline = fullName(data.implementations[0]);
		const subject = doc
			? `${operationNames[operation]} ${doc.name} (${formatSize(doc.bytes)}), in MB/s.`
			: `${operationNames[operation]} speed relative to ${baseline}, averaged over the ${group} documents.`;
		return element("div", "benchmarks-caption", `${subject} Longer bars are faster.`);
	}

	function makeControls(data, view, update) {
		const operations = element("div", "benchmarks-operations");
		operations.setAttribute("role", "group");
		operations.setAttribute("aria-label", "Operation");
		for (const [operation, name] of Object.entries(operationNames)) {
			const button = element("button", "", name);
			button.type = "button";
			button.setAttribute("aria-pressed", String(operation === view.operation));
			button.addEventListener("click", () => {
				for (const other of operations.children) other.setAttribute("aria-pressed", String(other === button));
				view.operation = operation;
				update();
			});
			operations.append(button);
		}

		const choices = [];
		const select = element("select", "");
		select.setAttribute("aria-label", "Documents");
		for (const group of new Set(data.documents.map((doc) => doc.group))) {
			const options = element("optgroup", "");
			options.label = groupNames[group] ?? group;
			const docs = data.documents.filter((doc) => doc.group === group);
			for (const doc of [null, ...docs]) {
				const text = doc ? `${doc.name}, ${formatSize(doc.bytes)}` : `${options.label}, average`;
				options.append(new Option(text, String(choices.length)));
				choices.push({ group, doc });
			}
			select.append(options);
		}
		select.addEventListener("change", () => {
			Object.assign(view, choices[Number(select.value)]);
			update();
		});

		const date = new Date(data.date).toLocaleDateString("en-GB", { day: "numeric", month: "long", year: "numeric" });
		return element("div", "benchmarks-controls", operations, select, element("span", "", `Measured on ${date}`));
	}

	function makeFootnote(data) {
		const toolchains = [...new Set(data.implementations.map((implementation) => implementation.toolchain))];
		return element("div", "benchmarks-muted", `${data.cpu}, ${toolchains.join(", ")}.`);
	}

	try {
		const response = await fetch(root.dataset.src);
		if (!response.ok) throw new Error(`HTTP status ${response.status}`);
		const data = await response.json();
		data.documents.sort((a, b) => a.group.localeCompare(b.group)); // large before small

		const view = { operation: "parse", group: data.documents[0].group, doc: null };
		const results = element("div", "");
		const update = () => {
			const rows = getRows(data, view);
			results.replaceChildren(makeCaption(data, view), makeChart(data, view, rows), makeTable(data, view, rows));
		};
		update();
		root.replaceChildren(makeControls(data, view, update), results, makeFootnote(data));
	} catch (err) {
		root.replaceChildren(element("div", "m-note m-warning", `The results could not be loaded: ${err.message}`));
	}
})();
