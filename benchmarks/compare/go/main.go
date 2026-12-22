// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

package main

import (
	"fmt"
	"os"
	"time"

	toml "LIBRARY" // compare.py replaces this with an import path
)

func check(err error) {
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}

func parse(text []byte) map[string]any {
	var document map[string]any
	check(toml.Unmarshal(text, &document))
	return document
}

func main() {
	if len(os.Args) != 4 {
		check(fmt.Errorf("usage: %s parse|format <document> <seconds>", os.Args[0]))
	}
	text, err := os.ReadFile(os.Args[2])
	check(err)
	limit, err := time.ParseDuration(os.Args[3] + "s")
	check(err)

	document := parse(text)
	run := func() { parse(text) }
	if os.Args[1] == "format" {
		run = func() {
			_, err := toml.Marshal(document)
			check(err)
		}
	}

	samples := []time.Duration{}
	for start := time.Now(); len(samples) == 0 || time.Since(start) < limit; {
		before := time.Now()
		run()
		samples = append(samples, time.Since(before))
	}

	fmt.Println(len(document))
	for _, sample := range samples {
		fmt.Println(sample.Seconds())
	}
}
