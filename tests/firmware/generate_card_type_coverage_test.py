#!/usr/bin/env python3
"""Check every advertised card type prepares natively or degrades to the placeholder."""
import argparse
import json
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output', required=True, type=Path)
args = parser.parse_args()
root = Path(__file__).resolve().parents[2]
template = Path(__file__).with_name('card_type_coverage_test.cpp.in').read_text()
fixtures = json.loads((root / 'common/config/card_runtime_baseline_card_normalization_fixtures.json').read_text())
inventory = json.loads((root / 'common/config/card_runtime_inventory.json').read_text())
fields = ('entity', 'label', 'icon', 'icon_on', 'sensor', 'unit', 'type', 'precision', 'options')
modes_by_name = {case['name']: case for case in fixtures}
modes = []
for card_type, spec in inventory['types'].items():
    for mode in spec['modes']:
        name = f'{card_type or "switch"}: {mode["name"]}'
        if name not in modes_by_name:
            raise SystemExit(f'Missing normalization fixture for {name}')
        expected = modes_by_name[name]['expected']
        values = ', '.join(json.dumps(expected[field], ensure_ascii=False) for field in fields)
        modes.append(f'  {{{json.dumps(name)}, {{{values}}}}},')
if not modes:
    raise SystemExit('No card modes found')
args.output.write_text('// Generated from card_runtime_inventory.json and its normalization fixtures.\n' +
                       template.replace('// @card-mode-fixtures', '\n'.join(modes)))
