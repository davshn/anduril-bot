#!/bin/sh
# Keeps the owner's notes repository in step with GitHub for Anduril's notes tools:
# commits what Anduril wrote, takes the owner's changes, and pushes, every NOTES_SYNC_INTERVAL seconds.
set -eu

repo_dir=${NOTES_DIR:-/notes}
branch=${NOTES_BRANCH:-main}
interval=${NOTES_SYNC_INTERVAL:-120}
key=${NOTES_KEY:-/run/secrets/notes-key}
known_hosts=${NOTES_KNOWN_HOSTS:-/etc/notes-sync/known_hosts}

log() {
    printf '%s notes-sync: %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*" >&2
}

if [ -z "${NOTES_REPO:-}" ]; then
    log "NOTES_REPO is empty: set it in .env, as the README's Memory section says"
    exit 1
fi
if [ ! -f "$key" ]; then
    log "no deploy key at $key: create notes-key, as the README's Memory section says"
    exit 1
fi

key_copy=$(mktemp)
trap 'rm -f "$key_copy"' EXIT
cat "$key" >"$key_copy"
chmod 600 "$key_copy"
export GIT_SSH_COMMAND="ssh -i $key_copy -o IdentitiesOnly=yes -o StrictHostKeyChecking=yes -o UserKnownHostsFile=$known_hosts"

git config --global user.name "Anduril"
git config --global user.email "anduril@notes.invalid"
git config --global init.defaultBranch "$branch"
git config --global core.quotePath false
git config --global --replace-all safe.directory "$repo_dir"

if [ ! -d "$repo_dir/.git" ]; then
    if [ -n "$(ls -A "$repo_dir" 2>/dev/null)" ]; then
        log "$repo_dir has files but is not a repository: move them away, then restart"
        exit 1
    fi
    git clone --quiet "$NOTES_REPO" "$repo_dir"
    log "cloned the notes repository"
fi
cd "$repo_dir"

commit_local() {
    git add -A || return 1
    if ! git diff --cached --quiet; then
        git commit --quiet -m "$1" || return 1
    fi
}

keep_conflict_copies() {
    stamp=$(date '+%Y-%m-%d %H%M')
    saved=$(mktemp -d)
    commit_local "notes: Anduril's notes" || return 1
    base=""
    if base=$(git merge-base HEAD "origin/$branch"); then
        git diff --name-only --diff-filter=AM "$base" HEAD >"$saved/list" || return 1
    else
        git ls-tree -r --name-only HEAD >"$saved/list" || return 1
    fi
    n=0
    while IFS= read -r file; do
        n=$((n + 1))
        if git diff --quiet "origin/$branch" HEAD -- "$file"; then
            continue
        fi
        git show "HEAD:$file" >"$saved/$n" || return 1
        printf '%s\n' "$file" >"$saved/$n.name"
        # A note the owner did not touch keeps Anduril's version in place.
        if ! git cat-file -e "origin/$branch:$file" 2>/dev/null ||
            { [ -n "$base" ] && git diff --quiet "$base" "origin/$branch" -- "$file"; }; then
            : >"$saved/$n.own"
        fi
    done <"$saved/list"
    git reset --quiet --hard "origin/$branch" || return 1
    for name_file in "$saved"/*.name; do
        [ -e "$name_file" ] || continue
        file=$(cat "$name_file")
        if [ -e "${name_file%.name}.own" ]; then
            target=$file
        else
            target="${file%.md} (conflicto Anduril $stamp).md"
            log "kept Anduril's version of a note that the owner also changed, as a conflict copy"
        fi
        mkdir -p "$(dirname "$target")"
        cp "${name_file%.name}" "$target"
    done
    rm -rf "$saved"
    commit_local "notes: keep Anduril's lines that clashed with the owner's"
}

sync_once() {
    commit_local "notes: Anduril's notes" || return 1
    git fetch --quiet origin || return 1
    if git rev-parse --verify --quiet "refs/remotes/origin/$branch" >/dev/null; then
        if ! git rev-parse --verify --quiet HEAD >/dev/null; then
            git checkout --quiet -B "$branch" "origin/$branch" || return 1
        elif ! git rebase --quiet --autostash "origin/$branch" >/dev/null 2>&1; then
            git rebase --abort >/dev/null 2>&1 || true
            keep_conflict_copies || return 1
        fi
    fi
    if git rev-parse --verify --quiet HEAD >/dev/null &&
        [ "$(git rev-parse HEAD)" != "$(git rev-parse --verify --quiet "origin/$branch" || true)" ]; then
        git push --quiet origin "HEAD:refs/heads/$branch" || return 1
    fi
}

if [ -n "${NOTES_SYNC_ONCE:-}" ]; then
    sync_once
    exit $?
fi

while :; do
    if ! sync_once; then
        log "sync failed; trying again in ${interval}s"
    fi
    sleep "$interval"
done
