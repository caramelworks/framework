#!/usr/bin/env python3
"""Calculate weighted progress from the committed inventory; never mutate it."""
import json
import pathlib
import sys


def summarize(data):
    if data.get("schema_version") != 1:
        raise ValueError("unsupported progress schema")
    components = data["components"]
    if not components:
        raise ValueError("empty component inventory")
    seen = set()
    rows = []
    for component in components:
        features = component["features"]
        if not features:
            raise ValueError(f"empty feature inventory: {component['name']}")
        for feature in features:
            if feature["id"] in seen:
                raise ValueError(f"duplicate feature: {feature['id']}")
            seen.add(feature["id"])
            if type(feature["weight"]) is not int or not 1 <= feature["weight"] <= 5:
                raise ValueError(f"invalid weight: {feature['id']}")
            if feature["status"] not in {"pending", "in_progress", "completed", "blocked"}:
                raise ValueError(f"invalid status: {feature['id']}")
            if feature["status"] == "completed" and not feature.get("evidence"):
                raise ValueError(f"missing completion evidence: {feature['id']}")
        done = [f for f in features if f["status"] == "completed"]
        rows.append((component["name"], sum(f["weight"] for f in done),
                     sum(f["weight"] for f in features), len(done), len(features)))
    return rows


def render(data):
    rows = summarize(data)
    completed, total, count, feature_count = (sum(row[i] for row in rows) for i in range(1, 5))
    percentage = 100 * completed / total
    filled = int(30 * completed / total)
    qualifier = "estimated; inventory still expanding" if not data["inventory_comprehensive"] else "audited inventory"
    lines = [f"Caramel progress ({qualifier})",
             f"Overall [{('#' * filled).ljust(30, '-')}] {percentage:.2f}%",
             f"Features: {count}/{feature_count} completed; weight: {completed}/{total}", ""]
    lines += [f"{name:16} {100 * done / weight:6.2f}%  {n}/{size} features ({done}/{weight} weight)"
              for name, done, weight, n, size in rows]
    lines += ["", f"Current task: {data['current_task']}", f"Next task: {data['next_task']}",
              f"Latest update: {data['updated_at']}"]
    if data.get("blockers"):
        lines += ["Blockers: " + "; ".join(data["blockers"])]
    return "\n".join(lines)


if __name__ == "__main__":
    try:
        print(render(json.loads(pathlib.Path(sys.argv[1]).read_text())))
    except (OSError, ValueError, KeyError, TypeError, IndexError) as error:
        print(f"Cannot read progress: {error}", file=sys.stderr)
        sys.exit(1)
