"""One validated Linux package definition for image build and source app setup.

Standalone and stdlib-only: usable before the host environment is installed.
Package availability and resolved versions belong to the actual apt/image check.
"""
import argparse
import json
from pathlib import Path
import re
import sys


def read_packages(path, group='all'):
    if group not in ('all', 'system', 'applications'):
        raise ValueError('Unknown Linux package group')

    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError('Duplicate Linux package definition field')
            result[key] = value
        return result

    data = json.loads(Path(path).read_text(encoding='utf-8'), object_pairs_hook=unique)
    if (not isinstance(data, dict) or set(data) != {'version', 'system', 'applications'} or
            type(data['version']) is not int or data['version'] != 1):
        raise ValueError('A version1 Linux package definition is required')
    seen = set()
    selected = []
    for name in ('system', 'applications'):
        values = data[name]
        if not isinstance(values, list) or not values:
            raise ValueError('Linux package groups must be nonempty lists')
        for package in values:
            if (not isinstance(package, str) or not re.fullmatch(r'[a-z0-9][a-z0-9+.-]*', package) or
                    package in seen):
                raise ValueError('Invalid or duplicate Linux package name')
            seen.add(package)
        if group in ('all', name):
            selected.extend(values)
    return tuple(selected)


def main(argv=None):
    parser = argparse.ArgumentParser(description='Print validated project Linux package names')
    parser.add_argument('--manifest', type=Path, required=True)
    parser.add_argument('--group', choices=('all', 'system', 'applications'), default='all')
    args = parser.parse_args(argv)
    try:
        packages = read_packages(args.manifest, args.group)
    except (OSError, ValueError):
        print('The project Linux package definition is missing or invalid.', file=sys.stderr)
        return 2
    # No partial output can be consumed by apt before complete validation.
    sys.stdout.write('\n'.join(packages) + '\n')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
