#!/usr/bin/env bash
# Checks that concurrent tools/p3vita/build.sh builds do not break each other (docs/platform/building.md):
#   1. a build of a directory that another build holds waits, and touches nothing in it meanwhile;
#   2. a trim of the generated-output cache (tools/p3vita/build_cache_trim.py) skips an entry that build_cache.lookup is reading;
#   3. it skips a publish in progress (run_bytes' staging directory), and removes one left over once its key's lock is free.
#
#   tools/p3vita/concurrent-build-test.sh
set -euo pipefail

repo="$(cd "$(dirname "$0")/../.." && pwd -P)"
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT
fail=0

build="$scratch/build"
mkdir "$build"
exec {held}<"$build"
flock "$held"
rc=0
P3VITA_BUILD_CACHE="$scratch/cache" P3VITA_BASE_ROOT="$scratch/base" timeout 15 "$repo/tools/p3vita/build.sh" "$build" >"$scratch/out" 2>&1 || rc=$?
exec {held}<&-
if [[ $rc == 124 && -z "$(ls -A "$build")" ]] && grep -q "waiting for it" "$scratch/out"; then
    echo "ok: a second build of a held build directory waits"
else
    echo "FAIL: a second build of a held build directory did not wait (exit $rc, directory: $(ls -A "$build" | head -3 | tr '\n' ' '))"
    sed 's/^/    /' "$scratch/out" | head -10
    fail=1
fi

python3 -I - "$repo" "$scratch/store" <<'EOF' || fail=1
import fcntl, importlib.util, os, sys
from pathlib import Path

repo, store = Path(sys.argv[1]), Path(sys.argv[2])
os.environ.update(P4PC_BUILD_CACHE_DIR=str(store), P4PC_BUILD_TOOLCHAIN_ID="sha256:" + "0" * 64)
os.environ.pop("P4PC_BUILD_TRACE_DIR", None)


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


build_cache = load("build_cache", repo / "tools/build_cache.py")
trim = load("build_cache_trim", repo / "tools/p3vita/build_cache_trim.py")
(store / "locks").mkdir(parents=True)
failed = False

build_cache.run_bytes("test", {"n": 1}, lambda: b"payload")
read = build_cache._read
build_cache._read = lambda entry, key: (trim.trim(store, 0), read(entry, key))[1]
try:
    ok = build_cache.lookup("test", {"n": 1}) == b"payload"
except build_cache.CacheCorruption as error:
    ok, failed = False, True
    print(f"    {error}")
build_cache._read = read
print("ok: a trim during a lookup keeps the entry" if ok else "FAIL: a trim during a lookup removed the entry")
failed |= not ok

_, key, entry = build_cache._locate("test", {"n": 2})
staging = entry.parent / (key + ".inprogress")
staging.mkdir(parents=True)
(staging / "payload.z").write_bytes(b"x")
with (store / "locks" / (key + ".lock")).open("a+b") as lock:
    fcntl.flock(lock.fileno(), fcntl.LOCK_EX)
    trim.trim(store, 0)
    kept = staging.exists()
trim.trim(store, 0)
ok = kept and not staging.exists()
print("ok: a trim skips a publish in progress and removes a left-over one" if ok else
      f"FAIL: a trim {'removed a publish in progress' if not kept else 'kept a left-over publish'}")
failed |= not ok
sys.exit(1 if failed else 0)
EOF

exit $fail
