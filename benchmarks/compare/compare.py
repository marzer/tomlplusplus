#!/usr/bin/env python3
# This file is a part of toml++ and is subject to the the terms of the MIT license.
# Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
# See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
# SPDX-License-Identifier: MIT

import io
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request
from argparse import ArgumentParser, RawDescriptionHelpFormatter
from collections import namedtuple
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
from itertools import product
from pathlib import Path
from statistics import geometric_mean, median

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
EXE = '.exe' if os.name == 'nt' else ''
CARGO_VERSION = '0.92.0'
CARGO_LOCK_URL = f'https://raw.githubusercontent.com/rust-lang/cargo/{CARGO_VERSION}/Cargo.lock'
OPERATIONS = ('parse', 'format')
ROUNDS = 3
TIMEOUT = 60  # in seconds, on top of the requested length of the measurement
MIN_GROUP_LENGTH = 0.02  # in seconds

Implementation = namedtuple('Implementation', 'language latest build formats', defaults=(True,))
Program = namedtuple('Program', 'name version implementation command toolchain')
Document = namedtuple('Document', 'group name path')


class Error(Exception):
    pass


def run(*command, **kwargs):
    try:
        result = subprocess.run(command, capture_output=True, **kwargs)
    except subprocess.TimeoutExpired:
        raise Error('timed out') from None
    if result.returncode:
        output = (result.stderr.strip() or result.stdout.strip()).decode('utf-8', 'replace')
        raise Error(output or f'exited with code {result.returncode}')
    return result.stdout


def tool(name):
    path = shutil.which(name)
    if not path:
        raise Error(f'{name} is not installed')
    return path


def git(*args):
    return run(tool('git'), '-C', ROOT, *args).decode().strip()


def download(url):
    try:
        with urllib.request.urlopen(url, timeout=60) as response:
            return response.url, response.read()
    except OSError as err:
        raise Error(f'could not download {url}: {err}') from None


def log(message):
    print(message, file=sys.stderr, flush=True)


# ---- Latest versions ----
# each returns a function that looks up the version of the latest release


def github(repository):
    # redirects to the page of the release, and the last part of that address is the tag
    return lambda: download(f'https://github.com/{repository}/releases/latest')[0].split('/')[-1].removeprefix('v')


def registry(url, *keys):
    def latest():
        value = json.loads(download(url)[1])
        for key in keys:
            value = value[key]
        # cargo doesn't accept the build metadata after a plus sign
        return value.removeprefix('v').split('+')[0]

    return latest


# ---- Builders ----
# each takes a directory to build in and a version, and returns the command that runs the benchmark program and the name
# of the compiler or runtime


def build_cpp(directory, source, **variables):
    cmake = tool('cmake')
    output = directory / 'bin'
    run(
        cmake,
        *('-S', HERE / 'cpp'),
        *('-B', directory),
        '-DCMAKE_BUILD_TYPE=Release',
        f'-DCMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE={output.as_posix()}',
        f'-DSOURCE={source}',
        *(f'-D{name}={value}' for name, value in variables.items()),
    )
    run(cmake, '--build', directory, '--config', 'Release')
    compiler = (directory / 'compiler.txt').read_text(encoding='utf-8').replace('GNU', 'GCC')
    return [output / f'benchmark{EXE}'], compiler


def cpp(source, url, **variables):
    return lambda directory, version: build_cpp(directory, source, LIBRARY_URL=url.format(version), **variables)


def tomlplusplus(directory, version):
    include = ROOT / 'include'
    if version:
        archive = run(tool('git'), '-C', ROOT, 'archive', '--format=tar', version, 'include')
        with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
            tar.extractall(directory / 'source', filter='data')
        include = directory / 'source' / 'include'
    return build_cpp(directory, 'tomlplusplus.cpp', LIBRARY_INCLUDE_DIR=include.as_posix())


def go(module):
    def build(directory, version):
        program = directory / f'benchmark{EXE}'
        source = (HERE / 'go' / 'main.go').read_text(encoding='utf-8')
        (directory / 'main.go').write_text(source.replace('LIBRARY', module), encoding='utf-8')
        (directory / 'go.mod').write_text(f'module benchmark\n\ngo 1.21\n\nrequire {module} v{version}\n')
        run(tool('go'), 'build', '-mod=mod', '-o', program, '.', cwd=directory)
        # a library that needs a newer go makes go download and use one in this directory
        compiler = run(tool('go'), 'env', 'GOVERSION', cwd=directory).decode().strip().replace('go', 'Go ')
        return [program], compiler

    return build


