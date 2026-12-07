# Presentation reference fixtures

The Beach Fort Classic-reference fixtures that the **water** contract consumes:

- `p0/references/water-beach-fort-reference.json`, read by
  [`tools/water/contracts_v1.py`](../../tools/water/contracts_v1.py)
  (`validate_fixture`, covered by `tools/harness/test_water_contracts_v1.py`).
- Its two capture images (`water-beach-fort-classic.png`, `water-beach-fort-original.png`)
  are retail client screenshots: dev reference only, never exported to the public mirror
  and read by no code.

Do not add frozen-hash census or inventory validators here: a fixture that only re-asserts
that checked-in files did not change duplicates what Git already tracks and runs nowhere in
the game or the content build (the proportionality rule in AGENTS.md).
