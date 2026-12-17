#!/usr/bin/env python3
"""Daily drift signal for the Izanagi -> Orpheus sync ledger (docs/p3/izanagi_sync.md).

Usage (from the Orpheus repo root, or with --orpheus):
  python3 tools/p3/izsync_check.py --izanagi /path/to/Persona4-PC [--issues] [--json]
  IZANAGI_REPO=... python3 tools/p3/izsync_check.py

Reads config/izanagi_pin.txt (last Izanagi commit whose shared-layer delta is classified)
and config/izanagi_sync.tsv (sha,date,areas,class,status,ref,owner,subject). Lists every
Izanagi commit touching the shared port layer since the pin that has no ledger row and
reports the A/B backlog and its oldest age. Exit 0 clean, 1 drift or missing ledger/pin.
Optional --issues lists Raikaru/Izanagi issues closed since the pin date with gh (read only).
"""
import argparse
import datetime as dt
import json
import os
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SHARED = ["src/render", "src/platform", "src/cri", "src/rwclean", "tools/gen_port.py",
          "tools/port64", "android", "ci/android"]
LEDGER = "config/izanagi_sync.tsv"
PIN = "config/izanagi_pin.txt"


def git(repo, *args):
    out = subprocess.run(["git", "-C", str(repo), *args], check=True, text=True,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return out.stdout


def read_ledger(path):
    rows = {}
    with open(path, encoding="utf-8") as f:
        head = f.readline().rstrip("\n").split("\t")
        for line in f:
            p = line.rstrip("\n").split("\t")
            if len(p) < len(head):
                p += [""] * (len(head) - len(p))
            row = dict(zip(head, p))
            rows[row["sha"][:10]] = row
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--izanagi", default=os.environ.get("IZANAGI_REPO", ""))
    ap.add_argument("--orpheus", default=str(ROOT))
    ap.add_argument("--issues", action="store_true", help="also list Izanagi issues closed since the pin date (gh, read-only)")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()
    orpheus = pathlib.Path(args.orpheus)
    if not args.izanagi:
        sys.stderr.write("izsync_check: --izanagi PATH or IZANAGI_REPO is required (read-only Persona4-PC clone)\n")
        return 2
    izanagi = pathlib.Path(args.izanagi)
    if not (izanagi / ".git").exists():
        # allow a bare repo or any worktree git dir
        try:
            git(izanagi, "rev-parse", "--git-dir")
        except Exception as exc:
            sys.stderr.write(f"izsync_check: {izanagi} is not a git repository: {exc}\n")
            return 2
    pin_file = orpheus / PIN
    ledger_file = orpheus / LEDGER
    if not pin_file.exists():
        sys.stderr.write(f"izsync_check: missing {PIN}\n")
        return 2
    pin = pin_file.read_text(encoding="utf-8").strip().split()[0]
    if not ledger_file.exists():
        sys.stderr.write(f"izsync_check: missing {LEDGER}\n")
        return 1
    rows = read_ledger(ledger_file)
    try:
        git(izanagi, "cat-file", "-e", pin + "^{commit}")
    except Exception:
        sys.stderr.write(f"izsync_check: pin {pin[:10]} is not in the Izanagi clone (history rewritten?)\n")
        return 1
    log = git(izanagi, "log", "--format=%H%x09%ad%x09%s", "--date=short", f"{pin}..HEAD", "--", *SHARED)
    commits = []
    for line in log.splitlines():
        if not line.strip():
            continue
        sha, date, subj = line.split("\t", 2)
        commits.append((sha, date, subj))
    unclassified = [c for c in commits if c[0][:10] not in rows]
    backlog = []
    today = dt.date.today()
    for sha, row in sorted(rows.items(), key=lambda kv: kv[1].get("date", "")):
        if row.get("class") in ("A", "B") and row.get("status") == "deferred":
            try:
                age = (today - dt.date.fromisoformat(row["date"])).days
            except ValueError:
                age = -1
            backlog.append({"sha": sha, "date": row["date"], "class": row["class"], "age_days": age,
                            "ref": row["ref"], "subject": row["subject"]})
    counts = {}
    for row in rows.values():
        key = f"{row.get('class')}/{row.get('status')}"
        counts[key] = counts.get(key, 0) + 1
    issue_list = []
    if args.issues:
        try:
            out = subprocess.run(["gh", "issue", "list", "-R", "Raikaru/Izanagi", "--state", "all",
                                  "--limit", "100", "--json", "number,title,state,closedAt,updatedAt"],
                                 check=True, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE).stdout
            pin_date = git(izanagi, "show", "-s", "--format=%cs", pin).strip()
            for it in json.loads(out):
                stamp = (it.get("closedAt") or it.get("updatedAt") or "")[:10]
                if it.get("state") == "CLOSED" and stamp >= pin_date:
                    issue_list.append(it)
        except Exception as exc:
            sys.stderr.write(f"izsync_check: gh issue query skipped: {exc}\n")
    result = {
        "pin": pin,
        "checked_izanagi": git(izanagi, "rev-parse", "HEAD").strip(),
        "shared_commits_since_pin": len(commits),
        "unclassified": [{"sha": s, "date": d, "subject": subj} for s, d, subj in unclassified],
        "ledger_rows": len(rows),
        "counts": counts,
        "backlog": backlog,
        "issues_closed_since_pin": issue_list,
    }
    if args.json:
        print(json.dumps(result, indent=2))
    else:
        print(f"Izanagi sync check: pin {pin[:10]}, izanagi {result['checked_izanagi'][:10]}, "
              f"{len(commits)} shared-path commits since pin, {len(unclassified)} unclassified")
        print(f"ledger: {len(rows)} rows; " + ", ".join(f"{k} {v}" for k, v in sorted(counts.items())))
        if unclassified:
            print("UNCLASSIFIED shared-path commits (add rows to config/izanagi_sync.tsv):")
            for sha, date, subj in unclassified:
                print(f"  {sha[:10]} {date} {subj[:120]}")
        else:
            print("unclassified: none")
        if backlog:
            oldest = max(b["age_days"] for b in backlog)
            print(f"A/B deferred backlog: {len(backlog)} (oldest {oldest} days)")
            for b in backlog:
                print(f"  {b['sha'][:10]} {b['class']} {b['age_days']}d {b['ref'][:70]}")
        if args.issues:
            print(f"issues closed since pin date: {len(issue_list)}")
            for it in issue_list:
                print(f"  #{it['number']} {it['title'][:100]}")
    return 1 if unclassified else 0


if __name__ == "__main__":
    sys.exit(main())
