// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

use std::error::Error;
use std::hint::black_box;
use std::process::ExitCode;
use std::time::Instant;

fn time_runs<T>(limit: f64, func: impl Fn() -> T) -> Vec<f64> {
    let mut samples = Vec::new();
    let start = Instant::now();
    while samples.is_empty() || start.elapsed().as_secs_f64() < limit {
        let before = Instant::now();
        drop(black_box(func()));
        samples.push(before.elapsed().as_secs_f64());
    }
    samples
}

fn main() -> ExitCode {
    if let Err(err) = run_benchmark() {
        eprintln!("{err}");
        return ExitCode::FAILURE;
    }
    ExitCode::SUCCESS
}

fn run_benchmark() -> Result<(), Box<dyn Error>> {
    let args: Vec<String> = std::env::args().collect();
    if args.len() != 4 {
        return Err("usage: benchmark parse|format <document> <seconds>".into());
    }
    let text = std::fs::read_to_string(&args[2])?;
    let limit: f64 = args[3].parse()?;

    let document: toml::Table = toml::from_str(&text).map_err(|err| err.message().to_owned())?;
    let samples = if args[1] == "format" {
        toml::to_string(&document)?;
        time_runs(limit, || toml::to_string(&document))
    } else {
        time_runs(limit, || toml::from_str::<toml::Table>(&text))
    };

    println!("{}", document.len());
    for sample in samples {
        println!("{sample}");
    }
    Ok(())
}
