#!/usr/bin/env bash
# On the hosted runner. Each job starts with a fresh checkout and its own empty build dir.
set -euo pipefail
root=$RUNNER_TEMP/orpheus
mkdir -p "$root"/{dist,build}
archive() {
    local repo=$1 commit=$2 dest=$3
    git init -q --bare "$root/$repo.git"
    git -C "$root/$repo.git" fetch --no-tags --depth=1 "https://github.com/Raikaru/$repo.git" "$commit"
    mkdir "$root/$dest"
    git -C "$root/$repo.git" archive "$commit" | tar -x -C "$root/$dest"
}
archive Persona4-Decompilation 3a2814000d25d16a1aba5ece57d9a098814b0ccc p4pin
archive Izanagi 5aea509f6fc47167f1119f420d34b235dd32b802 izroot
src=$PWD
mounts=()
if [[ -z $P4PC_BUILD_VERSION ]]; then
    mkdir -p "$root/ccache"
    mounts+=(-v "$root/ccache:/ccache")
fi
P4PC_CHECK_SHA=$(git -C "$src" rev-parse HEAD)
[[ $P4PC_CHECK_SHA == "${GITHUB_SHA:-$P4PC_CHECK_SHA}" ]]
export P4PC_CHECK_SHA
git -C "$src" submodule status
docker image inspect --format '{{.Id}}' orpheus-build:local
docker run --rm -w /orpheus/build "${mounts[@]}" \
    -v "$src:/orpheus/src" -v "$GITHUB_ACTION_PATH:/scripts:ro" \
    -v "$root/p4pin:/orpheus/p4pin:ro" -v "$root/izroot:/orpheus/izroot:ro" \
    -v "$root/build:/orpheus/build" -v "$root/dist:/orpheus/dist" \
    -e TARGET -e SOURCE_DATE_EPOCH=0 -e P4PC_BUILD_VERSION -e P4PC_CHECK_SHA \
    orpheus-build:local bash /scripts/build.sh
if [[ -f $root/build/hashes ]]; then
    {
        echo "### $TARGET ($P4PC_CHECK_SHA)"
        echo '```'
        docker image inspect --format 'image: {{.Id}}' orpheus-build:local
        cat "$root/build/hashes"
        echo '```'
    } >> "$GITHUB_STEP_SUMMARY"
fi