def rust(directory, version):
    (directory / 'src').mkdir(exist_ok=True)
    shutil.copy(HERE / 'rust' / 'main.rs', directory / 'src')
    # same profile as the benchmarks in the toml-rs repository
    (directory / 'Cargo.toml').write_text(
        '[package]\nname = "benchmark"\nedition = "2021"\n\n'
        f'[dependencies]\ntoml = "={version}"\n\n'
        '[profile.release]\ncodegen-units = 1\nlto = true\npanic = "abort"\n'
    )
    run(tool('cargo'), 'build', '--release', '--target-dir', directory / 'target', cwd=directory)
    compiler = ' '.join(run(tool('rustc'), '--version').decode().split()[:2])
    return [directory / 'target' / 'release' / f'benchmark{EXE}'], compiler


def javascript(package):
    def build(directory, version):
        shutil.copy(HERE / 'javascript' / 'main.mjs', directory)
        options = ('--ignore-scripts', '--no-audit', '--no-fund')
        run(tool('npm'), 'install', *options, '--prefix', directory, f'{package}@{version}')
        runtime = run(tool('node'), '--version').decode().strip().replace('v', 'Node.js ')
        return [tool('node'), directory / 'main.mjs', package], runtime

    return build


def python(package):
    def build(directory, version):
        shutil.copy(HERE / 'python' / 'main.py', directory)
        if not (directory / package).exists():
            run(sys.executable, '-m', 'pip', 'install', '--target', directory, f'{package}=={version}')
        return [sys.executable, directory / 'main.py', package], f'Python {platform.python_version()}'

    return build


def tomllib(_, version):
    if sys.version_info < (3, 11):
        raise Error('tomllib needs Python 3.11 or later')
    if version != platform.python_version():
        raise Error(f'to test the tomllib of Python {version}, run this script with that Python')
    return [sys.executable, HERE / 'python' / 'main.py', 'tomllib'], f'Python {version}'


IMPLEMENTATIONS = {
    'toml++': Implementation('C++', lambda: '', tomlplusplus),
    'toml11': Implementation(
        'C++',
        github('ToruNiina/toml11'),
        cpp('toml11.cpp', 'https://github.com/ToruNiina/toml11/archive/refs/tags/v{}.tar.gz'),
    ),
    'tomlc17': Implementation(
        'C',
        github('cktan/tomlc17'),
        cpp(
            'tomlc17.cpp',
            'https://github.com/cktan/tomlc17/archive/refs/tags/{}.tar.gz',
            LIBRARY_SOURCES='src/tomlc17.c',
        ),
        formats=False,
    ),
    'toml-rs': Implementation(
        'Rust', registry('https://crates.io/api/v1/crates/toml', 'crate', 'max_stable_version'), rust
    ),
    'go-toml': Implementation(
        'Go',
        registry('https://proxy.golang.org/github.com/pelletier/go-toml/v2/@latest', 'Version'),
        go('github.com/pelletier/go-toml/v2'),
    ),
    'BurntSushi/toml': Implementation(
        'Go',
        # the proxy wants a capital letter as an exclamation mark and the small letter
        registry('https://proxy.golang.org/github.com/!burnt!sushi/toml/@latest', 'Version'),
        go('github.com/BurntSushi/toml'),
    ),
    'smol-toml': Implementation(
        'JavaScript', registry('https://registry.npmjs.org/smol-toml/latest', 'version'), javascript('smol-toml')
    ),
    'tomllib': Implementation('Python', platform.python_version, tomllib, formats=False),
    'rtoml': Implementation(
        'Python (Rust)', registry('https://pypi.org/pypi/rtoml/json', 'info', 'version'), python('rtoml')
    ),
    # tomlkit prints a parsed document from the layout it stored
    'tomlkit': Implementation(
        'Python', registry('https://pypi.org/pypi/tomlkit/json', 'info', 'version'), python('tomlkit'), formats=False
    ),
}


# ---- Selection ----


def find_implementation(argument):
    for name, implementation in IMPLEMENTATIONS.items():
        if argument == name:
            return name, implementation.latest()
        if argument.startswith(f'{name}@'):
            return name, argument[len(name) + 1 :]
    raise Error(f'unknown implementation: {argument}')


def default_implementations():
    releases = ['toml++@v3.4.0']  # the release most users are upgrading from
    try:
        # on a release commit, the latest other release is the one to compare against
        modified = git('status', '--porcelain', '--', 'include')
        own_tags = [] if modified else git('tag', '--points-at', 'HEAD').split()
        latest = git('describe', '--tags', '--abbrev=0', *(f'--exclude={tag}' for tag in own_tags))
        releases.insert(0, f'toml++@{latest}')
    except Error as err:
        log(f'skipped the latest release of toml++: {err}')
    # the first one is the baseline
    return ['toml++', *releases, *IMPLEMENTATIONS]


