#!/usr/bin/env python3
# This file is a part of toml++ and is subject to the the terms of the MIT license.
# Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
# See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
# SPDX-License-Identifier: MIT

import importlib
import sys
from pathlib import Path
from time import perf_counter


def main():
    if len(sys.argv) != 5:
        sys.exit('usage: main.py <library> parse|format <document> <seconds>')
    toml = importlib.import_module(sys.argv[1])
    text = Path(sys.argv[3]).read_bytes().decode('utf-8')
    limit = float(sys.argv[4])

    document = toml.loads(text)
    func, argument = (toml.dumps, document) if sys.argv[2] == 'format' else (toml.loads, text)

    samples = []
    start = perf_counter()
    while not samples or perf_counter() - start < limit:
        before = perf_counter()
        func(argument)
        samples.append(perf_counter() - before)

    print(len(document))
    print(*samples, sep='\n')


if __name__ == '__main__':
    try:
        main()
    except Exception as err:
        sys.exit(f'{type(err).__name__}: {err}')
