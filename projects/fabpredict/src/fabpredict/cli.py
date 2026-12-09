"""fabpredict CLI.

    python3 -m fabpredict evaluate --log runs/faults.ndjson \
        --manifest runs/faults.manifest.json --out runs/fabpredict_alerts.ndjson
"""

from __future__ import annotations

import argparse
import sys

from fabpredict.evaluate import evaluate, print_comparison_table, write_alert_log


def _cmd_evaluate(args: argparse.Namespace) -> int:
    result = evaluate(args.log, args.manifest)
    print(
        f"fabpredict: {len(result.all_findings)} finding(s) across {len(result.reports)} detector(s)"
    )
    print()
    print_comparison_table(result)
    if args.out:
        n = write_alert_log(result, args.facility_id, args.out)
        print(f"\nwrote {n} maintenance.alert event(s) to {args.out}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="fabpredict")
    sub = parser.add_subparsers(dest="command", required=True)

    p_eval = sub.add_parser("evaluate", help="score every detector against a labelled run")
    p_eval.add_argument("--log", required=True, help="NDJSON event log (equipment.telemetry)")
    p_eval.add_argument("--manifest", required=True, help="run manifest with fault_manifest")
    p_eval.add_argument("--out", default=None, help="write maintenance.alert events here")
    p_eval.add_argument("--facility-id", default="FAB-A", dest="facility_id")
    p_eval.set_defaults(func=_cmd_evaluate)

    args = parser.parse_args(argv)
    return int(args.func(args))


if __name__ == "__main__":
    sys.exit(main())