def build(build_root, name, version):
    directory_name = f'{name}-{version}' if version else name
    if name == 'toml++' and version:
        # a branch can move to another commit
        directory_name += f'-{git("rev-parse", "--verify", version + "^{commit}")}'
    directory = build_root / re.sub(r'[^\w.+-]+', '-', directory_name)
    directory.mkdir(parents=True, exist_ok=True)
    return IMPLEMENTATIONS[name].build(directory, version)


def find_documents(build_root, selection):
    files = [name for name in selection if Path(name).is_file()]
    if selection and len(files) == len(selection):
        return [Document('files', name, Path(name).resolve()) for name in files]

    directory = build_root / 'documents'
    program, _ = build_cpp(build_root / 'write_documents', 'write_documents.cpp')
    run(*program, directory)
    cargo_lock = directory / f'cargo-{CARGO_VERSION}.lock'
    if not cargo_lock.exists():
        cargo_lock.write_bytes(download(CARGO_LOCK_URL)[1])

    known = [
        Document('small', 'bundled', HERE.parent / 'benchmark_data.toml'),
        Document('small', 'cargo-lock', cargo_lock),
    ]
    for group in ('small', 'large'):
        known += [Document(group, path.stem, path) for path in sorted((directory / group).glob('*.toml'))]
    if not selection:
        return known

    documents = []
    for name in selection:
        matches = [d for d in known if name in (d.group, f'{d.group}/{d.name}')]
        if name in files:
            matches = [Document('files', name, Path(name).resolve())]
        if not matches:
            raise Error(f'no such document: {name}')
        documents += matches
    return list(dict.fromkeys(documents))


# ---- Measuring ----


def typical_seconds(samples):
    # runs are averaged in groups so that a garbage collection is spread over the runs that caused it
    averages = []
    total = 0.0
    count = 0
    for sample in samples:
        total += sample
        count += 1
        if total >= MIN_GROUP_LENGTH:
            averages.append(total / count)
            total = 0.0
            count = 0
    return median(averages or [total / count])


def measure(command, operation, path, seconds):
    output = run(*command, operation, path, str(seconds), timeout=seconds + TIMEOUT).split()
    return int(output[0]), typical_seconds(float(sample) for sample in output[1:])


def measure_all(programs, documents, operations, seconds):
    results = {}
    failures = {}
    key_counts = {document: {} for document in documents}
    # each round covers everything, so other work on the machine rarely slows a measurement in all of them
    measurements = [(operation, document) for operation in operations for document in documents]
    for i, (operation, document) in enumerate(measurements * ROUNDS):
        log(f'{i + 1} of {len(measurements) * ROUNDS}: {operation}, {document.group}/{document.name}')
        for label, program in programs.items():
            key = operation, label, document
            if key in failures or (operation == 'format' and not program.implementation.formats):
                continue
            try:
                key_counts[document][label], duration = measure(program.command, operation, document.path, seconds)
                results[key] = min(duration, results.get(key, duration))
            except Error as err:
                failures[key] = f'{operation}, {document.group}/{document.name}, {label}: {str(err).splitlines()[0]}'
                results.pop(key, None)

    problems = list(failures.values())
    for document, counts in key_counts.items():
        if len(set(counts.values())) > 1:
            listing = ', '.join(f'{label} {count}' for label, count in counts.items())
            problems.append(f'{document.group}/{document.name}: the numbers of top-level keys differ: {listing}')
    return results, problems


# ---- Output ----


def relative_speed(results, operation, label, baseline, documents):
    ratios = [
        results[operation, baseline, document] / results[operation, label, document]
        for document in documents
        if (operation, label, document) in results and (operation, baseline, document) in results
    ]
    return geometric_mean(ratios) if ratios else None


def print_table(operation, group, documents, programs, results):
    baseline = next(iter(programs))
    rows = []
    for label, program in programs.items():
        times = [results.get((operation, label, document)) for document in documents]
        if not any(times):
            continue
        speeds = [
            f'{document.path.stat().st_size / 1e6 / seconds:.1f}' if seconds else 'error'
            for document, seconds in zip(documents, times)
        ]
        relative = relative_speed(results, operation, label, baseline, documents)
        row = [label, program.implementation.language, *speeds, f'{relative:.2f}x' if relative else '-']
        rows.append((relative or 0.0, row))
    if not rows:
        return

    rows.sort(key=lambda row: row[0], reverse=True)
    header = [f'{operation} {group}, MB/s', 'language', *(document.name for document in documents), f'vs {baseline}']
    cells = [header, *(row for _, row in rows)]
    widths = [max(map(len, column)) for column in zip(*cells)]
    cells.insert(1, ['-' * width if i < 2 else '-' * (width - 1) + ':' for i, width in enumerate(widths)])
    for row in cells:
        padded = [cell.ljust(widths[i]) if i < 2 else cell.rjust(widths[i]) for i, cell in enumerate(row)]
        print(f'| {" | ".join(padded)} |')
    print()


def cpu_name():
    try:
        match = re.search(r'^model name\s*:\s*(.+)$', Path('/proc/cpuinfo').read_text(), re.MULTILINE)
    except OSError:
        match = None
    return match.group(1) if match else platform.processor() or platform.machine()


def working_tree_version():
    try:
        return git('describe', '--tags', '--exact-match', '--dirty')
    except Error:
        commit = git('describe', '--always', '--exclude=*', '--abbrev=8', '--dirty')
        return f'{git("rev-parse", "--abbrev-ref", "HEAD")} ({commit})'


def to_json(documents, programs, operations, results, problems):
    baseline = next(iter(programs))
    groups = {group: [d for d in documents if d.group == group] for group in dict.fromkeys(d.group for d in documents)}
    implementations = []
    for label, program in programs.items():
        measurements = {}
        for operation in operations:
            if operation == 'format' and not program.implementation.formats:
                continue
            seconds = {
                f'{document.group}/{document.name}': results[operation, label, document]
                for document in documents
                if (operation, label, document) in results
            }
            relative = {
                group: relative_speed(results, operation, label, baseline, members) for group, members in groups.items()
            }
            measurements[operation] = {'seconds': seconds, 'relative': relative}
        implementations.append(
            {
                'name': program.name,
                'version': program.version or working_tree_version(),
                'language': program.implementation.language,
                'toolchain': program.toolchain,
                **measurements,
            }
        )
    # only add fields: the docs of older releases read this file too
    return {
        'date': datetime.now(timezone.utc).isoformat(timespec='seconds'),
        'commit': git('rev-parse', 'HEAD'),
        'cpu': cpu_name(),
        'documents': [
            {'group': document.group, 'name': document.name, 'bytes': document.path.stat().st_size}
            for document in documents
        ],
        'implementations': implementations,
        'problems': problems,
    }


def main():
    parser = ArgumentParser(
        description='Compare the speed of toml++ with other TOML implementations and other versions of toml++.',
        epilog='implementations:\n'
        + '\n'.join(f'  {name:<16} {implementation.language}' for name, implementation in IMPLEMENTATIONS.items()),
        formatter_class=RawDescriptionHelpFormatter,
    )
    parser.add_argument(
        'implementations',
        nargs='*',
        metavar='name[@version]',
        help='implementation to time (default: all of them); the default version is the working tree of toml++, and the '
        'latest release of anything else; a toml++ version is a git tag, branch or commit',
    )
    parser.add_argument(
        '--document',
        action='append',
        default=[],
        metavar='NAME|FILE',
        help='document to use, such as small, large/mixed or a TOML file; repeatable (default: small and large)',
    )
    parser.add_argument('--operation', choices=OPERATIONS, help='operation to time (default: both)')
    parser.add_argument(
        '--seconds',
        type=float,
        default=0.25,
        help=f'length of each measurement, of which the best of {ROUNDS} counts (default: %(default)s)',
    )
    parser.add_argument('--json', type=Path, metavar='FILE', help='also write the results to a JSON file')
    parser.add_argument(
        '--build-dir', type=Path, default=ROOT / 'build-compare', help='build directory (default: %(default)s)'
    )
    args = parser.parse_args()

    build_root = args.build_dir.resolve()
    try:
        with ThreadPoolExecutor() as pool:
            arguments = args.implementations or default_implementations()
            selection = dict.fromkeys(pool.map(find_implementation, arguments))
        log('building the documents')
        documents = find_documents(build_root, args.document)
    except Error as err:
        sys.exit(f'error: {err}')

    log('building the implementations')
    programs = {}
    with ThreadPoolExecutor() as pool:
        builds = {key: pool.submit(build, build_root, *key) for key in selection}
        for (name, version), result in builds.items():
            label = f'{name}@{version}' if version else name
            try:
                programs[label] = Program(name, version, IMPLEMENTATIONS[name], *result.result())
            except Error as err:
                log(f'skipped {label}: {err}')
    if not programs:
        sys.exit('error: no implementation could be built')

    operations = [args.operation] if args.operation else OPERATIONS
    results, problems = measure_all(programs, documents, operations, args.seconds)

    print()
    for operation, group in product(operations, dict.fromkeys(document.group for document in documents)):
        print_table(operation, group, [d for d in documents if d.group == group], programs, results)
    for problem in problems:
        print(problem)
    print(', '.join(dict.fromkeys([cpu_name(), *(program.toolchain for program in programs.values())])))
    if args.json:
        args.json.write_text(
            json.dumps(to_json(documents, programs, operations, results, problems), indent='\t') + '\n'
        )

    return 1 if problems or len(programs) < len(selection) else 0


if __name__ == '__main__':
    sys.exit(main())
